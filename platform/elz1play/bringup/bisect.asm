; Pure 32-bit uncompressed C674x bare-metal proof-of-execution stub (compiled with --no_compress)
; Injected directly at stock ELZ_1 play entry 0xC28B0500 (inside Gate 0's proven-bootable mmtd).
; Behavior:
;   1) Disable IER and CSR (matching stock _c_int00)
;   2) Wait ~1.5s via plain register countdown (zero timers/TSCL/cache ops)
;   3) Drive GP8[14] (LCD Reset) LOW -> visibly blanks the Sonicware logo
;   4) Wait ~0.5s, then execute verified shutdown (GP1[7] pulse 1->0, GP1[1]=0)

    .global _bisect_entry
    .sect ".text"
    .align 32

_bisect_entry:
    ; Disable interrupts
    MVK     0, B0
    MVC     B0, IER
    MVC     B0, CSR

    ; Wait ~1.5s (100,000,000 iterations * ~7 cycles @ 456 MHz)
    MVKL    0x05F5E100, A0
    MVKH    0x05F5E100, A0
wait1:
    SUB     A0, 1, A0
    [A0] B  wait1
    NOP     5

    ; Drive GP8[14] LOW (GPIO_DIR8 = 0x01E260B0, GPIO_CLR8 = 0x01E260BC, bit 14 = 0x4000)
    MVKL    0x01E260B0, A3
    MVKH    0x01E260B0, A3
    LDW     *A3, A4
    NOP     4
    MVKL    0xFFFFBFFF, A5
    MVKH    0xFFFFBFFF, A5
    AND     A4, A5, A4
    STW     A4, *A3

    MVKL    0x01E260BC, A3
    MVKH    0x01E260BC, A3
    MVK     0x4000, A4
    STW     A4, *A3

    ; Wait ~0.5s
    MVKL    0x02000000, A0
    MVKH    0x02000000, A0
wait2:
    SUB     A0, 1, A0
    [A0] B  wait2
    NOP     5

    ; Power shutdown: GP1[7] (bit 23 of bank pair 0) = 1, wait ~5ms, = 0, wait ~5ms, GP1[1] (bit 17) = 0
    ; GPIO_DIR01 = 0x01E26010, SET01 = 0x01E26018, CLR01 = 0x01E2601C
    MVKL    0x01E26010, A3
    MVKH    0x01E26010, A3
    LDW     *A3, A4
    NOP     4
    MVKL    0xFF7DFFFF, A5
    MVKH    0xFF7DFFFF, A5
    AND     A4, A5, A4
    STW     A4, *A3

    ; SET GP1[7] = 1 (0x00800000)
    MVKL    0x01E26018, A3
    MVKH    0x01E26018, A3
    MVKL    0x00800000, A4
    MVKH    0x00800000, A4
    STW     A4, *A3

    MVKL    0x00080000, A0
    MVKH    0x00080000, A0
wait3:
    SUB     A0, 1, A0
    [A0] B  wait3
    NOP     5

    ; CLR GP1[7] = 0 (0x00800000)
    MVKL    0x01E2601C, A3
    MVKH    0x01E2601C, A3
    STW     A4, *A3

    MVKL    0x00080000, A0
    MVKH    0x00080000, A0
wait4:
    SUB     A0, 1, A0
    [A0] B  wait4
    NOP     5

    ; CLR GP1[1] = 0 (0x00020000)
    MVKL    0x00020000, A4
    MVKH    0x00020000, A4
    STW     A4, *A3

halt:
    B       halt
    NOP     5
