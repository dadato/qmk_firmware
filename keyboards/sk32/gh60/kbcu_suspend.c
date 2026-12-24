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
 * USB 总线挂起期间的深睡眠与唤醒（SK32F077 STOP 模式）。
 *
 * suspend_power_down_kb() 会在挂起循环的每一轮被调用
 * （tmk_core/protocol/chibios/chibios.c 的 protocol_pre_task()），这里覆盖
 * 弱定义，让核心进入 STOP 而不是空转 wait_ms(17)：
 *   - 挂起开始时 kbcu_suspend_enter() 停掉 KBCU 与 LED DMA，把 15 条列线
 *     全部拉低、KEY 行接成带上拉的 EXTI 输入（详见 kbcu_matrix.c）；
 *   - 每一轮先采样行电平：有键按下就不睡，直接上报；
 *   - 没有键按下才进 STOP，被 TIM6 周期 tick / USB resume / 按键边沿唤醒；
 *   - 唤醒后立刻恢复时钟（sk32_lowpower_stop_restore）并重新采样。
 * suspend_wakeup_init_kb() 在总线真正恢复时恢复引脚与 KBCU。
 *
 * 逐键上报与 settle 的逻辑与 sk32/kb17、sk32/ld7_oled 一致：连按只上报
 * 一次，且上报后短暂不睡，否则会错过主机对 resume 的应答。
 */

#include "quantum.h"
#include "hal.h"
#include "hal_low_power_lld.h"
#include "kbcu_gh60.h"
#include "suspend.h"

#if (SK32_HAL_USE_LOWPOWER == TRUE)

/* 上报唤醒后继续保持清醒的挂起循环轮数。一轮约等于 wait_ms(17) 加一次
 * 采样，40 轮约 0.7 s：主机应答 resume 时会自己驱动 resume 再发 SOF，
 * 这时进 STOP 会把 USB 时钟关掉，应答就错过了。 */
#define KBCU_WAKE_SETTLE_PASSES 40U

static bool     kbcu_suspended      = false; /* KBCU 已停、引脚已接管 */
static bool     kbcu_press_reported = false; /* 本次按下已通知主机 */
static uint16_t kbcu_wake_settle    = 0U;    /* 剩余清醒轮数 */

void suspend_power_down_kb(void) {
    uint32_t edges = 0U;
    gh60_watchdog_feed();

    if (!kbcu_suspended) {
        gh60_usb_suspend(true);
        kbcu_suspend_enter();
        kbcu_suspended = true;
    }

    /* 列线已被拉低，所以这里读到的是真实按下状态：挂起期间一直按住的键
     * 也能看到，而不是只依赖 EXTI 边沿（边沿在 enter() 的清理里已经丢掉）。 */
    uint32_t pressed = kbcu_suspend_keys_down();

    if ((pressed == 0U) && (kbcu_wake_settle == 0U)) {
        sk32_lowpower_stop_enter();

        /* 在一个睡眠窗口内按下又松开的轻敲不留电平，只剩这条锁存的沿，
         * 必须在清理前读走。 */
        edges = kbcu_suspend_take_edges();

        /* STOP 拆掉了 PLL/HSI 配置，唤醒后重建时钟（同时也恢复 USB 的
         * 48MHz 参考），否则后续外设与报告都不可用。 */
        sk32_lowpower_stop_restore();

        /* 按键可能还按着，唤醒后重新采样 */
        pressed = kbcu_suspend_keys_down();
    }

    if (pressed != 0U) {
        /* 有键按下：只上报一次。若每轮都驱动 USB resume，总线会一直停在
         * resume 状态，主机的应答永远收不到，唤醒就被丢弃。 */
        if (!kbcu_press_reported) {
            kbcu_press_reported = true;
            kbcu_wake_settle    = KBCU_WAKE_SETTLE_PASSES;
            usb_lld_wakeup_host(&USBD1);
        }
    } else {
        /* 没有键按着：松开本身不驱动 resume（会冲掉主机对上一次按下的
         * 应答），但轻敲只留下边沿，用边沿补报一次。 */
        if (edges != 0U) {
            kbcu_wake_settle = KBCU_WAKE_SETTLE_PASSES;
            usb_lld_wakeup_host(&USBD1);
        }
        kbcu_press_reported = false;
    }

    if (kbcu_wake_settle != 0U) {
        kbcu_wake_settle--;
    }

    suspend_power_down_user();
}

void suspend_wakeup_init_kb(void) {
    kbcu_press_reported = false;
    kbcu_wake_settle    = 0U;

    if (kbcu_suspended) {
        kbcu_suspend_leave();
        kbcu_suspended = false;
    }

    gh60_usb_suspend(false);
    suspend_wakeup_init_user();
}

#endif /* SK32_HAL_USE_LOWPOWER */
