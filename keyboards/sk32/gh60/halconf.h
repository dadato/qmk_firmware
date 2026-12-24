/* Copyright 2020 QMK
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

/* SK32F077 的 KBCU（Keyboard Control Unit）外设负责本键盘的按键矩阵扫描
 * 与 RGB LED 列驱动，因此需要在本板 halconf.h 中打开。其余的 HAL 驱动
 * （USB device 等）由 SK32 平台公共 halconf.h 提供。
 * hal_kbcu_lld.c 在 platform.mk 中无条件编入，其函数体由 HAL_USE_KBCU
 * 自门控。*/
#define HAL_USE_KBCU TRUE

#include_next <halconf.h>

#undef HAL_USE_SERIAL
#define HAL_USE_SERIAL TRUE
#undef HAL_USE_ADC
#define HAL_USE_ADC TRUE
#undef HAL_USE_WDG
#define HAL_USE_WDG TRUE
