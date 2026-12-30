# MCU name: SK32F077 (3Think Cortex-M0, STM32F072-compatible)
MCU = SK32F077

# Boot layout selection (same convention as keyboards/sk32/gh60):
#   SK32_BOOT=iap    11 KB IAP / sk_-boot_-tool layout, app at 0x08002C00
#                    (SK32F077x8, 51 KB app, 64 KB image) [default]
#   SK32_BOOT=dfu16  16 KB sk32duino DFU layout, app at 0x08004000
#                    (SK32F077xB, 110 KB app)
#   SK32_BOOT=noboot no bootloader (SWD direct flash), app at 0x08000000
#                    (SK32F077xB_noboot, 126 KB)
SK32_BOOT ?= iap
ifeq ($(SK32_BOOT),iap)
    MCU_LDSCRIPT = SK32F077x8
else ifeq ($(SK32_BOOT),dfu16)
    MCU_LDSCRIPT = SK32F077xB
else ifeq ($(SK32_BOOT),noboot)
    MCU_LDSCRIPT = SK32F077xB_noboot
else
    $(error Unknown SK32_BOOT=$(SK32_BOOT), use iap/dfu16/noboot)
endif

# Bootloader selection
# sk32duino: custom DFU bootloader at 0x08000000 (16 KB), VID:PID 1EAF:0003.
# The QMK application is linked at 0x08004000 by
# platforms/chibios/boards/common/ld/.
BOOTLOADER = sk32duino

# EEPROM persistence: wear-leveling driver backed by the SK32F077 internal
# flash (native EFL / embedded_flash) in the last 2 KB page. The platform
# (common_features.mk) routes MCU_SERIES == SK32F0xx to WEAR_LEVELING_DRIVER ==
# embedded_flash and enables HAL_USE_EFL automatically.
EEPROM_DRIVER = vendor

BOOTMAGIC_ENABLE = yes    # Virtual DIP switch configuration
MOUSEKEY_ENABLE = yes     # Mouse keys
EXTRAKEY_ENABLE = yes     # Audio control and System control
CONSOLE_ENABLE = yes      # Console (debug prints over the USB console endpoint)
NKRO_ENABLE = yes         # USB Nkey Rollover
BACKLIGHT_ENABLE = no
RGBLIGHT_ENABLE = no

# RGB MATRIX over WS2812, driven by the native SK32F077 SLED peripheral.
RGB_MATRIX_ENABLE = yes
RGB_MATRIX_DRIVER = ws2812
WS2812_DRIVER = sled
