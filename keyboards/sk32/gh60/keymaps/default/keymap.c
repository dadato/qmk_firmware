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

enum layer_names {
    _BASE, /* 图层 0：标准 60% ANSI */
    _FN,   /* 图层 1：按住右 Shift 左侧的 MO(1) 进入 */
};

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [_BASE] = LAYOUT_60_ansi(
        KC_ESC,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT, KC_ENT,
        KC_LSFT, KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT,
        KC_LCTL, KC_LGUI, KC_LALT, KC_SPC,  KC_RALT, KC_RGUI, MO(_FN), KC_RCTL
    ),

    /* 图层 1：除四个功能键外全部透明
     *   Backspace -> 启动（进入 Bootloader）
     *   [         -> 明亮▼（降低 RGB 亮度）
     *   ]         -> 明亮▲（提高 RGB 亮度）
     *   \         -> 切换BL（RGB 灯光开关）
     */
    [_FN] = LAYOUT_60_ansi(
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, QK_BOOT,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALD, RM_VALU, RM_TOGG,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
        _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,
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
    bool is_apple = (os == OS_MACOS) || (os == OS_IOS);

    keymap_config.swap_lalt_lgui = is_apple;
    keymap_config.swap_ralt_rgui = is_apple;

    return true;
}
#endif
