#include "synth_engine.h"
#include "wavetable_bank.h"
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

void InstrumentPatch::init_wavetable_defaults() {
    init_default();
    engine          = ENGINE_WAVETABLE;
    memset(&wt_p, 0, sizeof(wt_p));
    wt_p.table_a    = 6u;    /* FORMANT2 (Waldorf) / VOWEL FORM (fallback) */
    wt_p.table_b    = 11u;   /* V 3 AA 55 (Waldorf) / CHOIR AA (fallback) */
    wt_p.octave     = 0;
    wt_p.pos_a      = 0.28f;
    wt_p.pos_b      = 0.35f;
    wt_p.blend      = 0.0f;
    wt_p.detune     = 0.32f;
    wt_p.sub_level  = 0.20f;
    wt_p.warp       = 0.0f;
    filter.cutoff   = 0.78f;
    filter.res      = 0.16f;
    filter.drive    = 0.12f;
    filter.keytrack = 0.40f;
    amp_env.attack  = 0.015f;
    amp_env.decay   = 0.35f;
    amp_env.sustain = 0.75f;
    amp_env.release = 0.40f;
    mod_env_target  = MOD_SHAPE;
    mod_env_depth   = 0.32f;
    lfo.target      = MOD_SHAPE;
    lfo.rate        = 0.85f;
    lfo.depth       = 0.12f;
    master_gain     = 0.82f;
}

void InstrumentPatch::init_multisample_defaults() {
    init_default();
    engine               = ENGINE_MULTISAMPLE;
    memset(&multi_p, 0, sizeof(multi_p));
    multi_p.inst_idx     = 0u;    /* 01 VINTAGE EP (3 velocity layers!) */
    multi_p.loop_mode    = 0u;    /* AUTO */
    multi_p.vel_xfade    = 1u;    /* Silky velocity crossfade ON by default */
    multi_p.octave       = 0;
    multi_p.vel_bias     = 0.0f;
    multi_p.start_offset = 0.0f;
    multi_p.tune_semi    = 0.0f;
    multi_p.drift_warmth = 0.24f;
    filter.cutoff        = 0.86f;
    filter.res           = 0.10f;
    filter.drive         = 0.10f;
    filter.keytrack      = 0.30f;
    amp_env.attack       = 0.004f;
    amp_env.decay        = 0.45f;
    amp_env.sustain      = 0.92f;
    amp_env.release      = 0.48f;
    mod_env_target       = MOD_CUTOFF;
    mod_env_depth        = 0.15f;
    lfo.target           = MOD_PAN;
    lfo.rate             = 2.6f;
    lfo.depth            = 0.18f;
    master_gain          = 0.86f;
}

void InstrumentPatch::init_macro_defaults() {
    init_default();
    engine            = ENGINE_MACRO;
    memset(&macro_p, 0, sizeof(macro_p));
    macro_p.machine   = MACRO_BRAIDS_CSW;
    macro_p.octave    = 0;
    macro_p.semi      = 0;
    macro_p.harmonics = 0.38f;
    macro_p.timbre    = 0.48f;
    macro_p.morph     = 0.34f;
    macro_p.aux_sub   = 0.24f;
    macro_p.spread    = 0.52f;
    macro_p.color     = 0.22f;
    filter.cutoff     = 0.76f;
    filter.res        = 0.18f;
    filter.drive      = 0.16f;
    filter.keytrack   = 0.42f;
    amp_env.attack    = 0.010f;
    amp_env.decay     = 0.36f;
    amp_env.sustain   = 0.78f;
    amp_env.release   = 0.42f;
    mod_env_target    = MOD_SHAPE;
    mod_env_depth     = 0.28f;
    lfo.target        = MOD_SHAPE;
    lfo.rate          = 1.1f;
    lfo.depth         = 0.12f;
    master_gain       = 0.82f;
}

void SampleBuffer::attach(int16_t* buf, uint32_t cap) {
    data = buf;
    capacity = cap;
    length = 0;
    rec_pos = 0;
    is_recording = false;
    memset(peaks, 0, sizeof(peaks));
}

/* Built-in crisp synthetic drum kit / groove sample so Sampler & Drum Slicer work immediately out of the box!
 * Zero division & zero expf() inside the 192,000-sample loop (~40x faster on boot!). */
