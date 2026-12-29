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
 * GH60 测试固件 SWD 邮箱实现。
 *
 * 量产构建（GH60_TEST_MODE 未定义或为 0）本文件不产生任何代码或数据，
 * 由 gh60.c / kbcu_matrix.c 中的条件编译引用。
 */

#include "gh60_test.h"

#if GH60_TEST_ACTIVE

#include <stddef.h>
#include "gh60_log.h"

/* SWD 脚本按固定字偏移访问邮箱，布局变化要在编译期暴露 */
_Static_assert(offsetof(gh60_test_mb_t, magic) == 0, "mailbox layout: magic");
_Static_assert(offsetof(gh60_test_mb_t, mode) == 4, "mailbox layout: mode");
_Static_assert(offsetof(gh60_test_mb_t, adc_ctrl) == 8, "mailbox layout: adc_ctrl");
_Static_assert(offsetof(gh60_test_mb_t, battery_raw) == 12, "mailbox layout: battery_raw");
_Static_assert(offsetof(gh60_test_mb_t, vref_raw) == 16, "mailbox layout: vref_raw");
_Static_assert(offsetof(gh60_test_mb_t, vbus_ctrl) == 20, "mailbox layout: vbus_ctrl");
_Static_assert(offsetof(gh60_test_mb_t, charge_ctrl) == 24, "mailbox layout: charge_ctrl");
_Static_assert(offsetof(gh60_test_mb_t, keys) == 28, "mailbox layout: keys");
_Static_assert(offsetof(gh60_test_mb_t, fault_ctrl) == 48, "mailbox layout: fault_ctrl");
_Static_assert(sizeof(gh60_test_mb_t) == 52, "mailbox layout: size");

__attribute__((used)) volatile gh60_test_mb_t gh60_test_mb;

void gh60_test_init(void) {
    gh60_test_mb.mode = GH60_TEST_MODE;
    gh60_logf("[test] mode=%u", (uint32_t)GH60_TEST_MODE);
}

bool gh60_test_keys_active(void) {
    if (gh60_test_mb.magic != GH60_TEST_MAGIC) {
        return false;
    }
    for (uint8_t row = 0; row < 5; row++) {
        if (gh60_test_mb.keys[row] != 0U) {
            return true;
        }
    }
    return false;
}

#endif /* GH60_TEST_ACTIVE */
