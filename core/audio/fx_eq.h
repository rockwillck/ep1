#pragma once

#include <stdint.h>
#include "../hal/hal_types.h"
#include "dsp_math.h"

namespace elz {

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

class EqFxProcessor {
public:
    void init();
    void clear_tails();
    void process(const EqFxParams& p, float* buf_l, float* buf_r, uint32_t nframes);

    /* Compute approximate magnitude response in dB (-12..+12) at normalized freq x01 for View 7 EQ curve */
    static float eq_response_db(const EqFxParams& p, float norm_freq01);

private:
    /* Simple stereo 3-band crossover EQ state (clean, zero-blowup on C674x) */
    float lp_l_ = 0.0f, lp_r_ = 0.0f;
    float hp_l_ = 0.0f, hp_r_ = 0.0f;
    float cached_lo_db_ = -999.0f, cached_mid_db_ = -999.0f, cached_hi_db_ = -999.0f;
    float g_lo_ = 1.0f, g_mid_ = 1.0f, g_hi_ = 1.0f;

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
