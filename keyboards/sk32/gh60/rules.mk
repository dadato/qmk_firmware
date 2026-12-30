# MCU name: SK32F077 (3Think Cortex-M0)
MCU = SK32F077
LTO_ENABLE = yes
# Avoid Windows lto-wrapper spawning an MSYS make with native path quoting.
LDFLAGS += -flto=1

# SK32F077xB: 128 KB Flash / 10 KB SRAM, last 2 KB page 0x0801F800..0x0801FFFF
# reserved for vendor flash-emulated EEPROM.
# Boot layout selection (both 11 KB boot types share 0x08000000..0x08002BFF):
#   SK32_BOOT=iap    11 KB IAP / sk32duino layout, app at 0x08002C00 (115 KB) [default]
#   SK32_BOOT=dfu16  16 KB sk32duino DFU layout, app at 0x08004000 (110 KB)
#   SK32_BOOT=noboot no bootloader (SWD direct flash), app at 0x08000000 (126 KB)
SK32_BOOT ?= iap
ifeq ($(SK32_BOOT),iap)
    MCU_LDSCRIPT = SK32F077xB_iap
else ifeq ($(SK32_BOOT),dfu16)
    MCU_LDSCRIPT = SK32F077xB
else ifeq ($(SK32_BOOT),noboot)
    MCU_LDSCRIPT = SK32F077xB_noboot
else
    $(error Unknown SK32_BOOT=$(SK32_BOOT), use iap/dfu16/noboot)
endif

# Both sk_-boot_-tool IAP (VID:PID 2E3C:AF01) and historical sk32duino DFU
# (VID:PID 1EAF:0003) use the same magic handshake at 0x200001F0 + reset.
BOOTLOADER = sk32duino

# 内部 Flash 模拟 EEPROM（末 2 KB 页，磨损均衡）
EEPROM_DRIVER = vendor

BOOTMAGIC_ENABLE = yes    # 虚拟 DIP 开关
MOUSEKEY_ENABLE = yes     # 鼠标键
EXTRAKEY_ENABLE = yes     # 系统/多媒体键
NKRO_ENABLE = yes         # USB N 键无冲

# 主机 OS 自动识别（USB 枚举阶段的 wLength 探测），macOS/iOS 上自动交换
# Alt 与 GUI，使物理键位符合 Apple 的 Control/Option/Command 顺序。
# 处理逻辑见 keymaps/default/keymap.c 的 process_detected_host_os_user()。
OS_DETECTION_ENABLE = yes

# 按键扫描 + LED 矩阵全部由 SK32F077 KBCU 外设完成，
# 矩阵实现放在 kbcu_matrix.c（CUSTOM_MATRIX = lite）。
CUSTOM_MATRIX = lite

# KBCU 直接输出 RGB 占空比到 LED 阳极，驱动为键盘内自定义实现
# （kbcu_rgb.c，driver 在 keyboard.json 中声明为 custom）。
RGB_MATRIX_ENABLE = yes

SRC += kbcu_matrix.c
SRC += kbcu_rgb.c
SRC += kbcu_suspend.c
SRC += gh60_log.c
# 测试固件 SWD 邮箱（GH60_TEST_MODE=0 时为空实现，不产生代码/数据）
SRC += gh60_test.c

# 调试日志（USART2 PD5 / 921600）默认关闭，量产固件不输出；需要时
# 加 SK32_BOOT 同级参数 GH60_LOG_ENABLE=yes 启用。
GH60_LOG_ENABLE ?= no
ifeq ($(strip $(GH60_LOG_ENABLE)), yes)
    OPT_DEFS += -DGH60_LOG_ENABLE
endif

# 台架取证开关：把 USB LLD 的 EP0 事件环形缓冲打开，并由 housekeeping 经 H2
# 日志口打印（量产不编入）。SRAM 只有 10 KB，环缓冲取 512 B。
GH60_USB_TRACE ?= no
ifeq ($(strip $(GH60_USB_TRACE)), yes)
    OPT_DEFS += -DSK32_USB_TRACE -DSK32_USB_TRACE_RING_SIZE=512
endif

ANALOG_DRIVER_REQUIRED = yes
# 三模无线：QMK-Wireless V2 客户端库（bridge_fw_client）
# 分层结构见 lib/qmk_wireless/README.md；模组命令集由 WB_MODULE 选择。
WB_MODULE = fr2012
OPT_DEFS += -DWB_TX_QUEUE_SIZE=8
# GH60 10 KB SRAM 紧张：WB 库实际载荷最大 34 B（NKRO/RAW/身份文本），收窄帧缓冲到 36 B；
# 台架诊断计数（~80 B）默认关闭，需要 SWD 观察时用 -e WB_DIAG_STATS=1 打开。
WB_MAX_PAYLOAD ?= 36
OPT_DEFS += -DWB_MAX_PAYLOAD=$(WB_MAX_PAYLOAD)
OPT_DEFS += -DWB_DIAG_STATS=0
OPT_DEFS += -DWB_WIRELESS_ENABLE
include lib/qmk_wireless/bridge_fw_client/wb.mk
SRC += lib/qmk_wireless/bridge_fw_client/src/qmk/wb_kbd_qmk.c
