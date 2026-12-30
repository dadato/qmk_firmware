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
 * GH60 调试日志：SK32 的 USART2_TX 引到 H2（PD5）测试点。
 * PD5 在 SK32F077 上的 USART2_TX 复用为 AF11（数据手册 2.3 节端口复用表），
 * 与无线模块业务口 USART1（PA0/PA1，AF10）互不影响。
 *
 * 输出格式为每行 "[<开机毫秒>] 内容\r\n"，写入走 ChibiOS SERIAL 驱动：
 * 按 16 字节一段（SERIAL_BUFFERS_SIZE 默认 16）非阻塞发送，队列满或超时就
 * 丢弃剩余内容，不会因为日志卡住扫描/USB。
 */

#include "quantum.h"
#include "hal.h"
#include "gh60_log.h"

#ifndef GH60_LOG_ENABLE

void gh60_log_init(void) {}
void gh60_log_flush(void) {}
void gh60_logf(const char *fmt, ...) {
    (void)fmt;
}

#else

#define GH60_LOG_BAUD 921600U
#define GH60_LOG_LINE_MAX 96U
#define GH60_LOG_CHUNK 16U
#define GH60_LOG_CHUNK_TIMEOUT_MS 2U
#define GH60_LOG_FLUSH_US 4000U

static const SerialConfig gh60_log_config = {
    GH60_LOG_BAUD,
    0,
    USART_CR2_STOP1_BITS,
    0,
};

static bool log_ready;

void gh60_log_init(void) {
    /* PD5 = USART2_TX，复用推挽输出；USART2 只在日志里使用，RX 不接 */
    palSetLineMode(PAL_LINE(GPIOD, 5), PAL_MODE_ALTERNATE(11) | PAL_SK32_OSPEED_HIGHEST);
    sdStart(&SD2, &gh60_log_config);
    log_ready = true;
}

static uint32_t log_put(char *buf, uint32_t pos, char c) {
    if (pos < GH60_LOG_LINE_MAX - 2U) {
        buf[pos++] = c;
    }
    return pos;
}

static uint32_t log_put_str(char *buf, uint32_t pos, const char *s) {
    while (*s != '\0') {
        pos = log_put(buf, pos, *s++);
    }
    return pos;
}

static uint32_t log_put_uint(char *buf, uint32_t pos, uint32_t v, uint8_t base, bool upper, uint8_t width, char pad) {
    static const char lower_digits[] = "0123456789abcdef";
    static const char upper_digits[] = "0123456789ABCDEF";
    const char       *digits = upper ? upper_digits : lower_digits;
    char              tmp[10];
    uint8_t           n = 0;

    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while (v != 0U);

    while (n < width) {
        pos = log_put(buf, pos, pad);
        --width;
    }
    while (n > 0U) {
        pos = log_put(buf, pos, tmp[--n]);
    }
    return pos;
}

static void log_write(const char *p, uint32_t n) {
    while (n > 0U) {
        size_t chunk = n > GH60_LOG_CHUNK ? GH60_LOG_CHUNK : (size_t)n;
        size_t done  = sdWriteTimeout(&SD2, (const uint8_t *)p, chunk, TIME_MS2I(GH60_LOG_CHUNK_TIMEOUT_MS));
        if (done == 0U) {
            return; /* 队列满：丢弃本行剩余内容，不阻塞主循环 */
        }
        p += done;
        n -= (uint32_t)done;
    }
}

void gh60_logf(const char *fmt, ...) {
    if (!log_ready) {
        return;
    }

    char     buf[GH60_LOG_LINE_MAX];
    uint32_t pos = 0;

    /* 行首时间戳（开机毫秒），便于对齐事件先后顺序 */
    pos = log_put(buf, pos, '[');
    pos = log_put_uint(buf, pos, timer_read32(), 10, false, 0, ' ');
    pos        = log_put(buf, pos, ']');
    pos        = log_put(buf, pos, ' ');

    va_list ap;
    va_start(ap, fmt);
    for (const char *p = fmt; *p != '\0'; ++p) {
        if (*p != '%') {
            pos = log_put(buf, pos, *p);
            continue;
        }
        ++p;
        char    pad   = ' ';
        uint8_t width = 0;
        if (*p == '0') {
            pad = '0';
            ++p;
        }
        while (*p >= '0' && *p <= '9') {
            width = (uint8_t)(width * 10U + (uint8_t)(*p - '0'));
            ++p;
        }
        switch (*p) {
            case 's':
                pos = log_put_str(buf, pos, va_arg(ap, const char *));
                break;
            case 'c':
                pos = log_put(buf, pos, (char)va_arg(ap, int));
                break;
            case 'u':
                pos = log_put_uint(buf, pos, va_arg(ap, uint32_t), 10, false, width, pad);
                break;
            case 'd': {
                int32_t v = va_arg(ap, int32_t);
                if (v < 0) {
                    pos = log_put(buf, pos, '-');
                    v   = -v;
                }
                pos = log_put_uint(buf, pos, (uint32_t)v, 10, false, width, pad);
                break;
            }
            case 'x':
                pos = log_put_uint(buf, pos, va_arg(ap, uint32_t), 16, false, width, pad);
                break;
            case 'X':
                pos = log_put_uint(buf, pos, va_arg(ap, uint32_t), 16, true, width, pad);
                break;
            case '%':
                pos = log_put(buf, pos, '%');
                break;
            case '\0':
                --p; /* 结尾孤立的 '%'，下一轮循环退出 */
                break;
            default:
                pos = log_put(buf, pos, '%');
                pos = log_put(buf, pos, *p);
                break;
        }
    }
    va_end(ap);

    pos = log_put(buf, pos, '\r');
    pos = log_put(buf, pos, '\n');
    log_write(buf, pos);
}

void gh60_log_flush(void) {
    if (!log_ready) {
        return;
    }
    /* 发送队列空且移位寄存器发完（TC=1）才算真正出去；最多等约 4ms */
    for (uint32_t i = 0; i < GH60_LOG_FLUSH_US; ++i) {
        if ((USART2->SR & USART_SR_TC) != 0U) {
            return;
        }
        wait_us(1);
    }
}

#endif /* GH60_LOG_ENABLE */
