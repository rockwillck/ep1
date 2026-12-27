; Bare-metal startup for Gate 3 Audio Bring-Up (/ELZBOOT.BIN @ 0xC0100000)

    .global _elz_ram_entry
    .global __TI_STATIC_BASE
    .global _intcVectorTable
    .global main

    .sect ".text:_elz_entry"
_elz_ram_entry:
    ; Disable global interrupts (CSR.GIE = 0)
    MVC     CSR, B0
    AND     -2, B0, B0
    MVC     B0, CSR
    NOP     2

    ; Stack at 0xC1FF0000 (inside cached MAR193, safely clear of uncached LCD FB MAR194 @ 0xC2400000!)
    MVKL    0xC1FF0000, B15
    MVKH    0xC1FF0000, B15
    MVKL    __TI_STATIC_BASE, B14
    MVKH    __TI_STATIC_BASE, B14

    ; Point ISTP to our 1024-byte aligned vector table
    MVKL    _intcVectorTable, B0
    MVKH    _intcVectorTable, B0
    MVC     B0, ISTP
    NOP     2

    ; Clear pending interrupts (ICR = 0xFFF0) & disable maskable ints (IER = 0)
    MVK     0, B0
    MVC     B0, IER
    MVKL    0xFFF0, B0
    MVKH    0x0000, B0
    MVC     B0, ICR
    NOP     2

    MVKL    main, B0
    MVKH    main, B0
    B       B0
    NOP     5

_ram_hang:
    B       _ram_hang
    NOP     5