void SampleBuffer::generate_demo_drum_loop() {
    if (!data || capacity < 48000u * 4u) return;
    const uint32_t total = 48000u * 4u; /* 4 seconds = 16 clean 0.25s slices */
    const uint32_t slice_len = total / 16u;
    dsp::Rng r;

    const float m_kfreq = expf(-36.0f * dsp::INV_SR);
    const float m_kenv  = expf(-11.0f * dsp::INV_SR);
    const float m_sbody = expf(-24.0f * dsp::INV_SR);
    const float m_ssnap = expf(-18.0f * dsp::INV_SR);
    const float m_hat_o = expf(-14.0f * dsp::INV_SR);
    const float m_hat_c = expf(-42.0f * dsp::INV_SR);
    const float m_chd   = expf(-6.5f  * dsp::INV_SR);
    static const float CHORD_HZ[4] = {261.63f, 329.63f, 392.00f, 493.88f};

    for (uint32_t sl = 0u; sl < 16u; sl++) {
        int16_t* dst = data + sl * slice_len;
        if (sl >= 12u) {
            /* Slice 12..15: warm melodic chord stabs for sampling fun! */
            float inc0 = CHORD_HZ[sl - 12u] * dsp::INV_SR;
            float inc1 = inc0 * 1.5f;
            float inc2 = inc0 * 2.0f;
            float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, env = 0.80f;
            for (uint32_t t = 0u; t < slice_len; t++) {
                float out = (dsp::fast_sin01(p0) * 0.5f +
                             dsp::fast_sin01(p1) * 0.3f +
                             dsp::fast_sin01(p2) * 0.15f) * env;
                dst[t] = (int16_t)(dsp::clampf(out, -0.98f, 0.98f) * 32760.0f);
                p0 += inc0; if (p0 >= 1.0f) p0 -= 1.0f;
                p1 += inc1; if (p1 >= 1.0f) p1 -= 1.0f;
                p2 += inc2; if (p2 >= 1.0f) p2 -= 1.0f;
                env *= m_chd;
            }
        } else if ((sl & 3u) == 0u) {
            /* Punchy analog kick */
            float ef = 140.0f, env = 0.90f, tf = 0.0f;
            for (uint32_t t = 0u; t < slice_len; t++) {
                float ph = (46.0f + ef) * tf;
                float out = dsp::fast_tanh(dsp::fast_sin01(ph) * 2.1f) * env;
                dst[t] = (int16_t)(dsp::clampf(out, -0.98f, 0.98f) * 32760.0f);
                tf += dsp::INV_SR;
                ef *= m_kfreq;
                env *= m_kenv;
            }
        } else if ((sl & 3u) == 2u) {
            /* Crisp snare (tone + filtered noise) */
            float inc = 185.0f * dsp::INV_SR;
            float ph = 0.0f, eb = 0.55f * 0.85f, es = 0.65f * 0.85f;
            for (uint32_t t = 0u; t < slice_len; t++) {
                float out = dsp::fast_sin01(ph) * eb + r.next_bipolar() * es;
                dst[t] = (int16_t)(dsp::clampf(out, -0.98f, 0.98f) * 32760.0f);
                ph += inc; if (ph >= 1.0f) ph -= 1.0f;
                eb *= m_sbody;
                es *= m_ssnap;
            }
        } else {
            /* Closed/Open hi-hat */
            float m_h = (sl == 7u || sl == 15u) ? m_hat_o : m_hat_c;
            float inc1 = 4120.0f * dsp::INV_SR, inc2 = 6340.0f * dsp::INV_SR;
            float p1 = 0.0f, p2 = 0.0f, env = 0.65f;
            for (uint32_t t = 0u; t < slice_len; t++) {
                float n = r.next_bipolar();
                float metal = dsp::fast_sin01(p1) * 0.3f + dsp::fast_sin01(p2) * 0.25f;
                float out = (n * 0.6f + metal * 0.4f) * env;
                dst[t] = (int16_t)(dsp::clampf(out, -0.98f, 0.98f) * 32760.0f);
                p1 += inc1; if (p1 >= 1.0f) p1 -= 1.0f;
                p2 += inc2; if (p2 >= 1.0f) p2 -= 1.0f;
                env *= m_h;
            }
        }
    }
    length = total;
    builtin_kit_id = 0u;
    rebuild_peaks();
}

/* Iconic 1980s LinnDrum / TR-707 Synthwave Kit (Blinding Lights style) with REAL Schroeder Gated-Reverb Snare,
 * SVF-sculpted punchy kick, crisp 8 kHz high-passed hats (zero chiptune metallic buzz!), & warm bandpass clap!
 * 16 crisp 0.25s slices (C3..D#4, and GM C2..B2):
 *   0(C3):Linn Kick, 1(C#3):Rimshot, 2(D3):Gated Snare, 3(D#3):80s Clap, 4(E3):Dry Snare,
 *   5(F3):Low Tom, 6(F#3):Closed Hat, 7(G3):Mid Tom, 8(G#3):Accent Hat, 9(A3):High Tom,
 *   10(A#3):Open Hat, 11(B3):Cowbell, 12(C4):Crash, 13(C#4):Sub Kick, 14(D4):Rev Snare, 15(D#4):F-Min Stab */
