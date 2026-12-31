# USB 探针台架固件：只验证 USB 栈与硬件
# - 关闭 RGB（不驱动 SLED）
# - 关闭按键扫描（空矩阵，不碰行列 GPIO）
# - 关闭 Bootmagic（避免启动时读矩阵）
RGB_MATRIX_ENABLE = no
BOOTMAGIC_ENABLE = no

CUSTOM_MATRIX = lite
SRC += matrix_stub.c

SRC += usb_probe.c
