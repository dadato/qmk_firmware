#include "quantum.h"
#include "action.h"
#include "dynamic_keymap.h"
#include "rgb_matrix.h"
#include "hal.h"
#include "analog.h"
#include "hal_low_power_lld.h"
#include "kbcu_gh60.h"
#include "suspend.h"
#include "usb_device_state.h"
#include "wb_kbd.h"
#include "wb_keycodes.h"
#include "wb_host.h"
#include "wb_session.h"
#include "gh60_log.h"
#include "gh60_test.h"

#define PA0 PAL_LINE(GPIOA, 0)
#define PA1 PAL_LINE(GPIOA, 1)
#define PB5 PAL_LINE(GPIOB, 5)
#define PB6 PAL_LINE(GPIOB, 6)
#define PC0 PAL_LINE(GPIOC, 0)
#define PC1 PAL_LINE(GPIOC, 1)
#define PC2 PAL_LINE(GPIOC, 2)
#define PC13 PAL_LINE(GPIOC, 13)
#define PC14 PAL_LINE(GPIOC, 14)
#define PC15 PAL_LINE(GPIOC, 15)
#define PF0 PAL_LINE(GPIOF, 0)

static wb_kbd_t wireless;
static bool sleeping;
static bool usb_suspended;
static uint32_t saved_config;
static uint32_t config_changed_at;
static uint8_t preferred_mode = WB_KBD_MODE_BLE;
static uint8_t preferred_profile = 1;
static uint8_t critical_samples;
static bool battery_locked;
static uint8_t recovery_samples;
static uint32_t last_recovery;
static bool recovering;
/* 恢复出厂设置（FN+Esc 长按）：先逐槽清 BLE 绑定（保留 Dongle 绑定），再清主控 EEPROM */
static bool     factory_reset_active;
static uint8_t  factory_reset_stage;
static uint32_t factory_reset_at;
static uint32_t factory_reset_start;
#define GH60_FR_STEP_MS    300U
#define GH60_FR_TIMEOUT_MS 8000U
/* 无线模式/槽位、配对、恢复出厂设置均需长按 GH60_HOLD_MS 才触发，避免误触；
 * 重新配对本身会覆盖旧绑定，因此不再需要单独的“解绑当前槽”键。 */
#define GH60_HOLD_MS 3000U
static bool hold_held;
static bool hold_fired;
static uint16_t hold_keycode;
static uint8_t hold_row;
static uint8_t hold_col;
static uint32_t hold_pressed_at;
static bool rgb_idle_off;
static bool mac_mode;

/* 无线模式手动 Mac 布局开关，保存在 user EEPROM；有线 USB 仍按 OS_DETECTION 自动识别 */
#define GH60_EE_MAC_MAGIC 0x474D0000UL
#define GH60_EE_MAC_ON    0x00000001UL

/* BLE 设备名：GH60-XXXXXX，后缀取芯片 96 位唯一 ID 低 24 位，避免同款多台重名 */
static char ble_name_buf[13] = "GH60";

static void gh60_update_ble_name(void) {
    static const char hex[] = "0123456789ABCDEF";
    const uint8_t    *uid = (const uint8_t *)0x1FFFF7AC;

    ble_name_buf[0] = 'G';
    ble_name_buf[1] = 'H';
    ble_name_buf[2] = '6';
    ble_name_buf[3] = '0';
    ble_name_buf[4] = '-';
    for (uint8_t i = 0; i < 3; i++) {
        ble_name_buf[5 + i * 2] = hex[(uid[i] >> 4) & 0x0F];
        ble_name_buf[6 + i * 2] = hex[uid[i] & 0x0F];
    }
    ble_name_buf[11] = '\0';
}

static void gh60_load_mac_mode(void) {
    uint32_t v = eeconfig_read_user();
    mac_mode   = ((v & 0xFFFF0000UL) == GH60_EE_MAC_MAGIC) && ((v & GH60_EE_MAC_ON) != 0);
}

static void gh60_save_mac_mode(void) {
    eeconfig_update_user(GH60_EE_MAC_MAGIC | (mac_mode ? GH60_EE_MAC_ON : 0UL));
}

void gh60_apply_host_os_layout(void) {
    bool apple;
#if defined(OS_DETECTION_ENABLE)
    if (wb_host_is_wireless()) {
        apple = mac_mode;
    } else {
        os_variant_t os = detected_host_os();
        apple           = (os == OS_MACOS) || (os == OS_IOS);
    }
#else
    apple = mac_mode;
#endif
    keymap_config.swap_lalt_lgui = apple;
    keymap_config.swap_ralt_rgui = apple;
}

/* USB 在位判定：协议栈只区分活跃/挂起，拔线与主机睡眠都表现为 USB_SUSPENDED，
 * 因此使用 PC1（USB_CHECK，VBUS 分压）做物理判定：VBUS 在位说明主机
 * 只是睡眠，继续留在挂起循环以保留遥控唤醒；VBUS 消失说明已拔线，去抖后
 * 判定无主机并退出挂起循环，交由无线会话回落。ACTIVE 下按毫秒去抖，
 * 拔线后必须收到新的配置/恢复事件，不能仅凭 VBUS 再次变高恢复 USB 优先。 */
#define GH60_VBUS_LOST_PASSES 3U /* 一轮 ≈ wait_ms(17) + 一个 STOP 窗口，去抖约 50ms */
#define GH60_USB_ABSENT_HOLDOFF_MS 300U /* USB 在位判定离线保持，过滤主机瞬时复位 READY 抖动 */
#define GH60_USB_ENUM_RETRY_MS 400U     /* 上电后迟迟不配置时的重枚举间隔 */
#define GH60_USB_ENUM_RETRY_MAX 4U      /* 重枚举次数上限，避免无限断连 */

static bool     s_usb_host_lost;
static bool     s_usb_suspending;
static uint32_t s_usb_suspend_passes;
#if !(GH60_TEST_ACTIVE && defined(GH60_TEST_MODE) && (GH60_TEST_MODE == GH60_TEST_MODE_WIRELESS))
/* 无线测试模式下 gh60_usb_present() 恒返回 false，这两个去抖变量不使用 */
static bool     s_vbus_missing;
static uint32_t s_vbus_missing_at;
#endif
static bool s_usb_reenumerated;
/* 曾经被主机成功配置（收到 SET_CONFIGURATION）过。只有这种挂起才是“主机睡眠”；
 * 充电器/仅 VBUS 的场景永远拿不到配置，不能冒充主机。 */
static bool s_usb_configured_once;

static bool gh60_vbus_present(void);
static bool gh60_charge_present(void);

void notify_usb_device_state_change_kb(struct usb_device_state state) {
    static usb_configure_state_t previous = USB_DEVICE_STATE_NO_INIT;
    if (state.configure_state == USB_DEVICE_STATE_INIT) {
        s_usb_reenumerated    = false;
        s_usb_configured_once = false;
    } else if (state.configure_state == USB_DEVICE_STATE_CONFIGURED) {
        s_usb_configured_once = true;
        if (previous != USB_DEVICE_STATE_CONFIGURED && gh60_vbus_present()) {
            s_usb_reenumerated = true;
        }
    }
    previous = state.configure_state;
    notify_usb_device_state_change_user(state);
}

