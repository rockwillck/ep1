#include "synth_engine.h"
#include <string.h>

namespace elz {

void InstrumentPatch::init_default() {
    engine = ENGINE_SYNTH;

    /* Layer A: Warm Analog Saw */
    layers[0].shape    = WAVE_SAW;
    layers[0].level    = 0.72f;
    layers[0].octave   = 0;
    layers[0].semi     = 0;
    layers[0].detune   = -7.0f;
    layers[0].pw_morph = 0.50f;

    /* Layer B: Detuned Soft Triangle/Square */
    layers[1].shape    = WAVE_SQUARE;
    layers[1].level    = 0.42f;
    layers[1].octave   = 0;
    layers[1].semi     = 0;
    layers[1].detune   = +8.0f;
    layers[1].pw_morph = 0.38f;

    /* Layer C: Warm Sub Sine (-1 oct) */
    layers[2].shape    = WAVE_SINE;
    layers[2].level    = 0.48f;
    layers[2].octave   = -1;
    layers[2].semi     = 0;
    layers[2].detune   = 0.0f;
    layers[2].pw_morph = 0.50f;

    drift = 0.22f;

    amp_env.attack  = 0.012f;
    amp_env.decay   = 0.30f;
    amp_env.sustain = 0.68f;
    amp_env.release = 0.35f;

    mod_env.attack  = 0.008f;
    mod_env.decay   = 0.28f;
    mod_env.sustain = 0.15f;
    mod_env.release = 0.25f;
    mod_env_target  = MOD_CUTOFF;
    mod_env_depth   = 0.30f;

    lfo.shape  = LFO_SINE;
    lfo.target = MOD_CUTOFF;
    lfo.rate   = 2.4f;
    lfo.depth  = 0.08f;

    filter.mode     = FILT_LP;
    filter.cutoff   = 0.68f;
    filter.res      = 0.24f;
    filter.drive    = 0.18f;
    filter.keytrack = 0.35f;

    string_p.mode_bow   = 0.0f;
    string_p.damping    = 0.32f;
    string_p.body       = 0.55f;
    string_p.brightness = 0.72f;

    sampler_p.start01   = 0.0f;
    sampler_p.end01     = 1.0f;
    sampler_p.tune_semi = 0.0f;
    sampler_p.loop      = false;
    sampler_p.reverse   = false;
    sampler_p.warp      = false;
    sampler_p.recording = false;
    sampler_p.selected_slice = 0;

    /* Equal 16-slice defaults across lower keys + melodic spread */
    for (int k = 0; k < NUM_KEYS; k++) {
        int s = k % 16;
        sampler_p.slice_start[k] = (float)s / 16.0f;
        sampler_p.slice_end[k]   = (float)(s + 1) / 16.0f;
        sampler_p.slice_pitch[k] = 0.0f;
        sampler_p.slice_gain[k]  = 0.85f;
    }

    master_gain = 0.78f;
}

void SampleBuffer::attach(int16_t* buf, uint32_t cap) {
    data = buf;
    capacity = cap;
    length = 0;
    rec_pos = 0;
    is_recording = false;
    memset(peaks, 0, sizeof(peaks));
}

/* Built-in crisp synthetic drum kit / groove sample so Sampler & Drum Slicer work immediately out of the box! */
void SampleBuffer::generate_demo_drum_loop() {
    if (!data || capacity < 48000u * 4u) return;
    const uint32_t total = 48000u * 4u; /* 4 seconds = 16 clean 0.25s slices */
    const uint32_t slice_len = total / 16u;
    dsp::Rng r;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t sl = i / slice_len;
        uint32_t t = i % slice_len;
        float tf = (float)t * dsp::INV_SR;
        float out = 0.0f;

        if (sl % 4 == 0) {
            /* Punchy analog kick */
            float freq = 46.0f + 140.0f * expf(-tf * 36.0f);
            float ph = freq * tf;
            float env = expf(-tf * 11.0f);
            out = dsp::fast_tanh(dsp::fast_sin01(ph) * 2.1f) * env * 0.90f;
        } else if (sl % 4 == 2) {
            /* Crisp snare (tone + filtered noise) */
            float body = dsp::fast_sin01(185.0f * tf) * expf(-tf * 24.0f);
            float snap = r.next_bipolar() * expf(-tf * 18.0f);
            out = (body * 0.55f + snap * 0.65f) * 0.85f;
        } else if (sl % 2 == 1) {
            /* Closed/Open hi-hat */
            float decay = (sl == 7 || sl == 15) ? 14.0f : 42.0f;
            float n = r.next_bipolar();
            float metal = dsp::fast_sin01(4120.0f * tf) * 0.3f + dsp::fast_sin01(6340.0f * tf) * 0.25f;
            out = (n * 0.6f + metal * 0.4f) * expf(-tf * decay) * 0.65f;
        }
        /* Slice 12..15: warm melodic chord stabs for sampling fun! */
        if (sl >= 12) {
            static const float CHORD_HZ[4] = {261.63f, 329.63f, 392.00f, 493.88f};
            float f0 = CHORD_HZ[sl - 12];
            float env = expf(-tf * 6.5f);
            out = (dsp::fast_sin01(f0 * tf) * 0.5f +
                   dsp::fast_sin01(f0 * 1.5f * tf) * 0.3f +
                   dsp::fast_sin01(f0 * 2.0f * tf) * 0.15f) * env * 0.80f;
        }
        float c = dsp::clampf(out, -0.98f, 0.98f);
        data[i] = (int16_t)(c * 32760.0f);
    }
    length = total;
    builtin_kit_id = 0u;
    rebuild_peaks();
}

