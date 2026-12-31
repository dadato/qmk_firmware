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
 * USB 探针测试固件（跑在 GH60 硬件上验证 kb17 的 USB 库与 USB 硬件）：
 *   - 日志输出位置与 GH60 一致：USART2_TX = PD5（AF11），921600 8N1
 *   - 记录 ChibiOS USB 驱动状态（USBD1.state）跳变、VBUS(PC1) 电平、
 *     QMK 挂起循环的进入/退出，用于判断 USB 是否被主机反复复位。
 * 该固件仅用于台架验证，不进量产。
 */

#include QMK_KEYBOARD_H
#include "hal.h"

#define PROBE_BAUD 921600U
#define PROBE_VBUS_LINE PAL_LINE(GPIOC, 1)

/* SK32 的 USART 是 F1 风格寄存器（SR/DR/BRR/CR1），位定义与 F0 一致 */
#define PROBE_USART_SR_TXE 0x0080U
#define PROBE_USART_CR1_TE 0x0008U
#define PROBE_USART_CR1_UE 0x2000U

/* ChibiOS usbstate_t：0 STOP / 1 RESET / 2 READY / 3 ACTIVE / 4 SUSPENDED */
static const char *probe_state_name(uint8_t st) {
    switch (st) {
        case 0:
            return "STOP";
        case 1:
            return "RESET";
        case 2:
            return "READY";
        case 3:
            return "ACTIVE";
        case 4:
            return "SUSPENDED";
        default:
            return "?";
    }
}

static void probe_putc(char c) {
    uint32_t guard = 200000U;
    while (!(USART2->SR & PROBE_USART_SR_TXE) && guard--) {
    }
    USART2->DR = (uint16_t)(uint8_t)c;
}

static void probe_puts(const char *s) {
    while (*s != '\0') {
        probe_putc(*s++);
    }
}

static void probe_u32(uint32_t v) {
    char    t[11];
    uint8_t n = 0;
    do {
        t[n++] = (char)('0' + (v % 10U));
        v /= 10U;
    } while (v != 0U && n < sizeof(t));
    while (n > 0U) {
        probe_putc(t[--n]);
    }
}

static void probe_begin(void) {
    probe_putc('[');
    probe_u32(timer_read32());
    probe_puts("] ");
}

/* PD5 = USART2_TX，AF11；BRR 直接用 SK32_PCLK1（= SYSCLK，本板 72 MHz），
 * 与 ChibiOS hal_serial_lld 的算法一致：BRR = (PCLK1 + baud/2) / baud */
static void probe_uart_init(void) {
    rccEnableAPB1(RCC_APB1ENR_USART2EN, true);
    palSetLineMode(PAL_LINE(GPIOD, 5), PAL_MODE_ALTERNATE(11) | PAL_SK32_OSPEED_HIGHEST);
    USART2->CR1   = 0U;
    USART2->BRR   = (uint16_t)((SK32_PCLK1 + PROBE_BAUD / 2U) / PROBE_BAUD);
    USART2->CR1   = PROBE_USART_CR1_TE | PROBE_USART_CR1_UE;
    palSetLineMode(PROBE_VBUS_LINE, PAL_MODE_INPUT);
}

static void probe_log_usb(const char *tag) {
    probe_begin();
    probe_puts(tag);
    probe_puts(" state=");
    probe_u32((uint32_t)USBD1.state);
    probe_putc('(');
    probe_puts(probe_state_name((uint8_t)USBD1.state));
    probe_puts(") vbus=");
    probe_u32(palReadLine(PROBE_VBUS_LINE) == PAL_HIGH ? 1U : 0U);
    probe_putc('\r');
    probe_putc('\n');
}

void keyboard_post_init_user(void) {
    probe_uart_init();
    probe_log_usb("boot");
}

void housekeeping_task_user(void) {
    static uint8_t  last_state = 0xFFU;
    static uint32_t last_hb;

    uint8_t  st  = (uint8_t)USBD1.state;
    uint32_t now = timer_read32();
    if (st != last_state) {
        last_state = st;
        probe_log_usb("usb");
    }
    if (timer_elapsed32(last_hb) >= 1000U) {
        last_hb = now;
        probe_log_usb("hb");
    }
}

/* kb17 的挂起路径每轮都会回调这里：确认 QMK 是否反复进出挂起循环 */
void suspend_power_down_user(void) {
    static uint32_t last;
    static uint32_t passes;
    passes++;
    if (timer_elapsed32(last) >= 500U) {
        last = timer_read32();
        probe_begin();
        probe_puts("pwr suspend-loop passes=");
        probe_u32(passes);
        probe_puts(" state=");
        probe_u32((uint32_t)USBD1.state);
        probe_putc('\r');
        probe_putc('\n');
    }
}

void suspend_wakeup_init_user(void) {
    probe_log_usb("pwr wakeup");
}