/* PC1 接 USB_CHECK 网络（VBUS 分压），高电平 = USB 供电在位 */
static bool gh60_vbus_present(void) {
#if GH60_TEST_ACTIVE && defined(GH60_TEST_MODE) && (GH60_TEST_MODE == GH60_TEST_MODE_WIRELESS)
    /* 无线测试模式：逻辑上默认 USB 未连接，忽略真实 VBUS 分压 */
    bool present = false;
#else
    bool present = (palReadLine(PC1) == PAL_HIGH);
#endif
#if GH60_TEST_ACTIVE
    if (gh60_test_mb.magic == GH60_TEST_MAGIC && (gh60_test_mb.vbus_ctrl & GH60_TEST_IO_OVERRIDE) != 0U) {
        present = (gh60_test_mb.vbus_ctrl & GH60_TEST_IO_VALUE) != 0U;
    }
#endif
    return present;
}

static bool gh60_usb_present(void) {
#if GH60_TEST_ACTIVE && defined(GH60_TEST_MODE) && (GH60_TEST_MODE == GH60_TEST_MODE_WIRELESS)
    /* 无线测试模式：USB 一律视为不在位，走无线主机驱动并跳过 USB 挂起/优先路径 */
    return false;
#else
    /* 主机侧会周期性把已枚举设备打回 USB_READY（软件复位后未重新配置），
     * 若直接把 READY 当“不在位”，无线模块会被反复断电重启、指示灯来回闪。
     * 这里加离线保持：一旦判定在位，离线结论必须持续 GH60_USB_ABSENT_HOLDOFF_MS 才生效。 */
    static bool     absent_pending;
    static bool     last_present;
    static uint32_t absent_since;
    bool            present;
    if (USBD1.state == USB_ACTIVE) {
        if (!gh60_vbus_present()) {
            if (!s_vbus_missing) {
                s_vbus_missing = true;
                s_vbus_missing_at = timer_read32();
            }
            if (timer_elapsed32(s_vbus_missing_at) >= 50) {
                if (!s_usb_host_lost) { gh60_logf("[usb] active vbus gone"); }
                s_usb_host_lost      = true;
                s_usb_reenumerated   = false;
                s_usb_configured_once = false; /* 拔线后必须重新枚举才算主机 */
            }
            present = !s_usb_host_lost;
            goto holdoff;
        }
        s_vbus_missing = false;
        s_usb_suspending     = false;
        s_usb_suspend_passes = 0;
        if (s_usb_host_lost) {
#if GH60_TEST_ACTIVE
            /* 测试固件：邮箱显式模拟 VBUS 在位时立即恢复 USB 优先，
             * 无需等待下一次重新枚举（测试板 PC1 分压可能未装配）。 */
            if (gh60_test_mb.magic == GH60_TEST_MAGIC &&
                (gh60_test_mb.vbus_ctrl & GH60_TEST_IO_OVERRIDE) != 0U &&
                (gh60_test_mb.vbus_ctrl & GH60_TEST_IO_VALUE) != 0U) {
                s_usb_host_lost   = false;
                s_usb_reenumerated = false;
                gh60_logf("[usb] host back");
                return true;
            }
#endif
            if (!s_usb_reenumerated) {
                present = false;
                goto holdoff;
            }
            s_usb_host_lost = false;
            gh60_logf("[usb] host back");
        }
        present = true;
        goto holdoff;
    }
    s_vbus_missing = false;
    present        = !s_usb_host_lost && (USBD1.state == USB_SUSPENDED);
holdoff:
    if (present) {
        absent_pending = false;
        last_present   = true;
        return true;
    }
    if (!absent_pending) {
        absent_pending = true;
        absent_since   = timer_read32();
    }
    if (last_present && timer_elapsed32(absent_since) < GH60_USB_ABSENT_HOLDOFF_MS) {
        return true;
    }
    last_present = false;
    /* 只有真正被主机配置过，SUSPENDED 才代表“主机睡眠”。充电器（VBUS 有电但
     * 无主机）拿不到 SET_CONFIGURATION，判为无主机，回落无线。 */
    return s_usb_configured_once && USBD1.state == USB_SUSPENDED;
#endif
}

#if GH60_TEST_ACTIVE && defined(GH60_TEST_MODE) && (GH60_TEST_MODE == 2)
/* 测试固件：模拟真实产品“无线模式下 USB 数据线未接入”，无线模式时 USB RAW HID 不应答 VIA；
 * USB 模式（或邮箱模拟 VBUS 在位）下仍正常应答。 */
bool gh60_test_via_usb_allowed(void) {
    return gh60_usb_present();
}
#endif

/* USB 枚举兜底：主机的端口可能停在上一次会话的挂起态（软件复位/DAP 复位运行时
 * 尤其常见），此时设备一上电就收到 SUSPEND，永远等不到 SOF，枚举走不完，
 * 表现为“经常枚举不成功、要拔插一次才能用”。
 * 上电后若一直没进过 CONFIGURED，就主动断开再连上 D+，给主机一次新的插入
 * 事件强制重新枚举；成功后不再干预（之后的挂起由 kbcu_suspend 逻辑处理）。 */
static void gh60_usb_enum_recover(void) {
    static bool     started;
    static bool     ever_configured;
    static uint32_t last_try;
    static uint8_t  tries;

    if (USBD1.state == USB_ACTIVE) {
        ever_configured = true;
        return;
    }
    if (!started) {
        started  = true;
        last_try = timer_read32();
        return;
    }
    if (ever_configured || tries >= GH60_USB_ENUM_RETRY_MAX) {
        return;
    }
    if (timer_elapsed32(last_try) < GH60_USB_ENUM_RETRY_MS) {
        return;
    }
    last_try = timer_read32();
    tries++;
    gh60_logf("[usb] enum retry %u state=%u", (unsigned)tries, (unsigned)USBD1.state);
    usb_lld_disconnect_bus(&USBD1);
    wait_ms(30);
    usb_lld_connect_bus(&USBD1);
}

/* 无线模式空闲 60s 后关灯；USB 有线模式不做定时无动作熄灭，保持常亮 */
#define GH60_RGB_IDLE_TIMEOUT_MS 60000U

