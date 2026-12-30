#pragma once

#include <stdint.h>
#include <stdbool.h>

void suspend_power_down(void);
bool suspend_wakeup_condition(void);
void suspend_wakeup_init(void);

/* 挂起循环是否应提前退出。
 * 由板级实现：当判定 USB 总线虽处于挂起、但实际已无主机（拔线/主机不再
 * 应答）时返回 true，主循环据此退出阻塞的挂起循环并继续执行任务。 */
bool suspend_exit_condition(void);

void suspend_wakeup_init_user(void);
void suspend_wakeup_init_kb(void);
void suspend_wakeup_init_quantum(void);
void suspend_power_down_user(void);
void suspend_power_down_kb(void);
void suspend_power_down_quantum(void);

bool keypress_is_wakeup_key(uint8_t row, uint8_t col);
void update_matrix_state_after_wakeup(void);
void wakeup_matrix_handle_key_event(uint8_t row, uint8_t col, bool pressed);

#ifndef USB_SUSPEND_WAKEUP_DELAY
#    define USB_SUSPEND_WAKEUP_DELAY 0
#endif
