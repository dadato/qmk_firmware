VIA_ENABLE = yes
# 测试固件：无线测试模式（逻辑上强制视为 USB 未连接），开启 H2 调试日志（PD5 921600）
OPT_DEFS += -DGH60_TEST_MODE=1
OPT_DEFS += -DGH60_LOG_ENABLE
# STOP 期间保留调试逻辑时钟，SWD 邮箱才能在主控深睡时读写（量产默认关闭）
OPT_DEFS += -DSK32_STOP_KEEP_DBG_CLOCK=TRUE
