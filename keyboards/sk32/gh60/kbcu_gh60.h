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

#pragma once

#include <stdint.h>
#include <stdbool.h>

void gh60_boost_enable(void);
void gh60_usb_suspend(bool suspended);
void gh60_watchdog_feed(void);
/* 应用 Alt/GUI 交换：有线按 OS_DETECTION 自动判定，无线按手动 Mac 模式 */
void gh60_apply_host_os_layout(void);

/* =========================================================================
 * SK32 GH60 硬件连接（数据来源：立创EDA 专业版工程
 * "SK32F077 GH60 三模机械键盘" V1.1，复位功能见 SK32F077 数据手册 Rev1.01
 * 的复用功能（AF）表）
 *
 * KBCU 独立扫描模式：COL 为扫描输出，KEY 为行输入。
 *   - 15 条 COL 同时作为 RGB 灯珠的阴极（列扫描线）
 *   - KEY0..KEY4 为 5 行按键输入
 *   - ROWx_R/G/B 为 5 行灯珠的 R/G/B 阳极，KBCU 直接输出 PWM 占空比
 *
 * 物理列 6（PA13/SWDIO）与物理列 8（PA14/SWCLK）被 SWD 调试口占用，
 * 未接入矩阵，因此 17 个 KBCU 列中只有 15 个有效。
 * ========================================================================= */

/* KBCU 扫描的物理列数量（含两条空列） */
#define KBCU_COL_COUNT 17

/* 物理列 → QMK 矩阵列，0xFF 表示该列未使用 */
extern const uint8_t kbcu_col_to_matrix[KBCU_COL_COUNT];

/* KBCU 行（KEY0..KEY4）数量 = 键盘行数 */
#define KBCU_ROW_COUNT 5

/* LED 行（ROW0..ROW4）数量 */
#define KBCU_LED_ROWS 5

/* LED 帧：KBCU 每个 (列, 行) 灯位对应一个 32 位字
 * （R | G << 8 | B << 16 | mask << 24），DMA 按列优先顺序连续送入：
 *   index = col * KBCU_LED_ROWS + row
 * 与厂商 RGBKeyboardSTK 例程的 KBCU_RGBBuff[col][row] 布局一致。*/
#define KBCU_LED_COLS KBCU_COL_COUNT
#define KBCU_LED_FRAME_WORDS (KBCU_LED_COLS * KBCU_LED_ROWS)

/* RGB 帧缓冲（kbcu_rgb.c 直接改写，DMA 循环模式下无需重新装载） */
extern uint32_t kbcu_led_frame[KBCU_LED_FRAME_WORDS];

/* GPIO 驱动能力等级（GPIOx_DCR 每个引脚 4 位，0..7 对应 LEVEL 0..7，
 * 7 为最强）。列扫描输出与 LED 行驱动的 G/B 线使用最强等级。 */
#define KBCU_DRIVE_LEVEL_MAX 7U

/* 初始化 KBCU 相关引脚（复用功能）并启动外设与 LED DMA */
void kbcu_matrix_init(void);

#if (SK32_HAL_USE_LOWPOWER == TRUE)
/* 挂起/唤醒（STOP 低功耗）用的引脚接管，实现见 kbcu_matrix.c，
 * 调用流程见 kbcu_suspend.c：
 *   kbcu_suspend_enter()      停 KBCU/DMA，全部引脚改普通 IO：
 *                             LED 行与 COL 输出低、KEY 行上拉输入 + EXTI
 *   kbcu_suspend_keys_down()  采样当前按下的键（位号 = 引脚号）
 *   kbcu_suspend_take_edges() 取走挂起期间锁存的按键沿
 *   kbcu_suspend_leave()      恢复引脚复用并重启 KBCU 与 LED DMA */
void     kbcu_suspend_enter(void);
uint32_t kbcu_suspend_keys_down(void);
uint32_t kbcu_suspend_take_edges(void);
void     kbcu_suspend_leave(void);
#endif