static void rgb_idle_update(void) {
    bool     usb  = gh60_usb_present();
    bool     idle = last_input_activity_elapsed() >= GH60_RGB_IDLE_TIMEOUT_MS;

    if (!rgb_idle_off) {
        if (!usb && !sleeping && !usb_suspended && idle) {
            rgb_idle_off = true;
            rgb_matrix_set_suspend_state(true);
        }
    } else if (usb || !idle) {
        rgb_idle_off = false;
        rgb_matrix_set_suspend_state(false);
    }
}
enum {
    LED_KEY_OFF = 0,
    LED_KEY_CHARGING,
    LED_KEY_LOW_BATT,
    LED_KEY_BLE_PAIRING,
    LED_KEY_BLE_LINKED,
    LED_KEY_BLE_DISCONN,
    LED_KEY_2G4_PAIRING,
    LED_KEY_2G4_LINKED,
    LED_KEY_2G4_DISCONN,
    LED_KEY_USB,
    LED_KEY_MODULE_FAULT,
};
static uint8_t status_led_key = 0xFF;
static uint32_t status_led_key_at;

/* 无线模式下与模组通讯失败的故障锁存：黄灯每 2s 闪一次，通讯恢复后立即清除。 */
static bool module_fault;
static bool module_fault_seen;
static uint32_t module_fault_at;
/* USB 模式进入时刻：充电提示排在最后，要等 USB 黄灯的 15s 窗口结束后才显示，
 * 因此不能复用 status_led_key_at（它在 USB/充电两种 key 之间切换会来回重置）。 */
static uint8_t status_led_mode = 0xFF;
static uint32_t status_led_usb_at;

static uint8_t vbus_last = 0xFF;


static const WDGConfig watchdog_config = {
    .pr = SK32_IWDG_PR_DIV256,
    .rlr = SK32_IWDG_RL(4095),
    .winr = SK32_IWDG_WIN_DISABLED,
};

void gh60_watchdog_feed(void) {
    wdgReset(&WDGD1);
}

void gh60_boost_enable(void) {
    /* +5V also supplies MCU VDD/VDDA: never remove it while executing. */
    palSetLine(PF0);
}

static void module_power(bool on) {
#if GH60_TEST_ACTIVE
    /* 测试板硬件缺陷（P1-22）：拉低 RF_EN 会同时切断 +3.3V（含 SK32 VDDIO），
     * 进入 SLEEP 后 SWD/DAPLink 失联，邮箱无法在 STOP 中写唤醒源。
     * 测试固件保持 RF_EN 为高，确保 STOP 期间 SWD 可用；量产逻辑不变。 */
    (void)on;
    palWriteLine(PC2, PAL_HIGH);
#else
    palWriteLine(PC2, on ? PAL_HIGH : PAL_LOW);
#endif
}

static void sleep_wait_tick(void) {
#if GH60_TEST_ACTIVE
    /* 测试固件：真实 STOP 会停 SWD/AHB-AP 时钟，DAPLink 事务可能无限挂住，
     * 邮箱无法在深睡中写唤醒源。用 10ms 节拍空转模拟 STOP 周期，
     * 保持休眠状态机与 ~1s 电池采样节拍可测；量产仍调用真实 STOP。 */
    wait_ms(10);
#else
    sk32_lowpower_stop_enter();
    sk32_lowpower_stop_restore();
#endif
}

static void sleep_enter(void) {
    gh60_logf("[pwr] sleep");
    gh60_log_flush();
    sleeping = true;
    hold_held = hold_fired = false;
    status_led_key = 0xFF;
    palSetLine(PB5);
    palClearLine(PC13);
    palClearLine(PC14);
    palClearLine(PC15);
#if !GH60_TEST_ACTIVE && !defined(GH60_USB_ONLY)
    kbcu_suspend_enter();
#endif
}

static void sleep_leave(void) {
    gh60_boost_enable();
    if (sleeping) {
#if !GH60_TEST_ACTIVE && !defined(GH60_USB_ONLY)
        kbcu_suspend_leave();
#endif
        sleeping = false;
        led_update_kb(host_keyboard_led_state());
        /* 唤醒后刷新 QMK 输入活动时间戳：否则 idle 钩子仍返回睡前累计的空闲时长，
         * 唤醒防抖 2s 一过 power_task 会立刻重新判定 60s/5min/30min 超时并再次入睡，
         * 表现为“每 2s sleep/wake”循环（充电/VBUS 唤醒源常驻时尤其必现）。 */
        {
            uint32_t now = timer_read32();
            set_activity_timestamps(now, now, now);
        }
        gh60_logf("[pwr] wake");
    }
}

void gh60_usb_suspend(bool suspended) {
    usb_suspended        = suspended;
    s_usb_suspending     = suspended;
    s_usb_suspend_passes = 0;
    if (suspended) {
        gh60_logf("[pwr] usb suspend");
        gh60_log_flush();
        palSetLine(PB5);
        palClearLine(PC13);
        palClearLine(PC14);
        palClearLine(PC15);
    } else {
        gh60_boost_enable();
        led_update_kb(host_keyboard_led_state());
        gh60_logf("[pwr] usb resume");
    }
}

/* 挂起循环的退出条件：总线挂起且 VBUS 已消失（拔线）。
 * PC1/USB_CHECK 仍在位时说明主机只是睡眠，继续留在挂起循环以保留遥控唤醒
 * 能力；VBUS 消失并去抖若干轮后，判定无主机并恢复键盘外设。 */
bool suspend_exit_condition(void) {
    if (s_usb_host_lost) {
        return true;
    }
    if (!s_usb_configured_once) {
        /* 从未枚举成功（充电器/仅 VBUS）：这不是主机睡眠，立即退出挂起循环让无线
         * 会话接管；否则 VBUS 一直在，循环永远退不出来。 */
        if (s_usb_suspending) {
            s_usb_suspending = false;
            gh60_logf("[usb] vbus only, fall back to wireless");
            suspend_wakeup_init();
        }
        return true;
    }
    if (!s_usb_suspending) {
        s_usb_suspending     = true;
        s_usb_suspend_passes = 0;
    }
    if (gh60_vbus_present()) {
        s_usb_suspend_passes = 0;
        return false;
    }
    if (++s_usb_suspend_passes < GH60_VBUS_LOST_PASSES) {
        return false;
    }

    s_usb_host_lost       = true;
    s_usb_reenumerated    = false;
    s_usb_configured_once = false; /* VBUS 消失后必须重新枚举才算主机 */
    s_usb_suspending      = false;
    gh60_logf("[usb] vbus gone, fall back to wireless");
    suspend_wakeup_init();
    return true;
}

