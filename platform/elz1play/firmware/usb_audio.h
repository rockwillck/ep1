#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Bare-Metal TI TMS320C6748 USB0 (MUSBHDRC) Class-Compliant Composite Audio + MIDI Driver
 *   - Full-Speed UAC 1.0 Stereo Audio 2-In / 2-Out @ 48 kHz 16-bit (Self-Powered 0 mA -> iOS/Android/macOS/Win!)
 *   - USB-MIDI 1.0 Bidirectional In / Out (EP3 Bulk)
 *   - Lock-free 1024-frame stereo ring buffers decoupling 1.000 ms USB frames from 1.333 ms McASP0 blocks
 *   - Compiled with -O2 --disable_software_pipeline (-mu) -> 0 SPLOOP / 0 DINT!
 */

void usb_audio_init(void);
void usb_audio_detach(void);

/* Called from 48 kHz Audio ISR (elz_audio_callback):
 * Pop nframes of incoming phone/PC USB audio (returns 1 if actively streaming, 0 if silent/idle) */
int  usb_audio_rx_pop(float* out_l, float* out_r, uint32_t nframes);

/* Called from 48 kHz Audio ISR (elz_audio_callback):
 * Push nframes of ELZ_1 play stereo output toward phone/PC over USB-C */
void usb_audio_tx_push(const float* in_l, const float* in_r, uint32_t nframes);

/* USB-C MIDI In/Out (lock-free SPSC queues — call from main UI/1 kHz loop) */
int  usb_midi_pop(uint8_t out_msg[3]);
void usb_midi_send_msg(uint8_t status, uint8_t d1, uint8_t d2);
void usb_midi_send_note(uint8_t ch_0_15, uint8_t note, uint8_t vel, int is_on);

/* Live status for UI indicators & SETUP screen */
int  usb_audio_is_configured(void);
int  usb_audio_is_rx_streaming(void);
int  usb_audio_is_tx_streaming(void);
void usb_audio_get_diag(uint32_t* rx_pkts, uint32_t* tx_pkts, uint32_t* resets);
void usb_midi_get_diag(uint32_t* rx_msgs, uint32_t* tx_msgs);

/* C674x INT7 ISR (INTC Event 19 -> USB0_INT) */
#ifdef __TMS320C6X__
interrupt void usb0_isr(void);
#endif

#ifdef __cplusplus
}
#endif
