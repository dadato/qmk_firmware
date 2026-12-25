#include "quantum.h"
#include "rgb_matrix.h"
#include "hal.h"
#include "analog.h"
#include "hal_low_power_lld.h"
#include "kbcu_gh60.h"
#include "wb_kbd.h"
#include "wb_keycodes.h"
#include "wb_host.h"
#include "wb_session.h"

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

/* 无线模式空闲 60s 后关灯；USB 有线模式不做定时无动作熄灭，保持常亮 */
#define GH60_RGB_IDLE_TIMEOUT_MS 60000U

static void rgb_idle_update(void) {
    bool     usb  = wb_kbd_board_usb_present();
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
    }
}

void gh60_usb_suspend(bool suspended) {
    usb_suspended = suspended;
    if (suspended) {
        palSetLine(PB5);
        palClearLine(PC13);
        palClearLine(PC14);
        palClearLine(PC15);
    } else {
        gh60_boost_enable();
        led_update_kb(host_keyboard_led_state());
    }
}

static bool battery_sample(uint16_t *mv, uint8_t *pct, bool *charging) {
    *charging = !palReadLine(PB6);
    /* R31/R32 may both be fitted: PC1 must never source current. */
    palClearLine(PC1);
    palSetLineMode(PC1, PAL_MODE_OUTPUT_OPENDRAIN);
    int16_t raw = analogReadPin(PC0);
    adcSK32EnableVREF(&ADCD1);
    wait_us(20);
    int16_t reference = adc_read(TO_MUX(17, 0));
    adcSK32DisableVREF(&ADCD1);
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
    if (!*charging && !wb_kbd_board_usb_present() && filtered < 3350) {
        if (critical_samples < 3) {
            ++critical_samples;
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
    } else if (state->batt_low) {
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

static uint32_t idle_elapsed(void) {
    for (uint8_t row = 0; row < MATRIX_ROWS; ++row) {
        if (matrix_get_row(row)) {
            return 0;
        }
    }
    return last_input_activity_elapsed();
}

static const wb_kbd_cfg_t wireless_config = {
    .link = {
        .tx_line = PA0, .rx_line = PA1,
        .mode_line = PAL_NOLINE, .pair_line = PAL_NOLINE, .nreset_line = PAL_NOLINE,
        .uart_pal_mode = PAL_MODE_ALTERNATE(10) | PAL_SK32_OSPEED_MID,
        .baud = 921600,
    },
    .identity = {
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
    .hooks = {.idle_elapsed_ms = idle_elapsed, .module_power = module_power, .mcu_sleep = sleep_enter, .mcu_wake = sleep_leave},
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
    palClearLine(PC1);
    palSetLineMode(PC1, PAL_MODE_OUTPUT_OPENDRAIN);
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
    keyboard_post_init_user();
}

bool led_update_kb(led_t state) {
    if (!led_update_user(state)) {
        return false;
    }
    palWriteLine(PB5, state.caps_lock && !sleeping && !usb_suspended ? PAL_LOW : PAL_HIGH);
    return true;
}

bool process_record_kb(uint16_t keycode, keyrecord_t *record) {
    /* QK_USER_0：手动切换无线 Mac 布局（有线模式仍由 OS_DETECTION 判定） */
    if (keycode == QK_USER_0) {
        if (record->event.pressed) {
            mac_mode = !mac_mode;
            gh60_save_mac_mode();
            gh60_apply_host_os_layout();
        }
        return false;
    }
    if (keycode == WB_UNPAIR_ALL) {
        clear_held = record->event.pressed;
        clear_pressed_at = timer_read32();
        wb_kbd_activity(&wireless);
        return false;
    }
    /* USB 枚举在位即有线模式：忽略会启动 RF 模块的无线模式/槽位切换键 */
    if (wb_kbd_board_usb_present() &&
        (keycode == WB_MODE_NEXT || keycode == WB_KC_BLE || keycode == WB_KC_2G4 ||
         (keycode >= WB_PROFILE_1 && keycode <= WB_PROFILE_3))) {
        return false;
    }
    if (record->event.pressed) {
        if (keycode == WB_KC_BLE || keycode == WB_KC_2G4) {
            preferred_mode = keycode == WB_KC_BLE ? WB_KBD_MODE_BLE : WB_KBD_MODE_2G4;
            config_changed_at = timer_read32();
        }
        if (keycode >= WB_PROFILE_1 && keycode <= WB_PROFILE_3) {
            preferred_profile = keycode - WB_PROFILE_1 + 1;
            preferred_mode = WB_KBD_MODE_BLE;
            wb_kbd_mode_set(&wireless, WB_KBD_MODE_BLE);
            config_changed_at = timer_read32();
        }
    }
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
        if (kbcu_suspend_keys_down() || kbcu_suspend_take_edges()) {
            wb_kbd_wake(&wireless);
        } else {
            sk32_lowpower_stop_enter();
            sk32_lowpower_stop_restore();
        }
        housekeeping_task_user();
        return;
    }
    if (clear_held && timer_elapsed32(clear_pressed_at) >= 5000) {
        clear_held = false;
        clear_requested = true;
        wb_kbd_mode_set(&wireless, preferred_mode);
    }
    if (clear_requested && wb_kbd_ready(&wireless)) {
        clear_requested = false;
        wb_kbd_unpair_all(&wireless);
    }
    wb_kbd_snapshot_t state;
    wb_kbd_snapshot(&wireless, &state);
    if (critical_samples >= 3 && wb_kbd_sleep_now(&wireless)) {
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
            wb_kbd_restart_module(&wireless);
            last_recovery = timer_read32();
        } else if (!recovering) {
            recovering = true;
            last_recovery = timer_read32();
        }
    } else {
        recovering = false;
    }
    status_led_update(&state);
    gh60_apply_host_os_layout();
    housekeeping_task_user();
}
