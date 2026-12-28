#include "quantum.h"
#include "action.h"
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
static bool clear_held;
static bool clear_requested;
static uint32_t clear_pressed_at;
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

static bool     s_usb_host_lost;
static bool     s_usb_suspending;
static uint32_t s_usb_suspend_passes;
#if !(GH60_TEST_ACTIVE && defined(GH60_TEST_MODE) && (GH60_TEST_MODE == GH60_TEST_MODE_WIRELESS))
/* 无线测试模式下 gh60_usb_present() 恒返回 false，这两个去抖变量不使用 */
static bool     s_vbus_missing;
static uint32_t s_vbus_missing_at;
#endif
static bool s_usb_reenumerated;

static bool gh60_vbus_present(void);
static bool gh60_charge_present(void);

void notify_usb_device_state_change_kb(struct usb_device_state state) {
    static usb_configure_state_t previous = USB_DEVICE_STATE_NO_INIT;
    if (state.configure_state == USB_DEVICE_STATE_INIT) {
        s_usb_reenumerated = false;
    } else if (state.configure_state == USB_DEVICE_STATE_CONFIGURED &&
               previous != USB_DEVICE_STATE_CONFIGURED && gh60_vbus_present()) {
        s_usb_reenumerated = true;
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
    if (USBD1.state == USB_ACTIVE) {
        if (!gh60_vbus_present()) {
            if (!s_vbus_missing) {
                s_vbus_missing = true;
                s_vbus_missing_at = timer_read32();
            }
            if (timer_elapsed32(s_vbus_missing_at) >= 50) {
                if (!s_usb_host_lost) { gh60_logf("[usb] active vbus gone"); }
                s_usb_host_lost = true;
                s_usb_reenumerated = false;
            }
            return !s_usb_host_lost;
        }
        s_vbus_missing = false;
        s_usb_suspending     = false;
        s_usb_suspend_passes = 0;
        if (s_usb_host_lost) {
            if (!s_usb_reenumerated) { return false; }
            s_usb_host_lost = false;
            gh60_logf("[usb] host back");
        }
        return true;
    }
    s_vbus_missing = false;
    if (s_usb_host_lost) {
        return false;
    }
    return USBD1.state == USB_SUSPENDED;
#endif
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
};
static uint8_t status_led_key = 0xFF;
static uint32_t status_led_key_at;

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
    palWriteLine(PC2, on ? PAL_HIGH : PAL_LOW);
}

static void sleep_enter(void) {
    gh60_logf("[pwr] sleep");
    gh60_log_flush();
    sleeping = true;
    status_led_key = 0xFF;
    palSetLine(PB5);
    palClearLine(PC13);
    palClearLine(PC14);
    palClearLine(PC15);
    kbcu_suspend_enter();
}

