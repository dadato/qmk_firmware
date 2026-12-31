/* Copyright 2026 SK32
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * SK32 GH60 按键扫描 + LED 帧提交，全部基于 SK32F077 的 KBCU 外设。
 *
 * KBCU 工作在独立扫描模式（independent scan mode）：RGB 列扫描与 KEY 扫描
 * 由硬件同步进行，按键状态从 KSR[6] 寄存器读出（每寄存器 4 列 × 8 行）。
 * QMK 侧使用 CUSTOM_MATRIX = lite，matrix_scan_custom() 只需把 KSR 拼装
 * 成 5 行 × 15 列的行位图。
 *
 * RGB 数据由 DMA1 通道 4 以内存→外设方式循环写入 KBCU->DMAR：每个
 * (列, 行) 灯位一个 32 位字（R | G << 8 | B << 16 | mask << 24），
 * 共 17 列 × 5 行 = 85 字，按列优先排列。DCR 的突发长度 = 行数 - 1
 * （与厂商例程 7 行取 6 的用法一致）。DMA 一直运行，kbcu_rgb.c 只需
 * 改写 RAM 中的帧缓冲，下一帧硬件自动取到新数据。
 */

#include "quantum.h"
#include "hal.h"
#include "hal_kbcu_lld.h"
#include "kbcu_gh60.h"
#include "gh60_test.h"

/* 物理列 → 矩阵列：物理列 6（PA13/SWDIO）与 8（PA14/SWCLK）被调试口占用 */
const uint8_t kbcu_col_to_matrix[KBCU_COL_COUNT] = {
    0, 1, 2, 3, 4, 5, 0xFF, 6, 0xFF, 7, 8, 9, 10, 11, 12, 13, 14,
};

typedef struct {
    GPIO_TypeDef *port;
    uint8_t       pad;
    uint8_t       af;
} kbcu_pin_t;

/* COL0..COL16（扫描输出，同时是灯珠阴极），复用功能按数据手册 AF 表 */
static const kbcu_pin_t kbcu_col_pins[] = {
    {GPIOA, 8U, 7U},   /* COL3  */
    {GPIOA, 9U, 7U},   /* COL4  */
    {GPIOA, 10U, 7U},  /* COL5  */
    {GPIOA, 15U, 7U},  /* COL9  */
    {GPIOB, 3U, 7U},   /* COL14 */
    {GPIOB, 4U, 7U},   /* COL15 */
    {GPIOB, 7U, 8U},   /* COL16 */
    {GPIOC, 7U, 7U},   /* COL0  */
    {GPIOC, 8U, 7U},   /* COL1  */
    {GPIOC, 9U, 7U},   /* COL2  */
    {GPIOC, 10U, 7U},  /* COL10 */
    {GPIOC, 11U, 7U},  /* COL11 */
    {GPIOC, 12U, 7U},  /* COL12 */
    {GPIOD, 2U, 7U},   /* COL13 */
    {GPIOD, 7U, 7U},   /* COL7  */
};

/* KEY0..KEY4（行输入） */
static const kbcu_pin_t kbcu_key_pins[] = {
    {GPIOD, 3U, 9U}, /* KEY0 */
    {GPIOB, 8U, 9U}, /* KEY1 */
    {GPIOB, 9U, 9U}, /* KEY2 */
    {GPIOD, 4U, 9U}, /* KEY3 */
    {GPIOF, 1U, 8U}, /* KEY4 */
};

/* ROW0..ROW4 的 R/G/B 阳极（KBCU 的 LED PWM 输出） */
static const kbcu_pin_t kbcu_led_pins[] = {
    {GPIOA, 4U, 7U},  /* ROW0_R */
    {GPIOA, 5U, 7U},  /* ROW0_G */
    {GPIOA, 6U, 7U},  /* ROW0_B */
    {GPIOA, 7U, 7U},  /* ROW1_R */
    {GPIOC, 4U, 7U},  /* ROW1_G */
    {GPIOC, 5U, 7U},  /* ROW1_B */
    {GPIOB, 0U, 7U},  /* ROW2_R */
    {GPIOB, 1U, 7U},  /* ROW2_G */
    {GPIOB, 2U, 7U},  /* ROW2_B */
    {GPIOB, 10U, 7U}, /* ROW3_R */
    {GPIOB, 11U, 7U}, /* ROW3_G */
    {GPIOB, 12U, 7U}, /* ROW3_B */
    {GPIOB, 13U, 7U}, /* ROW4_R */
    {GPIOB, 14U, 7U}, /* ROW4_G */
    {GPIOB, 15U, 7U}, /* ROW4_B */
};

