#include "multisample_bank.h"
#include "dsp_math.h"
#include <math.h>
#include <string.h>

namespace elz {

int16_t*         MultisampleBank::pool_          = nullptr;
uint32_t         MultisampleBank::pool_cap_      = 0u;
uint32_t         MultisampleBank::builtin_end_   = 0u;
uint32_t         MultisampleBank::active_end_    = 0u;
char             MultisampleBank::inst_names_[MS_MAX_INSTS][16];
elz_sd_ms_inst_t MultisampleBank::sd_insts_[MS_MAX_INSTS];
int              MultisampleBank::sd_saved_cnt_  = 0;
bool             MultisampleBank::sd_has_draft_  = false;
elz_sd_ms_inst_t MultisampleBank::sd_draft_entry_;
int              MultisampleBank::draft_slot_    = -1;
int              MultisampleBank::empty_slot_    = MS_BUILTIN_INSTS;
int              MultisampleBank::inst_count_    = MS_BUILTIN_INSTS + 1;
int              MultisampleBank::active_inst_   = 0;
volatile bool    MultisampleBank::active_ready_  = false;
MultiZone        MultisampleBank::builtin_zones_[MS_BUILTIN_INSTS][16];
int              MultisampleBank::builtin_zone_cnt_[MS_BUILTIN_INSTS];
int              MultisampleBank::builtin_vel_layers_[MS_BUILTIN_INSTS];
uint32_t         MultisampleBank::builtin_pool_off_[MS_BUILTIN_INSTS];
bool             MultisampleBank::builtin_built_[MS_BUILTIN_INSTS];
MultiZone        MultisampleBank::active_zones_[MS_MAX_ZONES];
elz_sd_ms_file_t MultisampleBank::active_zone_files_[MS_MAX_ZONES];
int              MultisampleBank::active_zone_cnt_   = 0;
int              MultisampleBank::active_vel_layers_ = 3;
MultiStreamSlot  MultisampleBank::streams_[MS_MAX_STREAMS];
MultiZone        MultisampleBank::ram_draft_zones_[MS_MAX_ZONES];
elz_sd_ms_file_t MultisampleBank::ram_draft_files_[MS_MAX_ZONES];
int              MultisampleBank::ram_draft_cnt_        = 0;
int              MultisampleBank::ram_draft_vel_layers_ = 1;
uint32_t         MultisampleBank::draft_pool_start_     = 0u;
bool             MultisampleBank::has_ram_draft_        = false;
volatile uint8_t MultisampleBank::last_hit_note_     = 60u;
volatile uint8_t MultisampleBank::last_hit_vel_      = 96u;
volatile uint8_t MultisampleBank::last_hit_raw_vel_  = 96u;
volatile uint8_t MultisampleBank::last_hit_layer_    = 1u;
volatile bool    MultisampleBank::last_hit_silent_   = false;
volatile int     MultisampleBank::last_zone_idx_     = 0;

uint64_t         MultisampleBank::armed_mask_            = 0ULL;
uint64_t         MultisampleBank::rec_armed_mask_        = 0ULL;
bool             MultisampleBank::rec_was_auto_armed_    = false;
volatile bool    MultisampleBank::live_rec_active_       = false;
bool             MultisampleBank::live_workspace_active_ = false;
bool             MultisampleBank::live_dirty_            = false;
int              MultisampleBank::rec_target_zone_       = -1;
uint8_t          MultisampleBank::rec_root_note_         = 60u;
uint8_t          MultisampleBank::rec_layer_mode_        = 1u;
uint8_t          MultisampleBank::rec_lo_key_            = 0u;
uint8_t          MultisampleBank::rec_hi_key_            = 127u;
uint8_t          MultisampleBank::rec_lo_vel_            = 0u;
uint8_t          MultisampleBank::rec_hi_vel_            = 127u;
uint8_t          MultisampleBank::rec_vel_layer_         = 0u;
uint32_t         MultisampleBank::rec_start_off_         = 0u;
volatile uint32_t MultisampleBank::rec_pos_              = 0u;
uint32_t         MultisampleBank::rec_max_len_           = 0u;

static void copy_name16(char dst[16], const char* src) {
    int i = 0;
    while (src && src[i] && i < 15) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static inline uint16_t rd16_le(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool ci_starts_with(const char* s, const char* pref) {
    while (*pref) {
        char a = *s++, b = *pref++;
        if (a >= 'A' && a <= 'Z') a = (char)(a + ('a' - 'A'));
        if (b >= 'A' && b <= 'Z') b = (char)(b + ('a' - 'A'));
        if (a != b) return false;
    }
    return true;
}

static bool ci_contains(const char* hay, const char* needle) {
    for (int i = 0; hay[i]; i++) {
        if (ci_starts_with(hay + i, needle)) return true;
    }
    return false;
}

static bool ci_eq(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb + ('a' - 'A'));
        if (ca != cb) return false;
    }
    return (*a == '\0' && *b == '\0');
}

/* Parse MIDI note from token like "C3", "F#4", "Bb2", "60" -> returns 0..127 or -1 */
static int parse_note_token(const char* s) {
    if (!s || !s[0]) return -1;
    /* Pure numeric MIDI note 0..127 */
    if (s[0] >= '0' && s[0] <= '9') {
        int v = 0, n = 0;
        while (s[n] >= '0' && s[n] <= '9' && n < 4) { v = v * 10 + (s[n] - '0'); n++; }
        if (n > 0 && s[n] == '\0' && v >= 0 && v <= 127) return v;
        return -1;
    }
    char ch = s[0];
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - ('a' - 'A'));
    int pc = -1;
    switch (ch) {
        case 'C': pc = 0; break; case 'D': pc = 2; break; case 'E': pc = 4; break;
        case 'F': pc = 5; break; case 'G': pc = 7; break; case 'A': pc = 9; break;
        case 'B': pc = 11; break; default: return -1;
    }
    int idx = 1;
    if (s[idx] == '#' || s[idx] == 's' || s[idx] == 'S') { pc += 1; idx++; }
    else if (s[idx] == 'b') { pc -= 1; idx++; }
    int sign = 1;
    if (s[idx] == '-') { sign = -1; idx++; }
    if (s[idx] < '0' || s[idx] > '9') return -1;
    int oct = s[idx] - '0';
    idx++;
    if (s[idx] != '\0') return -1;
    int midi = (sign * oct + 1) * 12 + pc; /* C4 = 60 standard */
    if (midi < 0 || midi > 127) return -1;
    return midi;
}

/* Scan a filename for an embedded note name (C3, F#4, Bb2) or MIDI number (_060, -60) */
static int extract_root_note_from_filename(const char* fn) {
    char clean[64];
    int n = 0;
    while (fn[n] && n < 63) {
        if (fn[n] == '.' && (fn[n + 1] == 'w' || fn[n + 1] == 'W')) break;
        clean[n] = fn[n];
        n++;
    }
    clean[n] = '\0';

    /* Pass 1: Tokenize on separators ('_', '-', ' ', '.') and prefer explicit note names (C3, F#4, Bb2) */
    int num_fallback = -1;
    int i = 0;
    while (i < n) {
        while (i < n && (clean[i] == '_' || clean[i] == '-' || clean[i] == ' ' || clean[i] == '.')) i++;
        int start = i;
        while (i < n && clean[i] != '_' && clean[i] != '-' && clean[i] != ' ' && clean[i] != '.') i++;
        int len = i - start;
        if (len >= 2 && len <= 4) {
            char tok[8];
            for (int k = 0; k < len; k++) tok[k] = clean[start + k];
            tok[len] = '\0';
            if (tok[0] >= '0' && tok[0] <= '9') {
                int mv = parse_note_token(tok);
                if (mv >= 21 && mv <= 108) num_fallback = mv;
            } else {
                int mv = parse_note_token(tok);
                if (mv >= 12 && mv <= 115) return mv;
            }
        }
    }
    return (num_fallback >= 0) ? num_fallback : 60;
}

/* Extract velocity tier hint (0..127 rank) from filename: v1..v4, soft/med/hard, pp/mp/mf/ff, v040..v127 */
static int extract_vel_rank_from_filename(const char* fn) {
    if (ci_contains(fn, "_pp") || ci_contains(fn, "-pp") || ci_contains(fn, "soft") || ci_contains(fn, "vel1") || ci_contains(fn, "_v1")) return 25;
    if (ci_contains(fn, "_mp") || ci_contains(fn, "-mp") || ci_contains(fn, "med")  || ci_contains(fn, "vel2") || ci_contains(fn, "_v2")) return 64;
    if (ci_contains(fn, "_mf") || ci_contains(fn, "-mf") || ci_contains(fn, "loud") || ci_contains(fn, "vel3") || ci_contains(fn, "_v3")) return 98;
    if (ci_contains(fn, "_ff") || ci_contains(fn, "-ff") || ci_contains(fn, "hard") || ci_contains(fn, "vel4") || ci_contains(fn, "_v4")) return 124;

    /* Check explicit v### pattern (e.g. _v040, _v090, _v127) */
    for (int i = 0; fn[i] && fn[i + 1]; i++) {
        if ((fn[i] == 'v' || fn[i] == 'V') && fn[i + 1] >= '0' && fn[i + 1] <= '9') {
            if (i == 0 || fn[i - 1] == '_' || fn[i - 1] == '-' || fn[i - 1] == ' ') {
                int v = 0, d = 0;
                while (fn[i + 1 + d] >= '0' && fn[i + 1 + d] <= '9' && d < 3) {
                    v = v * 10 + (fn[i + 1 + d] - '0');
                    d++;
                }
                if (v >= 1 && v <= 127) return (v <= 8) ? (v * 15) : v;
            }
        }
    }
    return 100;
}

/* Fast On-Demand Studio Multi-Velocity Instrument Synthesizer (0 B in ROM, 0 ms at boot, ~15 ms when selected!).
 * Uses precomputed harmonic tables & multiplicative decay recurrences (ZERO powf/expf inside sample loops!). */