static bool battery_sample(uint16_t *mv, uint8_t *pct, bool *charging) {
    *charging = gh60_charge_present();
    if (*charging || gh60_vbus_present()) {
        battery_locked = false;
        critical_samples = recovery_samples = 0;
    }
#if GH60_TEST_ACTIVE
    const bool test_mb_ok = (gh60_test_mb.magic == GH60_TEST_MAGIC);
#endif
    int16_t raw;
#if GH60_TEST_ACTIVE
    if (test_mb_ok && (gh60_test_mb.adc_ctrl & GH60_TEST_ADC_BATTERY) != 0U) {
        raw = (int16_t)gh60_test_mb.battery_raw;
    } else
#endif
    {
        raw = analogReadPin(PC0);
    }
    int16_t reference;
#if GH60_TEST_ACTIVE
    if (test_mb_ok && (gh60_test_mb.adc_ctrl & GH60_TEST_ADC_VREF) != 0U) {
        reference = (int16_t)gh60_test_mb.vref_raw;
    } else
#endif
    {
        adcSK32EnableVREF(&ADCD1);
        wait_us(20);
        reference = adc_read(TO_MUX(17, 0));
        adcSK32DisableVREF(&ADCD1);
    }
    /* SK32 系统存储区的 VREFINT_CAL 为大端字节序（0x1FFFF7BA 字节为 03 D7，
     * 实际值 0x03D7=983，对应 VREFINT≈1.20V@VDDA=5V）；直接按小端 16 位读
     * 会得到 0xD703=55043 而被误判无效。 */
    uint16_t cal_raw     = *(const uint16_t *)0x1FFFF7BA;
    uint16_t calibration = (uint16_t)((cal_raw >> 8) | (cal_raw << 8));
    if (raw <= 0 || reference <= 0 || calibration == 0 || calibration > 4095) {
        return false;
    }
    /* Factory VREFINT calibration is measured at VDDA=5.0V. */
    uint32_t vdda = 5000UL * calibration / reference;
    uint32_t voltage = (uint32_t)raw * vdda * 1510ULL / (4095UL * 510UL);
    if (vdda < 2000 || vdda > 5500 || voltage < 2500 || voltage > 4500) {
        return false;
    }
    static uint16_t filtered;
    filtered = filtered ? (3UL * filtered + voltage) / 4UL : voltage;
    *mv = filtered;
    static const uint16_t curve[] = {3300, 3500, 3600, 3650, 3700, 3750, 3800, 3900, 4000, 4100, 4200};
    uint8_t level = 0;
    while (level < 10 && filtered >= curve[level + 1]) {
        ++level;
    }
    *pct = filtered <= curve[0] ? 0 : level == 10 ? 100 :
           level * 10 + (filtered - curve[level]) * 10 / (curve[level + 1] - curve[level]);
    if (*charging || gh60_vbus_present()) {
        battery_locked = false;
        critical_samples = recovery_samples = 0;
    } else if (battery_locked) {
        if (filtered >= 3550) {
            if (++recovery_samples >= 3) {
                battery_locked = false;
                critical_samples = recovery_samples = 0;
            }
        } else {
            recovery_samples = 0;
        }
    } else if (filtered < 3350) {
        if (critical_samples < 3 && ++critical_samples == 3) {
            battery_locked = true;
        }
    } else {
        critical_samples = 0;
    }
    return true;
}

static const char *status_led_name(uint8_t key) {
    switch (key) {
        case LED_KEY_CHARGING:
            return "charging";
        case LED_KEY_LOW_BATT:
            return "low-batt";
        case LED_KEY_BLE_PAIRING:
            return "ble-pairing";
        case LED_KEY_BLE_LINKED:
            return "ble-linked";
        case LED_KEY_BLE_DISCONN:
            return "ble-broadcast";
        case LED_KEY_2G4_PAIRING:
            return "2g4-pairing";
        case LED_KEY_2G4_LINKED:
            return "2g4-linked";
        case LED_KEY_2G4_DISCONN:
            return "2g4-search";
        case LED_KEY_USB:
            return "usb";
        default:
            return "off";
    }
}

static void status_led_update(const wb_kbd_snapshot_t *state) {
    if (sleeping || usb_suspended || state->power != WB_KBD_POWER_ACTIVE) {
        if (status_led_key != 0xFF) {
            gh60_logf("[led] off (%s)", sleeping ? "sleep" : usb_suspended ? "usb suspend" : "power");
        }
        status_led_key = 0xFF;
        palWriteLine(PC13, false);
        palWriteLine(PC14, false);
        palWriteLine(PC15, false);
        return;
    }
    uint32_t now = timer_read32();
    if (state->mode != status_led_mode) {
        status_led_mode = state->mode;
        if (state->mode == WB_KBD_MODE_USB) {
            status_led_usb_at = now;
        }
    }
    uint8_t key;
    if (state->mode == WB_KBD_MODE_BLE) {
        key = state->wl == WB_KBD_WL_BLE_PAIRING ? LED_KEY_BLE_PAIRING :
              state->linked ? LED_KEY_BLE_LINKED : LED_KEY_BLE_DISCONN;
    } else if (state->mode == WB_KBD_MODE_2G4) {
        key = state->wl == WB_KBD_WL_2G4_PAIRING ? LED_KEY_2G4_PAIRING :
              state->linked ? LED_KEY_2G4_LINKED : LED_KEY_2G4_DISCONN;
    } else if (timer_elapsed32(status_led_usb_at) < 15000) {
        key = LED_KEY_USB;
    } else if (state->batt_low || state->batt_crit) {
        /* 低电倒数第二：USB 黄灯 15s 窗口结束后才显示，且优先于充电提示。
         * 无线模式下链路/配对灯优先，低电不再覆盖链路显示。 */
        key = LED_KEY_LOW_BATT;
    } else if (state->charging) {
        /* 充电提示优先级最低：仅在 USB 模式黄灯窗口结束、且无低电时显示。 */
        key = LED_KEY_CHARGING;
    } else {
        key = LED_KEY_USB;
    }
    /* 模组通讯故障：无线模式下优先级最高的可见状态（黄灯 2s 闪一次）。
     * 方案 B：不改变低功耗策略，IDLE/STANDBY/深睡仍全灭，故障提示只在 ACTIVE 期间显示。 */
    if (module_fault && state->mode != WB_KBD_MODE_USB) {
        key = LED_KEY_MODULE_FAULT;
    }
    if (key != status_led_key) {
        status_led_key = key;
        status_led_key_at = now;
        gh60_logf("[led] %s", status_led_name(key));
    }
    bool steady = timer_elapsed32(status_led_key_at) < 15000;
    bool fast = (now / 125) & 1;
    bool slow = (now / 500) & 1;
    bool red = false, green = false, blue = false;
    switch (key) {
        case LED_KEY_CHARGING:
            red = true;
            break;
        case LED_KEY_LOW_BATT:
            red = slow;
            break;
        /* 说明：batt_crit 也按低电红灯慢闪处理（见下方选择逻辑） */
        case LED_KEY_BLE_PAIRING:
            blue = fast;
            break;
        case LED_KEY_BLE_LINKED:
            blue = steady;
            break;
        case LED_KEY_BLE_DISCONN:
            blue = slow;
            break;
        case LED_KEY_2G4_PAIRING:
            green = fast;
            break;
        case LED_KEY_2G4_LINKED:
            green = steady;
            break;
        case LED_KEY_2G4_DISCONN:
            green = slow;
            break;
        case LED_KEY_USB:
            red = steady;
            green = steady;
            break;
        case LED_KEY_MODULE_FAULT:
            /* 黄（红+绿）每 2s 闪一次，亮 150ms；不受 15s 常亮窗口限制。 */
            red = (now % 2000u) < 150u;
            green = red;
            break;
        default:
            break;
    }
    palWriteLine(PC13, red);
    palWriteLine(PC14, green);
    palWriteLine(PC15, blue);
}

