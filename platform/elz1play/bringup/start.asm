; =============================================================================
; Clean uncompressed 32-bit C6748 entry stub (matches proven bisect.asm entry!)
; Assemble with cl6x --no_compress so zero compact .fphead opcodes appear here.
; =============================================================================

    .global _elz_entry
    .global main
    .global tsc_read

    .sect ".text:_elz_entry"
    .align 32

_elz_entry:
    ; Exact proven interrupt disable from bisect.asm & stock 0xC28B0500
    MVK     0, B0
    MVC     B0, IER
    MVC     B0, CSR

    ; 8-byte aligned stack at 0xC29AFFF8 (inside DDR_APP)
    MVKL    0xC29AFFF8, B15
    MVKH    0xC29AFFF8, B15

    ; Enable 456 MHz timestamp counter
    MVK     0, B0
    MVC     B0, TSCL

    ; Jump directly to main()
    MVKL    main, A3
    MVKH    main, A3
    B       A3
    MVKL    _halt, B3
    MVKH    _halt, B3
    NOP     3

_halt:
    B       _halt
    NOP     5

    .align 32
tsc_read:
    MVC     TSCL, B0
    B       B3
    MV      B0, A4
    NOP     4