void MultisampleBank::ensure_builtin_built(int idx) {
    if (idx < 0 || idx >= MS_BUILTIN_INSTS || builtin_built_[idx]) return;
    builtin_built_[idx] = true;
    builtin_zone_cnt_[idx] = 0;

    static const uint8_t ROOTS[4]   = { 48u, 55u, 62u, 69u }; /* C3, G3, D4, A4 */
    static const uint8_t LO_KEYS[4] = {  0u, 52u, 59u, 66u };
    static const uint8_t HI_KEYS[4] = { 51u, 58u, 65u, 127u };

    if (!pool_ || pool_cap_ < 100000u) {
        builtin_vel_layers_[idx] = 1;
        return;
    }

    uint32_t cursor = builtin_pool_off_[idx];
    const uint32_t max_builtin = builtin_end_;

    /* Helper: seamlessly crossfade loop tail to guarantee zero-click infinite sustain */
    auto apply_seamless_loop = [](int16_t* dst, uint32_t len, uint32_t l_start, uint32_t l_end) {
        const uint32_t xlen = 1024u;
        if (l_end <= l_start + xlen * 2u || l_end >= len) return;
        const float inv_xlen = 1.0f / (float)xlen;
        for (uint32_t k = 0u; k < xlen; k++) {
            float w = (float)k * inv_xlen;
            float a = (float)dst[l_end - xlen + k];
            float b = (float)dst[l_start - xlen + k];
            dst[l_end - xlen + k] = (int16_t)(a * (1.0f - w) + b * w);
        }
    };

    if (idx == 0) {
        /* ---- 0: VINTAGE EP (3 Velocity Layers x 4 Keys = 12 zones: Soft Bell -> Woody -> Barking Rhodes!) ---- */
        static const uint8_t VLO[3] = { 0u,  56u, 101u };
        static const uint8_t VHI[3] = { 55u, 100u, 127u };
        int zc = 0;
        const uint32_t zlen = 36000u; /* 0.75 s natural Rhodes decay per zone */
        for (int ki = 0; ki < 4; ki++) {
            float f0 = dsp::midi_to_hz((float)ROOTS[ki]);
            float ph_inc = f0 * dsp::INV_SR;
            float ph_inc2 = ph_inc * 2.0f;
            float ph_inc3 = ph_inc * 3.0f;
            float ph_inc7 = ph_inc * 7.015f;
            const float m_body = expf(-(2.6f + 0.35f * (float)ki) * dsp::INV_SR);
            const float m_atk  = expf(-420.0f * dsp::INV_SR);
            const float m_bark = expf(-7.5f * dsp::INV_SR);
            for (int vl = 0; vl < 3; vl++) {
                if (cursor + zlen > max_builtin) break;
                int16_t* dst = pool_ + cursor;
                const float bark = (vl == 0) ? 0.0f : ((vl == 1) ? 0.42f : 1.0f);
                const float tine = (vl == 0) ? 0.14f : ((vl == 1) ? 0.34f : 0.62f);
                const float h2_g = 0.14f + 0.26f * bark;
                const float h3_g = 0.04f + 0.24f * bark;
                const float m_tine = expf(-(18.0f - bark * 5.0f) * dsp::INV_SR);
                const bool  do_bark = (bark > 0.1f);
                const float bark_drv = 1.0f + bark * 0.95f;
                const float bark_norm = 1.0f / (1.0f + bark * 0.38f);
                float e_body = 1.0f, e_atk = 1.0f, e_tine = tine, e_bark = h3_g;
                float p1 = 0.0f, p2 = 0.0f, p3 = 0.0f, p7 = 0.0f;
                for (uint32_t i = 0u; i < zlen; i++) {
                    float env_body = e_body * (1.0f - e_atk);
                    float raw  = (dsp::fast_sin01(p1) + dsp::fast_sin01(p2) * h2_g + dsp::fast_sin01(p3) * e_bark) * env_body
                               + dsp::fast_sin01(p7) * e_tine;
                    if (do_bark) raw = dsp::fast_tanh(raw * bark_drv) * bark_norm;
                    dst[i] = (int16_t)(dsp::clampf(raw * 0.88f, -0.98f, 0.98f) * 32760.0f);
                    p1 += ph_inc;  if (p1 >= 1.0f) p1 -= 1.0f;
                    p2 += ph_inc2; if (p2 >= 1.0f) p2 -= 1.0f;
                    p3 += ph_inc3; if (p3 >= 1.0f) p3 -= 1.0f;
                    p7 += ph_inc7; if (p7 >= 1.0f) p7 -= (float)((int)p7);
                    e_body *= m_body;
                    e_atk  *= m_atk;
                    e_tine *= m_tine;
                    e_bark *= m_bark;
                }
                MultiZone& z = builtin_zones_[0][zc++];
                z = MultiZone{};
                z.pool_offset   = cursor;
                z.length        = zlen;
                z.prebuf_frames = zlen;
                z.loop_start    = 15000u;
                z.loop_end      = 34000u;
                z.sr_ratio      = 1.0f;
                z.gain          = 1.0f;
                z.channels      = 1u;
                z.root_note     = ROOTS[ki];
                z.lo_key        = LO_KEYS[ki];
                z.hi_key        = HI_KEYS[ki];
                z.lo_vel        = VLO[vl];
                z.hi_vel        = VHI[vl];
                z.vel_layer     = (uint8_t)vl;
                z.loop_enabled  = 0u;
                z.is_streaming  = 0u;
                cursor += zlen;
            }
        }
        builtin_zone_cnt_[0]   = zc;
        builtin_vel_layers_[0] = 3;
    } else if (idx == 1) {
        /* ---- 1: TAPE TRON (2 Velocity Layers x 4 Keys = 8 zones: Vintage Mellotron Flute -> Lush Tape Strings!) ---- */
        static const uint8_t VLO[2] = { 0u,  73u };
        static const uint8_t VHI[2] = { 72u, 127u };
        int zc = 0;
        const uint32_t zlen = 32000u; /* 0.67 s seamless looped tape */
        uint32_t rng = 0x5A17C321u;
        const float m_atk = expf(-22.0f * dsp::INV_SR);
        const float w1_inc = 2.1f * dsp::INV_SR;
        const float w2_inc = 5.7f * dsp::INV_SR;
        for (int ki = 0; ki < 4; ki++) {
            float f0 = dsp::midi_to_hz((float)ROOTS[ki]);
            float ph_inc = f0 * dsp::INV_SR;
            for (int vl = 0; vl < 2; vl++) {
                if (cursor + zlen > max_builtin) break;
                int16_t* dst = pool_ + cursor;
                float ph1 = 0.0f, ph2 = 0.13f, ph3 = 0.37f;
                float wp1 = 0.0f, wp2 = 0.0f;
                float e_atk = 1.0f;
                float lp_n = 0.0f;
                for (uint32_t i = 0u; i < zlen; i++) {
                    float wow = 1.0f + 0.0028f * dsp::fast_sin01(wp1) + 0.0012f * dsp::fast_sin01(wp2);
                    wp1 += w1_inc; if (wp1 >= 1.0f) wp1 -= 1.0f;
                    wp2 += w2_inc; if (wp2 >= 1.0f) wp2 -= 1.0f;
                    ph1 += ph_inc * wow;            if (ph1 >= 1.0f) ph1 -= 1.0f;
                    ph2 += ph_inc * 1.0038f * wow;  if (ph2 >= 1.0f) ph2 -= 1.0f;
                    ph3 += ph_inc * 0.9964f * wow;  if (ph3 >= 1.0f) ph3 -= 1.0f;
                    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                    float wn = (float)((int32_t)(rng >> 8) - 8388608) * (1.0f / 8388608.0f);
                    lp_n += 0.16f * (wn - lp_n);
                    float atk = 1.0f - e_atk;
                    e_atk *= m_atk;
                    float raw = 0.0f;
                    if (vl == 0) {
                        raw = (0.72f * dsp::fast_sin01(ph1) + 0.24f * dsp::fast_sin01(ph2 * 2.0f) +
                               0.08f * dsp::fast_sin01(ph3 * 3.0f) + 0.14f * lp_n) * atk;
                    } else {
                        float s1 = 0.55f * dsp::fast_sin01(ph1) + 0.30f * dsp::fast_sin01(ph1 * 2.0f) +
                                   0.18f * dsp::fast_sin01(ph1 * 3.0f) + 0.12f * dsp::fast_sin01(ph1 * 4.0f) +
                                   0.08f * dsp::fast_sin01(ph1 * 5.0f);
                        float s2 = 0.50f * dsp::fast_sin01(ph2) + 0.26f * dsp::fast_sin01(ph2 * 2.0f) +
                                   0.15f * dsp::fast_sin01(ph2 * 3.0f);
                        float s3 = 0.45f * dsp::fast_sin01(ph3) + 0.20f * dsp::fast_sin01(ph3 * 2.0f);
                        raw = dsp::fast_tanh((0.46f * s1 + 0.34f * s2 + 0.30f * s3 + 0.08f * lp_n) * 1.15f) * atk;
                    }
                    dst[i] = (int16_t)(dsp::clampf(raw * 0.85f, -0.98f, 0.98f) * 32760.0f);
                }
                apply_seamless_loop(dst, zlen, 9600u, 30400u);
                MultiZone& z = builtin_zones_[1][zc++];
                z = MultiZone{};
                z.pool_offset   = cursor;
                z.length        = zlen;
                z.prebuf_frames = zlen;
                z.loop_start    = 9600u;
                z.loop_end      = 30400u;
                z.sr_ratio      = 1.0f;
                z.gain          = 1.0f;
                z.channels      = 1u;
                z.root_note     = ROOTS[ki];
                z.lo_key        = LO_KEYS[ki];
                z.hi_key        = HI_KEYS[ki];
                z.lo_vel        = VLO[vl];
                z.hi_vel        = VHI[vl];
                z.vel_layer     = (uint8_t)vl;
                z.loop_enabled  = 1u;
                z.is_streaming  = 0u;
                cursor += zlen;
            }
        }
        builtin_zone_cnt_[1]   = zc;
        builtin_vel_layers_[1] = 2;
    } else {
        /* ---- 2: VEL GRAND (3 Velocity Layers x 4 Keys = 12 zones: Intimate Felt -> Warm Upright -> Bright Concert!) ---- */
        static const uint8_t VLO[3] = { 0u,  56u, 101u };
        static const uint8_t VHI[3] = { 55u, 100u, 127u };
        int zc = 0;
        const uint32_t zlen = 36000u;
        for (int ki = 0; ki < 4; ki++) {
            float f0 = dsp::midi_to_hz((float)ROOTS[ki]);
            float ph_inc = f0 * dsp::INV_SR;
            for (int vl = 0; vl < 3; vl++) {
                if (cursor + zlen > max_builtin) break;
                int16_t* dst = pool_ + cursor;
                const int max_h = (vl == 0) ? 3 : ((vl == 1) ? 6 : 10);
                const float exp_p = (vl == 0) ? 1.85f : ((vl == 1) ? 1.35f : 1.05f);
                const float m_atk = expf(-(vl == 0 ? 180.0f : 650.0f) * dsp::INV_SR);
                float h_inc1[10], h_inc2[10], h_ph1[10], h_ph2[10], h_env[10], h_mul[10];
                for (int h = 0; h < max_h; h++) {
                    int hn = h + 1;
                    float hf = (float)hn * (1.0f + 0.00018f * (float)(hn * hn));
                    h_inc1[h] = ph_inc * hf;
                    h_inc2[h] = h_inc1[h] * 1.0009f;
                    h_ph1[h]  = 0.0f;
                    h_ph2[h]  = 0.0f;
                    h_env[h]  = 1.0f / powf((float)hn, exp_p);
                    h_mul[h]  = expf(-(2.2f + 0.65f * (float)hn + 0.25f * (float)ki) * dsp::INV_SR);
                }
                float e_atk = 1.0f;
                for (uint32_t i = 0u; i < zlen; i++) {
                    float atk = 1.0f - e_atk;
                    e_atk *= m_atk;
                    float sum = 0.0f;
                    for (int h = 0; h < max_h; h++) {
                        sum += (dsp::fast_sin01(h_ph1[h]) + 0.55f * dsp::fast_sin01(h_ph2[h])) * h_env[h];
                        h_ph1[h] += h_inc1[h]; if (h_ph1[h] >= 1.0f) h_ph1[h] -= 1.0f;
                        h_ph2[h] += h_inc2[h]; if (h_ph2[h] >= 1.0f) h_ph2[h] -= 1.0f;
                        h_env[h] *= h_mul[h];
                    }
                    float raw = dsp::fast_tanh(sum * 0.62f * atk);
                    dst[i] = (int16_t)(dsp::clampf(raw * 0.90f, -0.98f, 0.98f) * 32760.0f);
                }
                MultiZone& z = builtin_zones_[2][zc++];
                z = MultiZone{};
                z.pool_offset   = cursor;
                z.length        = zlen;
                z.prebuf_frames = zlen;
                z.loop_start    = 15000u;
                z.loop_end      = 34000u;
                z.sr_ratio      = 1.0f;
                z.gain          = 1.0f;
                z.channels      = 1u;
                z.root_note     = ROOTS[ki];
                z.lo_key        = LO_KEYS[ki];
                z.hi_key        = HI_KEYS[ki];
                z.lo_vel        = VLO[vl];
                z.hi_vel        = VHI[vl];
                z.vel_layer     = (uint8_t)vl;
                z.loop_enabled  = 0u;
                z.is_streaming  = 0u;
                cursor += zlen;
            }
        }
        builtin_zone_cnt_[2]   = zc;
        builtin_vel_layers_[2] = 3;
    }
}

void MultisampleBank::rebuild_inst_table() {
    copy_name16(inst_names_[0], "VINTAGE EP");
    copy_name16(inst_names_[1], "TAPE TRON");
    copy_name16(inst_names_[2], "VEL GRAND");
    int idx = MS_BUILTIN_INSTS;
    const int max_saved = MS_MAX_INSTS - 2; /* Always reserve room for optional LIVE DRAFT + trailing EMPTY! */
    for (int i = 0; i < sd_saved_cnt_ && idx < max_saved; i++) {
        copy_name16(inst_names_[idx], sd_insts_[i].name);
        idx++;
    }
    if (has_ram_draft_ || sd_has_draft_) {
        draft_slot_ = idx;
        copy_name16(inst_names_[idx], "LIVE DRAFT");
        idx++;
    } else {
        draft_slot_ = -1;
    }
    empty_slot_ = idx;
    copy_name16(inst_names_[idx], "EMPTY");
    idx++;
    inst_count_ = idx;
}

void MultisampleBank::init(int16_t* pool, uint32_t pool_cap) {
    active_ready_          = false;
    live_rec_active_       = false;
    live_workspace_active_ = false;
    live_dirty_            = false;
    armed_mask_            = 0ULL;
    rec_armed_mask_        = 0ULL;
    rec_was_auto_armed_    = false;
    pool_                  = pool;
    pool_cap_              = pool_cap;
    draft_pool_start_      = pool_cap;
    has_ram_draft_         = false;
    ram_draft_cnt_         = 0;
    ram_draft_vel_layers_  = 1;
    sd_saved_cnt_          = 0;
    sd_has_draft_          = false;
    memset(&sd_draft_entry_, 0, sizeof(sd_draft_entry_));
    memset(active_zone_files_, 0, sizeof(active_zone_files_));
    memset(ram_draft_files_, 0, sizeof(ram_draft_files_));
    reset_all_streams();
    active_inst_           = -1;
    active_zone_cnt_       = 0;
    active_vel_layers_     = 3;

    const uint32_t max_builtin = (pool && pool_cap >= 100000u) ? (pool_cap / 5u) : 0u;
    const uint32_t need0 = 12u * 36000u; /* 432,000 samples */
    const uint32_t need1 =  8u * 32000u; /* 256,000 samples */
    const uint32_t need2 = 12u * 36000u; /* 432,000 samples */
    const uint32_t total = need0 + need1 + need2; /* 1,120,000 samples = 2.24 MiB */

    builtin_pool_off_[0] = 0u;
    builtin_pool_off_[1] = (need0 <= max_builtin) ? need0 : max_builtin;
    builtin_pool_off_[2] = (need0 + need1 <= max_builtin) ? (need0 + need1) : max_builtin;
    builtin_end_         = (total <= max_builtin) ? total : max_builtin;
    active_end_          = builtin_end_;

    for (int i = 0; i < MS_BUILTIN_INSTS; i++) {
        builtin_built_[i]      = false;
        builtin_zone_cnt_[i]   = 0;
        builtin_vel_layers_[i] = (i == 1) ? 2 : 3;
    }
    rebuild_inst_table();
}

void MultisampleBank::scan_sd_instruments(uint8_t* probe_buf, uint32_t probe_cap) {
    sd_saved_cnt_ = 0;
    sd_has_draft_ = false;
    static elz_sd_ms_inst_t s_raw[MS_MAX_INSTS];
    int sd_cnt = 0;
    int max_sd = MS_MAX_INSTS - MS_BUILTIN_INSTS;
    if (elz_sd_list_multisample_insts(s_raw, max_sd, &sd_cnt) == 0 && sd_cnt > 0) {
        const int max_saved = MS_MAX_INSTS - MS_BUILTIN_INSTS - 2;
        for (int i = 0; i < sd_cnt; i++) {
            if (ci_eq(s_raw[i].name, "TMPDRAFT")) {
                /* Verify TMPDRAFT actually has live regions (not cleared via permanent SAVE!) */
                bool valid_draft = true;
                if (probe_buf && probe_cap >= 1024u) {
                    static elz_sd_ms_file_t df[8];
                    int dfc = 0;
                    valid_draft = false;
                    if (elz_sd_list_multisample_files(&s_raw[i], df, 8, &dfc) == 0 && dfc > 0) {
                        for (int k = 0; k < dfc; k++) {
                            if (df[k].is_sfz) {
                                uint32_t rsz = 0u;
                                uint32_t cap = (probe_cap > 4096u) ? 4095u : (probe_cap - 1u);
                                if (elz_sd_read_multisample_file(&df[k], probe_buf, cap, &rsz) == 0 && rsz > 10u) {
                                    probe_buf[rsz] = '\0';
                                    if (ci_contains((const char*)probe_buf, "<region>")) valid_draft = true;
                                }
                                break;
                            }
                        }
                    }
                }
                if (valid_draft) {
                    sd_draft_entry_ = s_raw[i];
                    sd_has_draft_   = true;
                }
            } else if (sd_saved_cnt_ < max_saved) {
                sd_insts_[sd_saved_cnt_++] = s_raw[i];
            }
        }
    }
    rebuild_inst_table();
}

const char* MultisampleBank::instrument_name(int idx) {
    if (idx < 0 || idx >= inst_count_) return "VINTAGE EP";
    return inst_names_[idx];
}

uint32_t MultisampleBank::pool_used_pct() {
    if (pool_cap_ == 0u) return 0u;
    uint32_t pct = (uint32_t)(((uint64_t)active_end_ * 100u) / (uint64_t)pool_cap_);
    return (pct > 100u) ? 100u : pct;
}

/* Decode raw PCM 16/24/32 or IEEE Float 32 frames into int16_t (preserving native stereo when src_ch==2!).
 * Supports dst_ch == 1 (mono), dst_ch == 2 with src_ch == 2 (interleaved L/R), or dst_ch == 2 with src_ch == 1 (mono->stereo dup). */
static void decode_pcm_frames_to_i16(const uint8_t* raw, uint32_t frames,
                                     uint16_t afmt, uint8_t bps, uint8_t src_ch,
                                     int16_t* dst, uint8_t dst_ch) {
    const uint32_t bps_b  = (uint32_t)(bps >> 3);
    const uint32_t stride = (uint32_t)src_ch * bps_b;

    auto decode_one = [&](const uint8_t* cp) -> int16_t {
        if (afmt == 1u && bps == 16u) {
            return (int16_t)rd16_le(cp);
        }
        float v = 0.0f;
        if (afmt == 3u && bps == 32u) {
            uint32_t u = rd32_le(cp);
            memcpy(&v, &u, sizeof(float));
            if (!(v >= -10.0f && v <= 10.0f)) v = 0.0f;
        } else if (afmt == 1u && bps == 24u) {
            int32_t s = ((int32_t)cp[0] << 8) | ((int32_t)cp[1] << 16) | ((int32_t)cp[2] << 24);
            v = (float)(s >> 8) * (1.0f / 8388608.0f);
        } else {
            v = (float)((int32_t)rd32_le(cp)) * (1.0f / 2147483648.0f);
        }
        if (v >  0.999f) v =  0.999f;
        if (v < -0.999f) v = -0.999f;
        return (int16_t)(v * 32760.0f);
    };

    if (dst_ch == 2u) {
        if (src_ch == 2u) {
            if (afmt == 1u && bps == 16u) {
                /* Fast path: 16-bit interleaved stereo copies straight with zero float math! */
                memcpy(dst, raw, (size_t)frames * 4u);
                return;
            }
            for (uint32_t i = 0u; i < frames; i++) {
                const uint8_t* p = raw + i * stride;
                dst[i * 2u]      = decode_one(p);
                dst[i * 2u + 1u] = decode_one(p + bps_b);
            }
        } else {
            for (uint32_t i = 0u; i < frames; i++) {
                int16_t s = decode_one(raw + i * stride);
                dst[i * 2u]      = s;
                dst[i * 2u + 1u] = s;
            }
        }
    } else {
        if (src_ch == 1u && afmt == 1u && bps == 16u) {
            memcpy(dst, raw, (size_t)frames * 2u);
            return;
        }
        for (uint32_t i = 0u; i < frames; i++) {
            const uint8_t* p = raw + i * stride;
            if (src_ch == 1u) {
                dst[i] = decode_one(p);
            } else {
                int32_t s = ((int32_t)decode_one(p) + (int32_t)decode_one(p + bps_b)) >> 1;
                dst[i] = (int16_t)s;
            }
        }
    }
}

/* Fast Direct-from-SD WAV Header Probe + Zero-Latency Attack Pre-Buffer Loader:
 * Reads ONLY the WAV header (~4 KB) + first MS_PREBUF_FRAMES (~250 ms) into pool_!
 * Short zones (<= MS_PREBUF_FRAMES) stay 100% RAM-resident; longer zones stream seamlessly from SD! */
