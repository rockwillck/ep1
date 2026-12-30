#include "macro_engine.h"
#include "synth_engine.h"
#include <math.h>
#include <string.h>

namespace elz {

static const char* const MACRO_NAMES[MACRO_MACHINE_COUNT] = {
    "BRAIDS CSW",
    "BRAIDS FLD",
    "2-OP FM",
    "4-OP FM",
    "CHORD",
    "SUPER DRONE",
    "GRAINS",
    "MNMD PERC"
};

static const char* const CHORD_NAMES[11] = {
    "OCT", "5TH", "SUS4", "MIN", "MIN7", "MIN9", "MIN11", "MAJ", "MAJ7", "MAJ9", "6/9"
};

/* 11 iconic musical chord intervals in semitones (4 voices per chord) */
static const float CHORD_SEMI[11][4] = {
    { 0.0f, 12.0f, 24.0f, -12.0f }, /* OCT */
    { 0.0f,  7.0f, 12.0f,  19.0f }, /* 5TH */
    { 0.0f,  5.0f,  7.0f,  12.0f }, /* SUS4 */
    { 0.0f,  3.0f,  7.0f,  12.0f }, /* MIN */
    { 0.0f,  3.0f,  7.0f,  10.0f }, /* MIN7 */
    { 0.0f,  3.0f,  7.0f,  14.0f }, /* MIN9 */
    { 0.0f,  3.0f, 10.0f,  17.0f }, /* MIN11 */
    { 0.0f,  4.0f,  7.0f,  12.0f }, /* MAJ */
    { 0.0f,  4.0f,  7.0f,  11.0f }, /* MAJ7 */
    { 0.0f,  4.0f,  7.0f,  14.0f }, /* MAJ9 */
    { 0.0f,  4.0f,  9.0f,  14.0f }, /* 6/9 */
};

/* Musical 2-Op FM ratios (inspired by Open-XY 2-Op FM & DX7) */
static const float FM_RATIOS[12] = {
    0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f, 1.4142f, 2.756f, 3.5f, 6.0f
};

/* 4-Op FM (mod1, car1, mod2, car2) lush classic keyboard/brass/bell ratios */
static const float FM4_RATIOS[6][4] = {
    { 14.0f, 1.0f, 1.0f, 1.0f },   /* 0: Classic DX7 Electric Piano (bell tine + warm body) */
    {  1.0f, 1.0f, 2.0f, 1.0f },   /* 1: Warm Analog/DX Brass */
    {  3.0f, 1.0f, 5.0f, 2.0f },   /* 2: Glassy Organ / Mallet */
    {  7.0f, 1.0f, 1.5f, 0.5f },   /* 3: Deep Sub Bell Pad */
    {  2.76f,1.0f, 5.41f,1.0f },   /* 4: Crystalline FM Chime */
    {  1.0f, 0.5f, 3.0f, 1.0f },   /* 5: Punchy FM Lately Bass */
};

/* 7-oscillator supersaw detune spread ratios (symmetric) */
static const float SWARM_DET[7] = {
    -0.0195f, -0.0110f, -0.0042f, 0.0f, +0.0044f, +0.0114f, +0.0198f
};

/* Machinedrum/Monomachine metallic 6-partial inharmonic ratios */
static const float MNMD_MET[6] = {
    1.000f, 1.447f, 1.617f, 1.926f, 2.502f, 3.118f
};

static inline uint32_t xorshift32(uint32_t& s) {
    uint32_t x = s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s = x ? x : 0x9E3779B9u;
    return s;
}

static inline float rand_signed(uint32_t& s) {
    return (float)((int32_t)(xorshift32(s) >> 8) - 8388608) * (1.0f / 8388608.0f);
}

static inline float wrap01(float x) {
    x -= (float)((int)x);
    if (x < 0.0f) x += 1.0f;
    return x;
}

static inline float poly_blep_m(float t, float dt) {
    if (t < dt) {
        float x = t / dt;
        return x + x - x * x - 1.0f;
    } else if (t > 1.0f - dt) {
        float x = (t - 1.0f) / dt;
        return x * x + x + x + 1.0f;
    }
    return 0.0f;
}

void MacroVoiceState::reset(uint32_t seed) {
    for (int i = 0; i < 7; i++) {
        ph[i] = (float)((seed * (uint32_t)(i + 1) * 2654435761u) & 0xFFFFu) * (1.0f / 65536.0f);
    }
    ph[0] = 0.0f;
    sub_ph = 0.0f;
    fb_prev = 0.0f;
    fb_prev2 = 0.0f;
    g_pos[0] = 0.0f; g_pos[1] = 0.0f;
    g_env[0] = 0.0f; g_env[1] = 0.5f;
    g_rate[0] = 1.0f; g_rate[1] = 1.0f;
    perc_env = 1.0f;
    rng = seed ? seed : 0x12345678u;
}

const char* MacroEngine::machine_name(int m) {
    if (m < 0 || m >= MACRO_MACHINE_COUNT) return MACRO_NAMES[0];
    return MACRO_NAMES[m];
}

const char* MacroEngine::chord_name(float harmonics01) {
    int idx = (int)(dsp::clampf(harmonics01, 0.0f, 0.999f) * 11.0f);
    if (idx < 0) idx = 0;
    if (idx > 10) idx = 10;
    return CHORD_NAMES[idx];
}

void MacroEngine::render_sample(MacroVoiceState& st,
                                const MacroParams& p,
                                float base_inc,
                                float timbre_mod,
                                float morph_mod,
                                float vel_norm,
                                const SampleBuffer& sb,
                                float& out_l, float& out_r) {
    const float harm   = dsp::clampf(p.harmonics, 0.0f, 1.0f);
    const float timb   = dsp::clampf(p.timbre + timbre_mod, 0.0f, 1.0f);
    const float morph  = dsp::clampf(p.morph  + morph_mod,  0.0f, 1.0f);
    const float aux    = dsp::clampf(p.aux_sub, 0.0f, 1.0f);
    const float spread = dsp::clampf(p.spread,  0.0f, 1.0f);
    const float color  = dsp::clampf(p.color,   0.0f, 1.0f);

    if (base_inc < 0.00005f) base_inc = 0.00005f;
    if (base_inc > 0.45f)    base_inc = 0.45f;

    /* Common -1 octave warm sub-oscillator */
    st.sub_ph = wrap01(st.sub_ph + base_inc * 0.5f);
    float sub_sig = dsp::fast_sin01(st.sub_ph);

    float sl = 0.0f, sr = 0.0f;
    const uint8_t m = (p.machine < MACRO_MACHINE_COUNT) ? p.machine : 0u;

    switch (m) {
        case MACRO_BRAIDS_CSW: {
            /* CS-80 / VA Dual-Saw + Sync/PW Phase-Morph (Braids/Plaits-inspired) */
            float det = 1.0f + (harm * 0.028f + spread * 0.012f);
            float inc1 = base_inc;
            float inc2 = base_inc * det;
            if (inc2 > 0.45f) inc2 = 0.45f;
            float pw = 0.12f + timb * 0.76f;

            st.ph[0] = wrap01(st.ph[0] + inc1);
            st.ph[1] = wrap01(st.ph[1] + inc2);
            /* Hard-sync harmonic follower on ph[2] driven by morph */
            float sync_mult = 1.0f + morph * 5.0f;
            float prev0 = st.ph[0] - inc1;
            if (prev0 < 0.0f) st.ph[2] = st.ph[0] * sync_mult;
            else              st.ph[2] = wrap01(st.ph[2] + inc1 * sync_mult);

            float saw1 = (2.0f * st.ph[0] - 1.0f) - poly_blep_m(st.ph[0], inc1);
            float pul1 = ((st.ph[0] < pw) ? 1.0f : -1.0f) + poly_blep_m(st.ph[0], inc1) - poly_blep_m(wrap01(st.ph[0] - pw), inc1);
            float saw2 = (2.0f * st.ph[1] - 1.0f) - poly_blep_m(st.ph[1], inc2);
            float sync_w = 2.0f * st.ph[2] - 1.0f;

            float v1 = saw1 * (1.0f - timb * 0.55f) + pul1 * (timb * 0.55f);
            float v2 = saw2 * (1.0f - morph * 0.45f) + sync_w * (morph * 0.45f);
            sl = 0.55f * v1 + 0.45f * v2 * (1.0f - spread * 0.45f);
            sr = 0.55f * v2 + 0.45f * v1 * (1.0f - spread * 0.45f);
            break;
        }

        case MACRO_BRAIDS_FOLD: {
            /* West-Coast Buchla Wavefolder + Symmetry + Overtone Morph */
            float inc1 = base_inc;
            float inc2 = base_inc * (1.0f + floorf(harm * 4.0f) * 1.0f + (harm * 0.015f));
            if (inc2 > 0.45f) inc2 = 0.45f;
            st.ph[0] = wrap01(st.ph[0] + inc1);
            st.ph[1] = wrap01(st.ph[1] + inc2);

            float s1 = dsp::fast_sin01(st.ph[0]);
            float tri = 1.0f - 4.0f * fabsf(st.ph[0] - 0.5f);
            float core = s1 * (1.0f - harm * 0.5f) + tri * (harm * 0.5f);
            float ov   = dsp::fast_sin01(st.ph[1]) * (harm * 0.35f);

            float fold_gain = 1.0f + timb * 7.5f;
            float sym_bias  = (morph - 0.5f) * 1.25f;
            /* Two-stage smooth West-Coast trigonometric folder */
            float x_l = (core + ov) * fold_gain + sym_bias;
            float x_r = (core - ov * spread) * fold_gain + sym_bias * (1.0f - 0.3f * spread);
            float f_l = dsp::fast_sin01(wrap01(x_l * 0.25f));
            float f_r = dsp::fast_sin01(wrap01(x_r * 0.25f));
            sl = dsp::fast_tanh((f_l + 0.28f * dsp::fast_sin01(wrap01(f_l * 1.5f))) * 1.15f);
            sr = dsp::fast_tanh((f_r + 0.28f * dsp::fast_sin01(wrap01(f_r * 1.5f))) * 1.15f);
            break;
        }

        case MACRO_FM_2OP: {
            /* Open-XY Classic 2-Operator FM (Ratio on B, Mod Index on C, Feedback on D) */
            float rpos = harm * 11.0f;
            int r0 = (int)rpos;
            if (r0 > 10) r0 = 10;
            float rfrac = rpos - (float)r0;
            /* Snap cleanly to harmonic ratios with gentle glide only mid-way */
            float ratio = (rfrac < 0.2f || rfrac > 0.8f)
                        ? FM_RATIOS[(rfrac > 0.5f) ? (r0 + 1) : r0]
                        : (FM_RATIOS[r0] + (FM_RATIOS[r0 + 1] - FM_RATIOS[r0]) * rfrac);

            float inc_c = base_inc;
            float inc_m = base_inc * ratio;
            if (inc_m > 0.48f) inc_m = 0.48f;

            st.ph[0] = wrap01(st.ph[0] + inc_c);
            st.ph[1] = wrap01(st.ph[1] + inc_m);

            float mod_sig = dsp::fast_sin01(wrap01(st.ph[1] + st.fb_prev * (morph * 0.48f)));
            st.fb_prev = 0.5f * (st.fb_prev + mod_sig);
            float idx = timb * timb * 2.2f * (0.45f + 0.55f * vel_norm);
            float c_l = dsp::fast_sin01(wrap01(st.ph[0] + mod_sig * idx));
            float c_r = dsp::fast_sin01(wrap01(st.ph[0] + spread * 0.08f + mod_sig * idx * (1.0f - spread * 0.14f)));
            sl = c_l;
            sr = c_r;
            break;
        }

        case MACRO_FM_4OP: {
            /* Lush Polyphonic 4-Op DX / TX81Z Synth (Two Stereo Parallel Mod->Carrier Pairs) */
            int alg = (int)(harm * 5.99f);
            if (alg < 0) alg = 0;
            if (alg > 5) alg = 5;
            const float* R = FM4_RATIOS[alg];
            float det = 1.0f + (0.002f + morph * 0.012f);

            float i0 = base_inc * R[0]; if (i0 > 0.48f) i0 = 0.48f;
            float i1 = base_inc * R[1]; if (i1 > 0.48f) i1 = 0.48f;
            float i2 = base_inc * R[2] * det; if (i2 > 0.48f) i2 = 0.48f;
            float i3 = base_inc * R[3] * det; if (i3 > 0.48f) i3 = 0.48f;

            st.ph[0] = wrap01(st.ph[0] + i0);
            st.ph[1] = wrap01(st.ph[1] + i1);
            st.ph[2] = wrap01(st.ph[2] + i2);
            st.ph[3] = wrap01(st.ph[3] + i3);

            float idx1 = (0.12f + timb * timb * 1.45f) * (0.35f + 0.65f * vel_norm);
            float idx2 = (0.08f + timb * 0.95f) * (0.50f + 0.50f * vel_norm);
            float m1 = dsp::fast_sin01(wrap01(st.ph[0] + st.fb_prev * (morph * 0.35f)));
            st.fb_prev = 0.5f * (st.fb_prev + m1);
            float c1 = dsp::fast_sin01(wrap01(st.ph[1] + m1 * idx1));

            float m2 = dsp::fast_sin01(wrap01(st.ph[2] + st.fb_prev2 * (morph * 0.25f)));
            st.fb_prev2 = 0.5f * (st.fb_prev2 + m2);
            float c2 = dsp::fast_sin01(wrap01(st.ph[3] + m2 * idx2));

            sl = 0.58f * c1 + 0.42f * c2 * (1.0f - spread * 0.45f);
            sr = 0.58f * c2 + 0.42f * c1 * (1.0f - spread * 0.45f);
            break;
        }

        case MACRO_CHORD: {
            /* Mutable Plaits / OP-XY Polyphonic 4-Voice Chord Machine */
            int ci = (int)(harm * 10.99f);
            if (ci < 0) ci = 0;
            if (ci > 10) ci = 10;
            int inv = (int)(timb * 3.99f); /* 0..3 chord inversions! */
            float sum_l = 0.0f, sum_r = 0.0f;
            for (int v = 0; v < 4; v++) {
                float semi = CHORD_SEMI[ci][v];
                if (v < inv) semi += 12.0f;
                /* Fast pow2 approximation via midi_to_hz ratio (base_inc * 2^(semi/12)) */
                float mult = dsp::midi_to_hz(60.0f + semi) * (1.0f / 261.625565f);
                float inc = base_inc * mult;
                if (inc > 0.45f) inc = 0.45f;
                st.ph[v] = wrap01(st.ph[v] + inc);
                /* Morph waveform: 0=Warm Organ Sine -> 0.5=Juno Saw -> 1.0=Hollow Pulse */
                float w_sin = dsp::fast_sin01(st.ph[v]);
                float w_saw = (2.0f * st.ph[v] - 1.0f) - poly_blep_m(st.ph[v], inc);
                float w_pul = ((st.ph[v] < 0.35f) ? 0.85f : -0.85f);
                float w = (morph < 0.5f)
                        ? (w_sin + (morph * 2.0f) * (w_saw - w_sin))
                        : (w_saw + ((morph - 0.5f) * 2.0f) * (w_pul - w_saw));
                float pan = ((v & 1) ? +1.0f : -1.0f) * (0.35f + 0.55f * spread);
                sum_l += w * (0.5f - 0.35f * pan);
                sum_r += w * (0.5f + 0.35f * pan);
            }
            sl = sum_l * 0.55f;
            sr = sum_r * 0.55f;
            break;
        }

        case MACRO_SUPER_DRONE: {
            /* Solar / 7-Oscillator Detuned Stereo Supersaw Swarm */
            float det_scale = 0.18f + timb * 1.45f;
            float fifth_mix = (harm > 0.55f) ? ((harm - 0.55f) * 2.22f) : 0.0f;
            float oct_mix   = (harm < 0.45f) ? ((0.45f - harm) * 2.22f) : 0.0f;
            float sum_l = 0.0f, sum_r = 0.0f;
            for (int k = 0; k < 7; k++) {
                float mult = 1.0f + SWARM_DET[k] * det_scale;
                if (k == 0 && oct_mix > 0.01f)   mult *= (1.0f - 0.5f * oct_mix);  /* -1 oct drone */
                if (k == 6 && fifth_mix > 0.01f) mult *= (1.0f + 0.4983f * fifth_mix); /* +5th harmonic */
                float inc = base_inc * mult;
                if (inc > 0.45f) inc = 0.45f;
                st.ph[k] = wrap01(st.ph[k] + inc);
                float saw = (2.0f * st.ph[k] - 1.0f);
                float tri = 1.0f - 4.0f * fabsf(st.ph[k] - 0.5f);
                float w = tri * (1.0f - morph) + saw * morph;
                float p_k = ((float)(k - 3) * (1.0f / 3.0f)) * (0.25f + 0.70f * spread);
                sum_l += w * (0.5f - 0.40f * p_k);
                sum_r += w * (0.5f + 0.40f * p_k);
            }
            sl = sum_l * 0.34f;
            sr = sum_r * 0.34f;
            break;
        }

        case MACRO_GRAINS: {
            /* OP-XY-Grains-Inspired Polyphonic Granular Cloud over Live SampleBuffer! */
            const uint32_t slen = sb.length;
            if (!sb.data || slen < 128u) {
                /* Graceful warm sine shimmer if sample buffer is empty */
                st.ph[0] = wrap01(st.ph[0] + base_inc);
                sl = sr = dsp::fast_sin01(st.ph[0]) * 0.7f;
            } else {
                /* Grain duration: 18 ms .. 220 ms (harmonics knob) -> env step per sample */
                const float g_samps = 864.0f + harm * 9696.0f;
                const float g_inc   = 1.0f / g_samps;
                /* Chromatic pitch relative to Middle C (261.63 Hz) */
                const float pitch_rate = base_inc * (48000.0f / 261.625565f);
                const float f_slen = (float)(slen - 2u);
                float gl = 0.0f, gr = 0.0f;

                for (int g = 0; g < 2; g++) {
                    st.g_env[g] += g_inc;
                    if (st.g_env[g] >= 1.0f || st.g_pos[g] <= 0.0f || st.g_pos[g] >= f_slen) {
                        st.g_env[g] -= (float)((int)st.g_env[g]);
                        float jitter = rand_signed(st.rng) * (morph * 0.16f);
                        float norm_p = dsp::clampf(timb + jitter, 0.0f, 0.96f);
                        st.g_pos[g]  = norm_p * f_slen;
                        /* Subtle octave/detune shimmer at high morph! */
                        float pj = 1.0f + rand_signed(st.rng) * (spread * 0.018f);
                        if (morph > 0.75f && (g == 1) && (xorshift32(st.rng) & 1u)) pj *= 2.0f;
                        st.g_rate[g] = dsp::clampf(pitch_rate * pj, 0.125f, 4.0f);
                    }
                    float gp = st.g_pos[g];
                    uint32_t i0 = (uint32_t)gp;
                    if (i0 >= slen - 1u) i0 = slen - 2u;
                    float fr = gp - (float)i0;
                    float s0 = (float)sb.data[i0];
                    float s1 = (float)sb.data[i0 + 1u];
                    float raw = (s0 + fr * (s1 - s0)) * (1.0f / 32768.0f);

                    /* Raised-cosine Hann window: 0.5 - 0.5*cos(2*pi*u) */
                    float win = 0.5f - 0.5f * dsp::fast_sin01(wrap01(st.g_env[g] + 0.25f));
                    float out_g = raw * win;
                    float pan = (g == 0 ? -1.0f : +1.0f) * (0.25f + 0.65f * spread);
                    gl += out_g * (0.65f - 0.35f * pan);
                    gr += out_g * (0.65f + 0.35f * pan);

                    st.g_pos[g] += st.g_rate[g];
                    if (st.g_pos[g] >= f_slen) st.g_pos[g] -= f_slen;
                }
                sl = gl * 1.15f;
                sr = gr * 1.15f;
            }
            break;
        }

        case MACRO_MNMD_PERC:
        default: {
            /* Elektron Machinedrum / Monomachine-Style Hybrid FM + Metallic 6-Partial Perc */
            float decay_k = 0.9990f - (1.0f - morph) * 0.0028f;
            st.perc_env = dsp::flush_denormal(st.perc_env * decay_k);

            /* Pitch-drop FM body (TRX / EFM punch!) */
            float pdrop = 1.0f + st.perc_env * st.perc_env * (timb * 4.5f);
            float inc_b = base_inc * pdrop;
            if (inc_b > 0.45f) inc_b = 0.45f;
            float inc_m = inc_b * (1.0f + harm * 5.2f);
            if (inc_m > 0.48f) inc_m = 0.48f;
            st.ph[0] = wrap01(st.ph[0] + inc_b);
            st.ph[1] = wrap01(st.ph[1] + inc_m);
            float fm_body = dsp::fast_sin01(wrap01(st.ph[0] + dsp::fast_sin01(st.ph[1]) * (timb * 1.4f * st.perc_env)));

            /* 6-partial metallic cymbal/clang bank (scaled by harm) */
            float met_l = 0.0f, met_r = 0.0f;
            if (harm > 0.05f) {
                for (int k = 0; k < 5; k++) {
                    float mi = base_inc * (MNMD_MET[k] * (1.5f + harm * 2.5f));
                    if (mi > 0.48f) mi = 0.48f;
                    st.ph[2 + k] = wrap01(st.ph[2 + k] + mi);
                    float sq = (st.ph[2 + k] < 0.5f) ? 1.0f : -1.0f;
                    if (k & 1) met_r += sq;
                    else       met_l += sq;
                }
                met_l *= 0.22f * harm * (0.25f + 0.75f * st.perc_env);
                met_r *= 0.22f * harm * (0.25f + 0.75f * st.perc_env);
            }

            /* Crisp transient noise snap */
            float snap = rand_signed(st.rng) * st.perc_env * st.perc_env * (morph * 0.55f);
            sl = fm_body * (1.0f - harm * 0.45f) + met_l + snap;
            sr = fm_body * (1.0f - harm * 0.45f) + (met_r * spread + met_l * (1.0f - spread)) + snap;
            break;
        }
    }

    /* Blend Sub / Aux + Warm Color Drive */
    if (aux > 0.005f) {
        sl = sl * (1.0f - aux * 0.25f) + sub_sig * (aux * 0.65f);
        sr = sr * (1.0f - aux * 0.25f) + sub_sig * (aux * 0.65f);
    }
    if (color > 0.02f) {
        float drv = 1.0f + color * 2.8f;
        float norm = 1.0f / (0.68f + 0.32f * drv);
        sl = dsp::fast_tanh(sl * drv) * norm;
        sr = dsp::fast_tanh(sr * drv) * norm;
    }

    out_l = sl;
    out_r = sr;
}

} // namespace elz
