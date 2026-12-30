#pragma once

#include <stdint.h>
#include "../hal/hal_types.h"
#include "dsp_math.h"

namespace elz {

/* Keep EqFxParams byte-exact (40 bytes) for 100% v1/v2/v3 SD card compatibility! */
struct EqFxParams {
    /* 3-Band Visual EQ (dB: -12..+12) */
    float eq_low_db  = 0.0f;
    float eq_mid_db  = 0.0f;
    float eq_high_db = 0.0f;
    float eq_mid_hz  = 1100.0f;  /* 250..4500 Hz */

    /* FX Tab 1: Stereo Delay */
    float delay_mix  = 0.18f;    /* 0..1 */
    float delay_time = 0.32f;    /* seconds: 0.05..0.85 */
    float delay_fb   = 0.36f;    /* 0..0.88 */

    /* FX Tab 2: Space Reverb & Tape Saturation */
    float reverb_mix  = 0.22f;   /* 0..1 */
    float reverb_size = 0.58f;   /* 0..1 */
    float tape_sat    = 0.16f;   /* 0..1 warm cassette saturation */
};

/* FX Tab 3: Expanded Modulation & Character Effects Bus (stored in v4 SD tail!) */
enum ModFxType : uint8_t {
    MODFX_CHORUS = 0,  /* Juno-60 Style Dual-Voice Stereo BBD Chorus */
    MODFX_PHASER,      /* 4-Stage Small Stone Vintage Optical Phaser */
    MODFX_FLANGER,     /* Stereo Tape / Jet Resonant Flanger */
    MODFX_TREMOLO,     /* Vintage Stereo Amp Tremolo / Auto-Pan */
    MODFX_CRUSH,       /* Lo-Fi Sample-Rate & Bit-Depth Crusher */
    MODFX_DRIVE,       /* Asymmetric Warm Tube / Pedal Overdrive */
    MODFX_COUNT
};

struct ModFxParams {
    ModFxType type  = MODFX_CHORUS;
    uint8_t   pad[3] = {0u, 0u, 0u};
    float     rate  = 0.35f;     /* 0..1 (LFO rate for mod FX, SR/tone for Crush/Drive) */
    float     depth = 0.55f;     /* 0..1 (Mod depth / feedback / grit / drive gain) */
    float     mix   = 0.0f;      /* 0..1 (0.0 = transparent bypass by default!) */
};

class EqFxProcessor {
public:
    void init();
    void clear_tails();
    void process(const EqFxParams& p, const ModFxParams& mp,
                 float* buf_l, float* buf_r, uint32_t nframes);
    void process(const EqFxParams& p, float* buf_l, float* buf_r, uint32_t nframes) {
        ModFxParams off{};
        process(p, off, buf_l, buf_r, nframes);
    }

    float mod_lfo_phase() const { return mod_lfo_ph_; }

    /* Compute approximate magnitude response in dB (-12..+12) at normalized freq x01 for View 7 EQ curve */
    static float eq_response_db(const EqFxParams& p, float norm_freq01);

private:
    /* Simple stereo 3-band crossover EQ state (clean, zero-blowup on C674x) */
    float lp_l_ = 0.0f, lp_r_ = 0.0f;
    float hp_l_ = 0.0f, hp_r_ = 0.0f;
    float cached_lo_db_ = -999.0f, cached_mid_db_ = -999.0f, cached_hi_db_ = -999.0f;
    float g_lo_ = 1.0f, g_mid_ = 1.0f, g_hi_ = 1.0f;

    /* Expanded Modulation FX state (Chorus/Flanger delay ring, 4-stage Phaser allpass, Crush S&H) */
    static constexpr uint32_t MOD_LEN  = 2048u;
    static constexpr uint32_t MOD_MASK = MOD_LEN - 1u;
    float    mod_buf_l_[MOD_LEN];
    float    mod_buf_r_[MOD_LEN];
    uint32_t mod_wr_ = 0u;
    float    mod_lfo_ph_ = 0.0f;
    float    ph_ap_l_[4] = {0, 0, 0, 0};
    float    ph_ap_r_[4] = {0, 0, 0, 0};
    float    ph_fb_l_ = 0.0f, ph_fb_r_ = 0.0f;
    float    crush_acc_ = 0.0f;
    float    crush_hold_l_ = 0.0f, crush_hold_r_ = 0.0f;
    float    drv_lp_l_ = 0.0f, drv_lp_r_ = 0.0f;

    /* Stereo Delay line (power-of-two 32768 = 0.68 s @ 48 kHz -> zero integer division in ISR!) */
    static constexpr uint32_t DELAY_LEN = 32768u;
    static constexpr uint32_t DELAY_MASK = DELAY_LEN - 1u;
    int16_t dly_l_[DELAY_LEN];
    int16_t dly_r_[DELAY_LEN];
    uint32_t dly_wr_ = 0;

    /* 4-comb + 2-allpass lush lightweight Schroeder Reverb */
    static constexpr int C1 = 1559, C2 = 1747, C3 = 1979, C4 = 2213;
    static constexpr int A1 = 347,  A2 = 521;
    float cb1_[C1], cb2_[C2], cb3_[C3], cb4_[C4];
    float ap1_[A1], ap2_[A2];
    int ci1_ = 0, ci2_ = 0, ci3_ = 0, ci4_ = 0, ai1_ = 0, ai2_ = 0;
    float rv_lp1_ = 0.0f, rv_lp2_ = 0.0f, rv_lp3_ = 0.0f, rv_lp4_ = 0.0f;
};

} // namespace elz
