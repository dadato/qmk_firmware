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

/* 测试固件 keymap：与 via keymap 保持一致（VIA 键位表不变），
 * 测试相关差异仅在 rules.mk（GH60_TEST_MODE / GH60_LOG_ENABLE）。 */

#include QMK_KEYBOARD_H
#include "wb_keycodes.h"
#include "wb_host.h"

enum layer_names {
    _BASE,
    _FN,
    _VIA2,
    _VIA3,
};

enum custom_keycodes {
    MAC_TOGGLE    = GH60_MAC_TOGGLE,
    FACTORY_RESET = GH60_FACTORY_RESET,
};

#define BLANK60                                                                                                      \
    LAYOUT_60_ansi(                                                                                                  \
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,  \
        _______, _______,                                                                                            \
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,  \
        _______, _______,                                                                                            \
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,  \
        _______,                                                                                                     \
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, \
        _______, _______, _______, _______, _______, _______, _______, _______)

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [_BASE] = LAYOUT_60_ansi(
        KC_ESC,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT,
        KC_LCTL, KC_LGUI, KC_LALT, KC_SPC,  KC_RALT, KC_RGUI, MO(_FN), KC_RCTL
    ),

    [_FN] = LAYOUT_60_ansi(
        FACTORY_RESET, KC_F1, KC_F2, KC_F3, KC_F4, KC_F5, KC_F6, KC_F7, KC_F8, KC_F9, KC_F10, KC_F11, KC_F12, _______,
        _______, _______, KC_UP, _______, WB_KC_2G4, _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, WB_PAIR, RM_VALD, RM_VALU, RM_TOGG,
        _______, KC_LEFT, KC_DOWN, KC_RGHT, KC_PGUP, KC_PGDN, _______, KC_PSCR, KC_HOME, _______, KC_END, WB_KC_BLE, KC_ENT,
        _______, WB_PROFILE_1, WB_PROFILE_2, WB_PROFILE_3, KC_INS, KC_DEL, MAC_TOGGLE, RM_PREV, RM_NEXT, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______
    ),

    [_VIA2] = BLANK60,
    [_VIA3] = BLANK60,
};

#if defined(OS_DETECTION_ENABLE)
bool process_detected_host_os_user(os_variant_t os) {
    bool is_apple = !wb_host_is_wireless() && ((os == OS_MACOS) || (os == OS_IOS));

    keymap_config.swap_lalt_lgui = is_apple;
    keymap_config.swap_ralt_rgui = is_apple;

    return true;
}
#endif