/* Iconic 1980s LinnDrum / TR-707 Synthwave Kit (Blinding Lights style) with baked-in Gated-Reverb Snare!
 * 16 crisp 0.25s slices (C3..D#4, and GM C2..B2):
 *   0(C3):Linn Kick, 1(C#3):Rimshot, 2(D3):Gated Snare, 3(D#3):80s Clap, 4(E3):Dry Snare,
 *   5(F3):Low Tom, 6(F#3):Closed Hat, 7(G3):Mid Tom, 8(G#3):Accent Hat, 9(A3):High Tom,
 *   10(A#3):Open Hat, 11(B3):Cowbell, 12(C4):Crash, 13(C#4):Sub Kick, 14(D4):Rev Snare, 15(D#4):F-Min Stab */
void SampleBuffer::generate_80s_linn_kit() {
    if (!data || capacity < 48000u * 4u) return;
    const uint32_t total = 48000u * 4u;
    const uint32_t slice_len = total / 16u; /* 12,000 samples = 0.250s per slice */
    dsp::Rng r;

    for (uint32_t sl = 0; sl < 16u; sl++) {
        float ph0 = 0.0f, ph1 = 0.0f, ph2 = 0.0f, ph3 = 0.0f, ph4 = 0.0f, ph5 = 0.0f;
        float prev_n = 0.0f;
        float lp_n   = 0.0f;
        float lp2_n  = 0.0f;

        for (uint32_t t = 0; t < slice_len; t++) {
            const float tf = (float)t * dsp::INV_SR;
            const float wn = r.next_bipolar();
            const float hp_n = wn - prev_n;
            prev_n = wn;
            lp_n  += 0.36f * (hp_n - lp_n);   /* Bright airy snare/plate band */
            lp2_n += 0.18f * (wn   - lp2_n);  /* Warm woody low-mid noise */

            float out = 0.0f;

            switch (sl) {
                case 0: {
                    /* C3: Punchy LinnDrum mid-thump kick (tight for 171 BPM!) */
                    float hz = 52.0f + 135.0f * expf(-tf * 46.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 175.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float body  = dsp::fast_sin01(ph0) * expf(-tf * 14.5f);
                    float punch = dsp::fast_sin01(ph1) * expf(-tf * 65.0f) * 0.38f;
                    float click = (hp_n * 0.5f + wn * 0.5f) * expf(-tf * 240.0f) * 0.45f;
                    out = dsp::fast_tanh((body + punch + click) * 1.95f) * 0.94f;
                    break;
                }
                case 1: {
                    /* C#3: Crisp 80s LinnDrum sidestick / rimshot */
                    ph0 += 435.0f  * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 1720.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float wood = (dsp::fast_sin01(ph0) * 0.55f + dsp::fast_sin01(ph1) * 0.45f) * expf(-tf * 72.0f);
                    float tick = lp_n * expf(-tf * 180.0f) * 0.60f;
                    out = dsp::fast_tanh((wood + tick) * 1.6f) * 0.88f;
                    break;
                }
                case 2: {
                    /* D3: Iconic Blinding Lights 80s GATED-REVERB SNARE! */
                    float hz = 172.0f + 78.0f * expf(-tf * 65.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 348.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    ph2 += 910.0f * dsp::INV_SR; if (ph2 >= 1.0f) ph2 -= 1.0f;
                    ph3 += 1460.0f * dsp::INV_SR; if (ph3 >= 1.0f) ph3 -= 1.0f;

                    float body  = (dsp::fast_sin01(ph0) * 0.72f + dsp::fast_sin01(ph1) * 0.28f) * expf(-tf * 26.0f);
                    float crack = (wn * 0.6f + hp_n * 0.4f) * expf(-tf * 110.0f) * 0.85f;
                    float wires = lp_n * expf(-tf * 19.0f) * 0.60f;

                    /* Nonlinear 80s AMS/Plate Gated Reverb: dense bright burst held 12..155 ms, SLAMMED SHUT 155..186 ms! */
                    float gate = 0.0f;
                    if (tf < 0.012f) {
                        gate = tf * (1.0f / 0.012f);
                    } else if (tf < 0.155f) {
                        gate = 1.0f - (tf - 0.012f) * 1.15f;
                    } else if (tf < 0.186f) {
                        float u = (tf - 0.155f) * (1.0f / 0.031f);
                        float inv = 1.0f - u;
                        gate = 0.835f * inv * inv * inv;
                    }
                    float er = 0.0f;
                    static const float ER_MS[5] = {0.006f, 0.013f, 0.021f, 0.031f, 0.043f};
                    for (int e = 0; e < 5; e++) {
                        float dt = tf - ER_MS[e];
                        if (dt >= 0.0f && dt < 0.010f) er += expf(-dt * 260.0f) * 0.22f;
                    }
                    float plate_tex = lp_n * 0.78f + lp2_n * 0.34f +
                                      (dsp::fast_sin01(ph2) * 0.08f + dsp::fast_sin01(ph3) * 0.06f) * wn;
                    float gated_rev = plate_tex * (0.64f + er) * gate;

                    out = dsp::fast_tanh((body * 0.85f + crack + wires * 0.55f + gated_rev * 0.92f) * 1.38f) * 0.95f;
                    break;
                }
                case 3: {
                    /* D#3: Classic 80s staggered 4-flam Linn/TR handclap + tight gated splash */
                    float env = 0.0f;
                    static const float FLAM[4] = {0.0f, 0.010f, 0.020f, 0.031f};
                    for (int f = 0; f < 4; f++) {
                        float dt = tf - FLAM[f];
                        if (dt >= 0.0f) {
                            env += expf(-dt * (f < 3 ? 165.0f : 22.0f)) * (f < 3 ? 0.65f : 0.95f);
                        }
                    }
                    float gate = (tf < 0.145f) ? 1.0f : ((tf < 0.175f) ? (1.0f - (tf - 0.145f) * 33.3f) : 0.0f);
                    if (gate < 0.0f) gate = 0.0f;
                    out = dsp::fast_tanh((lp_n * 0.85f + lp2_n * 0.25f) * env * gate * 1.45f) * 0.88f;
                    break;
                }
                case 4: {
                    /* E3: Tight dry LinnDrum snare (ghost notes / crisp fills) */
                    float hz = 185.0f + 70.0f * expf(-tf * 75.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    float body = dsp::fast_sin01(ph0) * expf(-tf * 30.0f);
                    float wire = lp_n * expf(-tf * 26.0f);
                    out = dsp::fast_tanh((body * 0.70f + wire * 0.80f) * 1.45f) * 0.90f;
                    break;
                }
                case 5:
                case 7:
                case 9: {
                    /* F3 / G3 / A3: 80s Simmons/Linn Gated Low, Mid, High Toms */
                    float f_end = (sl == 5) ? 68.0f : ((sl == 7) ? 98.0f : 142.0f);
                    float f_add = (sl == 5) ? 72.0f : ((sl == 7) ? 96.0f : 128.0f);
                    float hz = f_end + f_add * expf(-tf * 32.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    float body = dsp::fast_sin01(ph0) * expf(-tf * 10.5f);
                    float slap = lp_n * expf(-tf * 140.0f) * 0.45f;
                    float gate = (tf < 0.175f) ? 1.0f : ((tf < 0.215f) ? (1.0f - (tf - 0.175f) * 25.0f) : 0.0f);
                    if (gate < 0.0f) gate = 0.0f;
                    float room = lp2_n * 0.28f * gate * (tf > 0.008f ? 1.0f : tf * 125.0f);
                    out = dsp::fast_tanh((body * 0.90f + slap + room) * 1.45f) * 0.90f;
                    break;
                }
                case 6:
                case 8:
                case 10: {
                    /* F#3 (Closed), G#3 (Accent), A#3 (Open): Crisp 6-osc Metallic LinnDrum Hi-Hats! */
                    static const float HAT_HZ[6] = {3140.0f, 4390.0f, 5210.0f, 6480.0f, 7830.0f, 9620.0f};
                    ph0 += HAT_HZ[0] * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += HAT_HZ[1] * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    ph2 += HAT_HZ[2] * dsp::INV_SR; if (ph2 >= 1.0f) ph2 -= 1.0f;
                    ph3 += HAT_HZ[3] * dsp::INV_SR; if (ph3 >= 1.0f) ph3 -= 1.0f;
                    ph4 += HAT_HZ[4] * dsp::INV_SR; if (ph4 >= 1.0f) ph4 -= 1.0f;
                    ph5 += HAT_HZ[5] * dsp::INV_SR; if (ph5 >= 1.0f) ph5 -= 1.0f;
                    float m = ((ph0 < 0.5f ? 1.0f : -1.0f) + (ph1 < 0.5f ? 1.0f : -1.0f) +
                               (ph2 < 0.5f ? 1.0f : -1.0f) + (ph3 < 0.5f ? 1.0f : -1.0f) +
                               (ph4 < 0.5f ? 1.0f : -1.0f) + (ph5 < 0.5f ? 1.0f : -1.0f)) * (1.0f / 6.0f);
                    float dec = (sl == 6) ? 62.0f : ((sl == 8) ? 32.0f : 11.5f);
                    float amp = (sl == 6) ? 0.72f : ((sl == 8) ? 0.80f : 0.78f);
                    float sizzle = hp_n * 0.58f + m * 0.42f;
                    out = sizzle * expf(-tf * dec) * amp;
                    break;
                }
                case 11: {
                    /* B3: Classic 80s Analog Cowbell (545 Hz + 815 Hz clipped metallic pair) */
                    ph0 += 545.0f * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 815.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float sq = ((ph0 < 0.5f ? 1.0f : -1.0f) + (ph1 < 0.5f ? 1.0f : -1.0f)) * 0.5f;
                    float env = expf(-tf * 17.0f) * 0.75f + expf(-tf * 85.0f) * 0.45f;
                    out = dsp::fast_tanh(sq * 1.4f) * env * 0.62f;
                    break;
                }
                case 12: {
                    /* C4: Bright 80s Crash Cymbal burst */
                    ph0 += 2760.0f * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 4110.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    ph2 += 6230.0f * dsp::INV_SR; if (ph2 >= 1.0f) ph2 -= 1.0f;
                    ph3 += 8490.0f * dsp::INV_SR; if (ph3 >= 1.0f) ph3 -= 1.0f;
                    float m = (dsp::fast_sin01(ph0) + dsp::fast_sin01(ph1) +
                               dsp::fast_sin01(ph2) + dsp::fast_sin01(ph3)) * 0.25f;
                    out = (hp_n * 0.55f + m * 0.45f) * expf(-tf * 6.5f) * 0.78f;
                    break;
                }
                case 13: {
                    /* C#4: Deep Synthwave 808 Sub-Kick */
                    float hz = 43.0f + 95.0f * expf(-tf * 32.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    out = dsp::fast_tanh(dsp::fast_sin01(ph0) * 1.8f) * expf(-tf * 8.5f) * 0.94f;
                    break;
                }
                case 14: {
                    /* D4: Reverse Gated Snare Swell (0..225 ms riser into hard slam!) */
                    float u = tf * (1.0f / 0.225f);
                    float env = (u < 1.0f) ? (u * u * u) : 0.0f;
                    out = dsp::fast_tanh((lp_n * 0.75f + lp2_n * 0.35f) * env * 1.6f) * 0.88f;
                    break;
                }
                case 15: {
                    /* D#4: Punchy F-Minor 80s Juno Brass Stab (F3 + Ab3 + C4 + F4) */
                    static const float FM_HZ[4] = {174.61f, 207.65f, 261.63f, 349.23f};
                    ph0 += FM_HZ[0] * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += FM_HZ[1] * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    ph2 += FM_HZ[2] * dsp::INV_SR; if (ph2 >= 1.0f) ph2 -= 1.0f;
                    ph3 += FM_HZ[3] * dsp::INV_SR; if (ph3 >= 1.0f) ph3 -= 1.0f;
                    float saw = ((2.0f * ph0 - 1.0f) + (2.0f * ph1 - 1.0f) +
                                 (2.0f * ph2 - 1.0f) + (2.0f * ph3 - 1.0f)) * 0.25f;
                    float atk = (tf < 0.004f) ? (tf * 250.0f) : 1.0f;
                    out = dsp::fast_tanh(saw * 1.6f) * atk * expf(-tf * 8.0f) * 0.85f;
                    break;
                }
                default: break;
            }

            /* Smooth 4 ms anti-click tail fade at end of each 0.25s slice */
            if (t > slice_len - 192u) {
                out *= (float)(slice_len - t) * (1.0f / 192.0f);
            }
            float c = dsp::clampf(out, -0.98f, 0.98f);
            data[sl * slice_len + t] = (int16_t)(c * 32760.0f);
        }
    }
    length = total;
    builtin_kit_id = 1u;
    rebuild_peaks();
}

void SampleBuffer::rebuild_peaks() {
    memset(peaks, 0, sizeof(peaks));
    if (!data || length == 0) return;
    uint32_t stride = length / 120u;
    if (stride < 1u) stride = 1u;
    for (int b = 0; b < 120; b++) {
        uint32_t s0 = (uint32_t)b * stride;
        uint32_t s1 = s0 + stride;
        if (s1 > length) s1 = length;
        int32_t mx = 0;
        for (uint32_t i = s0; i < s1; i += 4u) {
            int32_t a = data[i];
            if (a < 0) a = -a;
            if (a > mx) mx = a;
        }
        peaks[b] = (float)mx / 32768.0f;
    }
}

void SampleBuffer::normalize_recorded() {
    if (!data || length < 64u) return;
    int32_t mx = 0;
    for (uint32_t i = 0; i < length; i++) {
        int32_t a = data[i];
        if (a < 0) a = -a;
        if (a > mx) mx = a;
    }
    if (mx > 40 && mx < 26000) {
        float g = 28000.0f / (float)mx;
        if (g > 24.0f) g = 24.0f;
        for (uint32_t i = 0; i < length; i++) {
            float v = (float)data[i] * g;
            if (v > 32700.0f) v = 32700.0f;
            if (v < -32700.0f) v = -32700.0f;
            data[i] = (int16_t)v;
        }
    }
    builtin_kit_id = 255u;
    rebuild_peaks();
}

float SoundEngine::norm_to_cutoff_hz(float norm01) {
    float n = dsp::clampf(norm01, 0.0f, 1.0f);
    return 40.0f * powf(400.0f, n); /* 40 Hz .. 16,000 Hz logarithmic */
}

/* Precomputed block envelope coefficients (zero division inside 64-sample inner loop!) */
static inline void calc_env_rates(const AdsrParams& p, float& atk_inc, float& dec_k, float& rel_k) {
    atk_inc = 1.0f / (dsp::clampf(p.attack,  0.003f, 3.0f) * (float)SAMPLE_RATE);
    dec_k   = 4.5f / (dsp::clampf(p.decay,   0.008f, 4.0f) * (float)SAMPLE_RATE);
    rel_k   = 4.5f / (dsp::clampf(p.release, 0.008f, 5.0f) * (float)SAMPLE_RATE);
}

float SoundEngine::eval_vel_gain(uint8_t vel, VelocityCurve c) {
    if (c == VEL_OFF) return 1.0f;
    float v = dsp::clampf((float)vel * (1.0f / 127.0f), 0.0f, 1.0f);
    switch (c) {
        case VEL_SOFT: {
            /* Smooth convex curve (zero sqrt/pow in ISR!): 1-(1-v)^2 = v*(2-v) -> easy loud! */
            float u = v * (2.0f - v);
            return 0.24f + 0.76f * u;
        }
        case VEL_LINEAR:
            return 0.12f + 0.88f * v;
        case VEL_HARD: {
            float u = v * v;
            return 0.08f + 0.92f * u;
        }
        case VEL_WIDE: {
            float u = v * v * v;
            return 0.04f + 0.96f * u;
        }
        default:
            return 1.0f;
    }
}

void SoundEngine::init(int16_t* sample_mem, uint32_t sample_cap) {
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        voices_[v].active = false;
        voices_[v].held = false;
        voices_[v].filt.reset();
        memset(voices_[v].ks_buf, 0, sizeof(voices_[v].ks_buf));
    }
    memset(scope_ring_, 0, sizeof(scope_ring_));
    sample_.attach(sample_mem, sample_cap);
    sample_.generate_demo_drum_loop();
}

void SoundEngine::note_on(uint8_t midi_note, uint8_t velocity) {
    /* Steal matching note, free voice, or oldest voice */
    int pick = -1;
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        if (voices_[v].active && voices_[v].note == midi_note) { pick = v; break; }
    }
    if (pick < 0) {
        for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
            if (!voices_[v].active) { pick = v; break; }
        }
    }
    if (pick < 0) {
        uint32_t oldest = 0xFFFFFFFFu;
        pick = 0;
        for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
            if (voices_[v].age < oldest) { oldest = voices_[v].age; pick = v; }
        }
    }

    Voice& vc = voices_[pick];
    bool was_active = vc.active;
    vc.active = true;
    vc.held   = true;
    vc.note   = midi_note;
    vc.vel    = (velocity == 0) ? 100 : velocity;
    vc.age    = ++voice_age_;
    vc.amp_env.trigger();
    vc.mod_env.trigger();
    /* Only hard-reset SVF state on silent/idle voices so voice-stealing never clicks! */
    if (!was_active) {
        vc.filt.reset();
    }
    vc.drift_phase = (float)(pick * 137 % 100) * 0.01f;

    /* Excite Karplus-Strong string waveguide with warm filtered pluck burst.
     * IMPORTANT: set ks_idx = period (NOT 0!) so rd = ks_idx - period starts at 0! */
    float hz = dsp::midi_to_hz((float)midi_note);
    int period = (int)((float)SAMPLE_RATE / dsp::clampf(hz, 50.0f, 3500.0f));
    if (period < 12) period = 12;
    if (period >= Voice::KS_LEN) period = Voice::KS_LEN - 1;
    float lp = 0.0f;
    for (int i = 0; i < period; i++) {
        float n = rng_.next_bipolar();
        lp += 0.50f * (n - lp);
        vc.ks_buf[i] = lp * 0.95f;
    }
    vc.ks_idx = period & (Voice::KS_LEN - 1);
    vc.ks_lp = 0.0f;
    vc.ks_body_lp = 0.0f;

    /* Reset sampler head (actual start/end latched during process based on engine) */
    vc.smp_pos      = -1.0;
    vc.smp_gphase   = 0.0;
    vc.smp_anchor_a = 0.0;
    vc.smp_anchor_b = 0.0;
}

void SoundEngine::note_off(uint8_t midi_note) {
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        if (voices_[v].active && voices_[v].held && voices_[v].note == midi_note) {
            voices_[v].held = false;
            voices_[v].amp_env.release();
            voices_[v].mod_env.release();
        }
    }
}

