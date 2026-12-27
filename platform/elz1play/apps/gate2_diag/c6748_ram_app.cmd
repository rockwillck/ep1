/* Linker script for RAM-booted /ELZBOOT.BIN applications loaded at 0xC0100000 */
-e _elz_ram_entry

MEMORY
{
    DDR2_APP  : origin = 0xC0100000, length = 0x02000000  /* 32 MiB clean RAM app region */
}

SECTIONS
{
    GROUP > DDR2_APP
    {
        .text:_elz_entry : ALIGN(32)
        .text            : ALIGN(32)
        .const           : ALIGN(8)
        .rodata          : ALIGN(8)
        .switch          : ALIGN(8)
        .neardata        : ALIGN(8)
        .fardata         : ALIGN(8)
        .data            : ALIGN(8)
        .bss             : ALIGN(8)
    }
}
