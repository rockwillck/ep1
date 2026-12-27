#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Bare-Metal TI TMS320C6748 Analog SYNC IN / SYNC OUT Driver (2 PPQN, 15 ms Pulse)
 *
 * Verified against stock Sonicware ELZ_1 play V3.1.149 disassembly (0xC2877340..0xC28775D4):
 *   - PINMUX18 (0x01C14168): nibbles 4 & 5 = 8 (GP8[13] = SYNC IN, GP8[12] = SYNC OUT),
 *                            preserving GP8[10] (buttons), GP8[14] (LCD reset), GP8[15] (codec reset)
 *   - SYNC OUT = GP8[12] (pin 141, output): inverted NPN stage -> idles HIGH (0V at jack),
 *                pulses LOW for 15 ms (+5V at jack) at 2 PPQN (every 1/8th note), 60 ms min guard
 *   - SYNC IN  = GP8[13] (pin 142, input): rising edge (0 -> 1) at 2 PPQN (Korg Volca / PO / Sonicware)
 *   - Sampled at 4 kHz (250 us precision) inside main loop -> zero extra ISR overhead, 0 SPLOOP / 0 DINT!
 */

void sync_io_init(void);

/* Pure portable step function (also exposed for host unit tests!):
 *   now_us          : monotonic microsecond timestamp (wraps cleanly via uint32_t subtraction)
 *   in_pin_high     : raw GP8[13] SYNC IN pin state (0 or 1)
 *   clock_running   : 1 when Tape/Seq/Metronome is running (drives 2 PPQN SYNC OUT!), 0 when stopped
 *   bpm             : current device BPM (40..240)
 *   out_ext_bpm     : if return value == 1, receives external SYNC IN locked BPM (40..240)
 * Returns 1 if external SYNC IN clock is actively locked, 0 otherwise. */
int  sync_io_step_ex(uint32_t now_us, int in_pin_high, int clock_running, float bpm, float* out_ext_bpm);

/* Read current logical GP8[12] output pin level (1 = 0V idle at jack, 0 = +5V active pulse at jack) */
int  sync_io_out_pin_level(void);

/* Hardware 4 kHz poll wrapper (reads GP8[13], writes GP8[12]) */
int  sync_io_poll_4khz(uint32_t now_us, int clock_running, float bpm, float* out_ext_bpm);

/* Diagnostics */
void sync_io_get_diag(uint32_t* rx_pulses, uint32_t* tx_pulses, int* ext_locked);

#ifdef __cplusplus
}
#endif