/* LED 帧缓冲：每灯位一个 32 位字，由 kbcu_rgb.c 填写 */
uint32_t kbcu_led_frame[KBCU_LED_FRAME_WORDS];

static void set_alternate(const kbcu_pin_t *pins, size_t count, uint32_t flags) {
    for (size_t i = 0; i < count; i++) {
        palSetPadMode(pins[i].port, pins[i].pad, PAL_MODE_ALTERNATE(pins[i].af) | flags);
    }
}

/* 直接写 PUPDR 强制上拉：KBCU 使能时可能重新初始化引脚配置，
 * 只靠 palSetPadMode() 设置的上拉会被清掉，导致 KEY 行线浮空。 */
static void force_pullup(const kbcu_pin_t *pins, size_t count) {
    for (size_t i = 0; i < count; i++) {
        uint32_t shift      = (uint32_t)pins[i].pad * 2U;
        pins[i].port->PUPDR = (pins[i].port->PUPDR & ~(3U << shift)) | (1U << shift);
    }
}

/* 驱动能力：GPIOx_DCR[0]（偏移 0x34）管 pin0..7，DCR[1]（偏移 0x38）
 * 管 pin8..15，每个引脚 4 位，取值 0..7 对应 LEVEL 0..7。OSPEEDR 只决定
 * 边沿速度，真正决定灌/拉电流的是 DCR，默认 LEVEL 0 驱动太弱。 */
static void set_drive_level(GPIO_TypeDef *port, uint8_t pad, uint32_t level) {
    uint32_t           shift = (uint32_t)(pad & 7U) * 4U;
    volatile uint32_t *dcr   = &port->DCR[pad >> 3];
    *dcr                     = (*dcr & ~(0xFU << shift)) | ((level & 0xFU) << shift);
}

/* 复用输出 → 普通推挽输出：先清 ODR、清 AFR，再切 MODER。
 * palSetPadMode() 对非复用模式是"先切 MODER 再写 AFR"，引脚切到 GPIO 瞬间
 * 仍带着旧复用号，会被残留的外设输出带出毛刺，所以这里自己按先 AFR 后
 * MODER 的顺序处理。 */
static void pin_to_output_low(GPIO_TypeDef *port, uint8_t pad) {
    uint32_t shift = (uint32_t)(pad & 7U) * 4U;

    palClearPad(port, pad);
    port->AFR[pad >> 3U] &= ~(0xFU << shift);
    palSetPadMode(port, pad, PAL_MODE_OUTPUT_PUSHPULL);
}

static const KBCUConfig kbcu_config = {
    .columns_num             = KBCU_COLUMNS_NUM,
    .columns_cycle_value     = KBCU_COLUMNS_CYCLE_VALUE,
    .columns_cycle_count     = KBCU_COLUMNS_CYCLE_COUNT,
    .clock_division          = KBCU_CLOCK_DIVISION,
    .key_effective_level     = KBCU_KEY_LEVEL_LOW,
    .columns_effective_level = KBCU_COLUMN_LEVEL_LOW,
    .dead_time               = KBCU_DEAD_TIME,
    .flicker_length          = KBCU_FLICKER_LENGTH,
    .column_mask             = KBCU_COLUMN_MASK,
};

/* 35 个 KBCU 引脚的默认状态：与厂商 KBCUDVE_GPIOInit() 一致，列输出与
 * LED 行输出无上下拉，KEY 行输入使能内部上拉，避免行线浮空导致相邻多列
 * 被同时判为按下（按一个键读出整排字符）。所有引脚用中速驱动，高速会加剧
 * 测试板飞线间的串扰；真正的电流能力由 DCR 决定。 */
static void kbcu_pins_config(void) {
    set_alternate(kbcu_col_pins, sizeof(kbcu_col_pins) / sizeof(kbcu_col_pins[0]), PAL_SK32_OSPEED_MID);
    set_alternate(kbcu_key_pins, sizeof(kbcu_key_pins) / sizeof(kbcu_key_pins[0]),
                  PAL_SK32_OSPEED_MID | PAL_SK32_PUPDR_PULLUP);
    set_alternate(kbcu_led_pins, sizeof(kbcu_led_pins) / sizeof(kbcu_led_pins[0]), PAL_SK32_OSPEED_MID);
}

/* 列扫描输出（兼灯珠阴极）与 LED 行驱动的 G/B 线配置为最强驱动 LEVEL 7，
 * ROWn_R 保持默认等级。必须在 kbcu_lld_start() 之后调用，避免外设使能时
 * 把 DCR 冲掉。 */