static bool probe_and_prebuf_sd_wav(const elz_sd_ms_file_t& file,
                                    uint8_t* scratch_buf, uint32_t scratch_cap,
                                    int16_t* dst, uint32_t max_i16,
                                    uint32_t& out_total_frames, uint32_t& out_prebuf_frames,
                                    uint32_t& out_data_byte_off,
                                    uint16_t& out_afmt, uint8_t& out_bps, uint8_t& out_ch,
                                    float& out_sr_ratio,
                                    uint32_t& out_loop_s, uint32_t& out_loop_e, bool& out_has_loop,
                                    bool& out_is_streaming) {
    out_total_frames = 0u; out_prebuf_frames = 0u; out_data_byte_off = 0u;
    out_afmt = 0u; out_bps = 0u; out_ch = 1u; out_sr_ratio = 1.0f;
    out_loop_s = 0u; out_loop_e = 0u; out_has_loop = false; out_is_streaming = false;
    if (!scratch_buf || scratch_cap < 8192u || !dst || file.file_size < 44u) return false;

    /* 1. Read initial 4 KB header chunk (covers standard RIFF + fmt + smpl + data headers in 1 SD read!) */
    uint32_t hdr_read = 0u;
    uint32_t hdr_req  = (file.file_size < 4096u) ? file.file_size : 4096u;
    if (elz_sd_read_multisample_chunk(&file, 0u, scratch_buf, hdr_req, &hdr_read) != 0 || hdr_read < 44u) return false;
    if (scratch_buf[0] != 'R' || scratch_buf[1] != 'I' || scratch_buf[2] != 'F' || scratch_buf[3] != 'F') return false;
    if (scratch_buf[8] != 'W' || scratch_buf[9] != 'A' || scratch_buf[10] != 'V' || scratch_buf[11] != 'E') return false;

    uint16_t afmt = 0u, ch = 0u, bps = 0u;
    uint32_t sr = 48000u;
    uint32_t data_off = 0u, data_bytes = 0u;

    uint32_t pos = 12u;
    for (int iter = 0; iter < 32 && pos + 8u <= file.file_size; iter++) {
        uint8_t chdr[8];
        if (pos + 8u <= hdr_read) {
            memcpy(chdr, scratch_buf + pos, 8u);
        } else {
            uint32_t got = 0u;
            if (elz_sd_read_multisample_chunk(&file, pos, chdr, 8u, &got) != 0 || got < 8u) break;
        }
        uint32_t csz     = rd32_le(chdr + 4u);
        uint32_t pay_off = pos + 8u;
        uint32_t avail   = (pay_off <= file.file_size) ? (file.file_size - pay_off) : 0u;
        if (csz < avail) avail = csz;

        if (chdr[0] == 'f' && chdr[1] == 'm' && chdr[2] == 't' && chdr[3] == ' ' && avail >= 16u) {
            uint8_t fbuf[64];
            uint32_t fneed = (avail > 64u) ? 64u : avail;
            if (pay_off + fneed <= hdr_read) {
                memcpy(fbuf, scratch_buf + pay_off, fneed);
            } else {
                uint32_t got = 0u;
                if (elz_sd_read_multisample_chunk(&file, pay_off, fbuf, fneed, &got) != 0 || got < 16u) break;
                fneed = got;
            }
            afmt = rd16_le(fbuf + 0u);
            ch   = rd16_le(fbuf + 2u);
            sr   = rd32_le(fbuf + 4u);
            bps  = rd16_le(fbuf + 14u);
            if (afmt == 0xFFFEu && fneed >= 40u) afmt = rd16_le(fbuf + 24u);
        } else if (chdr[0] == 's' && chdr[1] == 'm' && chdr[2] == 'p' && chdr[3] == 'l' && avail >= 60u) {
            uint8_t sbuf[68];
            uint32_t sneed = (avail > 68u) ? 68u : avail;
            if (pay_off + sneed <= hdr_read) {
                memcpy(sbuf, scratch_buf + pay_off, sneed);
            } else {
                uint32_t got = 0u;
                if (elz_sd_read_multisample_chunk(&file, pay_off, sbuf, sneed, &got) != 0 || got < 60u) sneed = 0u;
            }
            if (sneed >= 60u) {
                uint32_t nloops = rd32_le(sbuf + 28u);
                if (nloops >= 1u) {
                    uint32_t ls = rd32_le(sbuf + 44u);
                    uint32_t le = rd32_le(sbuf + 48u);
                    if (le > ls + 32u) { out_loop_s = ls; out_loop_e = le; out_has_loop = true; }
                }
            }
        } else if (chdr[0] == 'd' && chdr[1] == 'a' && chdr[2] == 't' && chdr[3] == 'a') {
            data_off   = pay_off;
            data_bytes = avail;
        }
        uint32_t step = 8u + csz + (csz & 1u);
        if (step < 8u || pos + step <= pos) break;
        pos += step;
    }

    if (data_off == 0u || data_bytes < 16u || ch < 1u || ch > 2u) return false;
    if (!((afmt == 3u && bps == 32u) || (afmt == 1u && (bps == 16u || bps == 24u || bps == 32u)))) return false;
    if (sr < 8000u || sr > 192000u) sr = 48000u;

    const uint32_t bps_b  = (uint32_t)(bps >> 3);
    const uint32_t stride = (uint32_t)ch * bps_b;
    const uint32_t total  = data_bytes / stride;
    if (total < 16u) return false;

    /* 2. Decode ONLY the zero-latency attack pre-buffer (up to MS_PREBUF_FRAMES = 250 ms) into pool_! */
    uint32_t max_frames_fit = max_i16 / (uint32_t)ch;
    if (max_frames_fit < 16u) return false;
    uint32_t prebuf = (total <= MS_PREBUF_FRAMES) ? total : MS_PREBUF_FRAMES;
    if (prebuf > max_frames_fit) prebuf = max_frames_fit;

    uint32_t done_frames  = 0u;
    const uint32_t max_chunk_frames = (scratch_cap / stride);
    if (max_chunk_frames < 16u) return false;

    while (done_frames < prebuf) {
        uint32_t batch = prebuf - done_frames;
        if (batch > max_chunk_frames) batch = max_chunk_frames;
        uint32_t want_b = batch * stride;
        uint32_t got_b  = 0u;
        if (elz_sd_read_multisample_chunk(&file, data_off + done_frames * stride,
                                          scratch_buf, want_b, &got_b) != 0 || got_b < stride) {
            break;
        }
        uint32_t got_f = got_b / stride;
        if (got_f > batch) got_f = batch;
        decode_pcm_frames_to_i16(scratch_buf, got_f, afmt, (uint8_t)bps, (uint8_t)ch,
                                 dst + done_frames * (uint32_t)ch, (uint8_t)ch);
        done_frames += got_f;
        if (got_b < want_b) break;
    }
    if (done_frames < 16u) return false;

    if (out_has_loop && (out_loop_e >= total || out_loop_e <= out_loop_s + 32u)) {
        out_has_loop = false;
    }
    out_total_frames  = total;
    out_prebuf_frames = done_frames;
    out_data_byte_off = data_off;
    out_afmt          = afmt;
    out_bps           = (uint8_t)bps;
    out_ch            = (uint8_t)ch;
    out_sr_ratio      = (float)sr * dsp::INV_SR;
    out_is_streaming  = (done_frames < total);
    return true;
}

/* Lightweight SFZ <group>/<region> descriptor */
struct SfzRegionSpec {
    char     sample[64];
    int      root_note;
    int      lo_key;
    int      hi_key;
    int      lo_vel;
    int      hi_vel;
    uint32_t loop_start;
    uint32_t loop_end;
    int      loop_mode; /* -1=auto, 0=off, 1=on */
    float    tune_semi;
    float    gain;
};

static const char* basename_of(const char* p) {
    const char* b = p;
    for (int i = 0; p[i]; i++) {
        if (p[i] == '/' || p[i] == '\\') b = p + i + 1;
    }
    return b;
}

static int parse_sfz_text(const char* txt, uint32_t len, SfzRegionSpec* out_regs, int max_regs) {
    SfzRegionSpec grp{};
    grp.root_note = -1; grp.lo_key = 0; grp.hi_key = 127;
    grp.lo_vel = 0; grp.hi_vel = 127; grp.loop_mode = -1; grp.gain = 1.0f;

    SfzRegionSpec cur = grp;
    bool in_region = false;
    bool in_group  = false;
    int rcnt = 0;

    auto flush_region = [&]() {
        if (in_region && cur.sample[0] && rcnt < max_regs) {
            if (cur.root_note < 0) cur.root_note = (cur.lo_key + cur.hi_key) / 2;
            out_regs[rcnt++] = cur;
        }
        in_region = false;
    };

    uint32_t i = 0u;
    while (i < len) {
        /* Skip whitespace & // comments */
        while (i < len && (txt[i] == ' ' || txt[i] == '\t' || txt[i] == '\r' || txt[i] == '\n')) i++;
        if (i >= len) break;
        if (txt[i] == '/' && i + 1u < len && txt[i + 1u] == '/') {
            while (i < len && txt[i] != '\n') i++;
            continue;
        }
        if (txt[i] == '<') {
            uint32_t s = i + 1u;
            while (i < len && txt[i] != '>') i++;
            uint32_t el = i - s;
            if (i < len) i++;
            char tag[16];
            uint32_t k = 0u;
            while (k < el && k < 15u) { tag[k] = txt[s + k]; k++; }
            tag[k] = '\0';
            if (ci_eq(tag, "group")) {
                flush_region();
                grp = SfzRegionSpec{};
                grp.root_note = -1; grp.lo_key = 0; grp.hi_key = 127;
                grp.lo_vel = 0; grp.hi_vel = 127; grp.loop_mode = -1; grp.gain = 1.0f;
                in_group = true;
            } else if (ci_eq(tag, "region")) {
                flush_region();
                cur = grp;
                cur.sample[0] = '\0';
                in_region = true;
                in_group  = false;
            } else {
                flush_region();
                in_group = false;
            }
            continue;
        }

        /* Read opcode=value pair (note: sample= may contain spaces up to newline or next opcode!) */
        uint32_t ks = i;
        while (i < len && txt[i] != '=' && txt[i] != ' ' && txt[i] != '\t' && txt[i] != '\r' && txt[i] != '\n') i++;
        if (i >= len || txt[i] != '=') {
            while (i < len && txt[i] != ' ' && txt[i] != '\t' && txt[i] != '\r' && txt[i] != '\n') i++;
            continue;
        }
        char key[24];
        uint32_t kl = i - ks;
        if (kl > 23u) kl = 23u;
        for (uint32_t k = 0u; k < kl; k++) key[k] = txt[ks + k];
        key[kl] = '\0';
        i++; /* skip '=' */

        uint32_t vs = i;
        if (ci_eq(key, "sample")) {
            /* sample= path runs to end of line or next '<' or '//' */
            while (i < len && txt[i] != '\r' && txt[i] != '\n' && txt[i] != '<') {
                if (txt[i] == '/' && i + 1u < len && txt[i + 1u] == '/') break;
                i++;
            }
        } else {
            while (i < len && txt[i] != ' ' && txt[i] != '\t' && txt[i] != '\r' && txt[i] != '\n' && txt[i] != '<') i++;
        }
        uint32_t ve = i;
        while (ve > vs && (txt[ve - 1u] == ' ' || txt[ve - 1u] == '\t')) ve--;

        char val[64];
        uint32_t vl = ve - vs;
        if (vl > 63u) vl = 63u;
        for (uint32_t k = 0u; k < vl; k++) val[k] = txt[vs + k];
        val[vl] = '\0';

        SfzRegionSpec* tgt = in_region ? &cur : (in_group ? &grp : nullptr);
        if (!tgt) continue;

        if (ci_eq(key, "sample")) {
            const char* bn = basename_of(val);
            int bi = 0;
            while (bn[bi] && bi < 63) { tgt->sample[bi] = bn[bi]; bi++; }
            tgt->sample[bi] = '\0';
        } else if (ci_eq(key, "pitch_keycenter")) {
            int n = parse_note_token(val); if (n >= 0) tgt->root_note = n;
        } else if (ci_eq(key, "key")) {
            int n = parse_note_token(val); if (n >= 0) { tgt->root_note = n; tgt->lo_key = n; tgt->hi_key = n; }
        } else if (ci_eq(key, "lokey")) {
            int n = parse_note_token(val); if (n >= 0) tgt->lo_key = n;
        } else if (ci_eq(key, "hikey")) {
            int n = parse_note_token(val); if (n >= 0) tgt->hi_key = n;
        } else if (ci_eq(key, "lovel")) {
            int v = parse_note_token(val); if (v >= 0) tgt->lo_vel = v;
        } else if (ci_eq(key, "hivel")) {
            int v = parse_note_token(val); if (v >= 0) tgt->hi_vel = v;
        } else if (ci_eq(key, "loop_mode")) {
            if (ci_eq(val, "loop_continuous") || ci_eq(val, "loop_sustain")) tgt->loop_mode = 1;
            else if (ci_eq(val, "no_loop") || ci_eq(val, "one_shot")) tgt->loop_mode = 0;
        } else if (ci_eq(key, "loop_start")) {
            uint32_t u = 0u;
            for (int k = 0; val[k] >= '0' && val[k] <= '9'; k++) u = u * 10u + (uint32_t)(val[k] - '0');
            tgt->loop_start = u;
        } else if (ci_eq(key, "loop_end")) {
            uint32_t u = 0u;
            for (int k = 0; val[k] >= '0' && val[k] <= '9'; k++) u = u * 10u + (uint32_t)(val[k] - '0');
            tgt->loop_end = u;
        } else if (ci_eq(key, "tune")) {
            /* Cents -> semitones */
            int sign = 1, p = 0, cents = 0;
            if (val[0] == '-') { sign = -1; p = 1; }
            else if (val[0] == '+') p = 1;
            while (val[p] >= '0' && val[p] <= '9') { cents = cents * 10 + (val[p] - '0'); p++; }
            tgt->tune_semi = (float)(sign * cents) * 0.01f;
        } else if (ci_eq(key, "volume")) {
            /* Simple integer dB */
            int sign = 1, p = 0, db = 0;
            if (val[0] == '-') { sign = -1; p = 1; }
            else if (val[0] == '+') p = 1;
            while (val[p] >= '0' && val[p] <= '9') { db = db * 10 + (val[p] - '0'); p++; }
            tgt->gain = powf(10.0f, (float)(sign * db) * 0.05f);
            if (tgt->gain > 2.0f) tgt->gain = 2.0f;
        }
    }
    flush_region();
    return rcnt;
}

