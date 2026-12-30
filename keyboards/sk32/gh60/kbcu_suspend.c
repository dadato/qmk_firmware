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
#include "gh60_log.h"

#if (SK32_HAL_USE_LOWPOWER == TRUE)

/* 上报唤醒后继续保持清醒的挂起循环轮数。一轮约等于 wait_ms(17) 加一次
 * 采样，40 轮约 0.7 s：主机应答 resume 时会自己驱动 resume 再发 SOF，
 * 这时进 STOP 会把 USB 时钟关掉，应答就错过了。 */
#define KBCU_WAKE_SETTLE_PASSES 40U

static bool     kbcu_suspended      = false; /* KBCU 已停、引脚已接管 */
static bool     kbcu_press_reported = false; /* 本次按下已通知主机 */
static uint16_t kbcu_wake_settle    = 0U;    /* 剩余清醒轮数 */
static bool     kbcu_usb_configured = false; /* 本次上电已成功枚举过（进过 ACTIVE） */

/* 只有设备已经枚举完成、当前处于总线挂起态（USB_SUSPENDED）时才允许发
 * 远程唤醒：READY/RESET/STOP 表示主机还没把设备配置好，此时驱动 resume
 * 既不会被主机接受，还会打断正在进行中的枚举，形成 resume/reset 循环。 */
static bool kbcu_usb_wakeable(void) {
    return USBD1.state == USB_SUSPENDED;
}

void suspend_power_down_kb(void) {
    uint32_t edges = 0U;
    gh60_watchdog_feed();

    /* 开机阶段 ChibiOS 会在总线短暂静默时判定 USB_SUSPENDED（主机此时可能
     * 还在枚举，状态停在 READY）。若据此立刻停外设并进 STOP，USB 时钟会被
     * 关掉，枚举被打断，表现为“经常枚举不成功、要拔插才能用”。
     * 因此只有本次上电真正进过 ACTIVE（配置完成）之后，才接管挂起处理。 */
    if (USBD1.state == USB_ACTIVE) {
        kbcu_usb_configured = true;
    }
    if (!kbcu_usb_configured) {
        suspend_power_down_user();
        return;
    }

    if (!kbcu_suspended) {
        gh60_usb_suspend(true);
        kbcu_suspend_enter();
        kbcu_suspended = true;
    }

    /* 列线已被拉低，所以这里读到的是真实按下状态：挂起期间一直按住的键
     * 也能看到，而不是只依赖 EXTI 边沿（边沿在 enter() 的清理里已经丢掉）。
     * 双次采样确认：上拉建立不足或线间串扰会给出单次低电平的假按下，
     * 若据此唤醒主机，会形成“误唤醒→主机 resume→重新挂起”的循环。 */
    uint32_t pressed = kbcu_suspend_keys_down();
    if (pressed != 0U) {
        wait_ms(2);
        pressed &= kbcu_suspend_keys_down();
    }

    if ((pressed == 0U) && (kbcu_wake_settle == 0U) && kbcu_usb_wakeable()) {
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
        if (!kbcu_press_reported && kbcu_usb_wakeable()) {
            kbcu_press_reported = true;
            kbcu_wake_settle    = KBCU_WAKE_SETTLE_PASSES;
            gh60_logf("[sus] wake key pressed=%u", (unsigned)pressed);
            usb_lld_wakeup_host(&USBD1);
        }
    } else {
        /* 没有键按着：松开本身不驱动 resume（会冲掉主机对上一次按下的
         * 应答），但轻敲只留下边沿，用边沿补报一次。 */
        if (edges != 0U && kbcu_usb_wakeable()) {
            kbcu_wake_settle = KBCU_WAKE_SETTLE_PASSES;
            gh60_logf("[sus] wake edge=%u", (unsigned)edges);
            usb_lld_wakeup_host(&USBD1);
        }
        kbcu_press_reported = false;
    }

    if (kbcu_wake_settle != 0U) {
        kbcu_wake_settle--;
    }

#ifdef GH60_LOG_ENABLE
    /* 临时诊断：挂起循环节奏、采样值与唤醒是否被误触发。只在开启日志的构建里
     * 编入，量产深睡循环不保留这组每轮执行的计时与比对。 */
    {
        static uint32_t dbg_last;
        static uint32_t dbg_passes;
        dbg_passes++;
        if (timer_elapsed32(dbg_last) >= 500U) {
            dbg_last = timer_read32();
            gh60_logf("[sus] loop n=%u pressed=%u edges=%u settle=%u", (unsigned)dbg_passes, (unsigned)pressed, (unsigned)edges, (unsigned)kbcu_wake_settle);
        }
    }
#endif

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
