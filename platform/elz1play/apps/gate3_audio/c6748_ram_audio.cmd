/* Linker script for Gate 3 Audio Bring-Up RAM app (/ELZBOOT.BIN @ 0xC0100000) */
-e _elz_ram_entry

MEMORY
{
    DDR2_APP  : origin = 0xC0100000, length = 0x02000000
}

SECTIONS
{
    GROUP > DDR2_APP
    {
        .text:_elz_entry : ALIGN(32)
        .vecs            : ALIGN(1024)
        .text            : ALIGN(32)
        .const           : ALIGN(8)
        .rodata          : ALIGN(8)
        .switch          : ALIGN(8)
        .init_array      : ALIGN(8)
        .neardata        : ALIGN(8)
        .fardata         : ALIGN(8)
        .data            : ALIGN(8)
        .far             : ALIGN(8)
        .bss             : ALIGN(8)
    }
}
