/* Linker script targeting exact proven execution address 0xC28B0500..0xC28CD2FF
 * (118 KiB contiguous region inside sect[3] of ELZ_1 play V3.1.149). */

MEMORY
{
    DDR_ENTRY : org = 0xC28B0500, len = 0x0001CE00  /* 115.5 KiB right at stock _c_int00 */
}

SECTIONS
{
    GROUP > DDR_ENTRY
    {
        .text:_elz_entry : ALIGN(32)
        .text            : ALIGN(32)
        .const           : ALIGN(8)
        .rodata          : ALIGN(8)
        .switch          : ALIGN(8)
        .neardata        : ALIGN(8)
        .fardata         : ALIGN(8)
        .bss             : ALIGN(8)
    }
}