bool MultisampleBank::load_sd_entry(const elz_sd_ms_inst_t& entry, uint8_t* scratch_buf, uint32_t scratch_cap) {
    if (!pool_ || !scratch_buf || scratch_cap < 65536u) {
        return false;
    }

    static elz_sd_ms_file_t s_files[MS_MAX_ZONES + 8];
    int fcnt = 0;
    if (elz_sd_list_multisample_files(&entry, s_files, MS_MAX_ZONES + 8, &fcnt) != 0 || fcnt <= 0) {
        return false;
    }

    /* Check if an .sfz descriptor file exists in this instrument folder */
    int sfz_idx = -1;
    for (int i = 0; i < fcnt; i++) {
        if (s_files[i].is_sfz) { sfz_idx = i; break; }
    }

    static MultiZone        s_staged[MS_MAX_ZONES];
    static elz_sd_ms_file_t s_staged_files[MS_MAX_ZONES];
    int zc = 0;
    uint32_t cursor = builtin_end_;
    const uint32_t max_user_end = (has_ram_draft_ && draft_pool_start_ > builtin_end_ + 48000u)
                                ? draft_pool_start_ : pool_cap_;
    int max_vl = 1;

    if (sfz_idx >= 0) {
        /* Mode A: SFZ Instrument (<group>/<region> exact key + velocity layers, fast attack pre-buffer + SD streaming!) */
        uint32_t sfz_sz = 0u;
        uint32_t sfz_cap = (scratch_cap > 131072u) ? 131072u : scratch_cap;
        if (elz_sd_read_multisample_file(&s_files[sfz_idx], scratch_buf, sfz_cap - 1u, &sfz_sz) == 0 && sfz_sz > 8u) {
            scratch_buf[sfz_sz] = '\0';
            static SfzRegionSpec s_regs[MS_MAX_ZONES];
            int rcnt = parse_sfz_text((const char*)scratch_buf, sfz_sz, s_regs, MS_MAX_ZONES);
            for (int r = 0; r < rcnt && zc < MS_MAX_ZONES && cursor + 64u < max_user_end; r++) {
                /* Find matching WAV file in folder (case-insensitive basename match) */
                int wi = -1;
                for (int j = 0; j < fcnt; j++) {
                    if (!s_files[j].is_sfz && ci_eq(s_files[j].filename, s_regs[r].sample)) { wi = j; break; }
                }
                if (wi < 0) continue;
                uint32_t slen = 0u, prebuf = 0u, doff = 0u, ls = 0u, le = 0u;
                uint16_t afmt = 0u; uint8_t bps = 16u, ch = 1u;
                float srr = 1.0f; bool has_lp = false, is_strm = false;
                if (!probe_and_prebuf_sd_wav(s_files[wi], scratch_buf, scratch_cap,
                                             pool_ + cursor, max_user_end - cursor,
                                             slen, prebuf, doff, afmt, bps, ch,
                                             srr, ls, le, has_lp, is_strm)) continue;

                MultiZone& z = s_staged[zc];
                s_staged_files[zc] = s_files[wi];
                zc++;
                z = MultiZone{};
                z.pool_offset      = cursor;
                z.length           = slen;
                z.prebuf_frames    = prebuf;
                z.data_byte_offset = doff;
                z.src_afmt         = afmt;
                z.src_bps          = bps;
                z.channels         = ch;
                z.is_streaming     = is_strm ? 1u : 0u;
                z.loop_start       = (s_regs[r].loop_end > s_regs[r].loop_start + 32u) ? s_regs[r].loop_start : ls;
                z.loop_end         = (s_regs[r].loop_end > s_regs[r].loop_start + 32u) ? s_regs[r].loop_end   : le;
                z.sr_ratio         = srr;
                z.gain             = s_regs[r].gain;
                z.tune_semi        = s_regs[r].tune_semi;
                z.root_note        = (uint8_t)s_regs[r].root_note;
                z.lo_key           = (uint8_t)s_regs[r].lo_key;
                z.hi_key           = (uint8_t)s_regs[r].hi_key;
                z.lo_vel           = (uint8_t)s_regs[r].lo_vel;
                z.hi_vel           = (uint8_t)s_regs[r].hi_vel;
                z.loop_enabled     = (s_regs[r].loop_mode == 1) ? 1u : ((s_regs[r].loop_mode == 0) ? 0u : (has_lp ? 1u : 0u));
                /* Derive velocity layer index 0..3 cleanly from lo_vel/hi_vel for UI display */
                if      (z.lo_vel == 0u)   z.vel_layer = 0u;
                else if (z.lo_vel <= 60u)  z.vel_layer = 1u;
                else if (z.lo_vel <= 104u) z.vel_layer = 2u;
                else                       z.vel_layer = 3u;
                if ((int)z.vel_layer + 1 > max_vl) max_vl = (int)z.vel_layer + 1;
                cursor += prebuf * (uint32_t)ch;
            }
        }
    }

    if (zc == 0) {
        /* Mode B: Zero-Config Filename Auto-Mapper (parses root note + velocity layer automatically!) */
        struct AutoEntry { int file_idx; int root; int vrank; };
        AutoEntry ae[MS_MAX_ZONES];
        int acnt = 0;
        for (int i = 0; i < fcnt && acnt < MS_MAX_ZONES; i++) {
            if (s_files[i].is_sfz) continue;
            ae[acnt].file_idx = i;
            ae[acnt].root     = extract_root_note_from_filename(s_files[i].filename);
            ae[acnt].vrank    = extract_vel_rank_from_filename(s_files[i].filename);
            acnt++;
        }
        if (acnt == 0) return false;

        /* Sort by (root_note, vrank) */
        for (int i = 1; i < acnt; i++) {
            AutoEntry key = ae[i];
            int j = i - 1;
            while (j >= 0 && (ae[j].root > key.root || (ae[j].root == key.root && ae[j].vrank > key.vrank))) {
                ae[j + 1] = ae[j];
                j--;
            }
            ae[j + 1] = key;
        }

        /* Find unique sorted root notes to split keyboard zones halfway between adjacent roots */
        int roots[MS_MAX_ZONES];
        int nroots = 0;
        for (int i = 0; i < acnt; i++) {
            if (nroots == 0 || roots[nroots - 1] != ae[i].root) roots[nroots++] = ae[i].root;
        }

        for (int r = 0; r < nroots && zc < MS_MAX_ZONES; r++) {
            int lo_k = (r == 0) ? 0 : ((roots[r - 1] + roots[r]) / 2 + 1);
            int hi_k = (r == nroots - 1) ? 127 : ((roots[r] + roots[r + 1]) / 2);
            /* Count velocity layers sharing this root note */
            int v_indices[8];
            int nv = 0;
            for (int i = 0; i < acnt && nv < 8; i++) {
                if (ae[i].root == roots[r]) v_indices[nv++] = ae[i].file_idx;
            }
            if (nv > max_vl) max_vl = nv;
            for (int vi = 0; vi < nv && zc < MS_MAX_ZONES && cursor + 64u < max_user_end; vi++) {
                uint32_t slen = 0u, prebuf = 0u, doff = 0u, ls = 0u, le = 0u;
                uint16_t afmt = 0u; uint8_t bps = 16u, ch = 1u;
                float srr = 1.0f; bool has_lp = false, is_strm = false;
                if (!probe_and_prebuf_sd_wav(s_files[v_indices[vi]], scratch_buf, scratch_cap,
                                             pool_ + cursor, max_user_end - cursor,
                                             slen, prebuf, doff, afmt, bps, ch,
                                             srr, ls, le, has_lp, is_strm)) continue;

                MultiZone& z = s_staged[zc];
                s_staged_files[zc] = s_files[v_indices[vi]];
                zc++;
                z = MultiZone{};
                z.pool_offset      = cursor;
                z.length           = slen;
                z.prebuf_frames    = prebuf;
                z.data_byte_offset = doff;
                z.src_afmt         = afmt;
                z.src_bps          = bps;
                z.channels         = ch;
                z.is_streaming     = is_strm ? 1u : 0u;
                z.loop_start       = ls;
                z.loop_end         = le;
                z.sr_ratio         = srr;
                z.gain             = 1.0f;
                z.tune_semi        = 0.0f;
                z.root_note        = (uint8_t)roots[r];
                z.lo_key           = (uint8_t)lo_k;
                z.hi_key           = (uint8_t)hi_k;
                z.lo_vel           = (uint8_t)((vi == 0) ? 0 : ((vi * 128) / nv));
                z.hi_vel           = (uint8_t)((vi == nv - 1) ? 127 : (((vi + 1) * 128) / nv - 1));
                z.vel_layer        = (uint8_t)((vi < 4) ? vi : 3);
                z.loop_enabled     = has_lp ? 1u : 0u;
                cursor += prebuf * (uint32_t)ch;
            }
        }
    }

    if (zc == 0) return false;

    /* Atomically publish new active zones & SD file handles (ISR-safe!) */
    active_ready_ = false;
    reset_all_streams();
    memcpy(active_zones_, s_staged, (size_t)zc * sizeof(MultiZone));
    memcpy(active_zone_files_, s_staged_files, (size_t)zc * sizeof(elz_sd_ms_file_t));
    active_zone_cnt_   = zc;
    active_vel_layers_ = (max_vl > 4) ? 4 : ((max_vl < 1) ? 1 : max_vl);
    active_end_        = cursor;
    ms_mem_barrier();
    active_ready_      = true;
    return true;
}

bool MultisampleBank::save_ram_draft() {
    if (!pool_ || pool_cap_ <= builtin_end_ + 4096u || active_zone_cnt_ <= 0) return false;

    /* Collect unique resident RAM PCM spans (prebuf_frames * channels!) across active_zones_[] */
    struct Span { uint32_t old_off; uint32_t samps; uint32_t new_off; };
    Span spans[MS_MAX_ZONES];
    int n_spans = 0;
    uint32_t total_samps = 0u;
    for (int i = 0; i < active_zone_cnt_; i++) {
        const MultiZone& z = active_zones_[i];
        const uint32_t ram_f = (z.prebuf_frames > 0u && z.prebuf_frames <= z.length) ? z.prebuf_frames : z.length;
        const uint32_t ch    = (z.channels == 2u) ? 2u : 1u;
        const uint32_t z_samps = ram_f * ch;
        if (z.length < 4u || z_samps < 4u || z.pool_offset >= pool_cap_) continue;
        uint32_t clamped_samps = z_samps;
        if (z.pool_offset + clamped_samps > pool_cap_) clamped_samps = pool_cap_ - z.pool_offset;
        bool dup = false;
        for (int k = 0; k < n_spans; k++) {
            if (spans[k].old_off == z.pool_offset && spans[k].samps == clamped_samps) { dup = true; break; }
        }
        if (!dup && n_spans < MS_MAX_ZONES) {
            spans[n_spans].old_off = z.pool_offset;
            spans[n_spans].samps   = clamped_samps;
            spans[n_spans].new_off = 0u;
            total_samps += clamped_samps;
            n_spans++;
        }
    }

    /* Pack draft PCM cleanly into top end of DDR2 pool (up to half of user pool, never clobbering active_end_!) */
    const uint32_t max_draft_samps = (pool_cap_ - builtin_end_) / 2u;
    uint32_t dst_base = pool_cap_ - total_samps;
    if (total_samps > 0u && total_samps <= max_draft_samps && dst_base >= active_end_) {
        uint32_t wr = dst_base;
        for (int k = 0; k < n_spans; k++) {
            spans[k].new_off = wr;
            memmove(pool_ + wr, pool_ + spans[k].old_off, (size_t)spans[k].samps * sizeof(int16_t));
            wr += spans[k].samps;
        }
        draft_pool_start_ = dst_base;
    } else if (total_samps == 0u) {
        draft_pool_start_ = pool_cap_;
    } else {
        /* Fallback when active audio already spans >50% of pool: keep existing offsets (SD TMPDRAFT backs it up!) */
        for (int k = 0; k < n_spans; k++) spans[k].new_off = spans[k].old_off;
        if (draft_pool_start_ > active_end_) draft_pool_start_ = pool_cap_;
    }

    ram_draft_cnt_        = active_zone_cnt_;
    ram_draft_vel_layers_ = active_vel_layers_;
    for (int i = 0; i < active_zone_cnt_; i++) {
        ram_draft_zones_[i] = active_zones_[i];
        ram_draft_files_[i] = active_zone_files_[i];
        const MultiZone& z = active_zones_[i];
        const uint32_t ram_f = (z.prebuf_frames > 0u && z.prebuf_frames <= z.length) ? z.prebuf_frames : z.length;
        const uint32_t ch    = (z.channels == 2u) ? 2u : 1u;
        uint32_t z_samps = ram_f * ch;
        if (z.pool_offset < pool_cap_ && z.pool_offset + z_samps > pool_cap_) z_samps = pool_cap_ - z.pool_offset;
        if (z.length >= 4u && z_samps >= 4u) {
            for (int k = 0; k < n_spans; k++) {
                if (spans[k].old_off == z.pool_offset && spans[k].samps == z_samps) {
                    ram_draft_zones_[i].pool_offset = spans[k].new_off;
                    break;
                }
            }
        }
    }
    has_ram_draft_ = true;
    rebuild_inst_table();
    return true;
}

bool MultisampleBank::restore_ram_draft() {
    if (!has_ram_draft_ || ram_draft_cnt_ <= 0 || !pool_) return false;
    active_ready_ = false;
    reset_all_streams();

    /* Copy packed draft PCM back down to builtin_end_ (deduplicated) so user can keep recording seamlessly! */
    struct Span { uint32_t old_off; uint32_t samps; uint32_t new_off; };
    Span spans[MS_MAX_ZONES];
    int n_spans = 0;
    uint32_t cursor = builtin_end_;
    const uint32_t lim = (draft_pool_start_ > builtin_end_) ? draft_pool_start_ : pool_cap_;

    for (int i = 0; i < ram_draft_cnt_; i++) {
        const MultiZone& z = ram_draft_zones_[i];
        const uint32_t ram_f = (z.prebuf_frames > 0u && z.prebuf_frames <= z.length) ? z.prebuf_frames : z.length;
        const uint32_t ch    = (z.channels == 2u) ? 2u : 1u;
        const uint32_t z_samps = ram_f * ch;
        if (z.length < 4u || z_samps < 4u || z.pool_offset >= pool_cap_) continue;
        int found = -1;
        for (int k = 0; k < n_spans; k++) {
            if (spans[k].old_off == z.pool_offset && spans[k].samps == z_samps) { found = k; break; }
        }
        if (found < 0 && n_spans < MS_MAX_ZONES) {
            spans[n_spans].old_off = z.pool_offset;
            spans[n_spans].samps   = z_samps;
            if (z.pool_offset < builtin_end_) {
                /* Built-in zone copied via copy-on-write: keep direct built-in pool pointer! */
                spans[n_spans].new_off = z.pool_offset;
            } else if (cursor + z_samps <= lim) {
                spans[n_spans].new_off = cursor;
                memmove(pool_ + cursor, pool_ + z.pool_offset, (size_t)z_samps * sizeof(int16_t));
                cursor += z_samps;
            } else {
                spans[n_spans].new_off = z.pool_offset;
            }
            n_spans++;
        }
    }

    active_zone_cnt_   = ram_draft_cnt_;
    active_vel_layers_ = ram_draft_vel_layers_;
    for (int i = 0; i < ram_draft_cnt_; i++) {
        active_zones_[i]      = ram_draft_zones_[i];
        active_zone_files_[i] = ram_draft_files_[i];
        const MultiZone& z = ram_draft_zones_[i];
        const uint32_t ram_f = (z.prebuf_frames > 0u && z.prebuf_frames <= z.length) ? z.prebuf_frames : z.length;
        const uint32_t ch    = (z.channels == 2u) ? 2u : 1u;
        const uint32_t z_samps = ram_f * ch;
        if (z.length >= 4u && z_samps >= 4u) {
            for (int k = 0; k < n_spans; k++) {
                if (spans[k].old_off == z.pool_offset && spans[k].samps == z_samps) {
                    active_zones_[i].pool_offset = spans[k].new_off;
                    break;
                }
            }
        }
    }
    active_end_            = cursor;
    live_workspace_active_ = true;
    live_dirty_            = true;
    ms_mem_barrier();
    active_ready_          = (active_zone_cnt_ > 0);
    if (active_zone_cnt_ > 0) {
        int za = -1, zb = -1; float bb = 0.0f;
        int hit = find_zones(last_hit_note_, last_hit_vel_, false, za, zb, bb);
        last_zone_idx_ = (hit >= 0 && hit < active_zone_cnt_) ? hit : 0;
    } else {
        last_zone_idx_ = -1;
    }
    return true;
}

int MultisampleBank::save_live_draft(uint8_t* xfer_buf, uint32_t xfer_cap, bool flush_sd) {
    if (active_zone_cnt_ <= 0) return draft_slot_;
    (void)save_ram_draft();
    if (flush_sd && xfer_buf && xfer_cap >= 65536u) {
        int wr = write_active_sfz_to_sd("TMPDRAFT", xfer_buf, xfer_cap);
        if (wr > 0) {
            /* Refresh SD metadata so TMPDRAFT is also discoverable after a cold reboot! */
            static elz_sd_ms_inst_t s_raw[MS_MAX_INSTS];
            int sc = 0;
            if (elz_sd_list_multisample_insts(s_raw, MS_MAX_INSTS - MS_BUILTIN_INSTS, &sc) == 0) {
                for (int i = 0; i < sc; i++) {
                    if (ci_eq(s_raw[i].name, "TMPDRAFT")) {
                        sd_draft_entry_ = s_raw[i];
                        sd_has_draft_   = true;
                        break;
                    }
                }
            }
            rebuild_inst_table();
        }
    }
    if (draft_slot_ >= 0) {
        active_inst_           = draft_slot_;
        live_workspace_active_ = true;
        live_dirty_            = true;
    }
    return draft_slot_;
}

