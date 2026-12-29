#include "wavetable_bank.h"
#include "dsp_math.h"
#include <math.h>
#include <string.h>

namespace elz {

/* Runtime DDR2 Wavetable RAM Bank (640 KiB in .far BSS -> 0 bytes in ELZBOOT.BIN!) */
int16_t WavetableBank::tables_[WT_MAX_TABLES][WT_NUM_FRAMES][WT_FRAME_LEN];
char    WavetableBank::names_[WT_MAX_TABLES][16];
int     WavetableBank::count_        = WT_FALLBACK_TABLES;
bool    WavetableBank::has_contents_ = false;
bool    WavetableBank::has_waldorf_  = false;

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

static inline uint32_t rd32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void WavetableBank::init_fallback() {
    has_contents_ = false;
    has_waldorf_  = false;
    count_        = WT_FALLBACK_TABLES;
    float tmp[WT_FRAME_LEN];
    const float TWO_PI_N = dsp::TWO_PI / (float)WT_FRAME_LEN;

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
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 1: { /* SQR MORPH: Sine -> band-limited odd-harmonic square */
                    int maxh = 1 + (int)(m * 30.0f);
                    for (int h = 1; h <= maxh; h += 2) {
                        float fade = (h > maxh - 2) ? (0.35f + 0.65f * m) : 1.0f;
                        float g = fade / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 2: { /* PWM SWEEP: Band-limited pulse width 50% -> 8% */
                    float duty = 0.50f - m * 0.42f;
                    for (int h = 1; h <= 28; h++) {
                        float g = sinf(dsp::PI * (float)h * duty) / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * cosf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 3: { /* SAW SWEEP: Warm LP sine -> crisp 32-harmonic saw */
                    float roll = 0.35f + m * 31.0f;
                    for (int h = 1; h <= 32; h++) {
                        float lp = 1.0f / (1.0f + powf((float)h / roll, 4.0f));
                        float g = lp / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 4: { /* WAVEFOLD: West-Coast sine folder (1x -> 5.5x fold drive) */
                    float drv = 1.0f + m * 4.5f;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float x = sinf(TWO_PI_N * (float)i) * drv;
                        tmp[i] = sinf(x * 1.570796f) * 0.78f + dsp::fast_tanh(x * 0.85f) * 0.28f;
                    }
                    break;
                }
                case 5: { /* DUAL SYNC: Twin resonant sync overtone sweep */
                    float r1 = 1.0f + m * 6.0f;
                    float r2 = 2.0f + m * 9.0f;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float u = (float)i / (float)WT_FRAME_LEN;
                        float win = 0.5f - 0.5f * cosf(dsp::TWO_PI * u);
                        tmp[i] = (sinf(dsp::TWO_PI * u * r1) * 0.65f +
                                  sinf(dsp::TWO_PI * u * r2) * 0.35f) * (0.35f + 0.65f * win)
                               + sinf(dsp::TWO_PI * u) * (1.0f - m * 0.6f) * 0.5f;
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
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 7: { /* PHASE SYNC: Phase-distorted resonant hard sync */
                    float ratio = 1.0f + m * 7.5f;
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float u = (float)i / (float)WT_FRAME_LEN;
                        float p = u * ratio;
                        p -= (float)((int)p);
                        float win = sinf(dsp::PI * u);
                        tmp[i] = (2.0f * p - 1.0f) * win * 0.85f + sinf(dsp::TWO_PI * u) * 0.25f;
                    }
                    break;
                }
                case 8: { /* AIR CHIME: Bright crystalline upper harmonics */
                    float shift = 3.0f + m * 14.0f;
                    for (int h = 1; h <= 28; h++) {
                        float d = ((float)h - shift) * 0.45f;
                        float g = ((h == 1) ? (0.85f - 0.5f * m) : 0.0f)
                                + ((h & 1) ? 0.75f : 0.35f) / (1.0f + d * d);
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i) + (float)h * 0.4f);
                    }
                    break;
                }
                case 9: { /* KEYS REED: Warm EP fundamental -> reedy clarinet/sax harmonics */
                    for (int h = 1; h <= 16; h++) {
                        float g_keys = (h == 1) ? 1.0f : ((h == 2) ? 0.32f : ((h == 3) ? 0.14f : 0.03f / (float)h));
                        float g_reed = ((h & 1) ? (0.90f / (float)h) : (0.35f / (float)h)) * (1.0f + 0.5f * sinf((float)h * 0.6f));
                        float g = g_keys * (1.0f - m) + g_reed * m;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 10: { /* SUPER SAW: Phase-dispersed thick saw stack */
                    for (int h = 1; h <= 26; h++) {
                        float ph_off = m * (float)(h * h) * 0.19f;
                        float g = 1.0f / (float)h;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i) + ph_off);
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
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                case 12: { /* SILK PAD: Warm even -> odd lush harmonic cross-morph */
                    for (int h = 1; h <= 14; h++) {
                        float g = ((h & 1) ? m : (1.0f - m * 0.7f)) / (float)(h * h) * 2.0f;
                        if (h == 1) g = 0.95f;
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i) + (float)h * m * 0.8f);
                    }
                    break;
                }
                case 13: { /* TINE EP: Glassy Rhodes/DX bell tine -> pure warm body */
                    float tine = 1.0f - m; /* frame 0 = bright tine attack, frame 63 = warm sustain */
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float p = TWO_PI_N * (float)i;
                        float mod = sinf(p * 7.0f) * tine * 1.45f;
                        tmp[i] = sinf(p + mod * 0.35f) * 0.78f
                               + sinf(p * 2.0f) * (0.28f - 0.14f * m)
                               + sinf(p * 3.0f) * (0.14f * tine)
                               + sinf(p * 9.0f) * (0.22f * tine * tine);
                    }
                    break;
                }
                case 14: { /* CLAV PLUCK: Crisp funky comb-filtered clavinet */
                    float comb = 0.12f + m * 0.34f;
                    for (int h = 1; h <= 24; h++) {
                        float g = sinf(dsp::PI * (float)h * comb) * (1.0f / (0.4f + 0.25f * (float)h));
                        for (int i = 0; i < WT_FRAME_LEN; i++)
                            tmp[i] += g * sinf(TWO_PI_N * (float)(h * i));
                    }
                    break;
                }
                default: { /* 15 FM BELL: Metallic FM ratio sweep -> glassy sine */
                    float idx = (1.0f - m * 0.75f) * 2.8f;
                    float ratio = (m < 0.5f) ? 3.0f : 5.0f;
                    float xfade = (m < 0.5f) ? (m * 2.0f) : ((m - 0.5f) * 2.0f);
                    for (int i = 0; i < WT_FRAME_LEN; i++) {
                        float p = TWO_PI_N * (float)i;
                        float fm1 = sinf(p + idx * sinf(p * 3.0f));
                        float fm2 = sinf(p + idx * sinf(p * 5.0f));
                        tmp[i] = (m < 0.5f) ? (fm1 * (1.0f - xfade * 0.5f) + fm2 * (xfade * 0.5f))
                                            : (fm2 * (1.0f - xfade) + sinf(p + 0.6f * sinf(p * ratio)) * xfade);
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
    count_        = 0;
    has_contents_ = false;
    has_waldorf_  = false;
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

    count_ += WT_PWDD_TABLES;
    has_waldorf_ = true;
    return true;
}

void WavetableBank::finish_oem_load() {
    if (count_ <= 0) init_fallback();
}

const char* WavetableBank::table_name(int table_idx) {
    if (count_ <= 0) return "WAVE";
    if (table_idx < 0) table_idx = 0;
    else if (table_idx >= count_) table_idx = count_ - 1;
    return names_[table_idx];
}

} // namespace elz
