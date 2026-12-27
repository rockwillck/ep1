#include "fx_eq.h"
#include <string.h>

namespace elz {

void EqFxProcessor::init() {
    clear_tails();
    cached_lo_db_ = cached_mid_db_ = cached_hi_db_ = -999.0f;
    g_lo_ = g_mid_ = g_hi_ = 1.0f;
}

void EqFxProcessor::clear_tails() {
    lp_l_ = lp_r_ = hp_l_ = hp_r_ = 0.0f;
    memset(dly_l_, 0, sizeof(dly_l_));
    memset(dly_r_, 0, sizeof(dly_r_));
    dly_wr_ = 0;
    memset(cb1_, 0, sizeof(cb1_));
    memset(cb2_, 0, sizeof(cb2_));
    memset(cb3_, 0, sizeof(cb3_));
    memset(cb4_, 0, sizeof(cb4_));
    memset(ap1_, 0, sizeof(ap1_));
    memset(ap2_, 0, sizeof(ap2_));
    ci1_ = ci2_ = ci3_ = ci4_ = ai1_ = ai2_ = 0;
    rv_lp1_ = rv_lp2_ = rv_lp3_ = rv_lp4_ = 0.0f;
}

static inline float db_to_lin(float db) {
    return powf(10.0f, db * 0.05f);
}

float EqFxProcessor::eq_response_db(const EqFxParams& p, float x01) {
    /* Smooth visual bell/shelf sum across log frequency axis 40 Hz .. 16 kHz */
    float low_w  = 1.0f / (1.0f + expf((x01 - 0.25f) * 14.0f));
    float high_w = 1.0f / (1.0f + expf((0.72f - x01) * 14.0f));
    float mid_c  = logf(dsp::clampf(p.eq_mid_hz, 250.0f, 4500.0f) / 40.0f) / logf(400.0f);
    float d = (x01 - mid_c) * 4.5f;
    float mid_w  = expf(-d * d);
    return p.eq_low_db * low_w + p.eq_mid_db * mid_w + p.eq_high_db * high_w;
}

void EqFxProcessor::process(const EqFxParams& p, float* buf_l, float* buf_r, uint32_t nframes) {
    /* Only call powf() when EQ dB actually changes — saves thousands of cycles per audio ISR! */
    if (p.eq_low_db != cached_lo_db_) {
        cached_lo_db_ = p.eq_low_db;
        g_lo_ = db_to_lin(dsp::clampf(p.eq_low_db, -12.0f, 12.0f));
    }
    if (p.eq_mid_db != cached_mid_db_) {
        cached_mid_db_ = p.eq_mid_db;
        g_mid_ = db_to_lin(dsp::clampf(p.eq_mid_db, -12.0f, 12.0f));
    }
    if (p.eq_high_db != cached_hi_db_) {
        cached_hi_db_ = p.eq_high_db;
        g_hi_ = db_to_lin(dsp::clampf(p.eq_high_db, -12.0f, 12.0f));
    }
    const float g_lo  = g_lo_;
    const float g_mid = g_mid_;
    const float g_hi  = g_hi_;

    /* Crossover coeffs: Low ~260 Hz, High ~3200 Hz */
    const float a_lo = 0.034f;
    const float a_hi = 0.34f;

    uint32_t dly_samps = (uint32_t)(dsp::clampf(p.delay_time, 0.04f, 0.65f) * (float)SAMPLE_RATE);
    if (dly_samps >= DELAY_LEN - 1u) dly_samps = DELAY_LEN - 2u;
    const uint32_t dly_samps_r = (dly_samps * 3u) >> 2;
    const float dly_fb  = dsp::clampf(p.delay_fb, 0.0f, 0.86f);
    const float dly_mix = dsp::clampf(p.delay_mix, 0.0f, 0.9f);

    const float rv_mix  = dsp::clampf(p.reverb_mix, 0.0f, 0.85f);
    const float rv_fb   = 0.68f + dsp::clampf(p.reverb_size, 0.0f, 1.0f) * 0.24f;
    const float sat_drv = 1.0f + dsp::clampf(p.tape_sat, 0.0f, 1.0f) * 3.2f;
    const float inv_sat_norm = 1.0f / (0.65f + 0.35f * sat_drv);
    const bool  use_sat = (p.tape_sat > 0.01f);

    for (uint32_t i = 0; i < nframes; i++) {
        float xl = buf_l[i];
        float xr = buf_r[i];

        /* 1. 3-Band Musical Crossover EQ (denormal-safe) */
        lp_l_ = dsp::flush_denormal(lp_l_ + a_lo * (xl - lp_l_));
        lp_r_ = dsp::flush_denormal(lp_r_ + a_lo * (xr - lp_r_));
        hp_l_ = dsp::flush_denormal(hp_l_ + a_hi * (xl - hp_l_));
        hp_r_ = dsp::flush_denormal(hp_r_ + a_hi * (xr - hp_r_));

        float lo_l = lp_l_, hi_l = xl - hp_l_, mid_l = hp_l_ - lp_l_;
        float lo_r = lp_r_, hi_r = xr - hp_r_, mid_r = hp_r_ - lp_r_;

        xl = lo_l * g_lo + mid_l * g_mid + hi_l * g_hi;
        xr = lo_r * g_lo + mid_r * g_mid + hi_r * g_hi;

        /* 2. Warm Tape Saturation */
        if (use_sat) {
            xl = dsp::fast_tanh(xl * sat_drv) * inv_sat_norm;
            xr = dsp::fast_tanh(xr * sat_drv) * inv_sat_norm;
        }

        /* 3. Stereo Ping-Pong-ish Delay (bitmask wrap = 0 integer divisions!) */
        uint32_t rd_l = (dly_wr_ - dly_samps) & DELAY_MASK;
        uint32_t rd_r = (dly_wr_ - dly_samps_r) & DELAY_MASK;
        float dl = (float)dly_l_[rd_l] * (1.0f / 32768.0f);
        float dr = (float)dly_r_[rd_r] * (1.0f / 32768.0f);

        float wl = dsp::clampf(xl + dr * dly_fb, -0.98f, 0.98f);
        float wr = dsp::clampf(xr + dl * dly_fb, -0.98f, 0.98f);
        dly_l_[dly_wr_] = (int16_t)(wl * 32760.0f);
        dly_r_[dly_wr_] = (int16_t)(wr * 32760.0f);
        dly_wr_ = (dly_wr_ + 1u) & DELAY_MASK;

        xl += dl * dly_mix;
        xr += dr * dly_mix;

        /* 4. Lightweight Lush Stereo Reverb (denormal-safe) */
        if (rv_mix > 0.005f) {
            float mono = 0.5f * (xl + xr);
            float c1 = cb1_[ci1_]; rv_lp1_ = dsp::flush_denormal(rv_lp1_ + 0.38f * (c1 - rv_lp1_)); cb1_[ci1_] = dsp::flush_denormal(mono + rv_lp1_ * rv_fb);
            float c2 = cb2_[ci2_]; rv_lp2_ = dsp::flush_denormal(rv_lp2_ + 0.38f * (c2 - rv_lp2_)); cb2_[ci2_] = dsp::flush_denormal(mono + rv_lp2_ * rv_fb);
            float c3 = cb3_[ci3_]; rv_lp3_ = dsp::flush_denormal(rv_lp3_ + 0.38f * (c3 - rv_lp3_)); cb3_[ci3_] = dsp::flush_denormal(mono + rv_lp3_ * rv_fb);
            float c4 = cb4_[ci4_]; rv_lp4_ = dsp::flush_denormal(rv_lp4_ + 0.38f * (c4 - rv_lp4_)); cb4_[ci4_] = dsp::flush_denormal(mono + rv_lp4_ * rv_fb);
            if (++ci1_ >= C1) ci1_ = 0;
            if (++ci2_ >= C2) ci2_ = 0;
            if (++ci3_ >= C3) ci3_ = 0;
            if (++ci4_ >= C4) ci4_ = 0;

            float s_l = (c1 + c3) * 0.35f;
            float s_r = (c2 + c4) * 0.35f;

            float a1 = ap1_[ai1_]; float o1 = -0.5f * s_l + a1; ap1_[ai1_] = dsp::flush_denormal(s_l + 0.5f * o1);
            float a2 = ap2_[ai2_]; float o2 = -0.5f * s_r + a2; ap2_[ai2_] = dsp::flush_denormal(s_r + 0.5f * o2);
            if (++ai1_ >= A1) ai1_ = 0;
            if (++ai2_ >= A2) ai2_ = 0;

            xl += o1 * rv_mix;
            xr += o2 * rv_mix;
        }

        buf_l[i] = xl;
        buf_r[i] = xr;
    }
}

} // namespace elz
