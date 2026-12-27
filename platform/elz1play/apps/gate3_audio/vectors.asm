; C674x Interrupt Vector Table (1024-byte aligned for ISTP)
; Vector 5 (INT5) is routed from INTC Event 8 (EDMA3_0_CC0_INT1) for 48 kHz stereo audio.

    .global _intcVectorTable
    .global _elz_ram_entry
    .global edma_audio_isr

    .sect ".vecs"
    .align 1024

_intcVectorTable:
; Vector 0: RESET
    MVKL    _elz_ram_entry, B0
    MVKH    _elz_ram_entry, B0
    B       B0
    NOP     5
    NOP
    NOP
    NOP
    NOP

; Vector 1: NMI
    B       NRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP

; Vector 2: RSVD
    B       IRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP

; Vector 3: RSVD
    B       IRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP

; Vector 4: INT4
    B       IRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP

; Vector 5: INT5 -> EDMA3 CC0 Audio Block ISR (exact 32 bytes = 8 words)
    STW     B0, *B15--[2]
    MVKL    edma_audio_isr, B0
    MVKH    edma_audio_isr, B0
    B       B0
    LDW     *++B15[2], B0
    NOP     4
    NOP
    NOP

; Vectors 6..15: unused (safe return)
    .loop 10
    B       IRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP
    .endloop
