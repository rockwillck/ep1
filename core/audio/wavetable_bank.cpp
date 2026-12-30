#include "wavetable_bank.h"
#include "dsp_math.h"
#include <math.h>
#include <string.h>

namespace elz {

/* Runtime DDR2 Wavetable RAM Bank (8.0 MiB for 512 tables in .far BSS -> 0 bytes in ELZBOOT.BIN!) */
int16_t WavetableBank::tables_[WT_MAX_TABLES][WT_NUM_FRAMES][WT_FRAME_LEN];
char    WavetableBank::names_[WT_MAX_TABLES][16];
int     WavetableBank::count_         = WT_FALLBACK_TABLES;
bool    WavetableBank::has_contents_  = false;
bool    WavetableBank::has_waldorf_   = false;
int     WavetableBank::waldorf_start_ = -1;
int     WavetableBank::user_start_    = -1;
int     WavetableBank::user_count_    = 0;

static const char* const FALLBACK_NAMES[WT_FALLBACK_TABLES] = {
    "RESO SWEEP",   /* 0: Resonant spectral peak sweep */
    "SQR MORPH",    /* 1: Sine -> bright square harmonic morph */
    "PWM SWEEP",    /* 2: Band-limited pulse width sweep */
    "SAW SWEEP",    /* 3: Warm filtered -> bright saw sweep */
    "WAVEFOLD",     /* 4: West-Coast wavefolder / overdrive */
    "DUAL SYNC",    /* 5: Swept resonant sync overtone sweep */
    "VOWEL FORM",   /* 6: Synthetic A-E-I-O-U vocal formant sweep */
    "PHASE SYNC",   /* 7: Hard-sync phase distortion sweep */
    "AIR CHIME",    /* 8: Shimmering high-overtone crystal bank */
    "KEYS REED",    /* 9: Warm electric keys -> reedy nasal morph */
    "SUPER SAW",    /* 10: Phase-dispersed multi-harmonic saw stack */
    "CHOIR AA",     /* 11: Soft vocal choir overtone cluster */
    "SILK PAD",     /* 12: Smooth even/odd warm pad cross-morph */
    "TINE EP",      /* 13: Bell tine -> warm fundamental EP */
    "CLAV PLUCK",   /* 14: Percussive narrow-comb clavinet */
    "FM BELL",      /* 15: Metallic FM clang -> glassy sine */
};

static void set_clean_name(char dst[16], const char* src) {
    int out = 0;
    for (int i = 0; src && src[i] && out < 15; i++) {
        char c = src[i];
        /* Strip trailing ".wav" / ".WAV" extension */
        if (c == '.' && (src[i + 1] == 'w' || src[i + 1] == 'W')) break;
        if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
        dst[out++] = c;
    }
    while (out > 1 && dst[out - 1] == ' ') out--;
    dst[out] = '\0';
}

static inline uint16_t rd16_le(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void WavetableBank::init_fallback() {
    has_contents_  = false;
    has_waldorf_   = false;
    waldorf_start_ = -1;
    user_start_    = -1;
    user_count_    = 0;
    count_         = WT_FALLBACK_TABLES;
    float tmp[WT_FRAME_LEN];
    const float TWO_PI_N = dsp::TWO_PI / (float)WT_FRAME_LEN;

    /* Precompute 128-entry exact sin/cos LUT ONCE (~100x faster than 3,000,000 software sinf/cosf calls!) */
    float lut_sin[WT_FRAME_LEN];
    float lut_cos[WT_FRAME_LEN];
    float lut_win[WT_FRAME_LEN];
    float lut_hsin[WT_FRAME_LEN];
    for (int i = 0; i < WT_FRAME_LEN; i++) {
        float a = TWO_PI_N * (float)i;
        lut_sin[i]  = sinf(a);
        lut_cos[i]  = cosf(a);
        lut_win[i]  = 0.5f - 0.5f * lut_cos[i];
        lut_hsin[i] = sinf(dsp::PI * (float)i / (float)WT_FRAME_LEN);
    }

    for (int tid = 0; tid < WT_FALLBACK_TABLES; tid++) {
        set_clean_name(names_[tid], FALLBACK_NAMES[tid]);

        for (int fi = 0; fi < WT_NUM_FRAMES; fi++) {
            const float m = (float)fi / (float)(WT_NUM_FRAMES - 1); /* 0..1 morph */
            for (int i = 0; i < WT_FRAME_LEN; i++) tmp[i] = 0.0f;

            switch (tid) {
                case 0: { /* RESO SWEEP: Resonant spectral bandpass sweeping harmonics 1..20 */
                    float fc = 1.5f + m * 17.5f;
                    for (int h = 1; h <= 24; h++) {
                        float d = ((float)h - fc) * 0.65f;
                        float g = 1.0f / (1.0f + d * d) + ((h == 1) ? 0.55f : 0.0f);
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                case 1: { /* SQR MORPH: Sine -> band-limited odd-harmonic square */
                    int maxh = 1 + (int)(m * 30.0f);
                    for (int h = 1; h <= maxh; h += 2) {
                        float fade = (h > maxh - 2) ? (0.35f + 0.65f * m) : 1.0f;
                        float g = fade / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                case 2: { /* PWM SWEEP: Band-limited pulse width 50% -> 8% */
                    float duty = 0.50f - m * 0.42f;
                    for (int h = 1; h <= 28; h++) {
                        float g = sinf(dsp::PI * (float)h * duty) / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_cos[(h * i) & 127];
                    }
                    break;
                }
                case 3: { /* SAW SWEEP: Warm LP sine -> crisp 32-harmonic saw */
                    float inv_roll = 1.0f / (0.35f + m * 31.0f);
                    for (int h = 1; h <= 32; h++) {
                        float hr = (float)h * inv_roll;
                        float hr2 = hr * hr;
                        float lp = 1.0f / (1.0f + hr2 * hr2);
                        float g = lp / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                case 4: { /* WAVEFOLD: West-Coast sine folder (1x -> 5.5x fold drive) */
                    float drv = 1.0f + m * 4.5f;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float x = lut_sin[i] * drv;
                        tmp[i] = sinf(x * 1.570796f) * 0.78f + dsp::fast_tanh(x * 0.85f) * 0.28f;
                    }
                    break;
                }
                case 5: { /* DUAL SYNC: Twin resonant sync overtone sweep */
                    float r1 = 1.0f + m * 6.0f;
                    float r2 = 2.0f + m * 9.0f;
                    const float inv_n = 1.0f / (float)WT_FRAME_LEN;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float u = (float)i * inv_n;
                        tmp[i] = (dsp::fast_sin01(u * r1) * 0.65f +
                                  dsp::fast_sin01(u * r2) * 0.35f) * (0.35f + 0.65f * lut_win[i])
                               + lut_sin[i] * (1.0f - m * 0.6f) * 0.5f;
                    }
                    break;
                }
                case 6: { /* VOWEL FORM: Synthetic A-E-I-O-U twin-formant vocal morph */
                    static const float F1[5] = { 3.0f,  2.2f,  1.5f,  2.5f,  1.6f };
                    static const float F2[5] = { 6.5f, 11.0f, 14.5f,  4.8f,  4.0f };
                    float vp = m * 4.0f;
                    int v0 = (int)vp; if (v0 > 3) v0 = 3;
                    float vf = vp - (float)v0;
                    float c1 = F1[v0] + vf * (F1[v0 + 1] - F1[v0]);
                    float c2 = F2[v0] + vf * (F2[v0 + 1] - F2[v0]);
                    for (int h = 1; h <= 22; h++) {
                        float d1 = ((float)h - c1) * 0.90f;
                        float d2 = ((float)h - c2) * 0.55f;
                        float g = 1.0f / (1.0f + d1 * d1) + 0.72f / (1.0f + d2 * d2);
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                case 7: { /* PHASE SYNC: Phase-distorted resonant hard sync */
                    float ratio = 1.0f + m * 7.5f;
                    const float inv_n = 1.0f / (float)WT_FRAME_LEN;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float p = (float)i * inv_n * ratio;
                        p -= (float)((int)p);
                        tmp[i] = (2.0f * p - 1.0f) * lut_hsin[i] * 0.85f + lut_sin[i] * 0.25f;
                    }
                    break;
                }
                case 8: { /* AIR CHIME: Bright crystalline upper harmonics */
                    float shift = 3.0f + m * 14.0f;
                    for (int h = 1; h <= 28; h++) {
                        float d = ((float)h - shift) * 0.45f;
                        float g = ((h == 1) ? (0.85f - 0.5f * m) : 0.0f)
                                + ((h & 1) ? 0.75f : 0.35f) / (1.0f + d * d);
                        float phi = (float)h * 0.4f;
                        float gc = g * cosf(phi), gs = g * sinf(phi);
                        for (int i = 0; i < WT_FRAME_LEN; i++) {
                            int idx = (h * i) & 127;
                            tmp[i] += gc * lut_sin[idx] + gs * lut_cos[idx];
                        }
                    }
                    break;
                }
                case 9: { /* KEYS REED: Warm EP fundamental -> reedy clarinet/sax harmonics */
                    for (int h = 1; h <= 16; h++) {
                        float g_keys = (h == 1) ? 1.0f : ((h == 2) ? 0.32f : ((h == 3) ? 0.14f : 0.03f / (float)h));
                        float g_reed = ((h & 1) ? (0.90f / (float)h) : (0.35f / (float)h)) * (1.0f + 0.5f * sinf((float)h * 0.6f));
                        float g = g_keys * (1.0f - m) + g_reed * m;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                case 10: { /* SUPER SAW: Phase-dispersed thick saw stack */
                    for (int h = 1; h <= 26; h++) {
                        float ph_off = m * (float)(h * h) * 0.19f;
                        float g = 1.0f / (float)h;
                        float gc = g * cosf(ph_off), gs = g * sinf(ph_off);
                        for (int i = 0; i < WT_FRAME_LEN; i++) {
                            int idx = (h * i) & 127;
                            tmp[i] += gc * lut_sin[idx] + gs * lut_cos[idx];
                        }
                    }
                    break;
                }
                case 11: { /* CHOIR AA: Soft airy vocal choir overtone cluster */
                    float f_hi = 4.5f + m * 6.5f;
                    for (int h = 1; h <= 18; h++) {
                        float d1 = ((float)h - 2.0f) * 0.85f;
                        float d2 = ((float)h - f_hi) * 0.65f;
                        float g = (0.95f / (1.0f + d1 * d1) + 0.55f / (1.0f + d2 * d2)) / (0.6f + 0.2f * (float)h);
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                case 12: { /* SILK PAD: Warm even -> odd lush harmonic cross-morph */
                    for (int h = 1; h <= 14; h++) {
                        float g = ((h & 1) ? m : (1.0f - m * 0.7f)) / (float)(h * h) * 2.0f;
                        if (h == 1) g = 0.95f;
                        float phi = (float)h * m * 0.8f;
                        float gc = g * cosf(phi), gs = g * sinf(phi);
                        for (int i = 0; i < WT_FRAME_LEN; i++) {
                            int idx = (h * i) & 127;
                            tmp[i] += gc * lut_sin[idx] + gs * lut_cos[idx];
                        }
                    }
                    break;
                }
                case 13: { /* TINE EP: Glassy Rhodes/DX bell tine -> pure warm body */
                    float tine = 1.0f - m; /* frame 0 = bright tine attack, frame 63 = warm sustain */
                    const float inv_2pi = 1.0f / dsp::TWO_PI;
                    const float inv_n   = 1.0f / (float)WT_FRAME_LEN;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float mod = lut_sin[(7 * i) & 127] * tine * 1.45f;
                        tmp[i] = dsp::fast_sin01((float)i * inv_n + mod * 0.35f * inv_2pi) * 0.78f
                               + lut_sin[(2 * i) & 127] * (0.28f - 0.14f * m)
                               + lut_sin[(3 * i) & 127] * (0.14f * tine)
                               + lut_sin[(9 * i) & 127] * (0.22f * tine * tine);
                    }
                    break;
                }
                case 14: { /* CLAV PLUCK: Crisp funky comb-filtered clavinet */
                    float comb = 0.12f + m * 0.34f;
                    for (int h = 1; h <= 24; h++) {
                        float g = sinf(dsp::PI * (float)h * comb) * (1.0f / (0.4f + 0.25f * (float)h));
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * lut_sin[(h * i) & 127];
                    }
                    break;
                }
                default: { /* 15 FM BELL: Metallic FM ratio sweep -> glassy sine */
                    float idx = (1.0f - m * 0.75f) * 2.8f;
                    int r_int = (m < 0.5f) ? 3 : 5;
                    float xfade = (m < 0.5f) ? (m * 2.0f) : ((m - 0.5f) * 2.0f);
                    const float inv_2pi = 1.0f / dsp::TWO_PI;
                    const float inv_n   = 1.0f / (float)WT_FRAME_LEN;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float u = (float)i * inv_n;
                        float fm1 = dsp::fast_sin01(u + idx * inv_2pi * lut_sin[(3 * i) & 127]);
                        float fm2 = dsp::fast_sin01(u + idx * inv_2pi * lut_sin[(5 * i) & 127]);
                        tmp[i] = (m < 0.5f) ? (fm1 * (1.0f - xfade * 0.5f) + fm2 * (xfade * 0.5f))
                                            : (fm2 * (1.0f - xfade) + dsp::fast_sin01(u + 0.6f * inv_2pi * lut_sin[(r_int * i) & 127]) * xfade);
                    }
                    break;
                }
            }

            /* Remove DC and normalize cleanly to 16-bit headroom */
            float mean = 0.0f;
            for (int i = 0; i < WT_FRAME_LEN; i++) mean += tmp[i];
            mean *= (1.0f / (float)WT_FRAME_LEN);
            float pk = 0.0f;
            for (int i = 0; i < WT_FRAME_LEN; i++) {
                tmp[i] -= mean;
                float a = (tmp[i] < 0.0f) ? -tmp[i] : tmp[i];
                if (a > pk) pk = a;
            }
            float sc = (pk > 1e-4f) ? (31500.0f / pk) : 0.0f;
            for (int i = 0; i < WT_FRAME_LEN; i++) {
                float v = tmp[i] * sc;
                if (v >  32760.0f) v =  32760.0f;
                if (v < -32760.0f) v = -32760.0f;
                tables_[tid][fi][i] = (int16_t)v;
            }
        }
    }
}

void WavetableBank::begin_oem_load() {
    count_         = 0;
    has_contents_  = false;
    has_waldorf_   = false;
    waldorf_start_ = -1;
    user_start_    = -1;
    user_count_    = 0;
}

bool WavetableBank::append_contents_tables(const char names[WT_CONTENTS_TABLES][16],
                                           const int16_t* pcm_24x64x128) {
    if (!names || !pcm_24x64x128) return false;
    if (count_ + WT_CONTENTS_TABLES > WT_MAX_TABLES) return false;
    for (int t = 0; t < WT_CONTENTS_TABLES; t++) {
        int dst = count_ + t;
        set_clean_name(names_[dst], names[t]);
        if (!names_[dst][0]) set_clean_name(names_[dst], "WAVE");
        memcpy(tables_[dst],
               pcm_24x64x128 + (size_t)t * (size_t)(WT_NUM_FRAMES * WT_FRAME_LEN),
               (size_t)(WT_NUM_FRAMES * WT_FRAME_LEN) * sizeof(int16_t));
    }
    count_ += WT_CONTENTS_TABLES;
    has_contents_ = true;
    return true;
}

bool WavetableBank::append_from_pwdd_wtls(const uint8_t* data, uint32_t size) {
    if (!data || size < 0x700u + (uint32_t)(WT_PWDD_TABLES * WT_NUM_FRAMES * WT_FRAME_LEN)) {
        return false;
    }
    if (count_ + WT_PWDD_TABLES > WT_MAX_TABLES) return false;
    if (data[0] != 'W' || data[1] != 'T' || data[2] != 'L' || data[3] != 'S') return false;

    uint32_t hdr_sz = rd32_le(data + 4);
    uint32_t count  = rd32_le(data + 12);
    if (count < (uint32_t)WT_PWDD_TABLES || hdr_sz < 64u || hdr_sz > 0x2000u) return false;

    /* Payload starts at 256-byte boundary immediately following WTLS header (0x688 -> 0x700) */
    uint32_t payload_base = (hdr_sz + 255u) & ~255u;
    if (payload_base + (uint32_t)(WT_PWDD_TABLES * 0x2000u) > size) return false;

    /* Parse all 16 WTDT entries (WTNM name + WTPL offset/len) */
    char     parsed_names[WT_PWDD_TABLES][16];
    uint32_t parsed_off[WT_PWDD_TABLES];
    uint32_t pos = 16u;

    for (int t = 0; t < WT_PWDD_TABLES; t++) {
        if (pos + 16u > hdr_sz) return false;
        if (data[pos] != 'W' || data[pos + 1] != 'T' || data[pos + 2] != 'D' || data[pos + 3] != 'T') return false;
        uint32_t esz  = rd32_le(data + pos + 4);
        uint32_t esub = rd32_le(data + pos + 12);
        if (esz < 16u || pos + esz > hdr_sz) return false;

        parsed_names[t][0] = '\0';
        parsed_off[t] = (uint32_t)t * 0x2000u;
        uint32_t epos = pos + 16u;
        for (uint32_t s = 0; s < esub && epos + 16u <= pos + esz; s++) {
            uint32_t ssz = rd32_le(data + epos + 4);
            if (ssz < 16u || epos + ssz > pos + esz) break;
            const uint8_t* sp = data + epos + 16u;
            uint32_t plen = ssz - 16u;
            if (data[epos] == 'W' && data[epos + 1] == 'T' && data[epos + 2] == 'N' && data[epos + 3] == 'M') {
                char tmpn[32];
                uint32_t cl = (plen < 31u) ? plen : 31u;
                memcpy(tmpn, sp, cl);
                tmpn[cl] = '\0';
                set_clean_name(parsed_names[t], tmpn);
            } else if (data[epos] == 'W' && data[epos + 1] == 'T' && data[epos + 2] == 'P' && data[epos + 3] == 'L' && plen >= 8u) {
                uint32_t rel_off = rd32_le(sp);
                uint32_t rel_len = rd32_le(sp + 4);
                if (rel_len != (uint32_t)(WT_NUM_FRAMES * WT_FRAME_LEN)) return false;
                if (payload_base + rel_off + rel_len > size) return false;
                parsed_off[t] = rel_off;
            }
            epos += ssz;
        }
        if (!parsed_names[t][0]) set_clean_name(parsed_names[t], FALLBACK_NAMES[t]);
        pos += esz;
    }

    /* Decode all 16 authentic 64 x 128 uint8 wavetables into 16-bit signed DDR2 RAM
     * (per-frame DC centered + per-table peak normalized so quiet tables like MW Sync & V 3 Aa 55 hit full volume!) */
    for (int t = 0; t < WT_PWDD_TABLES; t++) {
        int dst = count_ + t;
        memcpy(names_[dst], parsed_names[t], 16);
        const uint8_t* src_tbl = data + payload_base + parsed_off[t];
        int32_t tbl_pk = 1;
        for (int f = 0; f < WT_NUM_FRAMES; f++) {
            const uint8_t* row = src_tbl + f * WT_FRAME_LEN;
            int32_t sum = 0;
            for (int i = 0; i < WT_FRAME_LEN; i++) sum += (int32_t)row[i];
            int32_t dc = sum / WT_FRAME_LEN;
            for (int i = 0; i < WT_FRAME_LEN; i++) {
                int32_t v = (int32_t)row[i] - dc;
                int32_t a = (v < 0) ? -v : v;
                if (a > tbl_pk) tbl_pk = a;
            }
        }
        float scale = 31500.0f / (float)tbl_pk;
        for (int f = 0; f < WT_NUM_FRAMES; f++) {
            const uint8_t* row = src_tbl + f * WT_FRAME_LEN;
            int32_t sum = 0;
            for (int i = 0; i < WT_FRAME_LEN; i++) sum += (int32_t)row[i];
            int32_t dc = sum / WT_FRAME_LEN;
            for (int i = 0; i < WT_FRAME_LEN; i++) {
                float fv = (float)((int32_t)row[i] - dc) * scale;
                if (fv >  32760.0f) fv =  32760.0f;
                if (fv < -32760.0f) fv = -32760.0f;
                tables_[dst][f][i] = (int16_t)fv;
            }
        }
    }

    waldorf_start_ = count_;
    count_ += WT_PWDD_TABLES;
    has_waldorf_ = true;
    return true;
}

void WavetableBank::finish_oem_load() {
    if (count_ <= 0) init_fallback();
}

static float read_wav_mono_sample(const uint8_t* data, uint32_t sample_idx,
                                  uint16_t audio_fmt, uint16_t channels, uint16_t bps) {
    const uint32_t bps_bytes = (uint32_t)(bps >> 3);
    const uint8_t* p = data + sample_idx * (uint32_t)channels * bps_bytes;
    float sum = 0.0f;
    for (uint16_t ch = 0; ch < channels; ch++) {
        const uint8_t* cp = p + (uint32_t)ch * bps_bytes;
        float v = 0.0f;
        if (audio_fmt == 3u && bps == 32u) {
            uint32_t u = rd32_le(cp);
            memcpy(&v, &u, sizeof(float));
            if (!(v >= -100.0f && v <= 100.0f)) v = 0.0f; /* guard NaN/Inf safely */
        } else if (audio_fmt == 1u && bps == 16u) {
            int16_t s = (int16_t)rd16_le(cp);
            v = (float)s * (1.0f / 32768.0f);
        } else if (audio_fmt == 1u && bps == 24u) {
            int32_t s = ((int32_t)cp[0] << 8) | ((int32_t)cp[1] << 16) | ((int32_t)cp[2] << 24);
            v = (float)(s >> 8) * (1.0f / 8388608.0f);
        } else if (audio_fmt == 1u && bps == 32u) {
            int32_t s = (int32_t)rd32_le(cp);
            v = (float)s * (1.0f / 2147483648.0f);
        }
        sum += v;
    }
    return (channels > 1u) ? (sum * 0.5f) : sum;
}

static void resample_wav_frame_128(const uint8_t* data, uint32_t frame_start_sample, uint32_t frame_len,
                                   uint16_t audio_fmt, uint16_t channels, uint16_t bps,
                                   float out128[WT_FRAME_LEN]) {
    if (frame_len >= (uint32_t)WT_FRAME_LEN && (frame_len % (uint32_t)WT_FRAME_LEN) == 0u) {
        /* Exact anti-aliased box-average decimation (handles Serum 2048/1024/512/256/128!) */
        const uint32_t ratio = frame_len / (uint32_t)WT_FRAME_LEN;
        const float inv_r = 1.0f / (float)ratio;
        for (int i = 0; i < WT_FRAME_LEN; i++) {
            float acc = 0.0f;
            const uint32_t base = frame_start_sample + (uint32_t)i * ratio;
            for (uint32_t k = 0u; k < ratio; k++) {
                acc += read_wav_mono_sample(data, base + k, audio_fmt, channels, bps);
            }
            out128[i] = acc * inv_r;
        }
    } else {
        /* Arbitrary frame length (e.g. 600-sample AKWF single-cycle): clean linear interpolation */
        const float step = (float)frame_len / (float)WT_FRAME_LEN;
        for (int i = 0; i < WT_FRAME_LEN; i++) {
            float pos = (float)i * step;
            uint32_t i0 = (uint32_t)pos;
            if (i0 >= frame_len) i0 = frame_len - 1u;
            uint32_t i1 = (i0 + 1u < frame_len) ? (i0 + 1u) : 0u;
            float frac = pos - (float)i0;
            float a = read_wav_mono_sample(data, frame_start_sample + i0, audio_fmt, channels, bps);
            float b = read_wav_mono_sample(data, frame_start_sample + i1, audio_fmt, channels, bps);
            out128[i] = a + frac * (b - a);
        }
    }
}

bool WavetableBank::decode_serum_wav(const uint8_t* wav_data, uint32_t wav_size,
                                     int16_t out_pcm[WT_NUM_FRAMES * WT_FRAME_LEN]) {
    if (!wav_data || !out_pcm || wav_size < 44u) return false;
    if (wav_data[0] != 'R' || wav_data[1] != 'I' || wav_data[2] != 'F' || wav_data[3] != 'F') return false;
    if (wav_data[8] != 'W' || wav_data[9] != 'A' || wav_data[10] != 'V' || wav_data[11] != 'E') return false;

    uint16_t audio_fmt = 0u, channels = 0u, bps = 0u;
    uint32_t clm_frame_len = 0u;
    const uint8_t* pcm_ptr = nullptr;
    uint32_t pcm_bytes = 0u;

    uint32_t pos = 12u;
    while (pos + 8u <= wav_size) {
        const uint8_t* cid = wav_data + pos;
        uint32_t csz = rd32_le(wav_data + pos + 4u);
        uint32_t pay_off = pos + 8u;
        uint32_t avail = (pay_off <= wav_size) ? (wav_size - pay_off) : 0u;
        if (csz < avail) avail = csz;
        const uint8_t* pay = wav_data + pay_off;

        if (cid[0] == 'f' && cid[1] == 'm' && cid[2] == 't' && cid[3] == ' ' && avail >= 16u) {
            audio_fmt = rd16_le(pay + 0u);
            channels  = rd16_le(pay + 2u);
            bps       = rd16_le(pay + 14u);
            if (audio_fmt == 0xFFFEu && avail >= 40u) {
                audio_fmt = rd16_le(pay + 24u); /* WAVE_FORMAT_EXTENSIBLE SubFormat (1=PCM, 3=Float) */
            }
        } else if (cid[0] == 'c' && cid[1] == 'l' && cid[2] == 'm' && cid[3] == ' ' && avail >= 6u) {
            /* Xfer Serum metadata chunk: "<!>2048 00000000 wavetable (xferrecords.com)" */
            if (pay[0] == '<' && pay[1] == '!' && pay[2] == '>') {
                uint32_t val = 0u;
                for (uint32_t i = 3u; i < avail && pay[i] >= '0' && pay[i] <= '9'; i++) {
                    val = val * 10u + (uint32_t)(pay[i] - '0');
                    if (val > 65536u) break;
                }
                if (val >= 16u && val <= 16384u) clm_frame_len = val;
            }
        } else if (cid[0] == 'd' && cid[1] == 'a' && cid[2] == 't' && cid[3] == 'a') {
            pcm_ptr   = pay;
            pcm_bytes = avail;
        }

        uint32_t step = 8u + csz + (csz & 1u);
        if (step < 8u || pos + step <= pos) break;
        pos += step;
    }

    if (!pcm_ptr || pcm_bytes < 32u || channels < 1u || channels > 2u) return false;
    const bool fmt_ok = (audio_fmt == 3u && bps == 32u) ||
                        (audio_fmt == 1u && (bps == 16u || bps == 24u || bps == 32u));
    if (!fmt_ok) return false;

    const uint32_t stride = (uint32_t)channels * (uint32_t)(bps >> 3);
    if (stride == 0u) return false;
    const uint32_t total_samples = pcm_bytes / stride;
    if (total_samples < 16u) return false;

    /* Determine samples per wavetable frame (prefer Serum `clm `, else standard 2048-sample Serum!) */
    uint32_t frame_len = 0u;
    if (clm_frame_len >= 16u && total_samples >= clm_frame_len) {
        frame_len = clm_frame_len;
    } else if (total_samples >= 2048u) {
        frame_len = 2048u;
    } else if (total_samples >= 1024u) {
        frame_len = 1024u;
    } else if (total_samples >= 512u) {
        frame_len = 512u;
    } else if (total_samples >= 256u) {
        frame_len = 256u;
    } else if (total_samples >= 128u) {
        frame_len = 128u;
    } else {
        frame_len = total_samples;
    }

    const uint32_t num_src_frames = total_samples / frame_len;
    if (num_src_frames == 0u) return false;

    /* Static scratch in .far DDR2 (zero stack bloat on C6748!) */
    static float s_fbuf[WT_NUM_FRAMES][WT_FRAME_LEN];
    static float s_row_a[WT_FRAME_LEN];
    static float s_row_b[WT_FRAME_LEN];

    float tbl_pk = 1e-5f;
    if (num_src_frames == 1u) {
        resample_wav_frame_128(pcm_ptr, 0u, frame_len, audio_fmt, channels, bps, s_row_a);
        for (int fi = 0; fi < WT_NUM_FRAMES; fi++) {
            memcpy(s_fbuf[fi], s_row_a, sizeof(s_row_a));
        }
    } else if (num_src_frames >= (uint32_t)WT_NUM_FRAMES) {
        for (int fi = 0; fi < WT_NUM_FRAMES; fi++) {
            uint32_t src_f = ((uint32_t)fi * (num_src_frames - 1u) + 31u) / (uint32_t)(WT_NUM_FRAMES - 1);
            resample_wav_frame_128(pcm_ptr, src_f * frame_len, frame_len, audio_fmt, channels, bps, s_fbuf[fi]);
        }
    } else {
        /* Smooth linear frame interpolation when source has 2..63 frames (e.g. 4-frame Basic Shapes!) */
        uint32_t cached_a = 0xFFFFFFFFu, cached_b = 0xFFFFFFFFu;
        for (int fi = 0; fi < WT_NUM_FRAMES; fi++) {
            float pos_f = ((float)fi * (float)(num_src_frames - 1u)) / (float)(WT_NUM_FRAMES - 1);
            uint32_t f0 = (uint32_t)pos_f;
            if (f0 >= num_src_frames - 1u) f0 = num_src_frames - 2u;
            uint32_t f1 = f0 + 1u;
            float frac = pos_f - (float)f0;
            if (cached_a != f0) {
                resample_wav_frame_128(pcm_ptr, f0 * frame_len, frame_len, audio_fmt, channels, bps, s_row_a);
                cached_a = f0;
            }
            if (cached_b != f1) {
                resample_wav_frame_128(pcm_ptr, f1 * frame_len, frame_len, audio_fmt, channels, bps, s_row_b);
                cached_b = f1;
            }
            for (int i = 0; i < WT_FRAME_LEN; i++) {
                s_fbuf[fi][i] = s_row_a[i] + frac * (s_row_b[i] - s_row_a[i]);
            }
        }
    }

    /* Per-frame DC removal + per-table peak normalization */
    for (int fi = 0; fi < WT_NUM_FRAMES; fi++) {
        float mean = 0.0f;
        for (int i = 0; i < WT_FRAME_LEN; i++) mean += s_fbuf[fi][i];
        mean *= (1.0f / (float)WT_FRAME_LEN);
        for (int i = 0; i < WT_FRAME_LEN; i++) {
            float v = s_fbuf[fi][i] - mean;
            s_fbuf[fi][i] = v;
            float a = (v < 0.0f) ? -v : v;
            if (a > tbl_pk) tbl_pk = a;
        }
    }
    if (tbl_pk <= 1e-4f) return false; /* Reject pure-silence / corrupt files */

    const float scale = 31500.0f / tbl_pk;
    for (int fi = 0; fi < WT_NUM_FRAMES; fi++) {
        int16_t* dst_row = out_pcm + fi * WT_FRAME_LEN;
        for (int i = 0; i < WT_FRAME_LEN; i++) {
            float v = s_fbuf[fi][i] * scale;
            if (v >  32760.0f) v =  32760.0f;
            if (v < -32760.0f) v = -32760.0f;
            dst_row[i] = (int16_t)v;
        }
    }
    return true;
}

bool WavetableBank::append_user_tables(int num_user, const char names[][16], const int16_t* pcm_nx64x128) {
    if (num_user <= 0 || !names || !pcm_nx64x128) return false;
    int avail = WT_MAX_TABLES - count_;
    if (avail <= 0) return false;
    if (num_user > avail) num_user = avail;

    user_start_ = count_;
    for (int t = 0; t < num_user; t++) {
        int dst = count_ + t;
        set_clean_name(names_[dst], names[t]);
        if (!names_[dst][0]) set_clean_name(names_[dst], "USER WT");
        memcpy(tables_[dst],
               pcm_nx64x128 + (size_t)t * (size_t)(WT_NUM_FRAMES * WT_FRAME_LEN),
               (size_t)(WT_NUM_FRAMES * WT_FRAME_LEN) * sizeof(int16_t));
    }
    count_ += num_user;
    user_count_ = num_user;
    return true;
}

int16_t* WavetableBank::reserve_user_slot_pcm(int rel_idx) {
    if (rel_idx < 0 || count_ + rel_idx >= WT_MAX_TABLES) return nullptr;
    return &tables_[count_ + rel_idx][0][0];
}

void WavetableBank::set_user_slot_name(int rel_idx, const char* name) {
    if (rel_idx < 0 || count_ + rel_idx >= WT_MAX_TABLES) return;
    int dst = count_ + rel_idx;
    set_clean_name(names_[dst], name);
    if (!names_[dst][0]) set_clean_name(names_[dst], "USER WT");
}

void WavetableBank::commit_user_tables(int num_user) {
    if (num_user <= 0) return;
    int avail = WT_MAX_TABLES - count_;
    if (num_user > avail) num_user = avail;
    if (num_user <= 0) return;
    user_start_ = count_;
    count_ += num_user;
    user_count_ = num_user;
}

const int16_t* WavetableBank::table_pcm(int table_idx) {
    if (table_idx < 0 || table_idx >= count_) return nullptr;
    return &tables_[table_idx][0][0];
}

const char* WavetableBank::table_name(int table_idx) {
    if (count_ <= 0) return "WAVE";
    if (table_idx < 0) table_idx = 0;
    else if (table_idx >= count_) table_idx = count_ - 1;
    return names_[table_idx];
}

} // namespace elz