void MultisampleBank::clear_live_draft(uint8_t* xfer_buf, uint32_t xfer_cap) {
    has_ram_draft_    = false;
    ram_draft_cnt_    = 0;
    draft_pool_start_ = pool_cap_;
    if (sd_has_draft_ && xfer_buf && xfer_cap >= 64u) {
        static const char CLEARED_SFZ[] = "// cleared\n";
        (void)elz_sd_save_multisample_file("TMPDRAFT", "INSTR.SFZ", CLEARED_SFZ, (uint32_t)(sizeof(CLEARED_SFZ) - 1u));
        sd_has_draft_ = false;
    }
    rebuild_inst_table();
}

bool MultisampleBank::select_instrument(int idx, uint8_t* scratch_buf, uint32_t scratch_cap) {
    live_rec_active_       = false;
    armed_mask_            = 0ULL;
    rec_armed_mask_        = 0ULL;
    rec_was_auto_armed_    = false;
    last_hit_silent_       = false;
    reset_all_streams();
    if (idx < 0 || idx >= inst_count_) idx = 0;

    /* 1. Built-in Studio Instruments (0..2) */
    if (idx < MS_BUILTIN_INSTS) {
        ensure_builtin_built(idx);
        active_ready_          = false;
        live_workspace_active_ = false;
        live_dirty_            = false;
        int zc = builtin_zone_cnt_[idx];
        if (zc > MS_MAX_ZONES) zc = MS_MAX_ZONES;
        memcpy(active_zones_, builtin_zones_[idx], (size_t)zc * sizeof(MultiZone));
        active_zone_cnt_   = zc;
        active_vel_layers_ = builtin_vel_layers_[idx];
        active_inst_       = idx;
        active_end_        = builtin_end_;
        active_ready_      = (zc > 0);
        if (zc > 0) {
            int za = -1, zb = -1; float bb = 0.0f;
            int hit = find_zones(last_hit_note_, last_hit_vel_, false, za, zb, bb);
            last_zone_idx_ = (hit >= 0 && hit < zc) ? hit : 0;
        } else {
            last_zone_idx_ = -1;
        }
        return active_ready_;
    }

    /* 2. Trailing EMPTY Patch (0 zones, 0 samples — launch right into fresh live sampling!) */
    if (idx == empty_slot_) {
        active_ready_          = false;
        active_zone_cnt_       = 0;
        active_vel_layers_     = 1;
        active_inst_           = empty_slot_;
        active_end_            = builtin_end_;
        live_workspace_active_ = true;
        live_dirty_            = false;
        last_zone_idx_         = -1;
        last_hit_silent_       = false;
        return true;
    }

    /* 3. Temporary Auto-Saved LIVE DRAFT (instant 0ms RAM restore, or SD TMPDRAFT restore after power-off!) */
    if (draft_slot_ >= 0 && idx == draft_slot_) {
        if (has_ram_draft_ && restore_ram_draft()) {
            active_inst_ = draft_slot_;
            return true;
        }
        if (sd_has_draft_ && load_sd_entry(sd_draft_entry_, scratch_buf, scratch_cap)) {
            active_inst_           = draft_slot_;
            live_workspace_active_ = true;
            live_dirty_            = true;
            if (active_zone_cnt_ > 0) {
                int za = -1, zb = -1; float bb = 0.0f;
                int hit = find_zones(last_hit_note_, last_hit_vel_, false, za, zb, bb);
                last_zone_idx_ = (hit >= 0 && hit < active_zone_cnt_) ? hit : 0;
            } else {
                last_zone_idx_ = -1;
            }
            return true;
        }
        return select_instrument(empty_slot_, nullptr, 0u);
    }

    /* 4. Saved SD Multisample Instrument */
    live_workspace_active_ = false;
    live_dirty_            = false;
    int sd_slot = idx - MS_BUILTIN_INSTS;
    if (sd_slot >= 0 && sd_slot < sd_saved_cnt_ && load_sd_entry(sd_insts_[sd_slot], scratch_buf, scratch_cap)) {
        active_inst_ = idx;
        if (active_zone_cnt_ > 0) {
            int za = -1, zb = -1; float bb = 0.0f;
            int hit = find_zones(last_hit_note_, last_hit_vel_, false, za, zb, bb);
            last_zone_idx_ = (hit >= 0 && hit < active_zone_cnt_) ? hit : 0;
        } else {
            last_zone_idx_ = -1;
        }
        return true;
    }
    /* Graceful fallback to built-in Vintage EP if SD instrument failed to load */
    return select_instrument(0, nullptr, 0u);
}

int MultisampleBank::find_zones(uint8_t note, uint8_t vel, bool allow_xfade,
                                int& out_zone_a, int& out_zone_b, float& out_blend_b) {
    out_zone_a  = -1;
    out_zone_b  = -1;
    out_blend_b = 0.0f;
    if (!active_ready_ || active_zone_cnt_ <= 0) return -1;

    /* 1. Find minimum keyboard distance so we evaluate ONLY the zones on this key column */
    int min_kdist = 1000000;
    for (int i = 0; i < active_zone_cnt_; i++) {
        const MultiZone& z = active_zones_[i];
        int kdist = 0;
        if (note < z.lo_key)      kdist = (int)z.lo_key - (int)note;
        else if (note > z.hi_key) kdist = (int)note - (int)z.hi_key;
        if (kdist < min_kdist) min_kdist = kdist;
    }

    /* 2. Among zones at min_kdist, check exact velocity coverage & bottom silence floor! */
    int min_lo_vel = 128;
    int best = -1;
    int best_rdist = 1000000;
    for (int i = 0; i < active_zone_cnt_; i++) {
        const MultiZone& z = active_zones_[i];
        int kdist = 0;
        if (note < z.lo_key)      kdist = (int)z.lo_key - (int)note;
        else if (note > z.hi_key) kdist = (int)note - (int)z.hi_key;
        if (kdist != min_kdist) continue;

        if ((int)z.lo_vel < min_lo_vel) min_lo_vel = (int)z.lo_vel;

        if (vel >= z.lo_vel && vel <= z.hi_vel) {
            int rdist = (int)note - (int)z.root_note;
            if (rdist < 0) rdist = -rdist;
            if (rdist < best_rdist) {
                best_rdist = rdist;
                best = i;
            }
        }
    }

    /* Any velocity strictly below the bottom-most zone's cutoff (or inside a deleted velocity gap) is PURE SILENCE! */
    if ((int)vel < min_lo_vel || best < 0) return -1;
    out_zone_a = best;

    /* 3. Optional silky Velocity Layer Crossfade near interior layer boundaries (recorded zones only!) */
    const MultiZone& za = active_zones_[best];
    if (allow_xfade && active_vel_layers_ > 1 && za.length >= 4u) {
        const int vspan = (int)za.hi_vel - (int)za.lo_vel;
        const int xw = (vspan > 24) ? 16 : (vspan / 2);
        if (xw >= 4) {
            int want_dir = 0;
            float frac = 0.0f;
            if (za.hi_vel < 127u && (int)vel > (int)za.hi_vel - xw) {
                want_dir = +1;
                frac = 0.5f * (float)((int)vel - ((int)za.hi_vel - xw)) / (float)xw;
            } else if (za.lo_vel > 0u && (int)vel < (int)za.lo_vel + xw) {
                want_dir = -1;
                frac = 0.5f * (float)(((int)za.lo_vel + xw) - (int)vel) / (float)xw;
            }
            if (want_dir != 0 && frac > 0.02f) {
                int target_v = (want_dir > 0) ? ((int)za.hi_vel + 2) : ((int)za.lo_vel - 2);
                int best_b = -1, best_b_sc = 1000000;
                for (int i = 0; i < active_zone_cnt_; i++) {
                    if (i == best) continue;
                    const MultiZone& zb = active_zones_[i];
                    if (zb.length < 4u) continue;
                    if (note < zb.lo_key || note > zb.hi_key) continue;
                    int vd = (target_v < (int)zb.lo_vel) ? ((int)zb.lo_vel - target_v)
                           : (target_v > (int)zb.hi_vel) ? (target_v - (int)zb.hi_vel) : 0;
                    if (vd < best_b_sc) { best_b_sc = vd; best_b = i; }
                }
                if (best_b >= 0 && best_b_sc <= 8) {
                    out_zone_b  = best_b;
                    out_blend_b = dsp::clampf(frac, 0.0f, 0.5f);
                }
            }
        }
    }

    return best;
}