static bool gh60_charge_present(void) {
#if GH60_TEST_ACTIVE
    if (gh60_test_mb.magic == GH60_TEST_MAGIC && (gh60_test_mb.charge_ctrl & GH60_TEST_IO_OVERRIDE) != 0U) {
        return (gh60_test_mb.charge_ctrl & GH60_TEST_IO_VALUE) != 0U;
    }
#endif
    /* PB6=TP4056 CHRG，低=充电中。实测未接电池/充电终止时该脚会 2~3Hz 抖动，
     * 直接电平判定会导致充电状态误报、低电锁定被误清、深睡被反复“充电唤醒”。
     * 这里要求连续 1000ms 低电平才认定充电中；真实充电时 CHRG 恒低，仅延迟约 1s。 */
    static bool     low_active;
    static bool     qualified;
    static uint32_t low_since;
    bool            raw = (palReadLine(PB6) == PAL_LOW);
    if (!raw) {
        low_active = false;
        qualified  = false;
        return false;
    }
    if (!low_active) {
        low_active = true;
        low_since  = timer_read32();
    } else if (!qualified && timer_elapsed32(low_since) >= 1000U) {
        qualified = true;
    }
    return qualified;
}

static uint32_t idle_elapsed(void) {
    /* 充电或 VBUS 在位时不进入空闲/深睡：睡眠唤醒源是电平检测，
     * 带电源入睡会被立刻唤醒并反复 sleep/wake。 */
    if (gh60_charge_present() || gh60_vbus_present()) {
        return 0;
    }
    for (uint8_t row = 0; row < MATRIX_ROWS; ++row) {
        if (matrix_get_row(row)) {
            return 0;
        }
    }
    return last_input_activity_elapsed();
}

/* 休眠状态下检测按键唤醒源。测试固件跳过 kbcu_suspend_enter/leave，KBCU 仍在正常扫描，
 * kbcu_suspend_keys_down() 直接读扫描中的 KEY 行会误判有键按下，导致入睡后约 10ms 立刻
 * 被“唤醒”（空闲睡眠 2s sleep/wake 循环）；测试构建改用 SWD 邮箱按键作为唤醒源。 */
static bool sleep_wake_source_active(void) {
#if GH60_TEST_ACTIVE
    return gh60_test_keys_active();
#else
    return (kbcu_suspend_keys_down() != 0U) || (kbcu_suspend_take_edges() != 0U);
#endif
}

/* 无线库的差分事件：模式/槽位/链路/电量/休眠/失联等关键节点都从这里出 log */
static void wireless_event(void *ctx, const wb_kbd_t *kbd, const wb_kbd_event_t *evt) {
    (void)ctx;
    (void)kbd;

    switch (evt->id) {
        case WB_KBD_EVT_READY: {
            wb_kbd_snapshot_t state;
            wb_kbd_snapshot(kbd, &state);
            if (state.mode == WB_KBD_MODE_BLE || state.mode == WB_KBD_MODE_2G4) {
                preferred_mode = state.mode;
                if (state.mode == WB_KBD_MODE_BLE) { preferred_profile = state.profile; }
                config_changed_at = timer_read32();
            }
            gh60_logf("[wl] ready");
            break;
        }
        case WB_KBD_EVT_MODE_CHANGED:
            if (evt->mode == WB_KBD_MODE_BLE || evt->mode == WB_KBD_MODE_2G4) {
                preferred_mode = evt->mode;
                if (evt->mode == WB_KBD_MODE_BLE && evt->profile >= 1 && evt->profile <= 3) {
                    preferred_profile = evt->profile;
                }
                config_changed_at = timer_read32();
            }
            gh60_logf("[wl] mode -> %u", evt->mode);
            break;
        case WB_KBD_EVT_PROFILE_CHANGED:
            if (evt->mode == WB_KBD_MODE_BLE && evt->profile >= 1 && evt->profile <= 3) {
                preferred_profile = evt->profile;
                config_changed_at = timer_read32();
            }
            gh60_logf("[wl] profile -> %u", evt->profile);
            break;
        case WB_KBD_EVT_LINK_UP:
            gh60_logf("[wl] link up");
            break;
        case WB_KBD_EVT_LINK_DOWN:
            gh60_logf("[wl] link down");
            break;
        case WB_KBD_EVT_USB_PLUGGED:
            gh60_logf("[usb] plugged");
            break;
        case WB_KBD_EVT_USB_UNPLUGGED:
            gh60_logf("[usb] unplugged");
            break;
        case WB_KBD_EVT_BATTERY_CHANGED:
            gh60_logf("[batt] %u%% %umV", evt->battery_pct, evt->battery_mv);
            break;
        case WB_KBD_EVT_BATTERY_LOW:
            gh60_logf("[batt] low");
            break;
        case WB_KBD_EVT_BATTERY_CRITICAL:
            gh60_logf("[batt] critical");
            break;
        case WB_KBD_EVT_CHARGING_CHANGED:
            gh60_logf("[batt] charging=%u", evt->charging);
            break;
        case WB_KBD_EVT_MODULE_LOST:
            gh60_logf("[wl] module lost");
            break;
        case WB_KBD_EVT_MODULE_RECOVERED:
            gh60_logf("[wl] module recovered");
            break;
        case WB_KBD_EVT_ERROR:
            gh60_logf("[wl] error 0x%02X", evt->error);
            break;
        default:
            break;
    }
}

static const wb_kbd_cfg_t wireless_config = {
    .link = {
        .tx_line = PA0, .rx_line = PA1,
        .mode_line = PAL_NOLINE, .pair_line = PAL_NOLINE, .nreset_line = PAL_NOLINE,
        .uart_pal_mode = PAL_MODE_ALTERNATE(10) | PAL_SK32_OSPEED_MID,
        .baud = 921600,
    },
    .identity = {
        .usb_vid = 0x3A27, .usb_pid = 0xFFC0,
        .usb_manufacturer = "SK32", .usb_product = "GH60 Trimode",
        .ble_manufacturer = "SK32", .ble_product = "GH60 Trimode",
        .ble_name = ble_name_buf, .max_ble_profiles = 3,
    },
    .battery = {.sample = battery_sample},
    .policy = {
        .flags              = WB_KBD_POLICY_REPORT_WAKE_KEY,
        .idle_timeout_ms    = 60000,
        .standby_timeout_ms = 300000,
        .sleep_timeout_ms   = 1800000,
    },
    .hooks = {.usb_present = gh60_usb_present, .idle_elapsed_ms = idle_elapsed, .module_power = module_power, .mcu_sleep = sleep_enter, .mcu_wake = sleep_leave, .on_event = wireless_event},
};

