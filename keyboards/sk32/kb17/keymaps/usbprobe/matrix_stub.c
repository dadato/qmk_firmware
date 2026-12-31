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
 * 空矩阵：台架 USB 测试固件不扫描任何按键，也不驱动任何行列 GPIO，
 * 排除按键扫描对 USB/日志的干扰。产测/量产不使用本文件。
 */

#include "quantum.h"

void matrix_init_custom(void) {}

bool matrix_scan_custom(matrix_row_t current_matrix[]) {
    (void)current_matrix;
    return false;
}