void MultisampleBank::record_silent_hit(uint8_t note, uint8_t adj_vel, uint8_t raw_vel) {
    last_hit_note_    = note;
    last_hit_vel_     = adj_vel;
    last_hit_raw_vel_ = raw_vel;
    last_hit_silent_  = true;

    /* Keep last_zone_idx_ locked onto the nearest (bottom-most) zone on this key so Knob D stays live! */
    if (!active_ready_ || active_zone_cnt_ <= 0) {
        last_zone_idx_ = -1;
        return;
    }
    int best = -1;
    int best_score = 1000000;
    for (int i = 0; i < active_zone_cnt_; i++) {
        const MultiZone& z = active_zones_[i];
        int kdist = 0;
        if (note < z.lo_key)      kdist = (int)z.lo_key - (int)note;
        else if (note > z.hi_key) kdist = (int)note - (int)z.hi_key;
        int vdist = 0;
        if (adj_vel < z.lo_vel)       vdist = (int)z.lo_vel - (int)adj_vel;
        else if (adj_vel > z.hi_vel)  vdist = (int)adj_vel - (int)z.hi_vel;
        int score = kdist * 2000 + vdist * 10 + (int)z.lo_vel;
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    if (best >= 0) {
        last_zone_idx_  = best;
        last_hit_layer_ = active_zones_[best].vel_layer;
    }
}

/* ==================== OP-XY LIVE ON-DEVICE MULTISAMPLING + VELOCITY LAYERS ==================== */

static void default_vel_splits(int n_layers, uint8_t out_lo[4], uint8_t out_hi[4]) {
    if (n_layers <= 1) {
        out_lo[0] = 0u;  out_hi[0] = 127u;
    } else if (n_layers == 2) {
        out_lo[0] = 0u;  out_hi[0] = 63u;
        out_lo[1] = 64u; out_hi[1] = 127u;
    } else if (n_layers == 3) {
        out_lo[0] = 0u;  out_hi[0] = 42u;
        out_lo[1] = 43u; out_hi[1] = 84u;
        out_lo[2] = 85u; out_hi[2] = 127u;
    } else {
        out_lo[0] = 0u;  out_hi[0] = 31u;
        out_lo[1] = 32u; out_hi[1] = 63u;
        out_lo[2] = 64u; out_hi[2] = 95u;
        out_lo[3] = 96u; out_hi[3] = 127u;
    }
}

void MultisampleBank::recompute_vel_layer_count() {
    if (active_zone_cnt_ <= 0) {
        active_vel_layers_ = 1;
        return;
    }
    int max_vl = 1;
    for (int i = 0; i < active_zone_cnt_; i++) {
        int col_cnt = 0;
        for (int j = 0; j < active_zone_cnt_; j++) {
            if (active_zones_[j].lo_key == active_zones_[i].lo_key &&
                active_zones_[j].hi_key == active_zones_[i].hi_key) {
                col_cnt++;
            }
        }
        if (col_cnt > max_vl) max_vl = col_cnt;
        if ((int)active_zones_[i].vel_layer + 1 > max_vl) {
            max_vl = (int)active_zones_[i].vel_layer + 1;
        }
    }
    if (max_vl > 4) max_vl = 4;
    if (max_vl < 1) max_vl = 1;
    active_vel_layers_ = max_vl;
}

int MultisampleBank::active_key_layer_count() {
    if (active_zone_cnt_ <= 0) return 0;
    int sel = last_zone_idx_;
    if (sel < 0 || sel >= active_zone_cnt_) sel = 0;
    uint8_t lo_k = active_zones_[sel].lo_key;
    uint8_t hi_k = active_zones_[sel].hi_key;
    int cnt = 0;
    for (int i = 0; i < active_zone_cnt_; i++) {
        if (active_zones_[i].lo_key == lo_k && active_zones_[i].hi_key == hi_k) cnt++;
    }
    return cnt;
}

bool MultisampleBank::split_zone_at_note(uint8_t target_note, int8_t kb_octave, uint8_t layer_mode) {
    if (live_rec_active_) return false;
    const int note_i   = (target_note <= 127u) ? (int)target_note : 60;
    const int kb_mid   = 66 + (int)kb_octave * 12; /* Exact 50% midpoint of 37-key keyboard [48..84] + oct*12 */
    const int n_layers = (layer_mode < 1u) ? 1 : ((layer_mode > 4u) ? 4 : (int)layer_mode);

    /* Top 50% of keyboard -> split directly to the LEFT of target_note ([lo..note-1] | [note..hi]).
     * Bottom 50% of keyboard -> split directly to the RIGHT of target_note ([lo..note] | [note+1..hi]). */
    int left_hi  = (note_i >= kb_mid) ? (note_i - 1) : note_i;
    int right_lo = left_hi + 1;
    if (left_hi < 0 || right_lo > 127) return false;

    /* Copy-on-write on built-ins & EMPTY workspace */
    if (active_inst_ < MS_BUILTIN_INSTS || active_inst_ == empty_slot_) {
        live_workspace_active_ = true;
        if (active_end_ < builtin_end_) active_end_ = builtin_end_;
    }

    /* Case A: Blank EMPTY workspace (0 zones) -> create both split halves with n_layers velocity zones each! */
    if (active_zone_cnt_ <= 0) {
        if (n_layers * 2 > MS_MAX_ZONES) return false;
        uint8_t d_lo[4], d_hi[4];
        default_vel_splits(n_layers, d_lo, d_hi);
        active_ready_ = false;
        armed_mask_   = 0ULL;

        int dst = 0;
        const int left_root  = (note_i <= left_hi) ? note_i : dsp::clampi((0 + left_hi) / 2, 0, left_hi);
        const int right_root = (note_i >= right_lo) ? note_i : dsp::clampi((right_lo + 127) / 2, right_lo, 127);
        for (int k = 0; k < n_layers; k++) {
            MultiZone& zl = active_zones_[dst++];
            zl = MultiZone{};
            zl.sr_ratio  = 1.0f; zl.gain = 1.0f;
            zl.root_note = (uint8_t)left_root;
            zl.lo_key    = 0u;   zl.hi_key = (uint8_t)left_hi;
            zl.lo_vel    = d_lo[k]; zl.hi_vel = d_hi[k];
            zl.vel_layer = (uint8_t)k;
        }
        for (int k = 0; k < n_layers; k++) {
            MultiZone& zr = active_zones_[dst++];
            zr = MultiZone{};
            zr.sr_ratio  = 1.0f; zr.gain = 1.0f;
            zr.root_note = (uint8_t)right_root;
            zr.lo_key    = (uint8_t)right_lo; zr.hi_key = 127u;
            zr.lo_vel    = d_lo[k]; zr.hi_vel = d_hi[k];
            zr.vel_layer = (uint8_t)k;
        }
        active_zone_cnt_   = dst;
        active_vel_layers_ = n_layers;
        live_dirty_        = true;
        last_hit_silent_   = false;
        active_ready_      = true;

        int za = -1, zb = -1; float bb = 0.0f;
        int hit = find_zones((uint8_t)note_i, last_hit_vel_, false, za, zb, bb);
        last_zone_idx_ = (hit >= 0 && hit < active_zone_cnt_) ? hit : 0;
        (void)save_ram_draft();
        return true;
    }

    /* Case B: Locate the active key column covering target_note */
    int col_ref = -1;
    int sel = last_zone_idx_;
    if (sel >= 0 && sel < active_zone_cnt_ &&
        note_i >= (int)active_zones_[sel].lo_key && note_i <= (int)active_zones_[sel].hi_key) {
        col_ref = sel;
    } else {
        for (int i = 0; i < active_zone_cnt_; i++) {
            if (note_i >= (int)active_zones_[i].lo_key && note_i <= (int)active_zones_[i].hi_key) {
                col_ref = i;
                break;
            }
        }
    }
    if (col_ref < 0) return false;

    const uint8_t col_lo = active_zones_[col_ref].lo_key;
    const uint8_t col_hi = active_zones_[col_ref].hi_key;
    if (left_hi < (int)col_lo || right_lo > (int)col_hi) return false; /* Cannot split further! */

    /* Count zones in this column & verify MS_MAX_ZONES headroom */
    int col_cnt = 0;
    for (int i = 0; i < active_zone_cnt_; i++) {
        if (active_zones_[i].lo_key == col_lo && active_zones_[i].hi_key == col_hi) col_cnt++;
    }
    if (col_cnt <= 0 || active_zone_cnt_ + col_cnt > MS_MAX_ZONES) return false;

    static MultiZone        s_split[MS_MAX_ZONES];
    static elz_sd_ms_file_t s_split_files[MS_MAX_ZONES];
    int dst = 0;
    for (int i = 0; i < active_zone_cnt_; i++) {
        const MultiZone& z = active_zones_[i];
        if (z.lo_key != col_lo || z.hi_key != col_hi) {
            s_split[dst]       = z;
            s_split_files[dst] = active_zone_files_[i];
            dst++;
            continue;
        }
        /* Split z into left [col_lo..left_hi] and right [right_lo..col_hi] */
        const bool has_audio   = (z.length >= 4u);
        const bool root_on_lhs = ((int)z.root_note <= left_hi);
        const int  mid_l       = ((int)col_lo + left_hi) / 2;
        const int  mid_r       = (right_lo + (int)col_hi) / 2;

        MultiZone zl = z;
        MultiZone zr = z;
        elz_sd_ms_file_t fl = active_zone_files_[i];
        elz_sd_ms_file_t fr = active_zone_files_[i];
        zl.lo_key = col_lo;            zl.hi_key = (uint8_t)left_hi;
        zr.lo_key = (uint8_t)right_lo; zr.hi_key = col_hi;

        if (has_audio) {
            if (root_on_lhs) {
                /* Left keeps recorded audio; newly carved right half starts empty ready for FN+OK! */
                zr.pool_offset = 0u; zr.length = 0u; zr.prebuf_frames = 0u; zr.loop_start = 0u; zr.loop_end = 0u;
                zr.sr_ratio = 1.0f;  zr.gain = 1.0f; zr.tune_semi = 0.0f; zr.loop_enabled = 0u;
                zr.channels = 1u;    zr.is_streaming = 0u; zr.data_byte_offset = 0u;
                zr.root_note = (note_i >= right_lo) ? (uint8_t)note_i : (uint8_t)mid_r;
                memset(&fr, 0, sizeof(fr));
            } else {
                /* Right keeps recorded audio; newly carved left half starts empty ready for FN+OK! */
                zl.pool_offset = 0u; zl.length = 0u; zl.prebuf_frames = 0u; zl.loop_start = 0u; zl.loop_end = 0u;
                zl.sr_ratio = 1.0f;  zl.gain = 1.0f; zl.tune_semi = 0.0f; zl.loop_enabled = 0u;
                zl.channels = 1u;    zl.is_streaming = 0u; zl.data_byte_offset = 0u;
                zl.root_note = (note_i <= left_hi) ? (uint8_t)note_i : (uint8_t)mid_l;
                memset(&fl, 0, sizeof(fl));
            }
        } else {
            zl.root_note = (note_i <= left_hi)  ? (uint8_t)note_i : (uint8_t)mid_l;
            zr.root_note = (note_i >= right_lo) ? (uint8_t)note_i : (uint8_t)mid_r;
            zl.channels = 1u; zl.is_streaming = 0u; zl.prebuf_frames = 0u;
            zr.channels = 1u; zr.is_streaming = 0u; zr.prebuf_frames = 0u;
        }
        s_split[dst]       = zl; s_split_files[dst] = fl; dst++;
        s_split[dst]       = zr; s_split_files[dst] = fr; dst++;
    }

    active_ready_ = false;
    reset_all_streams();
    memcpy(active_zones_, s_split, (size_t)dst * sizeof(MultiZone));
    memcpy(active_zone_files_, s_split_files, (size_t)dst * sizeof(elz_sd_ms_file_t));
    active_zone_cnt_ = dst;
    armed_mask_      = 0ULL; /* Clean slate so user can immediately FN-toggle whichever split zone they want! */
    recompute_vel_layer_count();
    live_dirty_      = true;
    last_hit_silent_ = false;
    active_ready_    = (active_zone_cnt_ > 0);

    int za = -1, zb = -1; float bb = 0.0f;
    int hit = find_zones((uint8_t)note_i, last_hit_vel_, false, za, zb, bb);
    if (hit >= 0 && hit < active_zone_cnt_) {
        last_zone_idx_  = hit;
        last_hit_layer_ = active_zones_[hit].vel_layer;
    } else if (active_zone_cnt_ > 0) {
        last_zone_idx_ = 0;
    }
    (void)save_ram_draft();
    return true;
}

uint8_t MultisampleBank::active_zone_lo_vel() {
    if (active_zone_cnt_ <= 0) return 0u;
    int sel = last_zone_idx_;
    if (sel < 0 || sel >= active_zone_cnt_) return 0u;
    return active_zones_[sel].lo_vel;
}

int MultisampleBank::armed_zone_count() {
    int c = 0;
    uint64_t m = armed_mask_;
    for (int i = 0; i < active_zone_cnt_ && i < 64; i++) {
        if ((m >> (unsigned)i) & 1ULL) c++;
    }
    return c;
}

bool MultisampleBank::toggle_zone_at_cursor(uint8_t target_note, uint8_t target_vel, uint8_t layer_mode) {
    if (live_rec_active_) return false;
    const uint8_t note_c = (target_note <= 127u) ? target_note : 60u;
    const uint8_t vel_c  = (target_vel  <= 127u) ? target_vel  : 96u;
    const int n_layers   = (layer_mode < 1u) ? 1 : ((layer_mode > 4u) ? 4 : (int)layer_mode);

    /* If workspace is completely empty (e.g. EMPTY patch), materialize 1..4 empty zones at target_note & arm! */
    if (active_zone_cnt_ <= 0) {
        uint8_t d_lo[4], d_hi[4];
        default_vel_splits(n_layers, d_lo, d_hi);
        active_ready_ = false;
        for (int k = 0; k < n_layers && k < MS_MAX_ZONES; k++) {
            MultiZone& z = active_zones_[k];
            z = MultiZone{};
            z.sr_ratio  = 1.0f;
            z.gain      = 1.0f;
            z.root_note = note_c;
            z.lo_key    = 0u;
            z.hi_key    = 127u;
            z.lo_vel    = d_lo[k];
            z.hi_vel    = d_hi[k];
            z.vel_layer = (uint8_t)k;
        }
        active_zone_cnt_       = n_layers;
        active_vel_layers_     = n_layers;
        live_workspace_active_ = true;
        live_dirty_            = true;
        if (active_end_ < builtin_end_) active_end_ = builtin_end_;
        active_ready_          = true;

        int chosen = 0;
        for (int k = 0; k < n_layers; k++) {
            if (vel_c >= active_zones_[k].lo_vel && vel_c <= active_zones_[k].hi_vel) { chosen = k; break; }
        }
        last_hit_note_    = note_c;
        last_hit_vel_     = vel_c;
        last_hit_raw_vel_ = vel_c;
        last_hit_layer_   = active_zones_[chosen].vel_layer;
        last_hit_silent_  = false;
        last_zone_idx_    = chosen;
        armed_mask_       = (1ULL << (unsigned)chosen);
        (void)save_ram_draft();
        return true;
    }

    int sel = last_zone_idx_;
    if (sel < 0 || sel >= active_zone_cnt_) {
        int za = -1, zb = -1; float bb = 0.0f;
        sel = find_zones(note_c, vel_c, false, za, zb, bb);
        if (sel < 0 || sel >= active_zone_cnt_) sel = 0;
    }
    last_zone_idx_ = sel;
    armed_mask_ ^= (1ULL << (unsigned)sel);
    return true;
}

bool MultisampleBank::set_key_vel_layers(uint8_t target_note, uint8_t mode) {
    if (live_rec_active_) return false;
    const int n_want = (mode < 1u) ? 1 : ((mode > 4u) ? 4 : (int)mode);

    /* Copy-on-write on built-ins & EMPTY workspace */
    if (active_inst_ < MS_BUILTIN_INSTS || active_inst_ == empty_slot_) {
        live_workspace_active_ = true;
        if (active_end_ < builtin_end_) active_end_ = builtin_end_;
    }

    uint8_t key_root = (target_note <= 127u) ? target_note : 60u;
    uint8_t col_lo   = 0u;
    uint8_t col_hi   = 127u;
    int sel = last_zone_idx_;
    if (active_zone_cnt_ > 0 && sel >= 0 && sel < active_zone_cnt_) {
        key_root = active_zones_[sel].root_note;
        col_lo   = active_zones_[sel].lo_key;
        col_hi   = active_zones_[sel].hi_key;
    }

    /* Gather existing zones on this exact key column [col_lo..col_hi] sorted ascending by lo_vel */
    int old_idx[MS_MAX_ZONES];
    int m = 0;
    for (int i = 0; i < active_zone_cnt_; i++) {
        if (active_zones_[i].lo_key == col_lo && active_zones_[i].hi_key == col_hi) old_idx[m++] = i;
    }
    for (int i = 1; i < m; i++) {
        int ki = old_idx[i];
        int j = i - 1;
        while (j >= 0 && active_zones_[old_idx[j]].lo_vel > active_zones_[ki].lo_vel) {
            old_idx[j + 1] = old_idx[j];
            j--;
        }
        old_idx[j + 1] = ki;
    }

    int old_sel_k = -1;
    for (int k = 0; k < m; k++) {
        if (old_idx[k] == sel) { old_sel_k = k; break; }
    }

    uint8_t d_lo[4], d_hi[4];
    default_vel_splits(n_want, d_lo, d_hi);

    active_ready_ = false;
    armed_mask_   = 0ULL; /* Clear stale zone indices when layer count changes */

    if (m == n_want && m > 0) {
        for (int k = 0; k < m; k++) active_zones_[old_idx[k]].vel_layer = (uint8_t)k;
        active_ready_ = (active_zone_cnt_ > 0);
        return true;
    }

    /* Build N replacement zones for this column (preserving exact lo_key/hi_key, SD file handles & recorded audio!) */
    MultiZone        repl[4];
    elz_sd_ms_file_t repl_f[4];
    memset(repl_f, 0, sizeof(repl_f));
    if (n_want == 1) {
        int pick_k = -1;
        if (old_sel_k >= 0 && active_zones_[old_idx[old_sel_k]].length > 0u) pick_k = old_sel_k;
        else {
            for (int k = 0; k < m; k++) {
                if (active_zones_[old_idx[k]].length > 0u) { pick_k = k; break; }
            }
        }
        if (pick_k >= 0) {
            repl[0]   = active_zones_[old_idx[pick_k]];
            repl_f[0] = active_zone_files_[old_idx[pick_k]];
        } else {
            repl[0] = MultiZone{};
            repl[0].sr_ratio  = 1.0f;
            repl[0].gain      = 1.0f;
            repl[0].channels  = 1u;
            repl[0].root_note = key_root;
        }
        repl[0].lo_key    = col_lo;
        repl[0].hi_key    = col_hi;
        repl[0].lo_vel    = 0u;
        repl[0].hi_vel    = 127u;
        repl[0].vel_layer = 0u;
    } else {
        for (int k = 0; k < n_want; k++) {
            if (k < m) {
                repl[k]   = active_zones_[old_idx[k]];
                repl_f[k] = active_zone_files_[old_idx[k]];
            } else {
                repl[k] = MultiZone{};
                repl[k].sr_ratio  = 1.0f;
                repl[k].gain      = 1.0f;
                repl[k].channels  = 1u;
                repl[k].root_note = key_root;
            }
            repl[k].lo_key    = col_lo;
            repl[k].hi_key    = col_hi;
            repl[k].lo_vel    = d_lo[k];
            repl[k].hi_vel    = d_hi[k];
            repl[k].vel_layer = (uint8_t)k;
        }
    }

    /* Rebuild active_zones_[] keeping all other columns untouched + inserting repl[0..n_want-1] */
    static MultiZone        s_rebuilt[MS_MAX_ZONES];
    static elz_sd_ms_file_t s_rebuilt_files[MS_MAX_ZONES];
    int dst = 0;
    for (int i = 0; i < active_zone_cnt_; i++) {
        if (!(active_zones_[i].lo_key == col_lo && active_zones_[i].hi_key == col_hi) && dst < MS_MAX_ZONES) {
            s_rebuilt[dst]       = active_zones_[i];
            s_rebuilt_files[dst] = active_zone_files_[i];
            dst++;
        }
    }
    int first_new = dst;
    for (int k = 0; k < n_want && dst < MS_MAX_ZONES; k++) {
        s_rebuilt[dst]       = repl[k];
        s_rebuilt_files[dst] = repl_f[k];
        dst++;
    }
    reset_all_streams();
    memcpy(active_zones_, s_rebuilt, (size_t)dst * sizeof(MultiZone));
    memcpy(active_zone_files_, s_rebuilt_files, (size_t)dst * sizeof(elz_sd_ms_file_t));
    active_zone_cnt_ = dst;

    recompute_vel_layer_count();
    live_dirty_      = true;
    last_hit_silent_ = false;
    active_ready_    = (active_zone_cnt_ > 0);

    /* Highlight whichever zone matches the player's last hit velocity on this key! */
    int chosen = -1;
    uint8_t hv = last_hit_vel_;
    for (int i = first_new; i < active_zone_cnt_; i++) {
        if (hv >= active_zones_[i].lo_vel && hv <= active_zones_[i].hi_vel) { chosen = i; break; }
    }
    if (chosen < 0 && first_new < active_zone_cnt_) chosen = first_new;
    last_zone_idx_ = chosen;
    if (chosen >= 0) {
        last_hit_layer_ = active_zones_[chosen].vel_layer;
    }
    (void)save_ram_draft();
    return true;
}

bool MultisampleBank::adjust_active_zone_floor(int delta) {
    if (live_rec_active_ || delta == 0 || active_zone_cnt_ <= 0) return false;
    int idx = last_zone_idx_;
    if (idx < 0 || idx >= active_zone_cnt_) return false;

    if (active_inst_ < MS_BUILTIN_INSTS || active_inst_ == empty_slot_) {
        live_workspace_active_ = true;
        if (active_end_ < builtin_end_) active_end_ = builtin_end_;
    }

    MultiZone& z = active_zones_[idx];

    /* Locate zone directly beneath z on the same key column (if any) */
    int below_idx = -1;
    int best_hi   = -1;
    for (int i = 0; i < active_zone_cnt_; i++) {
        if (i == idx) continue;
        const MultiZone& o = active_zones_[i];
        if (o.lo_key != z.lo_key || o.hi_key != z.hi_key) continue;
        if (o.lo_vel < z.lo_vel && (int)o.hi_vel > best_hi) {
            best_hi   = (int)o.hi_vel;
            below_idx = i;
        }
    }

    int min_lo = (below_idx >= 0) ? ((int)active_zones_[below_idx].lo_vel + 4) : 0;
    int max_lo = ((int)z.hi_vel >= 4) ? ((int)z.hi_vel - 4) : 0;
    if (min_lo > max_lo) return false;

    int new_lo = dsp::clampi((int)z.lo_vel + delta, min_lo, max_lo);
    if (new_lo == (int)z.lo_vel) return false;

    z.lo_vel = (uint8_t)new_lo;
    if (below_idx >= 0) {
        active_zones_[below_idx].hi_vel = (uint8_t)(new_lo - 1);
    }
    live_dirty_ = true;
    (void)save_ram_draft();
    return true;
}

void MultisampleBank::clear_all_zones() {
    if (live_rec_active_) cancel_live_rec();
    active_ready_          = false;
    reset_all_streams();
    active_zone_cnt_       = 0;
    active_vel_layers_     = 1;
    live_workspace_active_ = true;
    live_dirty_            = false;
    armed_mask_            = 0ULL;
    rec_armed_mask_        = 0ULL;
    if (active_end_ < builtin_end_) active_end_ = builtin_end_;
    last_zone_idx_         = -1;
    last_hit_silent_       = false;
}

bool MultisampleBank::start_live_rec(uint8_t target_note, uint8_t vel_layer_mode) {
    if (!pool_ || pool_cap_ <= builtin_end_ + 4096u) return false;
    if (live_rec_active_) return false;

    /* Copy-on-write on built-ins: keep all existing zones so user can record into the exact toggled/highlighted zone(s)! */
    if (!live_workspace_active_ && active_inst_ < MS_BUILTIN_INSTS) {
        live_workspace_active_ = true;
        if (active_end_ < builtin_end_) active_end_ = builtin_end_;
        live_dirty_ = true;
    }
    if (active_end_ < builtin_end_) active_end_ = builtin_end_;

    const uint32_t rec_lim = (has_ram_draft_ && draft_pool_start_ > active_end_ + 4800u)
                           ? draft_pool_start_ : pool_cap_;
    if (active_end_ + 4800u >= rec_lim) return false;

    const uint8_t note_c = (target_note <= 127u) ? target_note : 60u;
    const int n_layers   = (vel_layer_mode < 1u) ? 1 : ((vel_layer_mode > 4u) ? 4 : (int)vel_layer_mode);
    rec_layer_mode_      = (uint8_t)n_layers;

    /* Sanitize armed_mask_ against active_zone_cnt_ */
    uint64_t valid_bits = (active_zone_cnt_ >= 64) ? ~0ULL
                        : ((active_zone_cnt_ > 0) ? ((1ULL << (unsigned)active_zone_cnt_) - 1ULL) : 0ULL);
    armed_mask_ &= valid_bits;

    if (armed_mask_ != 0ULL) {
        /* Multi-zone armed recording: record simultaneously into ALL zones toggled ON via FN! */
        rec_was_auto_armed_ = false;
        rec_armed_mask_     = armed_mask_;
        int first_z = -1;
        for (int i = 0; i < active_zone_cnt_; i++) {
            if ((rec_armed_mask_ >> (unsigned)i) & 1ULL) { first_z = i; break; }
        }
        rec_target_zone_ = first_z;
        if (first_z >= 0) {
            const MultiZone& fz = active_zones_[first_z];
            rec_root_note_ = (fz.length < 4u && note_c >= fz.lo_key && note_c <= fz.hi_key) ? note_c : fz.root_note;
            rec_lo_key_    = fz.lo_key;
            rec_hi_key_    = fz.hi_key;
            rec_lo_vel_    = fz.lo_vel;
            rec_hi_vel_    = fz.hi_vel;
            rec_vel_layer_ = fz.vel_layer;
        }
    } else {
        /* No zones toggled ON -> auto-toggle ON the exact zone under the note indicator (NO auto-splitting!). */
        rec_was_auto_armed_ = true;
        if (active_zone_cnt_ <= 0) {
            /* Blank EMPTY workspace -> create 1..4 zones covering 0..127 and arm matching velocity slot! */
            uint8_t d_lo[4], d_hi[4];
            default_vel_splits(n_layers, d_lo, d_hi);
            active_ready_ = false;
            for (int k = 0; k < n_layers && k < MS_MAX_ZONES; k++) {
                MultiZone& z = active_zones_[k];
                z = MultiZone{};
                z.sr_ratio  = 1.0f;
                z.gain      = 1.0f;
                z.root_note = note_c;
                z.lo_key    = 0u;
                z.hi_key    = 127u;
                z.lo_vel    = d_lo[k];
                z.hi_vel    = d_hi[k];
                z.vel_layer = (uint8_t)k;
            }
            active_zone_cnt_   = n_layers;
            active_vel_layers_ = n_layers;
            active_ready_      = true;

            int chosen = 0;
            uint8_t hv = last_hit_vel_;
            for (int k = 0; k < n_layers; k++) {
                if (hv >= active_zones_[k].lo_vel && hv <= active_zones_[k].hi_vel) { chosen = k; break; }
            }
            last_zone_idx_   = chosen;
            armed_mask_      = (1ULL << (unsigned)chosen);
            rec_armed_mask_  = armed_mask_;
            rec_target_zone_ = chosen;
            rec_root_note_   = active_zones_[chosen].root_note;
            rec_lo_key_      = active_zones_[chosen].lo_key;
            rec_hi_key_      = active_zones_[chosen].hi_key;
            rec_lo_vel_      = active_zones_[chosen].lo_vel;
            rec_hi_vel_      = active_zones_[chosen].hi_vel;
            rec_vel_layer_   = active_zones_[chosen].vel_layer;
        } else {
            int sel = last_zone_idx_;
            if (sel < 0 || sel >= active_zone_cnt_) {
                int za = -1, zb = -1; float bb = 0.0f;
                sel = find_zones(note_c, last_hit_vel_, false, za, zb, bb);
                if (sel < 0 || sel >= active_zone_cnt_) sel = 0;
            }
            const MultiZone& sz = active_zones_[sel];
            armed_mask_      = (1ULL << (unsigned)sel);
            rec_armed_mask_  = armed_mask_;
            rec_target_zone_ = sel;
            rec_root_note_   = (sz.length < 4u && note_c >= sz.lo_key && note_c <= sz.hi_key) ? note_c : sz.root_note;
            rec_lo_key_      = sz.lo_key;
            rec_hi_key_      = sz.hi_key;
            rec_lo_vel_      = sz.lo_vel;
            rec_hi_vel_      = sz.hi_vel;
            rec_vel_layer_   = sz.vel_layer;
        }
    }

    rec_start_off_  = active_end_;
    rec_pos_        = 0u;
    uint32_t avail  = rec_lim - active_end_;
    rec_max_len_    = (avail > 48000u * 8u) ? (48000u * 8u) : avail; /* Up to 8.0 s per sampled take */
    live_rec_active_ = true;
    return true;
}

void MultisampleBank::feed_live_rec_block(const float* in_l, const float* in_r, uint32_t nframes) {
    if (!live_rec_active_ || !pool_) return;
    uint32_t pos = rec_pos_;
    const uint32_t lim = rec_max_len_;
    if (pos >= lim) return;
    int16_t* dst = pool_ + rec_start_off_;
    for (uint32_t i = 0u; i < nframes && pos < lim; i++) {
        float l = in_l ? in_l[i] : 0.0f;
        float r = in_r ? in_r[i] : l;
        float m = (l + r) * 0.5f;
        if (m >  0.99f) m =  0.99f;
        if (m < -0.99f) m = -0.99f;
        dst[pos++] = (int16_t)(m * 32760.0f);
    }
    rec_pos_ = pos;
}

void MultisampleBank::cancel_live_rec() {
    live_rec_active_ = false;
    rec_pos_ = 0u;
    if (rec_was_auto_armed_) armed_mask_ = 0ULL;
    rec_armed_mask_     = 0ULL;
    rec_was_auto_armed_ = false;
}

bool MultisampleBank::stop_live_rec() {
    if (!live_rec_active_) return false;
    live_rec_active_ = false;
    const uint32_t raw_len = rec_pos_;
    const uint64_t mask = rec_armed_mask_;
    rec_armed_mask_     = 0ULL;
    rec_was_auto_armed_ = false;
    if (raw_len < 512u || !pool_ || mask == 0ULL) {
        armed_mask_ = 0ULL;
        return false;
    }

    int16_t* buf = pool_ + rec_start_off_;

    /* 1. Auto-trim leading silence (-36 dB threshold, preserving 2 ms / 96-sample attack pre-roll!) */
    uint32_t first_sig = 0u;
    bool found_sig = false;
    for (uint32_t i = 0u; i < raw_len; i++) {
        int32_t a = buf[i];
        if (a < 0) a = -a;
        if (a >= 480) { first_sig = i; found_sig = true; break; }
    }
    uint32_t trim_s = (found_sig && first_sig > 96u) ? (first_sig - 96u) : 0u;
    uint32_t len = raw_len - trim_s;
    if (len < 256u) { trim_s = 0u; len = raw_len; }
    if (trim_s > 0u) {
        memmove(buf, buf + trim_s, (size_t)len * sizeof(int16_t));
    }

    /* 2. Peak normalize to ~90% headroom so soft & loud sources match cleanly */
    int32_t pk = 0;
    for (uint32_t i = 0u; i < len; i++) {
        int32_t a = buf[i];
        if (a < 0) a = -a;
        if (a > pk) pk = a;
    }
    if (pk > 40 && pk < 27500) {
        float g = 29500.0f / (float)pk;
        if (g > 24.0f) g = 24.0f;
        for (uint32_t i = 0u; i < len; i++) {
            float v = (float)buf[i] * g;
            if (v >  32700.0f) v =  32700.0f;
            if (v < -32700.0f) v = -32700.0f;
            buf[i] = (int16_t)v;
        }
    }

    /* 3. Smooth 3 ms anti-click tail fade-out */
    uint32_t fade_out = (len > 288u) ? 144u : (len >> 2);
    for (uint32_t k = 0u; k < fade_out; k++) {
        float w = (float)(fade_out - k) / (float)fade_out;
        buf[len - fade_out + k] = (int16_t)((float)buf[len - fade_out + k] * w);
    }

    /* 4. Atomically commit single captured PCM buffer into EVERY toggled-ON zone (zero duplicate RAM!) */
    active_ready_ = false;
    int last_written = -1;
    for (int zi = 0; zi < active_zone_cnt_; zi++) {
        if (((mask >> (unsigned)zi) & 1ULL) == 0ULL) continue;
        MultiZone& z = active_zones_[zi];
        if (z.length < 4u && rec_root_note_ >= z.lo_key && rec_root_note_ <= z.hi_key) {
            z.root_note = rec_root_note_;
        }
        z.pool_offset      = rec_start_off_;
        z.length           = len;
        z.prebuf_frames    = len;
        z.data_byte_offset = 0u;
        z.channels         = 1u;
        z.is_streaming     = 0u;
        z.loop_start       = (len > 4800u) ? (len / 3u) : 0u;
        z.loop_end         = (len > 4800u) ? (len - 512u) : 0u;
        z.sr_ratio         = 1.0f;
        z.gain             = 1.0f;
        z.tune_semi        = 0.0f;
        z.loop_enabled     = 0u;
        memset(&active_zone_files_[zi], 0, sizeof(active_zone_files_[zi]));
        last_written   = zi;
    }

    armed_mask_ = 0ULL; /* Clear armed toggles after committing take */
    if (last_written < 0) {
        active_ready_ = (active_zone_cnt_ > 0);
        return false;
    }

    active_end_       = rec_start_off_ + len;
    live_dirty_       = true;
    last_hit_note_    = active_zones_[last_written].root_note;
    last_hit_vel_     = (uint8_t)(((int)active_zones_[last_written].lo_vel + (int)active_zones_[last_written].hi_vel) / 2);
    last_hit_raw_vel_ = last_hit_vel_;
    last_hit_layer_   = active_zones_[last_written].vel_layer;
    last_hit_silent_  = false;
    last_zone_idx_    = last_written;
    active_ready_     = (active_zone_cnt_ > 0);
    return true;
}

bool MultisampleBank::delete_active_zone(uint8_t fallback_note) {
    if (live_rec_active_) cancel_live_rec();
    if (active_zone_cnt_ <= 0) return false;

    int del_idx = last_zone_idx_;
    if (del_idx < 0 || del_idx >= active_zone_cnt_) {
        int za = -1, zb = -1; float bb = 0.0f;
        del_idx = find_zones(fallback_note, last_hit_vel_, false, za, zb, bb);
    }
    if (del_idx < 0 || del_idx >= active_zone_cnt_) del_idx = active_zone_cnt_ - 1;

    active_ready_ = false;
    reset_all_streams();
    for (int i = del_idx; i + 1 < active_zone_cnt_; i++) {
        active_zones_[i]      = active_zones_[i + 1];
        active_zone_files_[i] = active_zone_files_[i + 1];
    }
    active_zone_cnt_--;

    /* Shift armed_mask_ bits cleanly when removing del_idx */
    uint64_t low  = (del_idx > 0) ? (armed_mask_ & ((1ULL << (unsigned)del_idx) - 1ULL)) : 0ULL;
    uint64_t high = (del_idx < 63) ? ((armed_mask_ >> (unsigned)(del_idx + 1)) << (unsigned)del_idx) : 0ULL;
    armed_mask_   = low | high;

    /* Copy-on-write when editing a built-in instrument: leaves builtin_zones_[] & built-in PCM untouched! */
    if (active_inst_ < MS_BUILTIN_INSTS || active_inst_ == empty_slot_) {
        live_workspace_active_ = true;
        if (active_end_ < builtin_end_) active_end_ = builtin_end_;
    }
    live_dirty_ = (active_zone_cnt_ > 0);
    recompute_vel_layer_count();
    active_ready_ = (active_zone_cnt_ > 0);

    if (active_zone_cnt_ > 0) {
        int za = -1, zb = -1; float bb = 0.0f;
        int nxt = find_zones(last_hit_note_, last_hit_vel_, false, za, zb, bb);
        if (nxt >= 0 && nxt < active_zone_cnt_) {
            last_zone_idx_   = nxt;
            last_hit_silent_ = false;
        } else {
            last_zone_idx_ = (del_idx < active_zone_cnt_) ? del_idx : (active_zone_cnt_ - 1);
        }
        (void)save_ram_draft();
    } else {
        last_zone_idx_   = -1;
        last_hit_silent_ = false;
    }
    return true;
}

static uint32_t append_str_buf(char* dst, uint32_t pos, uint32_t cap, const char* s) {
    while (s && *s && pos + 1u < cap) dst[pos++] = *s++;
    return pos;
}

static uint32_t append_u32_buf(char* dst, uint32_t pos, uint32_t cap, uint32_t v) {
    char tmp[12];
    int n = 0;
    if (v == 0u) tmp[n++] = '0';
    else { while (v > 0u && n < 11) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } }
    while (n > 0 && pos + 1u < cap) dst[pos++] = tmp[--n];
    return pos;
}

