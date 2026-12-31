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

/* 矩阵尺寸（MATRIX_ROWS 5 / MATRIX_COLS 15）由 keyboard.json 的
 * matrix_size 生成。按键扫描由 SK32F077 的 KBCU 外设完成，扫描输出（COL）
 * 与 LED 阴极共用，KEY0..KEY4 为行输入。引脚与复用功能见 kbcu_gh60.h。*/

/* 进入 Bootloader 的按键：Esc（矩阵 0,0）
 * 注意 KBCU 全硬件扫描，BOOTMAGIC 通过矩阵扫描结果生效。*/
#define BOOTMAGIC_LITE_ROW 0
#define BOOTMAGIC_LITE_COLUMN 0

/* NKRO 常开：不提供切换组合键；首次上电/EEPROM 复位后也用 NKRO 报告 */
#define NKRO_DEFAULT_ON true

/* -------------------------------------------------------------------------
 * KBCU 时序参数（见下方宏定义）
 * ------------------------------------------------------------------------- */
/* 对齐厂商 SK32F077x_RGBKeyboardSTK 例程的独立扫描模式配置：
 * ColumnsCycleValue 取 4（列有效窗口宽度），过大（如 0x7F）会让相邻列同时
 * 被拉低，按一个键读出整排鬼键；ClockDivision 取 9 使列周期约 35µs，与厂商
 * 参考设计 16 列 2KHz（31µs/列）相当，行线有足够时间恢复，否则扫描过快会
 * 让连续多列读到同一个按键；DeadTime 0、Flicker 0。 */
#define KBCU_COLUMNS_NUM 17
#define KBCU_COLUMNS_CYCLE_VALUE 0x04
#define KBCU_COLUMNS_CYCLE_COUNT 0xFF
#define KBCU_CLOCK_DIVISION 9
#define KBCU_DEAD_TIME 0x00
#define KBCU_FLICKER_LENGTH 0x00
#define KBCU_COLUMN_MASK 0x00

/* 每个灯位字的亮度屏蔽字节（mask）：0 为最亮（厂商 BrightnessMax - 1 - 亮度） */
#define KBCU_LED_MASK 0x00

/* Flash 擦除页配置为 512 B（platform_setup 写 FLASH->ECR=0），磨损均衡可用
 * 3 个 512 B 扇区 = 1536 B backing / 768 B logical：4 层 VIA 动态键位表占
 * 600 B + eeconfig/VIA 头/macro 共 768 B 刚好够用，RAM 缓存从 1024 B 降到
 * 768 B（省 256 B）。若减少 VIA 层数或不用 VIA 可继续调小。 */
#define WEAR_LEVELING_BACKING_SIZE 1536
#define WEAR_LEVELING_LOGICAL_SIZE 768

/* USB 总线挂起时让核心真正进入 Cortex-M0 的 STOP 深睡眠（默认的挂起流程
 * 只是 wait_ms(17) 空转，KBCU 与 DMA 照常运行，挂起功耗几乎不降）。
 * 打开后由 hal_low_power_lld 提供 STOP 进入/恢复，按键活动与 USB resume
 * 都能把核心唤醒；具体流程见 kbcu_suspend.c。 */
#define SK32_HAL_USE_LOWPOWER TRUE

/* -------------------------------------------------------------------------
 * RGB Matrix
 * 61 颗灯珠按 5 行 x 15 列排布，KBCU 每个 (列, 行) 灯位一个 32 位字，
 * 由 DMA 循环送入，支持逐灯颜色（详见 kbcu_rgb.c）。
 * ------------------------------------------------------------------------- */
#define ADC_RESOLUTION ADC_CFGR1_RES_12BIT
#define ADC_SAMPLING_RATE ADC_SMPR_SMP_239P5

/* 有线(USB)模式不做定时无动作熄灭；无线模式的 60s 空闲关灯在 gh60.c 处理，
 * 不使用 QMK 内置的 RGB_MATRIX_TIMEOUT。 */
#define RGB_MATRIX_TIMEOUT 0
#define RGB_MATRIX_SLEEP
/* 默认全灭：上电不点亮任何灯珠，需要时用 FN + \ 打开（亮度/灯效仍取下面的默认值） */
#define RGB_MATRIX_DEFAULT_ON false
#define RGB_MATRIX_MAXIMUM_BRIGHTNESS 250
#define RGB_MATRIX_DEFAULT_VAL 250
#define RGB_MATRIX_DEFAULT_SPD 127
#define RGB_MATRIX_DEFAULT_MODE RGB_MATRIX_CYCLE_LEFT_RIGHT
#define RGB_MATRIX_KEYPRESSES
#define RGB_MATRIX_FRAMEBUFFER_EFFECTS