void SampleBuffer::generate_80s_linn_kit() {
    if (!data || capacity < 48000u * 4u) return;
    const uint32_t total = 48000u * 4u;
    const uint32_t slice_len = total / 16u; /* 12,000 samples = 0.250s per slice */
    dsp::Rng r;

    /* Static mini-Schroeder room comb buffers (in .far DDR2, zero stack!) for real 80s gated room ambience */
    static float rc1[389], rc2[521], rc3[677], rc4[829];

    for (uint32_t sl = 0; sl < 16u; sl++) {
        float ph0 = 0.0f, ph1 = 0.0f, ph2 = 0.0f, ph3 = 0.0f;
        dsp::SvfFilter svf_a, svf_b;
        svf_a.reset();
        svf_b.reset();

        if (sl == 0) {
            svf_a.set_params_norm(0.58f, 0.10f); /* Warm 1.3 kHz LP beater thump */
        } else if (sl == 1) {
            svf_a.set_params_norm(0.56f, 0.32f); /* Woody 1.2 kHz rimshot bandpass */
        } else if (sl == 2 || sl == 4 || sl == 14) {
            svf_a.set_params_norm(0.64f, 0.16f); /* Crisp 1.8 kHz snare-wire bandpass */
            svf_b.set_params_norm(0.76f, 0.08f); /* Airy 3.8 kHz top snare crack HP */
            memset(rc1, 0, sizeof(rc1)); memset(rc2, 0, sizeof(rc2));
            memset(rc3, 0, sizeof(rc3)); memset(rc4, 0, sizeof(rc4));
        } else if (sl == 3) {
            svf_a.set_params_norm(0.57f, 0.30f); /* Authentic 1.25 kHz 80s handclap bandpass */
            memset(rc1, 0, sizeof(rc1)); memset(rc2, 0, sizeof(rc2));
            memset(rc3, 0, sizeof(rc3)); memset(rc4, 0, sizeof(rc4));
        } else if (sl == 5 || sl == 7 || sl == 9) {
            svf_a.set_params_norm(0.52f, 0.14f); /* Warm tom slap LP */
            memset(rc1, 0, sizeof(rc1)); memset(rc2, 0, sizeof(rc2));
            memset(rc3, 0, sizeof(rc3)); memset(rc4, 0, sizeof(rc4));
        } else if (sl == 6 || sl == 8 || sl == 10) {
            svf_a.set_params_norm(0.89f, 0.10f); /* Silky 8.2 kHz HP -> zero papery mud or Atari beep! */
            svf_b.set_params_norm(0.96f, 0.05f); /* Gentle 12.8 kHz air ceiling LP */
        } else if (sl == 11) {
            svf_a.set_params_norm(0.54f, 0.36f); /* Classic 1.0 kHz warm cowbell bandpass */
        } else if (sl == 12) {
            svf_a.set_params_norm(0.84f, 0.12f); /* Shimmering 6.0 kHz crash cymbal HP */
        } else if (sl == 15) {
            svf_a.set_params_norm(0.62f, 0.18f); /* Warm 1.6 kHz Juno chord stab LP */
        }

        int i1 = 0, i2 = 0, i3 = 0, i4 = 0;
        float rlp1 = 0.0f, rlp2 = 0.0f, rlp3 = 0.0f, rlp4 = 0.0f;
        auto step_room = [&](float inp, float fb, float damp) -> float {
            float c1 = rc1[i1]; rlp1 += damp * (c1 - rlp1); rc1[i1] = inp + rlp1 * fb; if (++i1 >= 389) i1 = 0;
            float c2 = rc2[i2]; rlp2 += damp * (c2 - rlp2); rc2[i2] = inp + rlp2 * fb; if (++i2 >= 521) i2 = 0;
            float c3 = rc3[i3]; rlp3 += damp * (c3 - rlp3); rc3[i3] = inp + rlp3 * fb; if (++i3 >= 677) i3 = 0;
            float c4 = rc4[i4]; rlp4 += damp * (c4 - rlp4); rc4[i4] = inp + rlp4 * fb; if (++i4 >= 829) i4 = 0;
            return (c1 + c2 + c3 + c4) * 0.42f;
        };

        for (uint32_t t = 0; t < slice_len; t++) {
            const float tf = (float)t * dsp::INV_SR;
            const float wn = r.next_bipolar();
            float out = 0.0f;

            switch (sl) {
                case 0: {
                    /* C3: Fat Studio 80s LinnDrum / DMX Kick (deep 49 Hz sub chest + warm woody beater!) */
                    float hz = 49.0f + 98.0f * expf(-tf * 54.0f) + 45.0f * expf(-tf * 180.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    float sub    = dsp::fast_sin01(ph0) * expf(-tf * 11.2f);
                    float beater = svf_a.process(wn * expf(-tf * 260.0f), 0) * 1.45f;
                    float atk_env = (tf < 0.0012f) ? (tf * (1.0f / 0.0012f)) : 1.0f;
                    out = dsp::fast_tanh((sub * 1.15f + beater * 0.65f) * 1.55f) * atk_env * 0.96f;
                    break;
                }
                case 1: {
                    /* C#3: Warm Woody 80s LinnDrum Rimshot / Sidestick */
                    ph0 += 390.0f * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 1180.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float wood = (dsp::fast_sin01(ph0) * 0.55f + dsp::fast_sin01(ph1) * 0.45f) * expf(-tf * 68.0f);
                    float tick = svf_a.process(wn * expf(-tf * 160.0f), 2) * 1.2f;
                    out = dsp::fast_tanh((wood + tick) * 1.5f) * 0.86f;
                    break;
                }
                case 2: {
                    /* D3: REAL 80s Studio Gated-Reverb Snare (acoustic shell + bandpass wires + Schroeder room + hard gate!) */
                    float hz = 152.0f + 68.0f * expf(-tf * 58.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += (hz * 1.62f) * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;

                    float shell = (dsp::fast_sin01(ph0) * 0.78f + dsp::fast_sin01(ph1) * 0.22f) * expf(-tf * 21.0f);
                    float bp_w  = svf_a.process(wn, 2);
                    float hi_w  = svf_b.process(wn, 1);
                    float wires = (bp_w * 0.85f + hi_w * 0.24f) * expf(-tf * 16.5f);
                    float crack = (bp_w * 0.75f + hi_w * 0.35f) * expf(-tf * 120.0f) * 0.90f;
                    float dry   = shell * 0.95f + wires * 0.72f + crack;

                    /* Feed real snare impulse into warm 4-comb Schroeder room (damped warm so zero static hiss!) */
                    float room_raw = step_room(dry * 0.95f, 0.92f, 0.30f);
                    float gate = 1.0f;
                    if (tf > 0.142f) {
                        if (tf < 0.176f) {
                            float u = (tf - 0.142f) * (1.0f / 0.034f);
                            float inv = 1.0f - u;
                            gate = inv * inv * inv; /* Classic abrupt SSL/AMS 80s noise-gate chop on full snare bus! */
                        } else {
                            gate = 0.0f;
                        }
                    }
                    out = dsp::fast_tanh((dry * 0.88f + room_raw * 1.10f) * 1.38f) * gate * 0.95f;
                    break;
                }
                case 3: {
                    /* D#3: Authentic 80s LinnDrum / TR-707 Bandpass Handclap + Tight Room */
                    float env = 0.0f;
                    static const float FLAM[4] = {0.0f, 0.011f, 0.021f, 0.032f};
                    for (int f = 0; f < 4; f++) {
                        float dt = tf - FLAM[f];
                        if (dt >= 0.0f) env += expf(-dt * (f < 3 ? 175.0f : 26.0f)) * (f < 3 ? 0.72f : 0.92f);
                    }
                    float clp = svf_a.process(wn * env, 2) * 1.9f;
                    float rm  = step_room(clp * 0.55f, 0.78f, 0.35f);
                    float gate = (tf < 0.135f) ? 1.0f : ((tf < 0.165f) ? (1.0f - (tf - 0.135f) * 33.3f) : 0.0f);
                    if (gate < 0.0f) gate = 0.0f;
                    out = dsp::fast_tanh((clp * 0.90f + rm * 0.55f * gate) * 1.25f) * 0.88f;
                    break;
                }
                case 4: {
                    /* E3: Tight Dry LinnDrum Acoustic Snare */
                    float hz = 165.0f + 65.0f * expf(-tf * 68.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    float shell = dsp::fast_sin01(ph0) * expf(-tf * 26.0f);
                    float wires = (svf_a.process(wn, 2) * 0.85f + svf_b.process(wn, 1) * 0.22f) * expf(-tf * 22.0f);
                    out = dsp::fast_tanh((shell * 0.85f + wires * 0.80f) * 1.35f) * 0.92f;
                    break;
                }
                case 5:
                case 7:
                case 9: {
                    /* F3 / G3 / A3: Warm 80s Gated Low, Mid, High Acoustic Toms */
                    float f_end = (sl == 5) ? 68.0f : ((sl == 7) ? 98.0f : 138.0f);
                    float f_add = (sl == 5) ? 62.0f : ((sl == 7) ? 84.0f : 112.0f);
                    float hz = f_end + f_add * expf(-tf * 36.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    float body = dsp::fast_sin01(ph0) * expf(-tf * 11.5f);
                    float slap = svf_a.process(wn * expf(-tf * 170.0f), 0) * 0.65f;
                    float dry  = body * 0.95f + slap;
                    float rm   = step_room(dry * 0.55f, 0.80f, 0.28f);
                    float gate = (tf < 0.175f) ? 1.0f : ((tf < 0.210f) ? (1.0f - (tf - 0.175f) * 28.6f) : 0.0f);
                    if (gate < 0.0f) gate = 0.0f;
                    out = dsp::fast_tanh((dry * 0.90f + rm * 0.45f * gate) * 1.35f) * 0.92f;
                    break;
                }
                case 6:
                case 8:
                case 10: {
                    /* F#3 (Closed), G#3 (Accent), A#3 (Open): Silky Studio TR-707/LinnDrum High-Passed Hi-Hats! */
                    ph0 += 6820.0f * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 9170.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float shimmer = (dsp::fast_sin01(ph0) + dsp::fast_sin01(ph1)) * 0.07f;
                    float hi = svf_b.process(svf_a.process(wn + shimmer, 1), 0);
                    float dec = (sl == 6) ? 74.0f : ((sl == 8) ? 36.0f : 12.5f);
                    float amp = (sl == 6) ? 0.68f : ((sl == 8) ? 0.78f : 0.76f);
                    float atk = (tf < 0.0008f) ? (tf * 1250.0f) : 1.0f;
                    out = hi * expf(-tf * dec) * atk * amp;
                    break;
                }
                case 11: {
                    /* B3: Warm Bandpass-Filtered 80s Analog Cowbell */
                    ph0 += 545.0f * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 815.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float sq = ((ph0 < 0.5f ? 1.0f : -1.0f) + (ph1 < 0.5f ? 1.0f : -1.0f)) * 0.5f;
                    float env = expf(-tf * 18.0f) * 0.72f + expf(-tf * 90.0f) * 0.40f;
                    out = svf_a.process(sq * env, 2) * 1.15f;
                    break;
                }
                case 12: {
                    /* C4: Bright Shimmering 80s Crash Cymbal */
                    ph0 += 5120.0f * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += 7430.0f * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    float m = (dsp::fast_sin01(ph0) + dsp::fast_sin01(ph1)) * 0.12f;
                    out = svf_a.process(wn + m, 1) * expf(-tf * 6.8f) * 0.74f;
                    break;
                }
                case 13: {
                    /* C#4: Deep Synthwave 808 Sub-Kick */
                    float hz = 44.0f + 85.0f * expf(-tf * 36.0f);
                    ph0 += hz * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    out = dsp::fast_tanh(dsp::fast_sin01(ph0) * 1.65f) * expf(-tf * 8.5f) * 0.94f;
                    break;
                }
                case 14: {
                    /* D4: Reverse Gated Snare Swell */
                    float u = tf * (1.0f / 0.220f);
                    float env = (u < 1.0f) ? (u * u * u) : 0.0f;
                    float sw = svf_a.process(wn, 2) * 0.9f + svf_b.process(wn, 1) * 0.22f;
                    out = dsp::fast_tanh(sw * env * 1.55f) * 0.85f;
                    break;
                }
                case 15: {
                    /* D#4: Warm Filtered F-Minor Juno Brass Chord Stab (F3 + Ab3 + C4 + F4) */
                    static const float FM_HZ[4] = {174.61f, 207.65f, 261.63f, 349.23f};
                    ph0 += FM_HZ[0] * dsp::INV_SR; if (ph0 >= 1.0f) ph0 -= 1.0f;
                    ph1 += FM_HZ[1] * dsp::INV_SR; if (ph1 >= 1.0f) ph1 -= 1.0f;
                    ph2 += FM_HZ[2] * dsp::INV_SR; if (ph2 >= 1.0f) ph2 -= 1.0f;
                    ph3 += FM_HZ[3] * dsp::INV_SR; if (ph3 >= 1.0f) ph3 -= 1.0f;
                    float saw = ((2.0f * ph0 - 1.0f) + (2.0f * ph1 - 1.0f) +
                                 (2.0f * ph2 - 1.0f) + (2.0f * ph3 - 1.0f)) * 0.25f;
                    float atk = (tf < 0.005f) ? (tf * 200.0f) : 1.0f;
                    out = svf_a.process(saw, 0) * atk * expf(-tf * 7.5f) * 1.15f;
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
    /* Only hard-reset SVF & seed free-running analog VCO phases on silent/idle voices! */
    if (!was_active) {
        vc.filt.reset();
        float p0 = 0.5f + 0.5f * rng_.next_bipolar();
        vc.phase[0] = p0;
        vc.phase[1] = (p0 + 0.37f >= 1.0f) ? (p0 - 0.63f) : (p0 + 0.37f);
        vc.phase[2] = (p0 + 0.71f >= 1.0f) ? (p0 - 0.29f) : (p0 + 0.71f);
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

    /* Reset multisampler & macro machine voice states (release any stolen SD streams cleanly!) */
    vc.filt_r.reset();
    MultisampleBank::release_stream(vc.ms_stream_a);
    MultisampleBank::release_stream(vc.ms_stream_b);
    vc.ms_zone_a    = -1;
    vc.ms_zone_b    = -1;
    vc.ms_pos_a     = 0.0f;
    vc.ms_pos_b     = 0.0f;
    vc.ms_spos_a    = -1.0;
    vc.ms_spos_b    = -1.0;
    vc.ms_blend_b   = 0.0f;
    vc.ms_triggered = false;
    vc.macro_st.reset(voice_age_ * 7919u + (uint32_t)midi_note * 131u + (uint32_t)pick * 17u);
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

        /* Latch sampler bounds on fresh trigger (ONLY for Sampler / Drum Slicer!) */
        const bool is_smp_eng = (patch.engine == ENGINE_SAMPLER || patch.engine == ENGINE_DRUM_SLICER);
        const bool fresh_smp_trigger = is_smp_eng && (vc.smp_pos < 0.0);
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

        /* Analog drift slow pitch shimmer + subtle Prophet/OB-style stereo voice spread */
        vc.drift_phase += 0.43f * ((float)nframes * dsp::INV_SR);
        if (vc.drift_phase >= 1.0f) vc.drift_phase -= 1.0f;
        float drift_semi = dsp::fast_sin01(vc.drift_phase) * patch.drift * 0.16f;
        if (patch.engine == ENGINE_SYNTH && patch.drift > 0.05f) {
            pan += ((v & 1) ? 1.0f : -1.0f) * patch.drift * 0.34f;
        } else if (patch.engine == ENGINE_WAVETABLE && patch.wt_p.detune > 0.04f) {
            pan += ((v & 1) ? 1.0f : -1.0f) * dsp::clampf(patch.wt_p.detune, 0.0f, 1.0f) * 0.42f;
        }

        vc.filt.set_params_norm(cut_norm, dsp::clampf(res_norm, 0.0f, 0.96f));
        if (patch.engine == ENGINE_MACRO || patch.engine == ENGINE_MULTISAMPLE) {
            vc.filt_r.set_params_norm(cut_norm, dsp::clampf(res_norm, 0.0f, 0.96f));
        }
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
                /* Independent per-layer VCO drift phases so Layers A/B/C weave organically like analog VCOs! */
                float lph = vc.drift_phase * (1.0f + (float)l * 0.31f) + (float)l * 0.333f;
                lph -= (float)((int)lph);
                float l_drift = dsp::fast_sin01(lph) * patch.drift * 0.16f;
                float semi = (float)vc.note + (float)(patch.layers[l].octave * 12 + patch.layers[l].semi)
                           + patch.layers[l].detune * 0.01f + pitch_semi_mod + l_drift;
                float inc = dsp::midi_to_hz(semi) * dsp::INV_SR;
                if (inc < 0.0001f) inc = 0.0001f;
                layer_inc[l] = inc;
                layer_inv_inc[l] = 1.0f / inc;
                layer_lvl[l] = dsp::clampf(patch.layers[l].level + ((l == 1) ? layer_b_mod : 0.0f), 0.0f, 1.0f);
            }
        }

        /* Precompute authentic Stock Wavetable oscillator params (zero div in inner loop!) */
        int   wt_tbl_a = 0, wt_tbl_b = 0;
        float wt_pos_a = 0.0f, wt_pos_b = 0.0f;
        float wt_blend = 0.0f, wt_sub = 0.0f;
        float wt_inc_a = 0.0f, wt_inc_b = 0.0f, wt_inc_sub = 0.0f;
        float wt_warp_k = 0.5f, wt_inv_k = 1.0f, wt_inv_1mk = 1.0f;
        bool  wt_use_b = false, wt_use_warp = false;
        if (patch.engine == ENGINE_WAVETABLE) {
            const int wt_n = WavetableBank::num_tables();
            const int ta = patch.wt_p.get_table_a();
            const int tb = patch.wt_p.get_table_b();
            wt_tbl_a = (ta >= 0 && ta < wt_n) ? ta : 0;
            wt_tbl_b = (tb >= 0 && tb < wt_n) ? tb : 0;
            wt_pos_a = dsp::clampf(patch.wt_p.pos_a + shape_mod, 0.0f, 1.0f);
            wt_pos_b = dsp::clampf(patch.wt_p.pos_b + shape_mod, 0.0f, 1.0f);
            wt_blend = dsp::clampf(patch.wt_p.blend + layer_b_mod, 0.0f, 1.0f);
            wt_sub   = dsp::clampf(patch.wt_p.sub_level, 0.0f, 1.0f);
            const float det = dsp::clampf(patch.wt_p.detune, 0.0f, 1.0f);
            const int oct_s = dsp::clampi((int)patch.wt_p.octave, -2, 2);
            const float base_semi = (float)vc.note + (float)(oct_s * 12) + pitch_semi_mod + drift_semi * 0.35f;
            const float det_semi  = det * 0.18f; /* up to +/- 18 cents lush unison spread */
            wt_inc_a   = dsp::midi_to_hz(base_semi - det_semi) * dsp::INV_SR;
            wt_inc_b   = dsp::midi_to_hz(base_semi + det_semi) * dsp::INV_SR;
            wt_inc_sub = dsp::midi_to_hz(base_semi - 12.0f)    * dsp::INV_SR;
            if (wt_inc_a < 0.0001f) wt_inc_a = 0.0001f;
            if (wt_inc_b < 0.0001f) wt_inc_b = 0.0001f;
            if (wt_inc_sub < 0.00005f) wt_inc_sub = 0.00005f;
            wt_use_b = (wt_blend > 0.005f || det > 0.005f);
            const float w = dsp::clampf(patch.wt_p.warp, 0.0f, 1.0f);
            if (w > 0.005f) {
                wt_use_warp = true;
                wt_warp_k   = 0.5f - w * 0.42f;
                wt_inv_k    = 0.5f / wt_warp_k;
                wt_inv_1mk  = 0.5f / (1.0f - wt_warp_k);
            }
            if (vc.amp_env.val >= env_peak) last_wt_pos_ = wt_pos_a;
        }

        /* Precompute Velocity-Layered Multisampler voice params */
        float ms_inc_a = 1.0f, ms_inc_b = 1.0f;
        float ms_warm_drv = 1.0f, ms_warm_norm = 1.0f;
        bool  ms_use_warm = false;
        if (patch.engine == ENGINE_MULTISAMPLE) {
            if (!vc.ms_triggered) {
                int adj_v = dsp::clampi((int)vc.vel + (int)(patch.multi_p.vel_bias * 48.0f), 1, 127);
                int play_note = dsp::clampi((int)vc.note + (int)patch.multi_p.octave * 12, 0, 127);
                int z0 = MultisampleBank::is_ready()
                       ? MultisampleBank::find_zones((uint8_t)play_note, (uint8_t)adj_v,
                                                     patch.multi_p.vel_xfade != 0u,
                                                     vc.ms_zone_a, vc.ms_zone_b, vc.ms_blend_b)
                       : -1;
                if (z0 >= 0) {
                    const MultiZone* zs = MultisampleBank::active_zones();
                    float soff = dsp::clampf(patch.multi_p.start_offset, 0.0f, 0.45f);
                    const MultiZone& za = zs[vc.ms_zone_a];
                    vc.ms_pos_a = soff * (float)za.length;
                    vc.ms_spos_a = -1.0;
                    if (za.is_streaming != 0u && za.length >= 4u) {
                        uint32_t sf_a = (uint32_t)vc.ms_pos_a;
                        vc.ms_stream_a = MultisampleBank::acquire_stream(vc.ms_zone_a, sf_a, patch.multi_p.loop_mode);
                        if (sf_a >= za.prebuf_frames) vc.ms_spos_a = 0.0;
                    }
                    if (vc.ms_zone_b >= 0) {
                        const MultiZone& zb = zs[vc.ms_zone_b];
                        vc.ms_pos_b = soff * (float)zb.length;
                        vc.ms_spos_b = -1.0;
                        if (zb.is_streaming != 0u && zb.length >= 4u) {
                            uint32_t sf_b = (uint32_t)vc.ms_pos_b;
                            vc.ms_stream_b = MultisampleBank::acquire_stream(vc.ms_zone_b, sf_b, patch.multi_p.loop_mode);
                            if (sf_b >= zb.prebuf_frames) vc.ms_spos_b = 0.0;
                        }
                    }
                    MultisampleBank::record_hit((uint8_t)play_note, (uint8_t)adj_v, vc.vel, za.vel_layer, z0);
                    if (za.length < 4u) {
                        /* Highlighted empty placeholder slot -> silent until user records into it! */
                        MultisampleBank::release_stream(vc.ms_stream_a);
                        MultisampleBank::release_stream(vc.ms_stream_b);
                        vc.active = false;
                    }
                } else {
                    /* Velocity fell into silent floor (below bottom zone's lo_vel) or empty workspace! */
                    MultisampleBank::record_silent_hit((uint8_t)play_note, (uint8_t)adj_v, vc.vel);
                    vc.active = false;
                }
                vc.ms_triggered = true;
                if (!vc.active) continue;
            }
            if (MultisampleBank::is_ready() && vc.ms_zone_a >= 0 && vc.ms_zone_a < MultisampleBank::active_zone_count()) {
                const MultiZone* zs = MultisampleBank::active_zones();
                float wfl = dsp::clampf(patch.multi_p.drift_warmth, 0.0f, 1.0f);
                float tape_wow = dsp::fast_sin01(vc.drift_phase * 1.4f) * (wfl * 0.14f);
                float base_semi = (float)vc.note + (float)(patch.multi_p.octave * 12) +
                                  patch.multi_p.tune_semi + pitch_semi_mod + tape_wow;
                const MultiZone& za = zs[vc.ms_zone_a];
                float da = base_semi - (float)za.root_note + za.tune_semi;
                ms_inc_a = za.sr_ratio * (dsp::midi_to_hz(60.0f + da) * (1.0f / 261.625565f));
                if (vc.ms_zone_b >= 0 && vc.ms_zone_b < MultisampleBank::active_zone_count()) {
                    const MultiZone& zb = zs[vc.ms_zone_b];
                    float db = base_semi - (float)zb.root_note + zb.tune_semi;
                    ms_inc_b = zb.sr_ratio * (dsp::midi_to_hz(60.0f + db) * (1.0f / 261.625565f));
                }
                if (wfl > 0.05f) {
                    ms_use_warm = true;
                    ms_warm_drv = 1.0f + wfl * 1.8f;
                    ms_warm_norm = 1.0f / (0.72f + 0.28f * ms_warm_drv);
                }
            }
        }

        /* Precompute Open-XY / Mutable Macro Machine base frequency increment */
        float macro_inc = 0.005f;
        const float macro_vel_norm = (float)vc.vel * (1.0f / 127.0f);
        if (patch.engine == ENGINE_MACRO) {
            float msemi = (float)vc.note + (float)(patch.macro_p.octave * 12 + patch.macro_p.semi) +
                          pitch_semi_mod + drift_semi * 0.22f;
            macro_inc = dsp::midi_to_hz(msemi) * dsp::INV_SR;
            if (macro_inc < 0.00005f) macro_inc = 0.00005f;
            if (macro_inc > 0.45f)    macro_inc = 0.45f;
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
        double warp_dir   = 1.0;
        double pitch_step = 1.0;
        if (is_smp_eng) {
            if (patch.engine == ENGINE_SAMPLER) {
                float semi = (float)vc.note + patch.sampler_p.tune_semi + pitch_semi_mod;
                smp_inc = (double)(dsp::midi_to_hz(semi) * (1.0f / 261.625565f));
                /* Constant-speed dual-grain OLA pitch shifter when WARP is ON and pitch != 1.0! */
                double diff = smp_inc - 1.0;
                if (diff < 0.0) diff = -diff;
                use_warp = patch.sampler_p.warp && (diff > 0.003);
            } else {
                int sl_k = drum_slice_for_note(vc.note);
                smp_inc = (double)(dsp::midi_to_hz(60.0f + patch.sampler_p.slice_pitch[sl_k] + pitch_semi_mod) * (1.0f / 261.625565f));
                smp_gain = patch.sampler_p.slice_gain[sl_k];
            }
            warp_dir   = patch.sampler_p.reverse ? -1.0 : 1.0;
            pitch_step = patch.sampler_p.reverse ? -smp_inc : smp_inc;
            if (patch.sampler_p.reverse) smp_inc = -smp_inc;
        }

        static constexpr double WARP_GRAIN_LEN = 1920.0; /* 40 ms @ 48 kHz: warm bass + smooth chords */
        static constexpr double WARP_INV_GRAIN = 1.0 / WARP_GRAIN_LEN;
        const double smp_span = (is_smp_eng && vc.smp_end > vc.smp_start + 2u) ? (double)(vc.smp_end - vc.smp_start - 1u) : 1.0;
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
                MultisampleBank::release_stream(vc.ms_stream_a);
                MultisampleBank::release_stream(vc.ms_stream_b);
                vc.active = false;
                break;
            }
            if (aenv > env_peak) env_peak = aenv;

            float sig = 0.0f;
            float sig_r = 0.0f;
            bool  stereo_sig = false;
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
            } else if (patch.engine == ENGINE_WAVETABLE) {
                vc.phase[0] += wt_inc_a;
                if (vc.phase[0] >= 1.0f) vc.phase[0] -= 1.0f;
                float ph_a = vc.phase[0];
                if (wt_use_warp) {
                    ph_a = (ph_a < wt_warp_k) ? (ph_a * wt_inv_k) : (0.5f + (ph_a - wt_warp_k) * wt_inv_1mk);
                }
                float sa = WavetableBank::sample_bilinear(wt_tbl_a, wt_pos_a, ph_a);

                if (wt_use_b) {
                    vc.phase[1] += wt_inc_b;
                    if (vc.phase[1] >= 1.0f) vc.phase[1] -= 1.0f;
                    float ph_b = vc.phase[1];
                    if (wt_use_warp) {
                        ph_b = (ph_b < wt_warp_k) ? (ph_b * wt_inv_k) : (0.5f + (ph_b - wt_warp_k) * wt_inv_1mk);
                    }
                    if (wt_blend > 0.005f) {
                        float sb = WavetableBank::sample_bilinear(wt_tbl_b, wt_pos_b, ph_b);
                        sig = sa * (1.0f - wt_blend) + sb * wt_blend;
                    } else {
                        /* Single-table stereo unison twin */
                        float sb = WavetableBank::sample_bilinear(wt_tbl_a, wt_pos_a, ph_b);
                        sig = (sa + sb) * 0.62f;
                    }
                } else {
                    sig = sa;
                }

                if (wt_sub > 0.005f) {
                    vc.phase[2] += wt_inc_sub;
                    if (vc.phase[2] >= 1.0f) vc.phase[2] -= 1.0f;
                    sig += dsp::fast_sin01(vc.phase[2]) * wt_sub * 0.52f;
                }
                sig *= 0.85f;
            } else if (patch.engine == ENGINE_MULTISAMPLE) {
                bool ended_a = false;
                float sa_l = 0.0f, sa_r = 0.0f;
                MultisampleBank::read_zone_sample(vc.ms_zone_a, vc.ms_stream_a, vc.ms_pos_a, vc.ms_spos_a,
                                                  ms_inc_a, patch.multi_p.loop_mode, sa_l, sa_r, ended_a);
                if (vc.ms_zone_b >= 0 && vc.ms_blend_b > 0.005f) {
                    bool ended_b = false;
                    float sb_l = 0.0f, sb_r = 0.0f;
                    MultisampleBank::read_zone_sample(vc.ms_zone_b, vc.ms_stream_b, vc.ms_pos_b, vc.ms_spos_b,
                                                      ms_inc_b, patch.multi_p.loop_mode, sb_l, sb_r, ended_b);
                    const float wa = 1.0f - vc.ms_blend_b;
                    sig   = sa_l * wa + sb_l * vc.ms_blend_b;
                    sig_r = sa_r * wa + sb_r * vc.ms_blend_b;
                    if (ended_a && ended_b) {
                        MultisampleBank::release_stream(vc.ms_stream_a);
                        MultisampleBank::release_stream(vc.ms_stream_b);
                        vc.active = false;
                        break;
                    }
                } else {
                    sig   = sa_l;
                    sig_r = sa_r;
                    if (ended_a) {
                        MultisampleBank::release_stream(vc.ms_stream_a);
                        MultisampleBank::release_stream(vc.ms_stream_b);
                        vc.active = false;
                        break;
                    }
                }
                if (ms_use_warm) {
                    sig   = dsp::fast_tanh(sig   * ms_warm_drv) * ms_warm_norm;
                    sig_r = dsp::fast_tanh(sig_r * ms_warm_drv) * ms_warm_norm;
                }
                sig   *= 1.25f;
                sig_r *= 1.25f;
                stereo_sig = true;
            } else if (patch.engine == ENGINE_MACRO) {
                MacroEngine::render_sample(vc.macro_st, patch.macro_p, macro_inc,
                                           shape_mod, layer_b_mod, macro_vel_norm, sample_,
                                           sig, sig_r);
                sig   *= 0.78f;
                sig_r *= 0.78f;
                stereo_sig = true;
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

            if (stereo_sig) {
                if (use_drive) {
                    sig   = dsp::fast_tanh(sig   * drive_gain) * inv_drive_norm;
                    sig_r = dsp::fast_tanh(sig_r * drive_gain) * inv_drive_norm;
                }
                sig   = vc.filt.process(sig,   (int)patch.filter.mode);
                sig_r = vc.filt_r.process(sig_r, (int)patch.filter.mode);
                out_l[i] += sig   * aenv * pan_l;
                out_r[i] += sig_r * aenv * pan_r;
            } else {
                if (use_drive) {
                    sig = dsp::fast_tanh(sig * drive_gain) * inv_drive_norm;
                }
                sig = vc.filt.process(sig, (int)patch.filter.mode);

                float vout = sig * aenv;
                out_l[i] += vout * pan_l;
                out_r[i] += vout * pan_r;
            }
        }
    }

    last_env_ = env_peak;
    if (patch.engine == ENGINE_WAVETABLE && env_peak <= 0.001f) {
        /* When idle, still show live LFO modulation of wavetable position on View 1! */
        float idle_mod = (patch.lfo.target == MOD_SHAPE) ? (lfo_mod * 0.40f) : 0.0f;
        last_wt_pos_ = dsp::clampf(patch.wt_p.pos_a + idle_mod, 0.0f, 1.0f);
    }

    /* Capture soft-clipped downsampled oscilloscope waveform for View 1 */
    for (uint32_t i = 0; i < nframes; i += 4u) {
        scope_ring_[scope_wr_] = dsp::fast_tanh((out_l[i] + out_r[i]) * 0.9f);
        scope_wr_ = (scope_wr_ + 1) % 96;
    }
}

} // namespace elz
