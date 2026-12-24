# MCU name: SK32F077 (3Think Cortex-M0)
MCU = SK32F077

# 64 KB image (46 KB application, tail 2 KB page reserved for EEPROM).
MCU_LDSCRIPT = SK32F077x8

# sk32duino: DFU bootloader at 0x08000000 (16 KB), VID:PID 1EAF:0003.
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
