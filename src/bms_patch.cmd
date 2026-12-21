/*
 * TI C2000 Linker Command File for SRNE HF4850S80-H V6.17 RS485-2 BMS Patch
 *
 * Flash cave: 0x3E7000..0x3E8FFF (8,192 words = 16 KiB inside erased 0x3E6F7E..0x3F3FF7)
 * RAM cave:   0x00E800..0x00E9FF (512 words = 1 KiB inside free L6 SARAM 0xE800..0xFFFF)
 */

MEMORY
{
PAGE 0:
    BMS_ENTRY : origin = 0x3E7000, length = 0x000014
    BMS_FLASH : origin = 0x3E7014, length = 0x001FEC

PAGE 1:
    BMS_RAM   : origin = 0x00E800, length = 0x000200
}

SECTIONS
{
    .bms_entry : > BMS_ENTRY, PAGE = 0
    .text      : > BMS_FLASH, PAGE = 0
    .econst    : > BMS_FLASH, PAGE = 0
    .const     : > BMS_FLASH, PAGE = 0
    .switch    : > BMS_FLASH, PAGE = 0

    .bms_bss   : > BMS_RAM,   PAGE = 1, type = NOINIT
    .ebss      : > BMS_RAM,   PAGE = 1, type = NOINIT
    .bss       : > BMS_RAM,   PAGE = 1, type = NOINIT
}