/* 启用的灯效：QMK 内置 RGB Matrix 灯效全量开启（SOLID_COLOR 由内核恒编）。
 * 灯效 ID 按 quantum/rgb_matrix/animations/rgb_matrix_effects.inc 的包含顺序
 * 对已启用项压缩编号，下面的顺序即固件枚举顺序（1=Solid Color ... 50=Riverflow），
 * 增删时必须同步 via.json 的灯效下拉。 */
#define ENABLE_RGB_MATRIX_ALPHAS_MODS
#define ENABLE_RGB_MATRIX_GRADIENT_UP_DOWN
#define ENABLE_RGB_MATRIX_GRADIENT_LEFT_RIGHT
#define ENABLE_RGB_MATRIX_BREATHING
#define ENABLE_RGB_MATRIX_BAND_SAT
#define ENABLE_RGB_MATRIX_BAND_VAL
#define ENABLE_RGB_MATRIX_BAND_PINWHEEL_SAT
#define ENABLE_RGB_MATRIX_BAND_PINWHEEL_VAL
#define ENABLE_RGB_MATRIX_BAND_SPIRAL_SAT
#define ENABLE_RGB_MATRIX_BAND_SPIRAL_VAL
#define ENABLE_RGB_MATRIX_CYCLE_ALL
#define ENABLE_RGB_MATRIX_CYCLE_LEFT_RIGHT
#define ENABLE_RGB_MATRIX_CYCLE_UP_DOWN
#define ENABLE_RGB_MATRIX_RAINBOW_MOVING_CHEVRON
#define ENABLE_RGB_MATRIX_CYCLE_OUT_IN
#define ENABLE_RGB_MATRIX_CYCLE_OUT_IN_DUAL
#define ENABLE_RGB_MATRIX_CYCLE_PINWHEEL
#define ENABLE_RGB_MATRIX_CYCLE_SPIRAL
#define ENABLE_RGB_MATRIX_DUAL_BEACON
#define ENABLE_RGB_MATRIX_RAINBOW_BEACON
#define ENABLE_RGB_MATRIX_RAINBOW_PINWHEELS
#define ENABLE_RGB_MATRIX_FLOWER_BLOOMING
#define ENABLE_RGB_MATRIX_RAINDROPS
#define ENABLE_RGB_MATRIX_JELLYBEAN_RAINDROPS
#define ENABLE_RGB_MATRIX_HUE_BREATHING
#define ENABLE_RGB_MATRIX_HUE_PENDULUM
#define ENABLE_RGB_MATRIX_HUE_WAVE
#define ENABLE_RGB_MATRIX_PIXEL_RAIN
#define ENABLE_RGB_MATRIX_PIXEL_FLOW
#define ENABLE_RGB_MATRIX_PIXEL_FRACTAL
#define ENABLE_RGB_MATRIX_TYPING_HEATMAP
#define ENABLE_RGB_MATRIX_DIGITAL_RAIN
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_SIMPLE
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_WIDE
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_MULTIWIDE
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_CROSS
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_MULTICROSS
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_NEXUS
#define ENABLE_RGB_MATRIX_SOLID_REACTIVE_MULTINEXUS
#define ENABLE_RGB_MATRIX_SPLASH
#define ENABLE_RGB_MATRIX_MULTISPLASH
#define ENABLE_RGB_MATRIX_SOLID_SPLASH
#define ENABLE_RGB_MATRIX_SOLID_MULTISPLASH
#define ENABLE_RGB_MATRIX_STARLIGHT_SMOOTH
#define ENABLE_RGB_MATRIX_STARLIGHT
#define ENABLE_RGB_MATRIX_STARLIGHT_DUAL_SAT
#define ENABLE_RGB_MATRIX_STARLIGHT_DUAL_HUE
#define ENABLE_RGB_MATRIX_RIVERFLOW

/* 键盘侧自定义键码：编号紧接无线库的 WB_*（QK_KB_0..5）。
 * 顺序必须与 via.json 的 customKeycodes 一致，增删要同步两边。 */
#define GH60_MAC_TOGGLE    QK_KB_6 /* 无线模式切换 Mac/Win 布局（写 user EEPROM） */
#define GH60_FACTORY_RESET QK_KB_7 /* 恢复出厂设置：清 EEPROM + 清 BLE 三槽绑定（保留 2.4G） */