int MultisampleBank::write_active_sfz_to_sd(const char* folder_name, uint8_t* xfer_buf, uint32_t xfer_cap) {
    if (!folder_name || !folder_name[0] || !xfer_buf || xfer_cap < 65536u || !pool_ || active_zone_cnt_ <= 0) {
        return -1;
    }

    auto w32 = [](uint8_t* p, uint32_t v) {
        p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
        p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
    };
    auto w16 = [](uint8_t* p, uint16_t v) {
        p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
    };

    /* 1. Write unique recorded zones (deduplicating multi-zone shared buffers!) as Z01.WAV..Z64.WAV */
    int zone_wav_id[MS_MAX_ZONES];
    int written_zones = 0;
    for (int zi = 0; zi < active_zone_cnt_; zi++) {
        zone_wav_id[zi] = -1;
        const MultiZone& z = active_zones_[zi];
        if (z.length < 16u || z.pool_offset >= pool_cap_) continue;
        /* Check if an earlier zone already wrote this exact PCM buffer! */
        int shared = -1;
        for (int prev = 0; prev < zi; prev++) {
            if (zone_wav_id[prev] >= 0 &&
                active_zones_[prev].is_streaming == z.is_streaming &&
                active_zones_[prev].channels == z.channels &&
                active_zones_[prev].pool_offset == z.pool_offset &&
                active_zones_[prev].length == z.length) {
                shared = zone_wav_id[prev];
                break;
            }
        }
        if (shared >= 0) {
            zone_wav_id[zi] = shared;
            written_zones++;
            continue;
        }
        const uint32_t ch = (z.channels == 2u) ? 2u : 1u;
        const uint32_t max_wav_frames = (xfer_cap - 44u) / (2u * ch);
        uint32_t frames = z.length;
        if (frames > max_wav_frames) frames = max_wav_frames;
        uint32_t data_bytes = 0u;

        if (z.is_streaming == 0u) {
            uint32_t avail_frames = (pool_cap_ > z.pool_offset) ? ((pool_cap_ - z.pool_offset) / ch) : 0u;
            if (frames > avail_frames) frames = avail_frames;
            data_bytes = frames * ch * 2u;
            memcpy(xfer_buf + 44, pool_ + z.pool_offset, data_bytes);
        } else {
            /* Stream full PCM from SD source WAV into xfer_buf + 44 when exporting modified SD instrument! */
            static uint8_t s_exp_raw[8192];
            const uint32_t bps_b  = (uint32_t)(z.src_bps >> 3);
            const uint32_t stride = ch * bps_b;
            if (stride == 0u) continue;
            uint32_t max_bf = (uint32_t)sizeof(s_exp_raw) / stride;
            uint32_t done_f = 0u;
            int16_t* dst_pcm = (int16_t*)(xfer_buf + 44);
            while (done_f < frames) {
                uint32_t batch = frames - done_f;
                if (batch > max_bf) batch = max_bf;
                uint32_t got_b = 0u;
                if (elz_sd_read_multisample_chunk(&active_zone_files_[zi],
                                                  z.data_byte_offset + done_f * stride,
                                                  s_exp_raw, batch * stride, &got_b) != 0 || got_b < stride) {
                    break;
                }
                uint32_t gf = got_b / stride;
                if (gf > batch) gf = batch;
                decode_pcm_frames_to_i16(s_exp_raw, gf, z.src_afmt, z.src_bps, (uint8_t)ch,
                                         dst_pcm + done_f * ch, (uint8_t)ch);
                done_f += gf;
                if (got_b < batch * stride) break;
            }
            frames = done_f;
            if (frames < 16u) continue;
            data_bytes = frames * ch * 2u;
        }

        uint32_t wav_sr = (uint32_t)(z.sr_ratio * 48000.0f + 0.5f);
        if (wav_sr < 8000u || wav_sr > 192000u) wav_sr = 48000u;
        memcpy(xfer_buf + 0,  "RIFF", 4); w32(xfer_buf + 4, 36u + data_bytes); memcpy(xfer_buf + 8,  "WAVE", 4);
        memcpy(xfer_buf + 12, "fmt ", 4); w32(xfer_buf + 16, 16u); w16(xfer_buf + 20, 1u); w16(xfer_buf + 22, (uint16_t)ch);
        w32(xfer_buf + 24, wav_sr); w32(xfer_buf + 28, wav_sr * ch * 2u); w16(xfer_buf + 32, (uint16_t)(ch * 2u)); w16(xfer_buf + 34, 16u);
        memcpy(xfer_buf + 36, "data", 4); w32(xfer_buf + 40, data_bytes);

        int n1 = zi + 1;
        char zfn[12];
        zfn[0] = 'Z'; zfn[1] = (char)('0' + (n1 / 10)); zfn[2] = (char)('0' + (n1 % 10));
        zfn[3] = '.'; zfn[4] = 'W'; zfn[5] = 'A'; zfn[6] = 'V'; zfn[7] = '\0';
        if (elz_sd_save_multisample_file(folder_name, zfn, xfer_buf, 44u + data_bytes) != 0) {
            return -2;
        }
        zone_wav_id[zi] = n1;
        written_zones++;
    }
    if (written_zones == 0) return 0;

    /* 2. Write standard SFZ descriptor (`INSTR.SFZ`) — `sample=` on its own line for 100% SFZ compliance! */
    char* sfz = (char*)xfer_buf;
    const uint32_t sfz_cap = (xfer_cap > 32768u) ? 32768u : xfer_cap;
    uint32_t p = 0u;
    p = append_str_buf(sfz, p, sfz_cap, "// EP1 OS Live Multisample\n<group>\n");
    for (int zi = 0; zi < active_zone_cnt_; zi++) {
        if (zone_wav_id[zi] < 0) continue;
        const MultiZone& z = active_zones_[zi];
        int n1 = zone_wav_id[zi];
        char zfn[12];
        zfn[0] = 'Z'; zfn[1] = (char)('0' + (n1 / 10)); zfn[2] = (char)('0' + (n1 % 10));
        zfn[3] = '.'; zfn[4] = 'W'; zfn[5] = 'A'; zfn[6] = 'V'; zfn[7] = '\0';

        p = append_str_buf(sfz, p, sfz_cap, "<region>\npitch_keycenter=");
        p = append_u32_buf(sfz, p, sfz_cap, z.root_note);
        p = append_str_buf(sfz, p, sfz_cap, " lokey=");
        p = append_u32_buf(sfz, p, sfz_cap, z.lo_key);
        p = append_str_buf(sfz, p, sfz_cap, " hikey=");
        p = append_u32_buf(sfz, p, sfz_cap, z.hi_key);
        p = append_str_buf(sfz, p, sfz_cap, " lovel=");
        p = append_u32_buf(sfz, p, sfz_cap, z.lo_vel);
        p = append_str_buf(sfz, p, sfz_cap, " hivel=");
        p = append_u32_buf(sfz, p, sfz_cap, z.hi_vel);
        if (z.loop_enabled && z.loop_end > z.loop_start + 32u) {
            p = append_str_buf(sfz, p, sfz_cap, " loop_mode=loop_continuous loop_start=");
            p = append_u32_buf(sfz, p, sfz_cap, z.loop_start);
            p = append_str_buf(sfz, p, sfz_cap, " loop_end=");
            p = append_u32_buf(sfz, p, sfz_cap, z.loop_end);
        }
        p = append_str_buf(sfz, p, sfz_cap, "\nsample=");
        p = append_str_buf(sfz, p, sfz_cap, zfn);
        p = append_str_buf(sfz, p, sfz_cap, "\n");
    }
    if (elz_sd_save_multisample_file(folder_name, "INSTR.SFZ", sfz, p) != 0) {
        return -3;
    }
    return written_zones;
}

