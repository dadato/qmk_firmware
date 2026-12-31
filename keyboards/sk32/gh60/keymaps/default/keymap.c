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

#include QMK_KEYBOARD_H
#include "wb_keycodes.h"
#include "wb_host.h"

enum layer_names {
    _BASE, /* 图层 0：标准 60% ANSI */
    _FN,   /* 图层 1：按住底行右 Ctrl 左侧的 MO(1) 进入 */
};

enum custom_keycodes {
    MAC_TOGGLE    = GH60_MAC_TOGGLE,    /* 无线模式手动切换 Mac/Win 键位 */
    FACTORY_RESET = GH60_FACTORY_RESET, /* 长按 3s：恢复出厂设置 */
};

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [_BASE] = LAYOUT_60_ansi(
        KC_ESC,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT,
        KC_LCTL, KC_LGUI, KC_LALT, KC_SPC,  KC_RALT, KC_RGUI, MO(_FN), KC_RCTL
    ),

    /* FN: 无线模式/槽位、配对、媒体键、导航、Mac 切换与维护键；USB 有线时自动屏蔽模式切换 */
    [_FN] = LAYOUT_60_ansi(
        FACTORY_RESET, KC_F1, KC_F2, KC_F3, KC_F4, KC_F5, KC_F6, KC_F7, KC_F8, KC_F9, KC_F10, KC_F11, KC_F12, _______,
        _______, _______, KC_UP, _______, WB_KC_2G4, _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, WB_PAIR, RM_VALD, RM_VALU, RM_TOGG,
        _______, KC_LEFT, KC_DOWN, KC_RGHT, KC_PGUP, KC_PGDN, _______, KC_PSCR, KC_HOME, _______, KC_END, WB_KC_BLE, KC_ENT,
        _______, WB_PROFILE_1, WB_PROFILE_2, WB_PROFILE_3, KC_INS, KC_DEL, MAC_TOGGLE, RM_PREV, RM_NEXT, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______
    ),
};

#if defined(OS_DETECTION_ENABLE)
/* 主机 OS 自动识别：OS_DETECTION 在 USB 枚举阶段探测主机类型，识别到
 * macOS / iOS 时把 Alt 与 GUI 对调，使物理键位变成 Apple 键盘的顺序
 * （左起 Control / Option / Command）。Windows、Linux 保持原样。
 *
 * 只改 RAM 里的 keymap_config，不写 EEPROM：每次开机都按实际接入的主机
 * 重新判定，避免把上次的结果固化下来，也不与 BOOTMAGIC 的设置互相覆盖。 */
bool process_detected_host_os_user(os_variant_t os) {
    bool is_apple = !wb_host_is_wireless() && ((os == OS_MACOS) || (os == OS_IOS));

    keymap_config.swap_lalt_lgui = is_apple;
    keymap_config.swap_ralt_rgui = is_apple;

    return true;
}
#endif
