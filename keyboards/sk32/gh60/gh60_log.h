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

#include <stdarg.h>
#include <stdint.h>

/* 调试日志通道：USART2_TX（PD5，H2 测试点），921600 8N1。
 * 写入为非阻塞（短超时 + 队列满丢弃），只能在线程上下文调用。
 * 建议用 921600 8N1 的 USB 串口模块接 H2（TX）、GND 抓取。 */
void gh60_log_init(void);
void gh60_logf(const char *fmt, ...);
/* 等待队列中的字节真正发完（进 STOP / USB 挂起前使用），最多等约 4ms */
void gh60_log_flush(void);