int MultisampleBank::save_active_to_sd(const char* inst_name, uint8_t* xfer_buf, uint32_t xfer_cap) {
    if (!inst_name || !inst_name[0] || !xfer_buf || xfer_cap < 65536u || !pool_ || active_zone_cnt_ <= 0) {
        return -1;
    }
    if (live_rec_active_) (void)stop_live_rec();

    int wr = write_active_sfz_to_sd(inst_name, xfer_buf, xfer_cap);
    if (wr <= 0) return (wr == 0) ? -1 : wr;

    /* Clear temporary draft cleanly now that user permanently saved this instrument! */
    clear_live_draft(xfer_buf, xfer_cap);

    /* Re-scan SD folder table and point active_inst_ straight to the saved SD instrument! */
    char clean_target[16];
    int o = 0;
    for (int i = 0; inst_name[i] && o < 8; i++) {
        char c = inst_name[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') clean_target[o++] = c;
        else if (c == ' ') clean_target[o++] = '_';
    }
    if (o == 0) { clean_target[0] = 'M'; clean_target[1] = 'L'; clean_target[2] = 'T'; o = 3; }
    clean_target[o] = '\0';

    scan_sd_instruments(xfer_buf, xfer_cap);
    int found = -1;
    for (int i = MS_BUILTIN_INSTS; i < empty_slot_; i++) {
        if (i != draft_slot_ && ci_eq(inst_names_[i], clean_target)) { found = i; break; }
    }
    if (found >= MS_BUILTIN_INSTS) {
        active_inst_           = found;
        live_workspace_active_ = false;
        live_dirty_            = false;
        armed_mask_            = 0ULL;
        return found;
    }
    live_dirty_ = false;
    return active_inst_;
}

/* ==================== DIRECT-FROM-SD ASYNC SPSC VOICE STREAMING ==================== */

int8_t MultisampleBank::acquire_stream(int zone_idx, uint32_t start_frame, uint8_t loop_override) {
    if (!active_ready_ || zone_idx < 0 || zone_idx >= active_zone_cnt_) return -1;
    const MultiZone& z = active_zones_[zone_idx];
    if (z.is_streaming == 0u || z.length <= z.prebuf_frames) return -1;

    /* If a loop sits completely inside the RAM attack pre-buffer, no SD stream is needed at all! */
    const bool do_loop = (loop_override == 1u) ? (z.length > 64u)
                       : (loop_override == 2u) ? false
                       : (z.loop_enabled != 0u && z.loop_end > z.loop_start + 32u);
    const uint32_t l_end = (z.loop_end > z.loop_start + 32u) ? z.loop_end : (z.length - 2u);
    if (do_loop && l_end <= z.prebuf_frames && start_frame < z.prebuf_frames) {
        return -1;
    }

    for (int i = 0; i < MS_MAX_STREAMS; i++) {
        if (streams_[i].active == 0u) {
            MultiStreamSlot& s = streams_[i];
            const uint32_t sf = (start_frame < z.prebuf_frames) ? z.prebuf_frames : start_frame;
            s.zone_idx   = (int16_t)zone_idx;
            s.loop_mode  = loop_override;
            s.seek_frame = sf;
            s.stream_rd  = 0u;
            s.last_l     = 0.0f;
            s.last_r     = 0.0f;
            s.fade_gain  = 1.0f;
            ms_mem_barrier();
            s.generation = s.generation + 1u;
            ms_mem_barrier();
            s.active     = 1u;
            return (int8_t)i;
        }
    }
    return -1;
}

void MultisampleBank::release_stream(int8_t& slot_idx) {
    if (slot_idx >= 0 && slot_idx < MS_MAX_STREAMS) {
        streams_[slot_idx].active = 0u;
        ms_mem_barrier();
    }
    slot_idx = -1;
}

void MultisampleBank::reset_all_streams() {
    for (int i = 0; i < MS_MAX_STREAMS; i++) {
        streams_[i].active      = 0u;
        streams_[i].zone_idx    = -1;
        streams_[i].stream_rd   = 0u;
        streams_[i].stream_wr   = 0u;
        streams_[i].eof_reached = 0u;
        streams_[i].acked_gen   = streams_[i].generation;
        streams_[i].last_l      = 0.0f;
        streams_[i].last_r      = 0.0f;
        streams_[i].fade_gain   = 1.0f;
    }
    ms_mem_barrier();
}

int MultisampleBank::active_stream_count() {
    int c = 0;
    for (int i = 0; i < MS_MAX_STREAMS; i++) {
        if (streams_[i].active != 0u) c++;
    }
    return c;
}

bool MultisampleBank::active_inst_has_streaming() {
    for (int i = 0; i < active_zone_cnt_; i++) {
        if (active_zones_[i].is_streaming != 0u) return true;
    }
    return false;
}

void MultisampleBank::service_streams(int max_chunks) {
    if (!active_ready_ || active_zone_cnt_ <= 0 || max_chunks <= 0) return;

    /* Scratch raw decode buffer in static DDR2 (max 1024 frames * 2 ch * 4 B = 8,192 B!) */
    static uint8_t s_chunk_raw[MS_STREAM_CHUNK_FRAMES * 8u];
    static int16_t s_chunk_dec[MS_STREAM_CHUNK_FRAMES * 2u];

    for (int pass = 0; pass < max_chunks; pass++) {
        /* Priority scheduler: always refill the active stream with the fewest buffered frames first! */
        int best_slot = -1;
        uint32_t best_avail = 0xFFFFFFFFu;

        for (int i = 0; i < MS_MAX_STREAMS; i++) {
            MultiStreamSlot& s = streams_[i];
            if (s.active == 0u) continue;
            uint32_t gen = s.generation;
            if (s.acked_gen != gen) {
                /* Newly acquired voice stream -> highest priority (0 frames buffered)! */
                best_slot  = i;
                best_avail = 0u;
                break;
            }
            if (s.eof_reached != 0u) continue;
            uint32_t rd = s.stream_rd;
            uint32_t wr = s.stream_wr;
            uint32_t avail = (wr >= rd) ? (wr - rd) : 0u;
            /* Low-water refill threshold: refill whenever ring has room for at least one full chunk! */
            if (avail + MS_STREAM_CHUNK_FRAMES <= MS_STREAM_RING_FRAMES - 128u && avail < best_avail) {
                best_avail = avail;
                best_slot  = i;
            }
        }
        if (best_slot < 0) break;

        MultiStreamSlot& s = streams_[best_slot];
        uint32_t gen = s.generation;
        ms_mem_barrier();
        int zi = (int)s.zone_idx;
        if (s.active == 0u || zi < 0 || zi >= active_zone_cnt_) {
            s.eof_reached = 1u;
            s.acked_gen   = gen;
            continue;
        }
        const MultiZone& z = active_zones_[zi];
        if (z.is_streaming == 0u || z.length < 4u) {
            s.eof_reached = 1u;
            s.acked_gen   = gen;
            continue;
        }

        if (s.acked_gen != gen) {
            uint8_t lm = s.loop_mode;
            bool do_lp = (lm == 1u) ? (z.length > 64u)
                       : (lm == 2u) ? false
                       : (z.loop_enabled != 0u && z.loop_end > z.loop_start + 32u);
            uint32_t ls = (z.loop_end > z.loop_start + 32u) ? z.loop_start : (z.length >> 1);
            uint32_t le = (z.loop_end > z.loop_start + 32u) ? z.loop_end   : (z.length - 1u);
            if (le > z.length) le = z.length;
            if (ls >= le) ls = 0u;
            s.file_frame  = (s.seek_frame < z.length) ? s.seek_frame : z.length;
            s.do_loop     = do_lp ? 1u : 0u;
            s.loop_start  = ls;
            s.loop_end    = le;
            s.channels    = (z.channels == 2u) ? 2u : 1u;
            s.stream_wr   = 0u;
            s.eof_reached = 0u;
            ms_mem_barrier();
            s.acked_gen   = gen;
        }

        const uint32_t ch     = (z.channels == 2u) ? 2u : 1u;
        const uint32_t bps_b  = (uint32_t)(z.src_bps >> 3);
        const uint32_t stride = ch * bps_b;
        if (stride == 0u) { s.eof_reached = 1u; continue; }

        uint32_t rd = s.stream_rd;
        uint32_t wr = s.stream_wr;
        uint32_t avail = (wr >= rd) ? (wr - rd) : 0u;
        uint32_t space = (avail < MS_STREAM_RING_FRAMES - 64u) ? (MS_STREAM_RING_FRAMES - 64u - avail) : 0u;
        uint32_t want  = (space > MS_STREAM_CHUNK_FRAMES) ? MS_STREAM_CHUNK_FRAMES : space;
        if (want == 0u) continue;

        uint32_t produced = 0u;
        while (produced < want) {
            if (s.generation != gen || s.active == 0u) break; /* Voice stolen/released mid-fill! */

            uint32_t end_lim = s.do_loop ? s.loop_end : z.length;
            if (s.file_frame >= end_lim) {
                if (s.do_loop && s.loop_end > s.loop_start) {
                    s.file_frame = s.loop_start;
                } else {
                    s.eof_reached = 1u;
                    break;
                }
            }

            uint32_t batch = want - produced;
            uint32_t to_end = end_lim - s.file_frame;
            if (batch > to_end) batch = to_end;

            /* Fast path: when a loop wraps back into the RAM attack pre-buffer, copy straight from pool_! */
            if (s.file_frame < z.prebuf_frames && pool_) {
                uint32_t ram_rem = z.prebuf_frames - s.file_frame;
                if (batch > ram_rem) batch = ram_rem;
                const int16_t* src = pool_ + z.pool_offset + s.file_frame * ch;
                for (uint32_t k = 0u; k < batch; k++) {
                    uint32_t ro = ((wr + produced + k) & MS_STREAM_RING_MASK) * 2u;
                    if (ch == 2u) {
                        s.ring[ro]      = src[k * 2u];
                        s.ring[ro + 1u] = src[k * 2u + 1u];
                    } else {
                        int16_t v = src[k];
                        s.ring[ro]      = v;
                        s.ring[ro + 1u] = v;
                    }
                }
                s.file_frame += batch;
                produced     += batch;
                continue;
            }

            /* SD Chunk Read + Decode into stereo ring! */
            uint32_t got_b = 0u;
            int rc = elz_sd_read_multisample_chunk(&active_zone_files_[zi],
                                                   z.data_byte_offset + s.file_frame * stride,
                                                   s_chunk_raw, batch * stride, &got_b);
            if (rc != 0 || got_b < stride) {
                s.eof_reached = 1u;
                break;
            }
            uint32_t got_f = got_b / stride;
            if (got_f > batch) got_f = batch;
            decode_pcm_frames_to_i16(s_chunk_raw, got_f, z.src_afmt, z.src_bps, (uint8_t)ch,
                                     s_chunk_dec, 2u);
            for (uint32_t k = 0u; k < got_f; k++) {
                uint32_t ro = ((wr + produced + k) & MS_STREAM_RING_MASK) * 2u;
                s.ring[ro]      = s_chunk_dec[k * 2u];
                s.ring[ro + 1u] = s_chunk_dec[k * 2u + 1u];
            }
            s.file_frame += got_f;
            produced     += got_f;
        }

        if (produced > 0u && s.generation == gen && s.active != 0u) {
            ms_mem_barrier();
            s.stream_wr = wr + produced;
        }
    }
}

} // namespace elz
