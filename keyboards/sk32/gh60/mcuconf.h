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

/* SK32F077 的时钟、DMA、USB 等配置由 GENERIC_SK32_F077 板级 mcuconf.h
 * 提供，KBCU 使用其默认中断优先级（SK32_IRQ_KBCU_PRIORITY = 3）。 */
#include_next <mcuconf.h>

#undef SK32_SERIAL_USE_USART1
#define SK32_SERIAL_USE_USART1 TRUE
#define SK32_ADC_USE_ADC1 TRUE
#define SK32_ADC_ADC1_CFGR2 ADC_CFGR2_CKMODE_ADCCLK
#undef SK32_WDG_USE_IWDG
#define SK32_WDG_USE_IWDG TRUE
