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

#include <stdbool.h>
#include <stdint.h>

/* =========================================================================
 * GH60 测试固件 SWD 邮箱（DAPLink / pyOCD 直接读写 RAM）
 *
 * GH60_TEST_MODE 编译宏（测试 keymap 的 rules.mk 通过 OPT_DEFS 传入）：
 *   0 / 未定义 = 量产固件，不编译任何测试代码
 *   1 = 无线测试模式：逻辑上强制视为 USB 未连接，不受真实 USB 影响
 *   2 = 三模测试模式：USB/无线完整逻辑保留，仅开放 mailbox 覆盖
 *
 * 使用约定：DAPLink 先写 magic = GH60_TEST_MAGIC，其余字段才生效；
 * 写 magic = 0 即关闭全部覆盖（安全默认）。所有字段 32 位对齐，便于 SWD 按字写入。
 * ========================================================================= */

#define GH60_TEST_MAGIC          0x47485431UL /* "GHT1" */
#define GH60_TEST_MODE_WIRELESS  1
#define GH60_TEST_MODE_TRIMODE   2

#if defined(GH60_TEST_MODE) && (GH60_TEST_MODE != 0)
#    define GH60_TEST_ACTIVE 1
#else
#    define GH60_TEST_ACTIVE 0
#endif

/* adc_ctrl 位 */
#define GH60_TEST_ADC_BATTERY (1UL << 0) /* 覆盖 PC0 电池 ADC 原始值 */
#define GH60_TEST_ADC_VREF    (1UL << 1) /* 覆盖 VREFINT ADC 原始值 */

/* vbus_ctrl / charge_ctrl 位 */
#define GH60_TEST_IO_VALUE    (1UL << 0) /* bit0：模拟值 */
#define GH60_TEST_IO_OVERRIDE (1UL << 1) /* bit1：覆盖使能 */

typedef struct {
    uint32_t magic;       /* 写入 GH60_TEST_MAGIC 后其余字段生效；0 = 无覆盖 */
    uint32_t mode;        /* 固件启动时写入 GH60_TEST_MODE，脚本可用来确认固件类型 */
    uint32_t adc_ctrl;    /* GH60_TEST_ADC_* 位 */
    uint32_t battery_raw; /* 电池 ADC（PC0）12bit 原始值 0..4095 */
    uint32_t vref_raw;    /* VREFINT ADC 12bit 原始值 0..4095，0 会被固件判为无效 */
    uint32_t vbus_ctrl;   /* bit0=VBUS 值（1=在位），bit1=覆盖使能 */
    uint32_t charge_ctrl; /* bit0=charging 值（1=充电中），bit1=覆盖使能 */
    uint32_t keys[5];     /* 行位图：bit n = 矩阵列 n，置位 = 按住 */
    uint32_t fault_ctrl;  /* bit0=故障值（1=模组通讯故障），bit1=覆盖使能 */
} gh60_test_mb_t;

#if GH60_TEST_ACTIVE
extern volatile gh60_test_mb_t gh60_test_mb;

void gh60_test_init(void);
bool gh60_test_keys_active(void);
#endif
