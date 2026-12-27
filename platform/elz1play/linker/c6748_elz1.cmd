/* Linker command script for Sonicware ELZ_1 play (TI TMS320C6748, 128 MiB DDR2)
 * Uses the EXACT DDR2 load region of stock ELZ_1 play V3.1.149 (0xC25C9800+)
 * so bmtd is 100% guaranteed not to collide with its own code/stack while loading.
 */

MEMORY
{
    DDR_APP : org = 0xC25C9800, len = 0x00400000   /* 4 MiB in exact stock app region */
}

SECTIONS
{
    GROUP > DDR_APP
    {
        .text:_elz_entry : ALIGN(32)
        .text            : ALIGN(32)
        .const           : ALIGN(8)
        .rodata          : ALIGN(8)
        .switch          : ALIGN(8)
        .cinit           : ALIGN(8)
        .neardata        : ALIGN(8)
        .fardata         : ALIGN(8)
        .far             : ALIGN(64)
        .bss             : ALIGN(8)
    }
}