void keyboard_pre_init_kb(void) {
#if GH60_TEST_ACTIVE
    /* DBG_STOP 让调试逻辑在深睡期间继续走时钟，量产会多出一份常驻静态电流，
     * 因此只在测试固件置位（SWD 邮箱需要主控在 STOP 中仍可被访问）。
     * 低功耗驱动的 STOP 入口里还有一处同名配置，由 SK32_STOP_KEEP_DBG_CLOCK
     * 控制，量产固件同样保持关闭。 */
    DBGMCU->CR |= DBGMCU_CR_DBG_STOP;
#endif
    palSetLine(PF0);
    palSetLineMode(PF0, PAL_MODE_OUTPUT_PUSHPULL);
    palClearLine(PC2);
    palSetLineMode(PC2, PAL_MODE_OUTPUT_PUSHPULL);
    palSetLine(PB5);
    palSetLineMode(PB5, PAL_MODE_OUTPUT_OPENDRAIN);
    palSetLineMode(PB6, PAL_MODE_INPUT_PULLUP);
    /* PC1 = USB_CHECK（VBUS 分压，外部有下拉）：浮空输入只读，禁止输出 */
    palSetLineMode(PC1, PAL_MODE_INPUT);
    palClearLine(PC13);
    palClearLine(PC14);
    palClearLine(PC15);
    palSetLineMode(PC13, PAL_MODE_OUTPUT_PUSHPULL);
    palSetLineMode(PC14, PAL_MODE_OUTPUT_PUSHPULL);
    palSetLineMode(PC15, PAL_MODE_OUTPUT_PUSHPULL);
    keyboard_pre_init_user();
}

void eeconfig_init_kb(void) {
    eeconfig_update_kb(0x47600101UL);
    eeconfig_init_user();
}

/* 上电判定窗口：USB 已插入时先等枚举完成，再让无线会话启动。
 * start_kbd() 按 usb_present 决定是否给模组上电：枚举已完成就直接进 USB 模式，
 * 模组不上电、状态灯直接黄灯，避免"先蓝灯闪一下再黄灯"；同时避免枚举刚完成就
 * module_off 拉低 RF_EN 把 +3.3V（含 SK32 VDDIO）拖塌而打断 USB 链路。
 * VBUS 有电但没有主机（充电器）时超时回落无线模式，保持原有行为。 */
#define GH60_VBUS_SETTLE_MS 300U
#define GH60_USB_BOOT_WAIT_MS 2000U

static void gh60_usb_boot_wait(void) {
    /* VBUS 上电/端口软启动需要时间，先等 300ms 让 5V 轨稳定再去判 USB 枚举状态 */
    wait_ms(GH60_VBUS_SETTLE_MS);
    if (!gh60_vbus_present()) {
        return;
    }
    uint32_t start = timer_read32();
    while (USBD1.state != USB_ACTIVE && timer_elapsed32(start) < GH60_USB_BOOT_WAIT_MS) {
        wait_ms(1);
    }
    gh60_logf("[boot] usb wait %ums state=%u", (unsigned)timer_elapsed32(start), (unsigned)USBD1.state);
}

void keyboard_post_init_kb(void) {
    gh60_log_init();
    /* 上电第一时间打印 VBUS / USB 读取值，便于对照上电指示灯（黄灯/蓝灯）序列 */
    gh60_logf("[vbus] power-up vbus=%u usb=%u", gh60_vbus_present() ? 1U : 0U, gh60_usb_present() ? 1U : 0U);
    gh60_usb_boot_wait();
    /* NKRO 常开：不提供切换键，每次上电强制打开（EEPROM 里可能残留旧值） */
    keymap_config.nkro = true;
    /* 灯效状态完全交给 EEPROM 里的 rgb_matrix_config：出厂/EEPCONFIG 复位时由
     * RGB_MATRIX_DEFAULT_ON=false 保持全灭，之后 VIA 改灯或 FN + \ （RM_TOGG）都会
     * 落盘并在下次上电恢复。这里不能再用 rgb_matrix_disable_noeeprom() 强制关灯，
     * 否则 VIA 保存的 enable/灯效每次重新拔插都被抹掉。 */
    saved_config = eeconfig_read_kb();
    uint8_t mode = (saved_config >> 8) & 0xFF;
    uint8_t profile = saved_config & 0xFF;
    if ((saved_config >> 16) == 0x4760 && mode >= WB_KBD_MODE_BLE && mode <= WB_KBD_MODE_2G4 && profile >= 1 && profile <= 3) {
        preferred_mode = mode;
        preferred_profile = profile;
    }
    gh60_update_ble_name();
    gh60_load_mac_mode();
#ifndef GH60_USB_ONLY
    wb_kbd_init(&wireless, &wireless_config);
    wb_kbd_restore(&wireless, preferred_mode, preferred_profile);
#else
    (void)wireless_config; /* 台架对照固件不启动无线模块，显式引用避免 -Werror */
#endif
    wdgStart(&WDGD1, &watchdog_config);
    gh60_apply_host_os_layout();
    gh60_logf("[boot] GH60 name=%s mode=%u profile=%u usb=%u vbus=%u mac=%u", ble_name_buf, preferred_mode, preferred_profile, gh60_usb_present() ? 1U : 0U, gh60_vbus_present() ? 1U : 0U, mac_mode ? 1U : 0U);
#if GH60_TEST_ACTIVE
    gh60_test_init();
#endif
    keyboard_post_init_user();
}

bool led_update_kb(led_t state) {
    if (!led_update_user(state)) {
        return false;
    }
    palWriteLine(PB5, state.caps_lock && !sleeping && !usb_suspended ? PAL_LOW : PAL_HIGH);
    return true;
}

/* 无线功能键按下时记一条 log（普通字符键不记录，避免刷屏） */
static void gh60_log_key(uint16_t keycode, bool pressed) {
    if (!pressed) {
        return;
    }
    switch (keycode) {
        case WB_KC_BLE:
            gh60_logf("[key] mode BLE");
            break;
        case WB_KC_2G4:
            gh60_logf("[key] mode 2G4");
            break;
        case WB_PAIR:
            gh60_logf("[key] pair");
            break;
        case WB_PROFILE_1:
            gh60_logf("[key] profile 1");
            break;
        case WB_PROFILE_2:
            gh60_logf("[key] profile 2");
            break;
        case WB_PROFILE_3:
            gh60_logf("[key] profile 3");
            break;
        default:
            break;
    }
}

/* 需长按触发的无线功能键：模式/槽位切换、配对、恢复出厂设置必须按住 3s 才生效，
 * 短按仅记录保持起点并被吞掉，避免误触切模式或清掉绑定。 */
static bool gh60_key_long_press(uint16_t keycode) {
    switch (keycode) {
        case WB_PROFILE_1:
        case WB_PROFILE_2:
        case WB_PROFILE_3:
        case WB_KC_BLE:
        case WB_KC_2G4:
        case WB_PAIR:
        case GH60_FACTORY_RESET:
            return true;
        default:
            return false;
    }
}

