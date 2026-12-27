#pragma once

#include <stdint.h>
#include <math.h>
#include "../hal/hal_types.h"

namespace elz {
namespace dsp {

static constexpr float PI = 3.14159265358979323846f;
static constexpr float TWO_PI = 6.28318530717958647692f;
static constexpr float INV_SR = 1.0f / (float)SAMPLE_RATE;

/* NaN-safe clamp (if x is NaN, returns lo instead of propagating NaN!) */
static inline float clampf(float x, float lo, float hi) {
    if (!(x >= lo)) return lo;
    if (!(x <= hi)) return hi;
    return x;
}

static inline int clampi(int x, int lo, int hi) {
    return (x < lo) ? lo : ((x > hi) ? hi : x);
}

static inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

/* Ultra-fast division-free C1-smooth soft-clip saturation (warm tape curve, ~3 cycles on C674x!) */
static inline float fast_tanh(float x) {
    if (!(x >= -1.5f)) return -1.0f;
    if (!(x <=  1.5f)) return  1.0f;
    float u = x * 0.66666667f;
    return u * (1.5f - 0.5f * u * u);
}

/* 1-cycle denormal flush to zero (prevents C674x FPU tail-end stall & crackling!) */
static inline float flush_denormal(float x) {
    /* On IEEE-754 float32, any value with |x| < 1e-18f is dead silent (-360 dB) */
    return (x > -1e-18f && x < 1e-18f) ? 0.0f : x;
}

/* Global fast LUTs (initialized once at startup via init_tables()) */
extern float g_sin_lut[512];
extern float g_midi_hz[128];
extern float g_svf_g_lut[256]; /* precomputed tan(PI * cutoff_hz(n) / 48000) -> zero powf/tanf in ISR! */

void init_tables();

static inline float svf_g_from_norm(float norm01) {
    float n = clampf(norm01, 0.0f, 1.0f) * 255.0f;
    int i0 = (int)n;
    if (i0 >= 255) return g_svf_g_lut[255];
    float frac = n - (float)i0;
    return g_svf_g_lut[i0] + frac * (g_svf_g_lut[i0 + 1] - g_svf_g_lut[i0]);
}

static inline float fast_sin01(float phase01) {
    float p = phase01 - (float)((int)phase01);
    if (p < 0.0f) p += 1.0f;
    float f = p * 512.0f;
    int i0 = (int)f & 511;
    int i1 = (i0 + 1) & 511;
    float frac = f - (float)((int)f);
    return g_sin_lut[i0] + frac * (g_sin_lut[i1] - g_sin_lut[i0]);
}

static inline float midi_to_hz(float midi_note) {
    if (midi_note <= 0.0f) return g_midi_hz[0];
    if (midi_note >= 127.0f) return g_midi_hz[127];
    int i = (int)midi_note;
    float frac = midi_note - (float)i;
    return g_midi_hz[i] * (1.0f + frac * 0.059463094f);
}

/* Fast LCG PRNG for noise oscillator & analog drift */
struct Rng {
    uint32_t state = 0x12345678u;
    inline float next_bipolar() {
        state = state * 1664525u + 1013904223u;
        return ((float)(int32_t)state) * (1.0f / 2147483648.0f);
    }
};

/* Zero-Delay-Feedback State Variable Filter (Cytomic / Simper SVF: LP, HP, BP, Notch) */
struct SvfFilter {
    float ic1eq = 0.0f;
    float ic2eq = 0.0f;
    float g = 0.1f;
    float k = 1.0f;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;

    void reset() { ic1eq = 0.0f; ic2eq = 0.0f; }

    void set_params_norm(float cutoff_norm01, float resonance01) {
        float res = clampf(resonance01, 0.0f, 0.96f);
        float q = 0.55f + res * res * 10.5f;
        g = svf_g_from_norm(cutoff_norm01);
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    /* mode: 0=LP, 1=HP, 2=BP, 3=Notch */
    inline float process(float v0, int mode) {
        float v3 = v0 - ic2eq;
        float v1 = a1 * ic1eq + a2 * v3;
        float v2 = ic2eq + a2 * ic1eq + a3 * v3;
        ic1eq = flush_denormal(2.0f * v1 - ic1eq);
        ic2eq = flush_denormal(2.0f * v2 - ic2eq);
        switch (mode) {
            case 0: return v2;                  /* Low-Pass */
            case 1: return v0 - k * v1 - v2;    /* High-Pass */
            case 2: return v1;                  /* Band-Pass */
            default: return v0 - k * v1;        /* Notch */
        }
    }
};

/* PolyBLEP residual for anti-aliased Saw / Square oscillators */
static inline float poly_blep(float t, float dt) {
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    } else if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

} // namespace dsp
} // namespace elz