void SoundEngine::all_notes_off() {
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        voices_[v].held = false;
        voices_[v].amp_env.release();
        voices_[v].mod_env.release();
    }
}

int SoundEngine::active_voice_count() const {
    int c = 0;
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) if (voices_[v].active) c++;
    return c;
}

void SoundEngine::copy_scope(float out_pts[96]) const {
    /* Snapshot ring buffer & align to rising zero-crossing so oscilloscope never jumps/spikes */
    int wr = scope_wr_;
    float tmp[96];
    for (int i = 0; i < 96; i++) {
        tmp[i] = dsp::clampf(scope_ring_[(wr + i) % 96], -1.0f, 1.0f);
    }
    int trig = 0;
    for (int i = 1; i < 48; i++) {
        if (tmp[i - 1] <= 0.0f && tmp[i] > 0.0f) { trig = i; break; }
    }
    for (int i = 0; i < 96; i++) {
        out_pts[i] = tmp[(trig + i) % 96];
    }
}

void SoundEngine::copy_string_energy(float out_str[4]) const {
    for (int s = 0; s < 4; s++) out_str[s] = 0.0f;
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        const Voice& vc = voices_[v];
        if (!vc.active) continue;
        float ev = vc.amp_env.val;
        if (ev <= 0.005f) continue;
        /* Map pitch across 4 strings: high notes excite upper strings (0), low notes lower strings (3) */
        float norm = dsp::clampf(((float)vc.note - 48.0f) / 36.0f, 0.0f, 1.0f);
        float pos  = (1.0f - norm) * 3.0f;
        for (int s = 0; s < 4; s++) {
            float d = (float)s - pos;
            if (d < 0.0f) d = -d;
            float w = 1.0f - d * 0.78f;
            if (w > 0.0f) {
                float e = ev * w;
                if (e > out_str[s]) out_str[s] = e;
            }
        }
    }
}

