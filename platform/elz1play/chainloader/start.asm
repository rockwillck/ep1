; Bare-metal startup for Gate 2 Chainloader on Sonicware ELZ_1 play (TI TMS320C6748)
; Linked at proven 0xC28B0500 entry address inside stock mmtd carrier.

    .global _elz_entry
    .global __TI_STATIC_BASE
    .global main

    .sect ".text:_elz_entry"
_elz_entry:
    ; Disable global interrupts (CSR.GIE = 0)
    MVC     CSR, B0
    AND     -2, B0, B0
    MVC     B0, CSR
    NOP     2

    ; Initialize stack pointer SP (B15) at 0xC2800000 and EABI DP (B14) = __TI_STATIC_BASE
    MVKL    0xC2800000, B15
    MVKH    0xC2800000, B15
    MVKL    __TI_STATIC_BASE, B14
    MVKH    __TI_STATIC_BASE, B14

    ; Jump directly to C main()
    MVKL    main, B0
    MVKH    main, B0
    B       B0
    NOP     5

_hang:
    B       _hang
    NOP     5