static void kbcu_drive_config(void) {
    for (size_t i = 0; i < sizeof(kbcu_col_pins) / sizeof(kbcu_col_pins[0]); i++) {
        set_drive_level(kbcu_col_pins[i].port, kbcu_col_pins[i].pad, KBCU_DRIVE_LEVEL_MAX);
    }
    for (size_t i = 0; i < sizeof(kbcu_led_pins) / sizeof(kbcu_led_pins[0]); i++) {
        /* ROWn_R 保持等级 0，G/B 用最强等级 7，用于均衡 RGB 色温；每次启动
         * 显式写回，确保唤醒后恢复同一组驱动等级。 */
        set_drive_level(kbcu_led_pins[i].port, kbcu_led_pins[i].pad,
                        ((i % 3U) == 0U) ? 0U : KBCU_DRIVE_LEVEL_MAX);
    }
}

/* 启动 KBCU 与 LED DMA：首次初始化与 STOP 唤醒共用同一套配置。
 * 全硬件扫描，不使用 KBCU 中断：按键状态在任务上下文轮询 KSR。 */
static void kbcu_matrix_start(void) {
    kbcu_pins_config();

    kbcu_lld_init();
    kbcu_lld_start(&kbcu_config);

    /* KBCU 已经启动，再确认一次 KEY 行输入的上拉（见 force_pullup 说明） */
    force_pullup(kbcu_key_pins, sizeof(kbcu_key_pins) / sizeof(kbcu_key_pins[0]));

    kbcu_drive_config();

    /* LED DMA 循环模式，启动一次后持续运行 */
    kbcu_lld_led_dma_start(KBCU_DMBASE_LEDR0, KBCU_LED_ROWS - 1, (const uint8_t *)kbcu_led_frame,
                           sizeof(kbcu_led_frame));
}

void kbcu_matrix_init(void) {
    kbcu_matrix_start();
}

void matrix_init_custom(void) {
    kbcu_matrix_init();
}

#if (SK32_HAL_USE_LOWPOWER == TRUE)

/* =========================================================================
 * 挂起时的按键唤醒接线（SK32 STOP 低功耗，见 kbcu_suspend.c）
 *
 * KBCU 扫描时列线轮流输出低电平。进入 STOP 之前把 15 条列线全部拉低
 * （等价于所有列同时选中），KEY 行改成带上拉的普通输入并接到 EXTI，
 * 于任意按键按下都会把对应行拉低（下降沿），松开由上拉抬起（上升沿）。
 * 唤醒后由 kbcu_suspend_leave() 恢复复用功能并重启 KBCU 与 LED DMA。
 * ========================================================================= */

/* KEY 行在 EXTI 上的位图，位号 = 引脚号 */
static uint32_t kbcu_wake_line_mask(void) {
    uint32_t mask = 0U;

    for (size_t i = 0; i < sizeof(kbcu_key_pins) / sizeof(kbcu_key_pins[0]); i++) {
        mask |= 1U << (uint32_t)kbcu_key_pins[i].pad;
    }

    return mask;
}

/* 采样 KEY 行电平（列线此时已全部拉低）：按下的键读回低电平 */
static uint32_t kbcu_keys_down(void) {
    uint32_t down = 0U;

    for (size_t i = 0; i < sizeof(kbcu_key_pins) / sizeof(kbcu_key_pins[0]); i++) {
        if (palReadPad(kbcu_key_pins[i].port, kbcu_key_pins[i].pad) == PAL_LOW) {
            down |= 1U << (uint32_t)kbcu_key_pins[i].pad;
        }
    }

    return down;
}