bool process_record_kb(uint16_t keycode, keyrecord_t *record) {
    /* 长按中的键可能在 FN 先松开后才释放，届时 keycode 已解析成基底层按键；
     * 按物理矩阵位置识别释放，避免长度保持状态残留导致短按也误触发。 */
    if (hold_held && !record->event.pressed && record->event.key.row == hold_row &&
        record->event.key.col == hold_col) {
        hold_held = false;
    }
    if (battery_locked && !gh60_vbus_present() && !gh60_charge_present()) {
#if GH60_TEST_ACTIVE
        static uint32_t blocked_log_ms;
        if (record->event.pressed && timer_elapsed32(blocked_log_ms) >= 200U) {
            blocked_log_ms = timer_read32();
            gh60_logf("[key] blocked: battery_locked");
        }
#endif
        return false;
    }
    if (!gh60_key_long_press(keycode)) {
        gh60_log_key(keycode, record->event.pressed);
    }
    /* GH60_MAC_TOGGLE（旧版为 QK_USER_0，兼容 EEPROM 里已存的旧键位）：
     * 手动切换无线 Mac 布局（有线模式仍由 OS_DETECTION 判定） */
    if (keycode == GH60_MAC_TOGGLE || keycode == QK_USER_0) {
        if (record->event.pressed) {
            if (gh60_usb_present()) {
                gh60_logf("[key] mac ignored: usb active");
            } else {
                mac_mode = !mac_mode;
                gh60_save_mac_mode();
                gh60_apply_host_os_layout();
                gh60_logf("[key] mac layout=%u", mac_mode ? 1U : 0U);
            }
        }
        return false;
    }
    if (gh60_usb_present() && keycode >= WB_KC_BLE && keycode <= WB_PROFILE_3) {
        factory_reset_active = false;
        hold_held            = false;
        if (record->event.pressed) {
            gh60_logf("[key] ignored: usb active");
        }
        return false;
    }
    if (gh60_key_long_press(keycode)) {
        if (record->event.pressed) {
            hold_held       = true;
            hold_fired      = false;
            hold_keycode    = keycode;
            hold_row        = record->event.key.row;
            hold_col        = record->event.key.col;
            hold_pressed_at = timer_read32();
            wb_kbd_activity(&wireless);
            gh60_logf(keycode == GH60_FACTORY_RESET ? "[key] factory-reset hold start" : "[key] hold start");
        } else {
            hold_held = false;
        }
        return false;
    }
    /* WB_PROFILE_1..3 的“先切 BLE 再设槽”由无线库内部完成（带延迟下发），
     * 这里不再额外调用 wb_kbd_mode_set()，否则会在槽位请求中被清掉。 */
    if (!wb_kbd_process_record(&wireless, keycode, record)) {
        return false;
    }
    if (keycode >= WB_KC_BLE && keycode <= WB_PROFILE_3) {
        return false;
    }
    return process_record_user(keycode, record);
}

/* 恢复出厂设置（FN+Esc 长按 3s）：
 * 1) 逐槽下发 CLEAR_BOND(arg=0/1/2) 清掉三个 BLE 绑定，不触碰 Dongle 绑定；
 * 2) 全部发完后清主控 EEPROM（eeconfig + VIA 动态键位），恢复出厂键位与默认配置。
 * 每步之间留 GH60_FR_STEP_MS，且必须等模组握手就绪后再发下一步；模组若在清绑定后
 * 复位，会在这里自然等待重新就绪。整体超时 GH60_FR_TIMEOUT_MS 后退化为只清 EEPROM。 */
static void gh60_factory_reset_task(void) {
    if (!factory_reset_active) {
        return;
    }
    if (factory_reset_stage < 3 && timer_elapsed32(factory_reset_start) >= GH60_FR_TIMEOUT_MS) {
        gh60_logf("[key] factory reset: ble clear timeout, eeprom only");
        factory_reset_stage = 3;
    }
    if (factory_reset_stage < 3) {
        if (!wb_kbd_ready(&wireless) || timer_elapsed32(factory_reset_at) < GH60_FR_STEP_MS) {
            return;
        }
        uint8_t arg = factory_reset_stage;
        wb_request(WB_REQ_CLEAR_BOND, &arg, 1);
        gh60_logf("[key] factory reset: clear BLE slot %u", (unsigned)(arg + 1U));
        factory_reset_stage++;
        factory_reset_at = timer_read32();
        return;
    }
    factory_reset_active = false;
    eeconfig_init();
    dynamic_keymap_reset();
    preferred_mode    = WB_KBD_MODE_BLE;
    preferred_profile = 1;
    gh60_load_mac_mode();
    gh60_apply_host_os_layout();
    gh60_logf("[key] factory reset done");
}

#if defined(SK32_USB_TRACE)
/* USB LLD 事件环：ISR 只往环里写（写满覆盖最旧），健康枚举时这里什么都不做，
 * 因为持续往 H2 口打印本身会改变枚举时序、把要查的失败掩盖掉。触发 dump 的条件：
 *   - ISR 发现 EP0 被 STALL：mark 0x01 stall_out / 0x02 stall_in；
 *   - 主机在 EP0 上彻底安静下来（枚举失败时 Windows 放弃重试就会这样），由本例
 *     计事件计数判断后补 mark 0x80，这样抓到的正是失败当时的现场，而打印发生在
 *     失败已经发生之后，不会反过来影响时序。 */
extern size_t   sk32_usb_trace_drain(uint8_t *bp, size_t max);
extern uint8_t  sk32_usb_trace_take_mark(void);
extern uint16_t sk32_usb_trace_evt_count(void);
extern void     sk32_usb_trace_mark_dump(uint8_t m);

static void gh60_usb_trace_task(void) {
    static const char hex[] = "0123456789abcdef";
    static uint32_t   quiet_since;
    static uint16_t   last_evt;
    static uint8_t    idle_dumps;
    uint8_t           buf[32];
    uint8_t           mark;
    size_t            n;
    uint16_t          evt = sk32_usb_trace_evt_count();

    if (evt != last_evt) {
        last_evt    = evt;
        quiet_since = timer_read32();
    }
    else if ((USBD1.state == USB_ACTIVE) && (idle_dumps < 4U) &&
             timer_elapsed32(quiet_since) >= 400U) {
        idle_dumps  = (uint8_t)(idle_dumps + 1U);
        quiet_since = timer_read32();
        sk32_usb_trace_mark_dump(0x80U);
    }

    mark = sk32_usb_trace_take_mark();
    if (mark == 0U) {
        return;
    }
    gh60_logf("[usbt] mark=%02x usbd=%u ep0=%u", mark, (unsigned)USBD1.state, (unsigned)USBD1.ep0state);
    while ((n = sk32_usb_trace_drain(buf, sizeof(buf))) > 0U) {
        char line[2U * sizeof(buf) + 1U];
        for (size_t i = 0U; i < n; i++) {
            line[i * 2U]      = hex[buf[i] >> 4];
            line[i * 2U + 1U] = hex[buf[i] & 0x0FU];
        }
        line[n * 2U] = '\0';
        gh60_logf("[usbt] %s", line);
    }
}
#endif