static void sleep_leave(void) {
    gh60_boost_enable();
    if (sleeping) {
        kbcu_suspend_leave();
        sleeping = false;
        led_update_kb(host_keyboard_led_state());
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

    s_usb_host_lost  = true;
    s_usb_reenumerated = false;
    s_usb_suspending = false;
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
    uint16_t calibration = *(const uint16_t *)0x1FFFF7BA;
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

static void status_led_update(const wb_kbd_snapshot_t *state) {
    if (sleeping || usb_suspended || state->power != WB_KBD_POWER_ACTIVE) {
        status_led_key = 0xFF;
        palWriteLine(PC13, false);
        palWriteLine(PC14, false);
        palWriteLine(PC15, false);
        return;
    }
    uint8_t key;
    if (state->charging) {
        key = LED_KEY_CHARGING;
    } else if (state->batt_low || state->batt_crit) {
        key = LED_KEY_LOW_BATT;
    } else if (state->mode == WB_KBD_MODE_BLE) {
        key = state->wl == WB_KBD_WL_BLE_PAIRING ? LED_KEY_BLE_PAIRING :
              state->linked ? LED_KEY_BLE_LINKED : LED_KEY_BLE_DISCONN;
    } else if (state->mode == WB_KBD_MODE_2G4) {
        key = state->wl == WB_KBD_WL_2G4_PAIRING ? LED_KEY_2G4_PAIRING :
              state->linked ? LED_KEY_2G4_LINKED : LED_KEY_2G4_DISCONN;
    } else {
        key = LED_KEY_USB;
    }
    uint32_t now = timer_read32();
    if (key != status_led_key) {
        status_led_key = key;
        status_led_key_at = now;
    }
    bool steady = timer_elapsed32(status_led_key_at) < 15000;
    bool fast = (now / 125) & 1;
    bool slow = (now / 500) & 1;
    bool red = false, green = false, blue = false;
    switch (key) {
        case LED_KEY_CHARGING:
            red = steady;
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
        default:
            break;
    }
    palWriteLine(PC13, red);
    palWriteLine(PC14, green);
    palWriteLine(PC15, blue);
}

static bool gh60_charge_present(void) {
    bool charging = (palReadLine(PB6) == PAL_LOW);
#if GH60_TEST_ACTIVE
    if (gh60_test_mb.magic == GH60_TEST_MAGIC && (gh60_test_mb.charge_ctrl & GH60_TEST_IO_OVERRIDE) != 0U) {
        charging = (gh60_test_mb.charge_ctrl & GH60_TEST_IO_VALUE) != 0U;
    }
#endif
    return charging;
}

static uint32_t idle_elapsed(void) {
    for (uint8_t row = 0; row < MATRIX_ROWS; ++row) {
        if (matrix_get_row(row)) {
            return 0;
        }
    }
    return last_input_activity_elapsed();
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
    /* 让调试器在 STOP 期间仍能访问 AHB/SWD（若芯片支持 DBG_STOP 写保留） */
    DBGMCU->CR |= DBGMCU_CR_DBG_STOP;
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

void keyboard_post_init_kb(void) {
    gh60_log_init();
    /* 默认全灭：EEPROM 里可能残留 enabled=1 与旧灯效，这里每次上电都关掉且不写
     * EEPROM；需要时用 FN + \ （RM_TOGG）临时打开。 */
    rgb_matrix_disable_noeeprom();
    saved_config = eeconfig_read_kb();
    uint8_t mode = (saved_config >> 8) & 0xFF;
    uint8_t profile = saved_config & 0xFF;
    if ((saved_config >> 16) == 0x4760 && mode >= WB_KBD_MODE_BLE && mode <= WB_KBD_MODE_2G4 && profile >= 1 && profile <= 3) {
        preferred_mode = mode;
        preferred_profile = profile;
    }
    gh60_update_ble_name();
    gh60_load_mac_mode();
    wb_kbd_init(&wireless, &wireless_config);
    wb_kbd_restore(&wireless, preferred_mode, preferred_profile);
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
        case WB_MODE_NEXT:
            gh60_logf("[key] mode-cycle");
            break;
        case WB_KC_USB:
            gh60_logf("[key] mode USB");
            break;
        case WB_KC_BLE:
            gh60_logf("[key] mode BLE");
            break;
        case WB_KC_2G4:
            gh60_logf("[key] mode 2G4");
            break;
        case WB_PAIR:
            gh60_logf("[key] pair");
            break;
        case WB_UNPAIR:
            gh60_logf("[key] unpair");
            break;
        case WB_RESET:
            gh60_logf("[key] module reset");
            break;
        case WB_HOST_NEXT:
            gh60_logf("[key] host next");
            break;
        case WB_HOST_PREV:
            gh60_logf("[key] host prev");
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
        case WB_UNPAIR_ALL:
            gh60_logf("[key] unpair-all hold start");
            break;
        default:
            break;
    }
}

bool process_record_kb(uint16_t keycode, keyrecord_t *record) {
    if (battery_locked && !gh60_vbus_present() && !gh60_charge_present()) {
        return false;
    }
    gh60_log_key(keycode, record->event.pressed);
    /* QK_USER_0：手动切换无线 Mac 布局（有线模式仍由 OS_DETECTION 判定） */
    if (keycode == QK_USER_0) {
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
    if (gh60_usb_present() && keycode >= WB_MODE_NEXT && keycode <= WB_UNPAIR_ALL) {
        clear_held = clear_requested = false;
        if (record->event.pressed) {
            gh60_logf("[key] ignored: usb active");
        }
        return false;
    }
    if (keycode == WB_KC_USB && !gh60_usb_present()) {
        if (record->event.pressed) {
            gh60_logf("[key] ignored: usb mode needs cable");
        }
        return false;
    }
    if (keycode == WB_UNPAIR_ALL) {
        clear_held = record->event.pressed;
        clear_pressed_at = timer_read32();
        wb_kbd_activity(&wireless);
        return false;
    }
    /* WB_PROFILE_1..3 的“先切 BLE 再设槽”由无线库内部完成（带延迟下发），
     * 这里不再额外调用 wb_kbd_mode_set()，否则会在槽位请求中被清掉。 */
    if (!wb_kbd_process_record(&wireless, keycode, record)) {
        return false;
    }
    if (keycode >= WB_MODE_NEXT && keycode <= WB_UNPAIR_ALL) {
        return false;
    }
    return process_record_user(keycode, record);
}

void housekeeping_task_kb(void) {
    gh60_watchdog_feed();
    wb_kbd_task(&wireless);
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
                (void)kbcu_suspend_take_edges();
                if (!battery_locked) {
                    wb_kbd_wake(&wireless);
                }
            }
            if (sleeping && battery_locked) {
                sk32_lowpower_stop_enter();
                sk32_lowpower_stop_restore();
            }
        } else if (gh60_vbus_present() || gh60_charge_present() ||
                   kbcu_suspend_keys_down() || kbcu_suspend_take_edges()
#if GH60_TEST_ACTIVE
                   || gh60_test_keys_active()
#endif
                   ) {
            /* VBUS/充电插入同样必须能唤醒：不能只依赖 10ms STOP tick 后
             * USB 控制器自行枚举或 SysTick 充电采样（STOP 中 SysTick 停走）。 */
            wb_kbd_wake(&wireless);
        } else {
            sk32_lowpower_stop_enter();
            sk32_lowpower_stop_restore();
        }
        housekeeping_task_user();
        return;
    }
    if (gh60_usb_present()) {
        clear_held = clear_requested = false;
    }
    if (clear_held && timer_elapsed32(clear_pressed_at) >= 5000) {
        clear_held = false;
        clear_requested = true;
        gh60_logf("[key] unpair-all armed");
        wb_kbd_mode_set(&wireless, preferred_mode);
    }
    if (clear_requested && wb_kbd_ready(&wireless)) {
        clear_requested = false;
        wb_kbd_unpair_all(&wireless);
        gh60_logf("[key] unpair-all sent");
    }
    wb_kbd_snapshot_t state;
    wb_kbd_snapshot(&wireless, &state);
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
    status_led_update(&state);
    gh60_apply_host_os_layout();
    housekeeping_task_user();
}
