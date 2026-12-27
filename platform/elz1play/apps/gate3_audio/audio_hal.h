#ifndef ELZ_AUDIO_HAL_H
#define ELZ_AUDIO_HAL_H

#include <stdint.h>

#define AUDIO_SAMPLE_RATE  48000u
#define AUDIO_BLOCK_FRAMES 64u   /* 64 stereo frames = 1.333 ms @ 48 kHz (exact stock) */

typedef void (*elz_audio_cb_t)(const int32_t *rx_interleaved,
                               int32_t *tx_interleaved,
                               uint32_t num_frames);

typedef struct {
    int      i2c_writes_ok;
    int      i2c_writes_err;
    uint8_t  reg3_readback;
    uint8_t  reg8_readback;
    uint32_t isr_blocks;
    uint32_t last_xstat;
    uint32_t last_rstat;
} audio_hal_status_t;

extern volatile audio_hal_status_t g_audio_status;

void audio_hal_debug_regs(uint32_t *gbl, uint32_t *xstat, uint32_t *ipr1, uint32_t *xcnt, uint32_t *bcnt);

/* Initializes Audio GPIOs, I2C0 + TLV320AIC3106 (48 kHz I2S master, all outputs + Aux In),
 * McASP0 (AXR13 TX / AXR14 RX), EDMA3 CC0 ping-pong (64 stereo frames in L1D SRAM),
 * C674x INTC INT5 (Event 8), enables global interrupts, and unmutes audio cleanly. */
int audio_hal_init(elz_audio_cb_t cb);

/* Mute/unmute audio hardware cleanly (call before power shutdown) */
void audio_hal_mute(int mute);

/* Program TLV320AIC3106 hardware ADC PGA gain (0..108 = 0.0..+54.0 dB in 0.5 dB steps)
 * and optional 2.5V MICBIAS (reg 25) for 3.5 mm microphones plugged into AUX IN!
 * Safe to call from main loop (never from ISR). */
void audio_hal_set_input_gain(uint8_t pga_half_db, uint8_t micbias_on);

/* Poll GP1[2] Headphone Jack Detect (stock 0xC288B5B8 -> 0xC28A2604): applies exact
 * 0.5 dB right-channel balance trim on Reg 64/71 when headphones plug/unplug. Returns 1 if HP pin HIGH. */
int audio_hal_poll_hp_detect(void);

#endif /* ELZ_AUDIO_HAL_H */
