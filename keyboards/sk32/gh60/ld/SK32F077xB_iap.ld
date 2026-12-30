/*
    SK32F077xB (128 KB Flash / 10 KB SRAM) memory setup with the 11 KB
    bootloader layout shared by both supported boot images:
      - sk_-boot_-tool IAP bootloader (VID:PID 2E3C:AF01), and
      - historical sk32duino DFU bootloader (VID:PID 1EAF:0003).

    The bootloader owns 0x08000000 .. 0x08002BFF (10 KB code + 512 B status
    page at 0x08002A00).  The QMK application starts at 0x08002C00 and may use
    up to 0x0801F7FF (115 KB), leaving the last 2 KB page 0x0801F800 ..
    0x0801FFFF to the vendor flash-emulated EEPROM driver.

    Cortex-M0 has no VTOR: the bootloader copies the first 256 bytes of the
    application vector table to SRAM 0x20000000 .. 0x200000FF and remaps SRAM
    before jumping here, so the application RAM starts at 0x20000100
    (9984 bytes of the 10 KB SRAM).
*/

MEMORY
{
    flash0 (rx) : org = 0x08002C00, len = 115k
    flash1 (rx) : org = 0x00000000, len = 0
    flash2 (rx) : org = 0x00000000, len = 0
    flash3 (rx) : org = 0x00000000, len = 0
    flash4 (rx) : org = 0x00000000, len = 0
    flash5 (rx) : org = 0x00000000, len = 0
    flash6 (rx) : org = 0x00000000, len = 0
    flash7 (rx) : org = 0x00000000, len = 0
    ram0   (wx) : org = 0x20000100, len = 9984
    ram1   (wx) : org = 0x00000000, len = 0
    ram2   (wx) : org = 0x00000000, len = 0
    ram3   (wx) : org = 0x00000000, len = 0
    ram4   (wx) : org = 0x00000000, len = 0
    ram5   (wx) : org = 0x00000000, len = 0
    ram6   (wx) : org = 0x00000000, len = 0
    ram7   (wx) : org = 0x00000000, len = 0
}

REGION_ALIAS("VECTORS_FLASH", flash0);
REGION_ALIAS("VECTORS_FLASH_LMA", flash0);
REGION_ALIAS("XTORS_FLASH", flash0);
REGION_ALIAS("XTORS_FLASH_LMA", flash0);
REGION_ALIAS("TEXT_FLASH", flash0);
REGION_ALIAS("TEXT_FLASH_LMA", flash0);
REGION_ALIAS("RODATA_FLASH", flash0);
REGION_ALIAS("RODATA_FLASH_LMA", flash0);
REGION_ALIAS("VARIOUS_FLASH", flash0);
REGION_ALIAS("VARIOUS_FLASH_LMA", flash0);
REGION_ALIAS("RAM_INIT_FLASH_LMA", flash0);
REGION_ALIAS("MAIN_STACK_RAM", ram0);
REGION_ALIAS("PROCESS_STACK_RAM", ram0);
REGION_ALIAS("DATA_RAM", ram0);
REGION_ALIAS("DATA_RAM_LMA", flash0);
REGION_ALIAS("BSS_RAM", ram0);
REGION_ALIAS("HEAP_RAM", ram0);

INCLUDE rules.ld
