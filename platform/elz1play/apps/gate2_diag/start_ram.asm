; Bare-metal startup for RAM-booted /ELZBOOT.BIN payloads on Sonicware ELZ_1 play
; Loaded by Gate 2 Chainloader to 0xC0100000 in DDR2 SDRAM.

    .global _elz_ram_entry
    .global __TI_STATIC_BASE
    .global main

    .sect ".text:_elz_entry"
_elz_ram_entry:
    ; Ensure interrupts disabled while initializing
    MVC     CSR, B0
    AND     -2, B0, B0
    MVC     B0, CSR
    NOP     2

    ; Stack at 0xC23F0000 and EABI DP (B14) = __TI_STATIC_BASE
    MVKL    0xC23F0000, B15
    MVKH    0xC23F0000, B15
    MVKL    __TI_STATIC_BASE, B14
    MVKH    __TI_STATIC_BASE, B14

    MVKL    main, B0
    MVKH    main, B0
    B       B0
    NOP     5

_ram_hang:
    B       _ram_hang
    NOP     5
