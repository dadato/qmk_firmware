# 台架对照固件：只保留 USB + 日志，描述符集合与 VIA 量产版一致
VIA_ENABLE = yes
OPT_DEFS += -DGH60_USB_ONLY -DGH60_LOG_ENABLE
# 判定实验：去掉 NKRO/系统键/媒体键，使各接口报告描述符都不超过 EP0 的 64 字节
NKRO_ENABLE = no
EXTRAKEY_ENABLE = no