void kbcu_suspend_enter(void) {
    /* 停掉 KBCU 与 LED DMA：STOP 会关掉 APB1 时钟，先把外设停干净，
     * 唤醒后按原始配置整体重建，避免扫描状态机停在半帧。 */
    kbcu_lld_stop();

    /* 全部 35 个 KBCU 引脚改回普通 IO：
     *   LED 行（ROWx_R/G/B）输出低 —— 灯珠阳极无电压，彻底不亮；
     *   COL 列输出低 —— 所有列同时“选中”，任意按键都能把对应行拉低；
     *   KEY 行带上拉输入 —— 未按键时读高，按下被列线拉低。
     *
     * 这里只切换引脚模式和电平，不改 DCR：ROWn_R 保持 0、G/B 行与 COL 保持 7
     * 是运行期均衡色温的设计，挂起期间保持原样，唤醒后 kbcu_drive_config()
     * 也会再写回同一组等级。ODR/AFR/MODER 的切换顺序见 pin_to_output_low()。 */
    for (size_t i = 0; i < sizeof(kbcu_led_pins) / sizeof(kbcu_led_pins[0]); i++) {
        pin_to_output_low(kbcu_led_pins[i].port, kbcu_led_pins[i].pad);
    }
    for (size_t i = 0; i < sizeof(kbcu_col_pins) / sizeof(kbcu_col_pins[0]); i++) {
        pin_to_output_low(kbcu_col_pins[i].port, kbcu_col_pins[i].pad);
    }

    /* KEY 行改成带上拉的普通输入，并把每条线路由到自己的端口
     * （SYSCFG EXTICR，每线 4 位；SYSCFG 时钟要先打开） */
    rccEnableAPB2(RCC_APB2ENR_SYSCFGEN, true);
    for (size_t i = 0; i < sizeof(kbcu_key_pins) / sizeof(kbcu_key_pins[0]); i++) {
        GPIO_TypeDef *port  = kbcu_key_pins[i].port;
        uint32_t      pad   = (uint32_t)kbcu_key_pins[i].pad;
        uint32_t      portx = (((uint32_t)port - (uint32_t)GPIOA) >> 10U) & 0xFU;
        uint32_t      cr    = pad >> 2U;
        uint32_t      shift = (pad & 3U) * 4U;

        palSetPadMode(port, (uint8_t)pad, PAL_MODE_INPUT_PULLUP);
        SYSCFG->EXTICR[cr] = (SYSCFG->EXTICR[cr] & ~(0xFU << shift)) | (portx << shift);
    }

    /* KEY 行外部中断：双沿都算按键活动 —— 按下把行线拉低、松开由上拉抬起，
     * 以及在同一个睡眠窗口内按下又松开的轻敲，都不会漏掉。IMR/EMR 同时
     * 置位，这些线自身没有独立 NVIC 向量，只用事件把核心从 WFE 唤醒。 */
    uint32_t mask = kbcu_wake_line_mask();
    EXTI->RTSR |= mask;
    EXTI->FTSR |= mask;
    EXTI->EMR |= mask;
    EXTI->IMR |= mask;

    /* 丢弃挂起前残留的沿，避免第一次 WFE 立刻被旧事件唤醒 */
    EXTI->PR = mask;

    /* 上拉建立时间：行线上挂着 15 条列线与二极管，内部上拉（数十 kΩ）
     * 把线拉回高电平需要毫秒级时间。若切换后立刻采样会读回低电平，
     * 被误判成“有键按下”，进而误唤醒主机（表现为主机反复 resume/复位）。 */
    wait_ms(3);
}

uint32_t kbcu_suspend_keys_down(void) {
    return kbcu_keys_down();
}

uint32_t kbcu_suspend_take_edges(void) {
    uint32_t mask = kbcu_wake_line_mask();
    uint32_t edges;

    /* 先读再清：连同 leave() 里的清理一起，绝不让旧沿跨过本次睡眠 */
    edges    = EXTI->PR & mask;
    EXTI->PR = mask;

    return edges;
}

void kbcu_suspend_leave(void) {
    uint32_t mask = kbcu_wake_line_mask();

    EXTI->IMR &= ~mask;
    EXTI->EMR &= ~mask;
    EXTI->FTSR &= ~mask;
    EXTI->RTSR &= ~mask;
    EXTI->PR = mask;

    /* 恢复列/行/LED 的复用功能、上拉与驱动能力，并重启 KBCU 与 LED DMA */
    kbcu_matrix_start();
}

#endif /* SK32_HAL_USE_LOWPOWER */

bool matrix_scan_custom(matrix_row_t current_matrix[]) {
    uint32_t ksr[SK32_KBCU_KSRS];
    kbcu_lld_read_ksr(ksr);

    bool changed = false;
#if GH60_TEST_ACTIVE
    /* 测试固件：SWD 邮箱置位的矩阵位叠加到 KBCU 扫描结果上（走真实防抖/keymap 路径） */
    const bool test_magic_ok = (gh60_test_mb.magic == GH60_TEST_MAGIC);
    const matrix_row_t test_col_mask = (matrix_row_t)((1UL << MATRIX_COLS) - 1UL);
#endif

    for (uint8_t row = 0; row < KBCU_ROW_COUNT; row++) {
        matrix_row_t row_bits = 0;

        for (uint8_t col = 0; col < KBCU_COL_COUNT; col++) {
            uint8_t matrix_col = kbcu_col_to_matrix[col];
            if (matrix_col == 0xFF) {
                continue;
            }
            if ((ksr[col / 4] >> (((col % 4) * 8) + row)) & 1U) {
                row_bits |= (matrix_row_t)1 << matrix_col;
            }
        }

#if GH60_TEST_ACTIVE
        if (test_magic_ok) {
            row_bits |= (matrix_row_t)(gh60_test_mb.keys[row] & test_col_mask);
        }
#endif

        if (row_bits != current_matrix[row]) {
            current_matrix[row] = row_bits;
            changed             = true;
        }
    }

    return changed;
}