void SoundEngine::get_latest_env_state(bool is_mod, uint8_t& out_stage, float& out_val) const {
    int best = -1;
    uint32_t newest = 0u;
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        if (voices_[v].active && voices_[v].age >= newest) {
            newest = voices_[v].age;
            best = v;
        }
    }
    if (best < 0) {
        out_stage = 0u;
        out_val = 0.0f;
        return;
    }
    const EnvState& es = is_mod ? voices_[best].mod_env : voices_[best].amp_env;
    out_stage = (uint8_t)es.stage;
    out_val   = es.val;
}

void SoundEngine::get_latest_note_info(uint8_t& out_note, float& out_env) const {
    int best = -1;
    uint32_t newest = 0u;
    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        if (voices_[v].active && voices_[v].age >= newest) {
            newest = voices_[v].age;
            best = v;
        }
    }
    if (best < 0) {
        out_note = 60u;
        out_env = 0.0f;
        return;
    }
    out_note = voices_[best].note;
    out_env  = voices_[best].amp_env.val;
}

static inline float poly_blep_fast(float t, float dt, float inv_dt) {
    if (t < dt) {
        t *= inv_dt;
        return t + t - t * t - 1.0f;
    } else if (t > 1.0f - dt) {
        t = (t - 1.0f) * inv_dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

static inline float eval_wave(WaveShape sh, float ph, float dt, float inv_dt, float pw, dsp::Rng& rng) {
    switch (sh) {
        case WAVE_SINE:
            return dsp::fast_sin01(ph);
        case WAVE_TRI: {
            return (ph < 0.5f) ? (4.0f * ph - 1.0f) : (3.0f - 4.0f * ph);
        }
        case WAVE_SAW: {
            float s = 2.0f * ph - 1.0f;
            s -= poly_blep_fast(ph, dt, inv_dt);
            return s;
        }
        case WAVE_SQUARE: {
            float w = dsp::clampf(pw, 0.08f, 0.92f);
            float sq = (ph < w) ? 1.0f : -1.0f;
            sq += poly_blep_fast(ph, dt, inv_dt);
            float ph2 = ph - w;
            if (ph2 < 0.0f) ph2 += 1.0f;
            sq -= poly_blep_fast(ph2, dt, inv_dt);
            return sq;
        }
        case WAVE_SUB: {
            return dsp::fast_sin01(ph * 0.5f) * 0.85f + dsp::fast_sin01(ph) * 0.15f;
        }
        case WAVE_NOISE:
            return rng.next_bipolar();
        default:
            return 0.0f;
    }
}

void SoundEngine::record_sample_block(const float* in_l, const float* in_r, uint32_t nframes) {
    if (!sample_.is_recording || !sample_.data || !in_l || !in_r) return;
    sample_.builtin_kit_id = 255u;
    for (uint32_t i = 0; i < nframes; i++) {
        if (sample_.rec_pos < sample_.capacity) {
            float mono = 0.5f * (in_l[i] + in_r[i]);
            sample_.data[sample_.rec_pos++] = (int16_t)(dsp::clampf(mono, -0.99f, 0.99f) * 32760.0f);
            sample_.length = sample_.rec_pos;
        } else {
            sample_.is_recording = false;
            break;
        }
    }
}

void SoundEngine::process(const InstrumentPatch& patch, const float* aux_in_l, const float* aux_in_r,
                          float* out_l, float* out_r, uint32_t nframes) {
    /* Optional live sample recording when external source pointers are passed */
    if (sample_.is_recording && aux_in_l && aux_in_r) {
        record_sample_block(aux_in_l, aux_in_r, nframes);
    }

    /* Update global LFO once per block for smooth musical modulation */
    lfo_phase_ += patch.lfo.rate * ((float)nframes * dsp::INV_SR);
    if (lfo_phase_ >= 1.0f) lfo_phase_ -= (float)((int)lfo_phase_);
    float lfo_raw = 0.0f;
    switch (patch.lfo.shape) {
        case LFO_SINE:   lfo_raw = dsp::fast_sin01(lfo_phase_); break;
        case LFO_TRI:    lfo_raw = (lfo_phase_ < 0.5f) ? (4.0f * lfo_phase_ - 1.0f) : (3.0f - 4.0f * lfo_phase_); break;
        case LFO_SAW:    lfo_raw = 2.0f * lfo_phase_ - 1.0f; break;
        case LFO_SQUARE: lfo_raw = (lfo_phase_ < 0.5f) ? 1.0f : -1.0f; break;
        default: break;
    }
    lfo_val_ = lfo_raw;
    const float lfo_mod = lfo_raw * patch.lfo.depth;

    for (uint32_t i = 0; i < nframes; i++) {
        out_l[i] = 0.0f;
        out_r[i] = 0.0f;
    }

    /* Precompute envelope rates ONCE per block (eliminates 1,024 float divisions per block!) */
    float amp_atk, amp_dec, amp_rel;
    float mod_atk, mod_dec, mod_rel;
    calc_env_rates(patch.amp_env, amp_atk, amp_dec, amp_rel);
    calc_env_rates(patch.mod_env, mod_atk, mod_dec, mod_rel);
    const float drive_gain = 1.0f + patch.filter.drive * 3.5f;
    const float inv_drive_norm = 1.0f / (0.65f + 0.35f * drive_gain);
    const bool  use_drive = (patch.filter.drive > 0.01f);

    float env_peak = 0.0f;

    for (int v = 0; v < SYNTH_MAX_VOICES; v++) {
        Voice& vc = voices_[v];
        if (!vc.active) continue;

        /* Latch sampler bounds on fresh trigger */
        const bool fresh_smp_trigger = (vc.smp_pos < 0.0);
        auto drum_slice_for_note = [](uint8_t midi_n) -> int {
            int k = (int)midi_n - 48;
            if (k < 0) {
                /* Map GM drum range (C2=36..B2=47) cleanly onto slices 0..11! */
                k = ((k % 12) + 12) % 12;
            } else if (k >= NUM_KEYS) {
                k = k % NUM_KEYS;
            }
            return k;
        };
        if (fresh_smp_trigger) {
            if (patch.engine == ENGINE_DRUM_SLICER) {
                int sl_k = drum_slice_for_note(vc.note);
                vc.smp_start = (uint32_t)(patch.sampler_p.slice_start[sl_k] * (float)sample_.length);
                vc.smp_end   = (uint32_t)(patch.sampler_p.slice_end[sl_k] * (float)sample_.length);
            } else {
                vc.smp_start = (uint32_t)(patch.sampler_p.start01 * (float)sample_.length);
                vc.smp_end   = (uint32_t)(patch.sampler_p.end01 * (float)sample_.length);
            }
            if (vc.smp_end <= vc.smp_start + 16u) vc.smp_end = sample_.length;
            vc.smp_pos = patch.sampler_p.reverse ? (double)(vc.smp_end - 2u) : (double)vc.smp_start;
        }

        const float vel_gain = eval_vel_gain(vc.vel, vel_curve_);

        /* Compute per-block modulated filter coefficients */
        float env_m_block = vc.mod_env.val * patch.mod_env_depth;
        float cut_norm = patch.filter.cutoff + ((float)vc.note - 60.0f) * (patch.filter.keytrack * 0.012f);
        float res_norm = patch.filter.res;
        float pitch_semi_mod = 0.0f;
        float shape_mod = 0.0f;
        float layer_b_mod = 0.0f;
        float pan = 0.0f;

        auto apply_mod = [&](ModTarget tgt, float amt) {
            switch (tgt) {
                case MOD_CUTOFF:    cut_norm += amt * 0.65f; break;
                case MOD_RESONANCE: res_norm += amt * 0.65f; break;
                case MOD_PITCH:     pitch_semi_mod += amt * 2.0f; break;
                case MOD_SHAPE:     shape_mod += amt * 0.40f; break;
                case MOD_LAYER_B:   layer_b_mod += amt * 0.60f; break;
                case MOD_PAN:       pan += amt * 0.85f; break;
                default: break;
            }
        };
        apply_mod(patch.mod_env_target, env_m_block);
        apply_mod(patch.lfo.target, lfo_mod);

        /* Analog drift slow pitch shimmer */
        vc.drift_phase += 0.37f * ((float)nframes * dsp::INV_SR);
        if (vc.drift_phase >= 1.0f) vc.drift_phase -= 1.0f;
        float drift_semi = dsp::fast_sin01(vc.drift_phase) * patch.drift * 0.14f;

        vc.filt.set_params_norm(cut_norm, dsp::clampf(res_norm, 0.0f, 0.96f));
        const float pan_c = dsp::clampf(pan, -0.9f, 0.9f);
        /* Clean polyphonic headroom (~0.30 per voice so 4-8 note chords stay clean & never clip speakers!) */
        const float voice_scale = vel_gain * patch.master_gain * 0.34f;
        const float pan_l = voice_scale * (1.0f - pan_c * 0.5f);
        const float pan_r = voice_scale * (1.0f + pan_c * 0.5f);

        /* Precompute per-layer frequency increments & reciprocals (zero div inside 64-sample loop!) */
        float layer_inc[SYNTH_NUM_LAYERS];
        float layer_inv_inc[SYNTH_NUM_LAYERS];
        float layer_lvl[SYNTH_NUM_LAYERS];
        if (patch.engine == ENGINE_SYNTH) {
            for (int l = 0; l < SYNTH_NUM_LAYERS; l++) {
                float semi = (float)vc.note + (float)(patch.layers[l].octave * 12 + patch.layers[l].semi)
                           + patch.layers[l].detune * 0.01f + pitch_semi_mod + drift_semi;
                float inc = dsp::midi_to_hz(semi) * dsp::INV_SR;
                if (inc < 0.0001f) inc = 0.0001f;
                layer_inc[l] = inc;
                layer_inv_inc[l] = 1.0f / inc;
                layer_lvl[l] = dsp::clampf(patch.layers[l].level + ((l == 1) ? layer_b_mod : 0.0f), 0.0f, 1.0f);
            }
        }

        /* String period & reciprocal */
        int ks_period = 100;
        float ks_inv_period = 0.01f;
        if (patch.engine == ENGINE_STRING) {
            float hz = dsp::midi_to_hz((float)vc.note + pitch_semi_mod + drift_semi);
            ks_period = (int)((float)SAMPLE_RATE / dsp::clampf(hz, 50.0f, 3500.0f));
            if (ks_period < 12) ks_period = 12;
            if (ks_period >= Voice::KS_LEN) ks_period = Voice::KS_LEN - 1;
            ks_inv_period = 1.0f / (float)ks_period;
        }

        /* Sampler playback increment (uses precomputed midi_to_hz LUT -> zero powf in ISR!) */
        double smp_inc = 1.0;
        float smp_gain = 1.0f;
        bool  use_warp = false;
        if (patch.engine == ENGINE_SAMPLER) {
            float semi = (float)vc.note + patch.sampler_p.tune_semi + pitch_semi_mod;
            smp_inc = (double)(dsp::midi_to_hz(semi) * (1.0f / 261.625565f));
            /* Constant-speed dual-grain OLA pitch shifter when WARP is ON and pitch != 1.0! */
            double diff = smp_inc - 1.0;
            if (diff < 0.0) diff = -diff;
            use_warp = patch.sampler_p.warp && (diff > 0.003);
        } else if (patch.engine == ENGINE_DRUM_SLICER) {
            int sl_k = drum_slice_for_note(vc.note);
            smp_inc = (double)(dsp::midi_to_hz(60.0f + patch.sampler_p.slice_pitch[sl_k] + pitch_semi_mod) * (1.0f / 261.625565f));
            smp_gain = patch.sampler_p.slice_gain[sl_k];
        }
        const double warp_dir   = patch.sampler_p.reverse ? -1.0 : 1.0;
        const double pitch_step = patch.sampler_p.reverse ? -smp_inc : smp_inc;
        if (patch.sampler_p.reverse) smp_inc = -smp_inc;

        static constexpr double WARP_GRAIN_LEN = 1920.0; /* 40 ms @ 48 kHz: warm bass + smooth chords */
        static constexpr double WARP_INV_GRAIN = 1.0 / WARP_GRAIN_LEN;
        const double smp_span = (vc.smp_end > vc.smp_start + 2u) ? (double)(vc.smp_end - vc.smp_start - 1u) : 1.0;
        const double inv_smp_span = 1.0 / smp_span;
        if (fresh_smp_trigger) {
            /* Start Grain A at peak (gph=0.5, wa=1.0) and Grain B at 0.0 so t=0..20ms plays
             * phase-coherently right from sample 0 (preserves full attack transient!). */
            vc.smp_gphase   = 0.5;
            vc.smp_anchor_a = vc.smp_pos - (0.5 * WARP_GRAIN_LEN) * pitch_step;
            vc.smp_anchor_b = vc.smp_pos;
        }

        const float damp_c = 0.15f + (1.0f - patch.string_p.damping) * 0.75f;
        const float ks_fb  = 0.9965f - patch.string_p.damping * 0.012f;
        const float ks_br  = 0.6f + 0.4f * patch.string_p.brightness;
        const float ks_bd  = patch.string_p.body * 0.7f;

        for (uint32_t i = 0; i < nframes; i++) {
            float aenv = vc.amp_env.step_fast(amp_atk, amp_dec, patch.amp_env.sustain, amp_rel);
            vc.mod_env.step_fast(mod_atk, mod_dec, patch.mod_env.sustain, mod_rel);
            if (vc.amp_env.stage == ENV_OFF) {
                vc.active = false;
                break;
            }
            if (aenv > env_peak) env_peak = aenv;

            float sig = 0.0f;
            if (patch.engine == ENGINE_SYNTH) {
                for (int l = 0; l < SYNTH_NUM_LAYERS; l++) {
                    if (layer_lvl[l] <= 0.001f) continue;
                    vc.phase[l] += layer_inc[l];
                    if (vc.phase[l] >= 1.0f) vc.phase[l] -= 1.0f;
                    float w = eval_wave(patch.layers[l].shape, vc.phase[l], layer_inc[l], layer_inv_inc[l],
                                        patch.layers[l].pw_morph + shape_mod, rng_);
                    sig += w * layer_lvl[l];
                }
                sig *= 0.48f;
            } else if (patch.engine == ENGINE_STRING) {
                int rd = (vc.ks_idx - ks_period) & (Voice::KS_LEN - 1);
                float delayed = vc.ks_buf[rd];
                if (vc.held && patch.string_p.mode_bow > 0.05f) {
                    float bow = (dsp::fast_sin01(vc.phase[0]) + rng_.next_bipolar() * 0.12f)
                              * patch.string_p.mode_bow * 0.06f;
                    vc.phase[0] += ks_inv_period;
                    if (vc.phase[0] >= 1.0f) vc.phase[0] -= 1.0f;
                    delayed = dsp::fast_tanh(delayed + bow);
                }
                vc.ks_lp = dsp::flush_denormal(vc.ks_lp + damp_c * (delayed - vc.ks_lp));
                vc.ks_buf[vc.ks_idx] = dsp::flush_denormal(vc.ks_lp * ks_fb);
                vc.ks_idx = (vc.ks_idx + 1) & (Voice::KS_LEN - 1);
                vc.ks_body_lp = dsp::flush_denormal(vc.ks_body_lp + 0.08f * (vc.ks_lp - vc.ks_body_lp));
                sig = (vc.ks_lp * ks_br + vc.ks_body_lp * ks_bd) * 1.45f;
            } else {
                if (sample_.data && sample_.length > 16u) {
                    if (vc.smp_pos >= (double)vc.smp_start && vc.smp_pos < (double)vc.smp_end - 1.0) {
                        if (use_warp) {
                            /* Constant-speed Dual-Grain Overlap-Add (Hann window sum = 1.000, zero tremolo!) */
                            double prev_ph = vc.smp_gphase;
                            double gph = prev_ph + WARP_INV_GRAIN;
                            if (gph >= 1.0) {
                                gph -= 1.0;
                                vc.smp_anchor_a = vc.smp_pos;
                            }
                            if (prev_ph < 0.5 && gph >= 0.5) {
                                vc.smp_anchor_b = vc.smp_pos;
                            }
                            vc.smp_gphase = gph;
                            double gph_b = (gph >= 0.5) ? (gph - 0.5) : (gph + 0.5);

                            auto read_grain = [&](double anchor, double ph_local) -> float {
                                double p = anchor + (ph_local * WARP_GRAIN_LEN) * pitch_step;
                                if (patch.sampler_p.loop && smp_span > 2.0) {
                                    double off = p - (double)vc.smp_start;
                                    if (off < 0.0 || off >= smp_span) {
                                        double wraps = (double)((int32_t)(off * inv_smp_span));
                                        off -= wraps * smp_span;
                                        if (off < 0.0) off += smp_span;
                                        if (off >= smp_span) off -= smp_span;
                                    }
                                    p = (double)vc.smp_start + off;
                                } else {
                                    if (p < (double)vc.smp_start || p >= (double)vc.smp_end - 1.0) return 0.0f;
                                }
                                uint32_t i0 = (uint32_t)p;
                                if (i0 + 1u >= vc.smp_end) return 0.0f;
                                float fr = (float)(p - (double)i0);
                                float s0 = (float)sample_.data[i0] * (1.0f / 32768.0f);
                                float s1 = (float)sample_.data[i0 + 1u] * (1.0f / 32768.0f);
                                return s0 + fr * (s1 - s0);
                            };

                            float sa = read_grain(vc.smp_anchor_a, gph);
                            float sb = read_grain(vc.smp_anchor_b, gph_b);
                            /* Exact Hann window: 0.5 - 0.5*cos(2*pi*gph) = 0.5 - 0.5*sin(2*pi*(gph+0.25)) */
                            float wa = 0.5f - 0.5f * dsp::fast_sin01((float)gph + 0.25f);
                            float wb = 1.0f - wa;
                            sig = (sa * wa + sb * wb) * smp_gain * 1.35f;
                            /* Advance timeline cursor at CONSTANT 1.0x real-time speed! */
                            vc.smp_pos += warp_dir;
                        } else {
                            uint32_t i0 = (uint32_t)vc.smp_pos;
                            if (i0 + 1u < sample_.capacity) {
                                float frac = (float)(vc.smp_pos - (double)i0);
                                float s0 = (float)sample_.data[i0] * (1.0f / 32768.0f);
                                float s1 = (float)sample_.data[i0 + 1u] * (1.0f / 32768.0f);
                                sig = (s0 + frac * (s1 - s0)) * smp_gain * 1.35f;
                            }
                            vc.smp_pos += smp_inc;
                        }
                    } else if (patch.sampler_p.loop && patch.engine == ENGINE_SAMPLER && vc.held) {
                        vc.smp_pos = patch.sampler_p.reverse ? (double)(vc.smp_end - 2u) : (double)vc.smp_start;
                        vc.smp_gphase   = 0.5;
                        vc.smp_anchor_a = vc.smp_pos - (0.5 * WARP_GRAIN_LEN) * pitch_step;
                        vc.smp_anchor_b = vc.smp_pos;
                    } else {
                        vc.active = false;
                        break;
                    }
                }
            }

            if (use_drive) {
                sig = dsp::fast_tanh(sig * drive_gain) * inv_drive_norm;
            }
            sig = vc.filt.process(sig, (int)patch.filter.mode);

            float vout = sig * aenv;
            out_l[i] += vout * pan_l;
            out_r[i] += vout * pan_r;
        }
    }

    last_env_ = env_peak;

    /* Capture soft-clipped downsampled oscilloscope waveform for View 1 */
    for (uint32_t i = 0; i < nframes; i += 4u) {
        scope_ring_[scope_wr_] = dsp::fast_tanh((out_l[i] + out_r[i]) * 0.9f);
        scope_wr_ = (scope_wr_ + 1) % 96;
    }
}

} // namespace elz