void housekeeping_task_kb(void) {
    gh60_watchdog_feed();
#if defined(SK32_USB_TRACE)
    gh60_usb_trace_task();
#endif
    gh60_usb_enum_recover();
#ifndef GH60_USB_ONLY
    wb_kbd_task(&wireless);
#endif
    rgb_idle_update();
    if (sleeping) {
        static uint8_t locked_sample_div;
        if (battery_locked) {
            /* STOP 每 ~10ms 唤醒一次：锁定态下不要每轮都开 ADC/VREF 采样，
             * 每 100 轮（约 1s 墙钟）采样一次，3 次恢复去抖≈3s。 */
            bool do_sample = (++locked_sample_div >= 100U);
            if (do_sample) {
                uint16_t mv;
                uint8_t pct;
                bool charging;
                locked_sample_div = 0U;
                battery_sample(&mv, &pct, &charging);
#if !GH60_TEST_ACTIVE
                (void)kbcu_suspend_take_edges();
#endif
                if (!battery_locked) {
                    wb_kbd_wake(&wireless);
                }
            }
            if (sleeping && battery_locked) {
                sleep_wait_tick();
            }
        } else if (gh60_vbus_present() || gh60_charge_present() || sleep_wake_source_active()) {
            /* VBUS/充电插入同样必须能唤醒：不能只依赖 10ms STOP tick 后
             * USB 控制器自行枚举或 SysTick 充电采样（STOP 中 SysTick 停走）。 */
            wb_kbd_wake(&wireless);
        } else {
            sleep_wait_tick();
        }
        housekeeping_task_user();
        return;
    }
    if (gh60_usb_present()) {
        factory_reset_active = false;
        hold_held            = false;
    }
    if (hold_held && !hold_fired && timer_elapsed32(hold_pressed_at) >= GH60_HOLD_MS) {
        hold_fired = true;
        if (hold_keycode == GH60_FACTORY_RESET) {
            factory_reset_active = true;
            factory_reset_stage  = 0;
            factory_reset_at     = timer_read32();
            factory_reset_start  = timer_read32();
            gh60_logf("[key] factory reset armed");
            wb_kbd_mode_set(&wireless, preferred_mode);
        } else {
            gh60_log_key(hold_keycode, true);
            keyrecord_t rec = {0};
            rec.event.pressed = true;
            (void)wb_kbd_process_record(&wireless, hold_keycode, &rec);
        }
    }
    gh60_factory_reset_task();
    /* GH60_USB_ONLY 台架固件不做 wb_kbd_init()，在未初始化的无线对象上取快照
     * 会断言停机（枚举到一半设备就死掉），这里直接给零值快照。 */
    wb_kbd_snapshot_t state = {0};
#if !defined(GH60_USB_ONLY)
    wb_kbd_snapshot(&wireless, &state);
#endif
#ifdef GH60_LOG_ENABLE
    {
        /* 临时诊断：mode 来自快照（含未就绪回退），wl 来自底层 s_mode，用两者差异定位灯态翻转源。
         * 只在开启日志的构建里编入：量产不保留这段每轮执行的快照比对与 GPIO 读取。 */
        static uint8_t dbg_sig = 0xFF;
        bool           rdy     = wb_kbd_ready(&wireless);
        bool           usb     = gh60_usb_present();
        uint8_t        sig     = (uint8_t)((state.mode & 0x3U) | ((state.wl & 0x7U) << 2) | (rdy ? 0x20U : 0U) | (usb ? 0x40U : 0U));
        if (sig != dbg_sig) {
            dbg_sig = sig;
            gh60_logf("[dbg] mode=%u wl=%u ready=%u link=%u usb=%u usbd=%u vbus=%u", state.mode, state.wl, rdy ? 1U : 0U, state.linked ? 1U : 0U, usb ? 1U : 0U, (unsigned)USBD1.state, gh60_vbus_present() ? 1U : 0U);
        }
    }
#endif
    if (battery_locked && wb_kbd_sleep_now(&wireless)) {
        clear_keyboard();
        housekeeping_task_user();
        return;
    }
    uint32_t config = 0x47600000UL | ((uint32_t)preferred_mode << 8) | preferred_profile;
    if (config != saved_config && timer_elapsed32(config_changed_at) >= 2000) {
        eeconfig_update_kb(config);
        saved_config = config;
    }
    /* 模组通讯故障锁存：无线模式 ACTIVE 下持续失联即置位，恢复后立即清除；
     * 只在边沿打日志，供无人值守断言。 */
    bool fault_now = (state.mode != WB_KBD_MODE_USB) &&
                     (state.power == WB_KBD_POWER_ACTIVE) &&
                     (wb_comm_lost != 0U);
#if GH60_TEST_ACTIVE
    if (gh60_test_mb.magic == GH60_TEST_MAGIC &&
        (gh60_test_mb.fault_ctrl & GH60_TEST_IO_OVERRIDE) != 0U) {
        fault_now = ((gh60_test_mb.fault_ctrl & GH60_TEST_IO_VALUE) != 0U) &&
                    (state.mode != WB_KBD_MODE_USB) &&
                    (state.power == WB_KBD_POWER_ACTIVE);
    }
#endif
    if (fault_now) {
        /* 冷启动时模组还在自举，失联会短暂成立：需连续 1s 才锁存故障。 */
        if (!module_fault_seen) {
            module_fault_seen = true;
            module_fault_at   = timer_read32();
        } else if (!module_fault && timer_elapsed32(module_fault_at) >= 1000u) {
            module_fault = true;
            gh60_logf("[wl] module fault=1");
        }
    } else {
        module_fault_seen = false;
        if (module_fault) {
            module_fault = false;
            gh60_logf("[wl] module fault=0");
        }
    }
    if (state.mode != WB_KBD_MODE_USB && wb_comm_lost && state.power == WB_KBD_POWER_ACTIVE) {
        if (recovering && timer_elapsed32(last_recovery) >= 30000) {
            gh60_logf("[wl] module restart");
            wb_kbd_restart_module(&wireless);
            last_recovery = timer_read32();
        } else if (!recovering) {
            recovering = true;
            gh60_logf("[wl] comm lost, restart in 30s");
            last_recovery = timer_read32();
        }
    } else {
        recovering = false;
    }
    /* VBUS 电平变化（插拔线/主机断电）单独打点，便于和 [led] 灯态对应 */
    uint8_t vbus_now = gh60_vbus_present() ? 1U : 0U;
    if (vbus_now != vbus_last) {
        if (vbus_last != 0xFF) {
            gh60_logf("[vbus] %s", vbus_now ? "in" : "out");
        }
        vbus_last = vbus_now;
    }
    status_led_update(&state);
    gh60_apply_host_os_layout();
    housekeeping_task_user();
}
