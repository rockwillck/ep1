; C674x Interrupt Vector Table (1024-byte aligned for ISTP)
; Vector 4 (INT4): INTC Event 4 (TIMER64P0_TINT12) -> 3 kHz Preemptive RGB LED Matrix ISR (500 Hz/row, zero flicker!)
; Vector 5 (INT5): INTC Event 8 (EDMA3_0_CC0_INT1) -> 48 kHz Stereo Audio ISR (750 Hz)
; Vector 7 (INT7): INTC Event 19 (USB0_INT)        -> USB-C UAC1 Audio + USB-MIDI ISR

    .global _intcVectorTable
    .global _elz_ram_entry
    .global edma_audio_isr
    .global led_timer_isr
    .global usb0_isr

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

; Vector 4: INT4 -> TIMER64P0 3 kHz Preemptive RGB LED Matrix ISR (exact 32 bytes = 8 words)
; Highest maskable priority so LED row timing stays exact even during heavy polyphonic DSP!
    STW     B0, *B15--[2]
    MVKL    led_timer_isr, B0
    MVKH    led_timer_isr, B0
    B       B0
    LDW     *++B15[2], B0
    NOP     4
    NOP
    NOP

; Vector 5: INT5 -> EDMA3 CC0 Audio Block ISR (exact 32 bytes = 8 words)
; C674x EABI: B15 points to free slot -> POST-dec push (*B15--[2]) paired with PRE-inc pop (*++B15[2])!
    STW     B0, *B15--[2]
    MVKL    edma_audio_isr, B0
    MVKH    edma_audio_isr, B0
    B       B0
    LDW     *++B15[2], B0
    NOP     4
    NOP
    NOP

; Vector 6: INT6 -> unused (safe return)
    B       IRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP

; Vector 7: INT7 -> USB0 (MUSBHDRC Event 19) Class-Compliant UAC1 Audio + USB-MIDI ISR
    STW     B0, *B15--[2]
    MVKL    usb0_isr, B0
    MVKH    usb0_isr, B0
    B       B0
    LDW     *++B15[2], B0
    NOP     4
    NOP
    NOP

; Vectors 8..15: unused (safe return)
    .loop 8
    B       IRP
    NOP     5
    NOP
    NOP
    NOP
    NOP
    NOP
    NOP
    .endloop
