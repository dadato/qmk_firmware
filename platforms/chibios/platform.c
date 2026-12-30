/* Copyright 2021 QMK
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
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

#include "platform_deps.h"

void platform_setup(void) {
    halInit();
#if defined(SK32F077)
    /* SK32F077 复位后 FLASH_ECR.EPS 默认 2 KiB 擦除页；统一切到 512 B 页，
     * 与 bootloader（BootFlash_Init 写 ECR=0）及 EFL/wear-leveling 扇区定义
     * 保持一致。必须在 keyboard_setup() 的 eeprom_driver_init() 之前完成。 */
    FLASH->ECR = 0U;
#endif
    chSysInit();
}
