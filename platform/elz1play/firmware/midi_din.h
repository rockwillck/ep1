#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Bare-Metal TI TMS320C6748 5-Pin DIN MIDI IN / OUT Driver (UART0 @ 0x01C42000)
 *
 * Verified against stock Sonicware ELZ_1 play V3.1.149 disassembly:
 *   - PSC0 Module 9 (UART0) enabled
 *   - SYSCFG0 PINMUX3 (0x01C1412C) nibbles 4..5 = 2 (UART0_RXD, UART0_TXD), SPI0 preserved
 *   - SYSCLK2 = 228,000,000 Hz -> 16x oversampling divisor = 456 (0x01C8) = exact 31,250 bps (0.000% err!)
 *   - Polled non-blocking 16-byte HW FIFOs + 128-byte TX ring + full MIDI 1.0 running-status parser
 *   - Compiled with -O2 --disable_software_pipeline (-mu) -> 0 SPLOOP / 0 DINT!
 */

void midi_din_init(void);

/* Call at >= 1 kHz from main loop: drains UART0 RX FIFO into parser & flushes pending TX bytes */
void midi_din_poll(void);

/* Feed a raw byte into the MIDI 1.0 running-status parser (also exposed for host unit tests!) */
void midi_din_feed_rx_byte(uint8_t b);

/* Pop next parsed 1..3-byte MIDI message (returns 1 if message popped, 0 if empty) */
int  midi_din_pop(uint8_t out_msg[3]);

/* Enqueue MIDI messages onto 5-pin DIN MIDI OUT (non-blocking 128-byte ring + instant FIFO push) */
void midi_din_send_msg(uint8_t status, uint8_t d1, uint8_t d2, uint8_t len);
void midi_din_send_note(uint8_t ch_0_15, uint8_t note, uint8_t vel, int is_on);

/* Diagnostics for SETUP screen */
void midi_din_get_diag(uint32_t* rx_msgs, uint32_t* tx_msgs);

#ifdef __cplusplus
}
#endif
