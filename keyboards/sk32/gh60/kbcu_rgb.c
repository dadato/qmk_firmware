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
 * KBCU RGB Matrix 驱动（RGB_MATRIX_DRIVER = custom）
 *
 * KBCU 的 LED 帧由 DMA 循环送入：每个 (列, 行) 灯位一个 32 位字
 *   R | G << 8 | B << 16 | mask << 24
 * 缓冲区按列优先排列：index = 列 * KBCU_LED_ROWS + 行（与厂商
 * RGBKeyboardSTK 例程的 KBCU_RGBBuff[col][row] 布局一致）。
 *
 * QMK 的灯效按 LED 序号给色，这里在初始化时反查出每颗 LED 对应的
 * 矩阵 (行, 列)，再换算成 KBCU 列号与帧缓冲字下标；flush 时直接
 * 把颜色写入帧缓冲，DMA 在下一帧自动取走。
 */

#include "quantum.h"
#include "rgb_matrix.h"
#include "kbcu_gh60.h"

static uint8_t led_color[RGB_MATRIX_LED_COUNT][3];
static uint8_t led_word_index[RGB_MATRIX_LED_COUNT];

static void kbcu_rgb_init(void) {
    memset(led_color, 0, sizeof(led_color));
    memset(led_word_index, 0xFF, sizeof(led_word_index));

    for (uint8_t row = 0; row < MATRIX_ROWS && row < KBCU_LED_ROWS; row++) {
        for (uint8_t col = 0; col < MATRIX_COLS; col++) {
            uint8_t index = g_led_config.matrix_co[row][col];
            if (index >= RGB_MATRIX_LED_COUNT) {
                continue;
            }
            for (uint8_t kbcu_col = 0; kbcu_col < KBCU_COL_COUNT; kbcu_col++) {
                if (kbcu_col_to_matrix[kbcu_col] == col) {
                    led_word_index[index] = kbcu_col * KBCU_LED_ROWS + row;
                    break;
                }
            }
        }
    }

    /* 所有灯位先写 mask 字节（亮度屏蔽，0 为最亮），其余字节由 flush 更新 */
    for (uint8_t i = 0; i < KBCU_LED_FRAME_WORDS; i++) {
        kbcu_led_frame[i] = (uint32_t)KBCU_LED_MASK << 24;
    }
}

static void kbcu_rgb_set_color(int index, uint8_t r, uint8_t g, uint8_t b) {
    if (index < 0 || index >= RGB_MATRIX_LED_COUNT) {
        return;
    }
    led_color[index][0] = r;
    led_color[index][1] = g;
    led_color[index][2] = b;
}

static void kbcu_rgb_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < RGB_MATRIX_LED_COUNT; i++) {
        kbcu_rgb_set_color(i, r, g, b);
    }
}

static void kbcu_rgb_flush(void) {
    for (int i = 0; i < RGB_MATRIX_LED_COUNT; i++) {
        uint8_t word = led_word_index[i];
        if (word >= KBCU_LED_FRAME_WORDS) {
            continue;
        }
        kbcu_led_frame[word] = (uint32_t)led_color[i][0] | ((uint32_t)led_color[i][1] << 8) |
                               ((uint32_t)led_color[i][2] << 16) | ((uint32_t)KBCU_LED_MASK << 24);
    }
}

const rgb_matrix_driver_t rgb_matrix_driver = {
    .init          = kbcu_rgb_init,
    .set_color     = kbcu_rgb_set_color,
    .set_color_all = kbcu_rgb_set_color_all,
    .flush         = kbcu_rgb_flush,
};
