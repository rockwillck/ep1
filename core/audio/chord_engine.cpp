#include "chord_engine.h"
#include <string.h>

namespace elz {

ChordTelemetry ChordEngine::telem_{};
uint8_t        ChordEngine::prev_voicing_[5]   = {60u, 64u, 67u, 71u, 74u};
int            ChordEngine::prev_voicing_cnt_  = 0;
uint8_t        ChordEngine::alt_dir_           = 0u;
uint16_t       ChordEngine::split_held_mask_   = 0u;
uint8_t        ChordEngine::split_qual_        = CQUAL_MAJ;
uint8_t        ChordEngine::split_ext_         = CEXT_TRIAD;
bool           ChordEngine::split_has_override_= false;

const char* ChordEngine::mode_name(int m) {
    static const char* const N[CHORD_MODE_COUNT] = {"DIAT", "FREE", "SPLT"};
    return N[(m >= 0 && m < CHORD_MODE_COUNT) ? m : 0];
}

const char* ChordEngine::key_name(int pc) {
    static const char* const N[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    return N[((pc % 12) + 12) % 12];
}

const char* ChordEngine::scale_name(int s) {
    static const char* const N[CSCALE_COUNT] = {"MAJ", "MIN", "DOR", "LYD", "MIX", "HMIN", "PENT", "NEO"};
    return N[(s >= 0 && s < CSCALE_COUNT) ? s : 0];
}

const char* ChordEngine::quality_name(int q) {
    static const char* const N[CQUAL_COUNT] = {
        "MAJ", "MIN", "MAJ7", "MIN7", "DOM7", "MAJ9", "MIN9",
        "DOM9", "SUS2", "SUS4", "6/9", "DIM7", "AUG", "M7B5"
    };
    return N[(q >= 0 && q < CQUAL_COUNT) ? q : 0];
}

const char* ChordEngine::extension_name(int e) {
    static const char* const N[CEXT_COUNT] = {
        "TRI", "6TH", "7TH", "MAJ7", "ADD9", "9TH", "11TH", "SUS2", "SUS4", "NEO"
    };
    return N[(e >= 0 && e < CEXT_COUNT) ? e : 0];
}

const char* ChordEngine::voicing_name(int v) {
    static const char* const N[CVOIC_COUNT] = {
        "AUTO", "CLOS", "INV1", "INV2", "DRP2", "OPEN", "WIDE", "SOUL"
    };
    return N[(v >= 0 && v < CVOIC_COUNT) ? v : 0];
}

const char* ChordEngine::strum_name(int st) {
    static const char* const N[CSTRUM_COUNT] = {"BLK", "DN", "UP", "ALT", "HARP", "ROLL"};
    return N[(st >= 0 && st < CSTRUM_COUNT) ? st : 0];
}

const char* ChordEngine::sound_name(int snd) {
    static const char* const N[CSND_COUNT] = {
        "ORCHID EP", "NOPIA PAD", "TAPE KEYS", "NYLON HARP", "NEO ORGAN", "GLASS BELL"
    };
    return N[(snd >= 0 && snd < CSND_COUNT) ? snd : 0];
}

void ChordVoiceState::reset(uint32_t seed) {
    tone_count     = 0u;
    base_chord_cnt = 0u;
    triggered      = 0u;
    pad0           = 0u;
    lfo_ph         = 0.0f;
    rng            = (seed != 0u) ? seed : 0x2468ACE1u;
    for (int i = 0; i < CHORD_MAX_TONES; i++) {
        midi_notes[i] = 60u;
        base_inc[i]   = 0.005f;
        ph_a[i]       = (float)i * 0.137f;
        ph_b[i]       = (float)i * 0.271f;
        env[i]        = 0.0f;
        tine[i]       = 0.0f;
        pan_l[i]      = 1.0f;
        pan_r[i]      = 1.0f;
        delay_rem[i]  = 0u;
    }
}

void ChordEngine::reset_session() {
    prev_voicing_cnt_   = 0;
    alt_dir_            = 0u;
    split_held_mask_    = 0u;
    split_qual_         = CQUAL_MAJ;
    split_ext_          = CEXT_TRIAD;
    split_has_override_ = false;
    memset(&telem_, 0, sizeof(telem_));
    telem_.chord_name[0] = '-';
    telem_.chord_name[1] = '-';
    telem_.chord_name[2] = '\0';
}

/* Orchid Split Keyboard (bottom octave C3..B3 = 0..11):
 *   White keys pick primary quality: C=MAJ, D=MIN, E=SUS2, F=SUS4, G=DIM7, A=AUG, B=DOM7
 *   Black keys pick instant extension: C#=+7, D#=+MAJ7, F#=+9, G#=+11, A#=+6/9 */
void ChordEngine::set_split_key(int key_idx_0_to_11, bool is_down) {
    if (key_idx_0_to_11 < 0 || key_idx_0_to_11 > 11) return;
    if (is_down) {
        split_held_mask_ |= (uint16_t)(1u << key_idx_0_to_11);
        split_has_override_ = true;
        switch (key_idx_0_to_11) {
            case 0:  split_qual_ = CQUAL_MAJ;  split_ext_ = CEXT_TRIAD; break; /* C3 */
            case 2:  split_qual_ = CQUAL_MIN;  split_ext_ = CEXT_TRIAD; break; /* D3 */
            case 4:  split_qual_ = CQUAL_SUS2; split_ext_ = CEXT_SUS2;  break; /* E3 */
            case 5:  split_qual_ = CQUAL_SUS4; split_ext_ = CEXT_SUS4;  break; /* F3 */
            case 7:  split_qual_ = CQUAL_DIM7; split_ext_ = CEXT_7TH;   break; /* G3 */
            case 9:  split_qual_ = CQUAL_AUG;  split_ext_ = CEXT_TRIAD; break; /* A3 */
            case 11: split_qual_ = CQUAL_DOM7; split_ext_ = CEXT_7TH;   break; /* B3 */
            case 1:  split_ext_  = CEXT_7TH;   break;                          /* C#3 */
            case 3:  split_ext_  = CEXT_MAJ7;  break;                          /* D#3 */
            case 6:  split_ext_  = CEXT_9TH;   break;                          /* F#3 */
            case 8:  split_ext_  = CEXT_11TH;  break;                          /* G#3 */
            case 10: split_ext_  = CEXT_6TH;   break;                          /* A#3 */
            default: break;
        }
        telem_.split_qual_override = split_qual_;
        telem_.split_ext_override  = split_ext_;
        telem_.split_custom_active = true;
    } else {
        split_held_mask_ &= (uint16_t)~(1u << key_idx_0_to_11);
    }
}

void ChordEngine::clear_split_override() {
    split_has_override_        = false;
    telem_.split_custom_active = false;
}

static inline void append_cstr(char* dst, int cap, const char* src) {
    int l = 0;
    while (l < cap - 1 && dst[l]) l++;
    int i = 0;
    while (src && src[i] && l < cap - 1) dst[l++] = src[i++];
    dst[l] = '\0';
}

/* Scale pitch-class tables (up to 7 notes per scale) */
struct ScaleDef {
    uint8_t len;
    int8_t  pcs[7];
};

static const ScaleDef SCALE_DEFS[CSCALE_COUNT] = {
    { 7, {0, 2, 4, 5, 7, 9, 11} }, /* MAJOR */
    { 7, {0, 2, 3, 5, 7, 8, 10} }, /* NATURAL MINOR */
    { 7, {0, 2, 3, 5, 7, 9, 10} }, /* DORIAN */
    { 7, {0, 2, 4, 6, 7, 9, 11} }, /* LYDIAN */
    { 7, {0, 2, 4, 5, 7, 9, 10} }, /* MIXOLYDIAN */
    { 7, {0, 2, 3, 5, 7, 8, 11} }, /* HARMONIC MINOR */
    { 5, {0, 3, 5, 7, 10, 0, 0} }, /* MINOR PENTATONIC */
    { 7, {0, 2, 3, 5, 7, 9, 10} }  /* NEO-SOUL (Dorian + lush 9/11 extensions) */
};

/* Build interval set [0..4] (semitones above root) + readable chord suffix */
static int build_intervals(int trig_pc, const ChordParams& p, int8_t out_iv[5], char out_suffix[8]) {
    out_suffix[0] = '\0';
    const int mode = (p.mode < CHORD_MODE_COUNT) ? (int)p.mode : 0;
    const int ext  = (mode == CHORD_MODE_SPLIT && ChordEngine::telemetry().split_custom_active)
                   ? (int)ChordEngine::telemetry().split_ext_override
                   : ((p.extension < CEXT_COUNT) ? (int)p.extension : 0);

    /* Mode B (FREE) or Mode C (SPLT): Direct Orchid Chord Quality + Extension Builder */
    if (mode == CHORD_MODE_FREE || mode == CHORD_MODE_SPLIT) {
        int q = (mode == CHORD_MODE_SPLIT && ChordEngine::telemetry().split_custom_active)
              ? (int)ChordEngine::telemetry().split_qual_override
              : ((p.root_key < CQUAL_COUNT) ? (int)p.root_key : 0);

        int n = 3;
        out_iv[0] = 0; out_iv[1] = 4; out_iv[2] = 7;
        const char* base_s = "";
        switch (q) {
            case CQUAL_MAJ:  out_iv[1] = 4; out_iv[2] = 7; base_s = "";     break;
            case CQUAL_MIN:  out_iv[1] = 3; out_iv[2] = 7; base_s = "M";    break;
            case CQUAL_MAJ7: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 11; n = 4; base_s = "MAJ7"; break;
            case CQUAL_MIN7: out_iv[1] = 3; out_iv[2] = 7; out_iv[3] = 10; n = 4; base_s = "M7";   break;
            case CQUAL_DOM7: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 10; n = 4; base_s = "7";    break;
            case CQUAL_MAJ9: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 11; out_iv[4] = 14; n = 5; base_s = "MAJ9"; break;
            case CQUAL_MIN9: out_iv[1] = 3; out_iv[2] = 7; out_iv[3] = 10; out_iv[4] = 14; n = 5; base_s = "M9";   break;
            case CQUAL_DOM9: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 10; out_iv[4] = 14; n = 5; base_s = "9";    break;
            case CQUAL_SUS2: out_iv[1] = 2; out_iv[2] = 7; base_s = "SUS2"; break;
            case CQUAL_SUS4: out_iv[1] = 5; out_iv[2] = 7; base_s = "SUS4"; break;
            case CQUAL_69:   out_iv[1] = 4; out_iv[2] = 9; out_iv[3] = 14; n = 4; base_s = "6/9";  break;
            case CQUAL_DIM7: out_iv[1] = 3; out_iv[2] = 6; out_iv[3] = 9;  n = 4; base_s = "DIM7"; break;
            case CQUAL_AUG:  out_iv[1] = 4; out_iv[2] = 8; base_s = "AUG";  break;
            case CQUAL_M7B5: out_iv[1] = 3; out_iv[2] = 6; out_iv[3] = 10; n = 4; base_s = "M7B5"; break;
            default: break;
        }
        append_cstr(out_suffix, 8, base_s);

        /* Layer Knob B / Split black-key extension color cleanly on top! */
        const bool is_minor = (out_iv[1] == 3);
        if (ext == CEXT_6TH && n < 5) {
            out_iv[n++] = 9;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "M6" : "6");
        } else if (ext == CEXT_7TH && n == 3) {
            out_iv[n++] = 10;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "M7" : "7");
        } else if (ext == CEXT_MAJ7 && n == 3) {
            out_iv[n++] = 11;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "MMJ7" : "MAJ7");
        } else if (ext == CEXT_ADD9 && n < 5) {
            out_iv[n++] = 14;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "MADD9" : "ADD9");
        } else if (ext == CEXT_9TH) {
            if (n == 3) out_iv[n++] = is_minor ? 10 : 11;
            if (n < 5)  out_iv[n++] = 14;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "M9" : ((out_iv[3] == 10) ? "9" : "MAJ9"));
        } else if (ext == CEXT_11TH) {
            if (n == 3) out_iv[n++] = 10;
            if (n < 5)  out_iv[n++] = 17;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "M11" : "11");
        } else if (ext == CEXT_SUS2) {
            out_iv[1] = 2;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, "SUS2");
        } else if (ext == CEXT_SUS4) {
            out_iv[1] = 5;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, "SUS4");
        } else if (ext == CEXT_NEO) {
            out_iv[3] = is_minor ? 10 : 11;
            out_iv[4] = is_minor ? 17 : 14;
            n = 5;
            out_suffix[0] = '\0'; append_cstr(out_suffix, 8, is_minor ? "M11" : "MAJ9");
        }
        return n;
    }

    /* Mode A (DIAT — Nopia Style): Stack diatonic 3rds inside the active Key & Scale! */
    const int key_pc = ((int)p.root_key % 12 + 12) % 12;
    const int sc_idx = (p.scale < CSCALE_COUNT) ? (int)p.scale : 0;
    const ScaleDef& sc = SCALE_DEFS[sc_idx];
    const int rel = ((trig_pc - key_pc) % 12 + 12) % 12;

    int deg = -1;
    for (int i = 0; i < (int)sc.len; i++) {
        if (sc.pcs[i] == rel) { deg = i; break; }
    }

    int8_t iv3 = 4, iv5 = 7, iv7 = 11, iv9 = 14, iv11 = 17;
    if (deg >= 0 && sc.len == 7u) {
        auto step_iv = [&](int d_off) -> int8_t {
            int idx = deg + d_off;
            int oct = idx / 7;
            int rem = idx % 7;
            return (int8_t)(sc.pcs[rem] + oct * 12 - rel);
        };
        iv3  = step_iv(2);
        iv5  = step_iv(4);
        iv7  = step_iv(6);
        iv9  = step_iv(8);
        iv11 = step_iv(10);
    } else if (deg >= 0 && sc.len == 5u) {
        /* Minor Pentatonic musical chord map: i7, bIII(maj7), iv7, v7, bVII(9) */
        static const int8_t P3[5]  = {3, 4, 3, 3, 4};
        static const int8_t P7[5]  = {10, 11, 10, 10, 10};
        iv3 = P3[deg]; iv5 = 7; iv7 = P7[deg]; iv9 = 14; iv11 = 17;
    } else {
        /* Out-of-scale chromatic key -> smart borrowed / secondary dominant / dim7 passing chord (Nopia vibe!) */
        if (rel == 1 || rel == 6) {
            /* #I / #IV -> expressive diminished 7th passing chord */
            iv3 = 3; iv5 = 6; iv7 = 9; iv9 = 14;
        } else if (rel == 3 || rel == 8 || rel == 10) {
            /* bIII / bVI / bVII -> warm borrowed parallel-minor Major7/9! */
            iv3 = 4; iv5 = 7; iv7 = 11; iv9 = 14;
        } else {
            /* Secondary dominant 7/9 */
            iv3 = 4; iv5 = 7; iv7 = 10; iv9 = 14;
        }
    }

    int n = 3;
    out_iv[0] = 0; out_iv[1] = iv3; out_iv[2] = iv5;

    const bool is_dim = (iv3 == 3 && iv5 == 6);
    const bool is_aug = (iv3 == 4 && iv5 == 8);
    const bool is_min = (iv3 == 3 && iv5 == 7);

    /* Neo-Soul scale automatically upgrades plain triads into lush 9th/11th voicings! */
    int eff_ext = (sc_idx == CSCALE_NEO_SOUL && ext == CEXT_TRIAD) ? CEXT_NEO : ext;

    switch (eff_ext) {
        case CEXT_TRIAD:
            append_cstr(out_suffix, 8, is_dim ? "DIM" : (is_aug ? "AUG" : (is_min ? "M" : "")));
            break;
        case CEXT_6TH:
            out_iv[n++] = 9;
            append_cstr(out_suffix, 8, is_min ? "M6" : "6");
            break;
        case CEXT_7TH:
            out_iv[n++] = iv7;
            if (is_dim)      append_cstr(out_suffix, 8, (iv7 == 9) ? "DIM7" : "M7B5");
            else if (is_min) append_cstr(out_suffix, 8, (iv7 == 11) ? "MMJ7" : "M7");
            else             append_cstr(out_suffix, 8, (iv7 == 11) ? "MAJ7" : "7");
            break;
        case CEXT_MAJ7:
            out_iv[n++] = 11;
            append_cstr(out_suffix, 8, is_min ? "MMJ7" : "MAJ7");
            break;
        case CEXT_ADD9:
            out_iv[n++] = iv9;
            append_cstr(out_suffix, 8, is_min ? "MADD9" : "ADD9");
            break;
        case CEXT_9TH:
            out_iv[n++] = iv7;
            out_iv[n++] = iv9;
            if (is_dim)      append_cstr(out_suffix, 8, "M9B5");
            else if (is_min) append_cstr(out_suffix, 8, "M9");
            else             append_cstr(out_suffix, 8, (iv7 == 11) ? "MAJ9" : "9");
            break;
        case CEXT_11TH:
            out_iv[n++] = iv7;
            out_iv[n++] = iv11;
            append_cstr(out_suffix, 8, is_min ? "M11" : "11");
            break;
        case CEXT_SUS2:
            out_iv[1] = 2;
            append_cstr(out_suffix, 8, "SUS2");
            break;
        case CEXT_SUS4:
            out_iv[1] = 5;
            append_cstr(out_suffix, 8, "SUS4");
            break;
        case CEXT_NEO:
            out_iv[n++] = iv7;
            out_iv[n++] = is_min ? 14 : 14;
            if (is_min && iv5 == 7) out_iv[2] = 17; /* Lush rootless-ish 11th color on minor chords! */
            append_cstr(out_suffix, 8, is_min ? "M11" : ((iv7 == 11) ? "MAJ9" : "13"));
            break;
        default:
            break;
    }
    return n;
}

static void sort_u8_asc(uint8_t* arr, int n) {
    for (int i = 1; i < n; i++) {
        uint8_t k = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j] > k) { arr[j + 1] = arr[j]; j--; }
        arr[j + 1] = k;
    }
}

void ChordEngine::build_voice(ChordVoiceState& st, uint8_t trigger_midi, const ChordParams& p) {
    const int oct_off   = dsp::clampi((int)p.octave, -2, 2) * 12;
    const int root_midi = dsp::clampi((int)trigger_midi + oct_off, 36, 84);
    const int root_pc   = ((root_midi % 12) + 12) % 12;

    int8_t iv[5] = {0, 4, 7, 11, 14};
    char suffix[8];
    int n_chord = build_intervals(root_pc, p, iv, suffix);
    if (n_chord < 3) n_chord = 3;
    if (n_chord > 5) n_chord = 5;

    /* 1. Dedicated Bass Root (-1 octave, clamped into warm bass pocket C2..B3 = 36..59) */
    int bass_m = root_midi - 12;
    while (bass_m < 36) bass_m += 12;
    while (bass_m > 59) bass_m -= 12;

    /* 2. Apply Voicing / Inversion / Intelligent AUTO Voice-Leading! */
    uint8_t voiced[5];
    const int voic = (p.voicing < CVOIC_COUNT) ? (int)p.voicing : 0;

    if (voic == CVOIC_AUTO) {
        /* Real-time minimal-distance voice leading across consecutive chords (Nopia / Orchid signature!):
         * Anchor chord tones near the previous chord's centroid (default E4 = 64) minimizing total movement! */
        int target_center = 64;
        if (prev_voicing_cnt_ > 0) {
            int sum = 0;
            for (int i = 0; i < prev_voicing_cnt_; i++) sum += (int)prev_voicing_[i];
            target_center = dsp::clampi(sum / prev_voicing_cnt_, 54, 76);
        }
        /* Evaluate all inversions + octave centers and pick the one minimizing semitone travel! */
        int best_cost = 1000000;
        uint8_t best_v[5];
        for (int i = 0; i < n_chord; i++) best_v[i] = (uint8_t)dsp::clampi(root_midi + iv[i], 48, 88);

        for (int inv = 0; inv < n_chord; inv++) {
            for (int oct_try = -1; oct_try <= 1; oct_try++) {
                uint8_t cand[5];
                int c_sum = 0;
                for (int i = 0; i < n_chord; i++) {
                    int m = root_midi + iv[i] + oct_try * 12 + ((i < inv) ? 12 : 0);
                    m = dsp::clampi(m, 48, 88);
                    cand[i] = (uint8_t)m;
                    c_sum += m;
                }
                sort_u8_asc(cand, n_chord);
                int c_avg = c_sum / n_chord;
                int cost = (c_avg > target_center) ? (c_avg - target_center) : (target_center - c_avg);
                cost *= 2;
                if (prev_voicing_cnt_ > 0) {
                    /* Sum of nearest-voice distances between candidate and previous chord */
                    for (int i = 0; i < n_chord; i++) {
                        int min_d = 99;
                        for (int j = 0; j < prev_voicing_cnt_; j++) {
                            int d = (int)cand[i] - (int)prev_voicing_[j];
                            if (d < 0) d = -d;
                            if (d < min_d) min_d = d;
                        }
                        cost += min_d * 3;
                    }
                }
                /* Penalize drifting too low/high out of the sweet mid-register */
                if (cand[0] < 52) cost += (52 - cand[0]) * 4;
                if (cand[n_chord - 1] > 81) cost += (cand[n_chord - 1] - 81) * 4;
                if (cost < best_cost) {
                    best_cost = cost;
                    for (int i = 0; i < n_chord; i++) best_v[i] = cand[i];
                }
            }
        }
        for (int i = 0; i < n_chord; i++) voiced[i] = best_v[i];
    } else {
        for (int i = 0; i < n_chord; i++) {
            int m = root_midi + iv[i];
            if (voic == CVOIC_INV1 && i == 0) m += 12;
            else if (voic == CVOIC_INV2 && i < 2) m += 12;
            else if (voic == CVOIC_DROP2 && n_chord >= 4 && i == n_chord - 2) m -= 12;
            else if (voic == CVOIC_OPEN && (i == 1 || i == 3)) m += 12;
            else if (voic == CVOIC_WIDE) {
                if (i == 1) m += 12;
                if (i >= 3) m += 12;
            } else if (voic == CVOIC_SOUL) {
                /* Rootless Neo-Soul upper-structure: replace root with sparkling 9th/14! */
                if (i == 0) m = root_midi + 14;
            }
            voiced[i] = (uint8_t)dsp::clampi(m, 45, 92);
        }
        sort_u8_asc(voiced, n_chord);
    }

    /* Update voice-leading memory for next chord press */
    prev_voicing_cnt_ = n_chord;
    for (int i = 0; i < n_chord; i++) prev_voicing_[i] = voiced[i];

    /* 3. Assemble final tone array: index 0 = dedicated Bass, 1..n_chord = voiced chord, + octave harp shimmer! */
    int total_tones = 0;
    st.midi_notes[total_tones++] = (uint8_t)bass_m;
    for (int i = 0; i < n_chord && total_tones < CHORD_MAX_TONES; i++) {
        st.midi_notes[total_tones++] = voiced[i];
    }

    const int sstyle = (p.strum_style < CSTRUM_COUNT) ? (int)p.strum_style : 0;
    if (sstyle == CSTRUM_HARP) {
        /* Orchid / Omnichord 2-octave cascading harp shimmer: append upper-octave echoes up to 8 tones! */
        for (int i = 0; i < n_chord && total_tones < CHORD_MAX_TONES; i++) {
            int hi = (int)voiced[i] + 12;
            if (hi <= 100) st.midi_notes[total_tones++] = (uint8_t)hi;
        }
    }

    st.tone_count     = (uint8_t)total_tones;
    st.base_chord_cnt = (uint8_t)((n_chord < 3) ? n_chord : 3);
    st.triggered      = 1u;

    /* 4. Precompute phase increments, stereo fan panning, and per-tone strum delay schedule! */
    const float sprd = dsp::clampf(p.spread, 0.0f, 1.0f);
    const float samt = dsp::clampf(p.strum_amt, 0.0f, 1.0f);
    /* Strum step delay: 0..65 ms per note (up to ~120 ms in HARP mode for lush cascading arps!) */
    const float step_ms = (sstyle == CSTRUM_BLOCK) ? 0.0f
                        : (sstyle == CSTRUM_ROLL)  ? (6.0f + samt * 26.0f)
                        : (sstyle == CSTRUM_HARP)  ? (18.0f + samt * 85.0f)
                        : (4.0f + samt * 58.0f);
    const uint32_t step_samps = (uint32_t)(step_ms * 48.0f);

    bool rev_strum = (sstyle == CSTRUM_UP);
    if (sstyle == CSTRUM_ALT) {
        rev_strum = (alt_dir_ != 0u);
        alt_dir_ ^= 1u;
    }

    for (int i = 0; i < total_tones; i++) {
        float inc = dsp::midi_to_hz((float)st.midi_notes[i]) * dsp::INV_SR;
        if (inc < 0.00005f) inc = 0.00005f;
        if (inc > 0.44f)    inc = 0.44f;
        st.base_inc[i] = inc;

        /* Fan chord tones gracefully across stereo field (bass anchored dead center!) */
        float pan = 0.0f;
        if (i > 0 && total_tones > 2) {
            float u = ((float)(i - 1) / (float)(total_tones - 2)) * 2.0f - 1.0f; /* -1..+1 */
            pan = u * sprd * 0.78f;
        }
        st.pan_l[i] = 1.0f - pan * 0.5f;
        st.pan_r[i] = 1.0f + pan * 0.5f;

        /* Compute per-tone strum order */
        uint32_t order = (uint32_t)i;
        if (rev_strum && i > 0) {
            order = (uint32_t)(total_tones - i);
        }
        uint32_t jitter = 0u;
        if (sstyle == CSTRUM_ROLL && i > 0) {
            st.rng ^= st.rng << 13; st.rng ^= st.rng >> 17; st.rng ^= st.rng << 5;
            jitter = (st.rng & 255u) * 2u; /* +/- ~10 ms organic human feel */
        }
        st.delay_rem[i] = (i == 0) ? 0u : (order * step_samps + jitter);
        st.env[i]       = (st.delay_rem[i] == 0u) ? 1.0f : 0.0f;
        st.tine[i]      = (st.delay_rem[i] == 0u) ? 1.0f : 0.0f;
    }

    /* 5. Publish live UI telemetry (chord symbol + active voicing notes!) */
    telem_.chord_name[0] = '\0';
    append_cstr(telem_.chord_name, sizeof(telem_.chord_name), key_name(root_pc));
    append_cstr(telem_.chord_name, sizeof(telem_.chord_name), suffix);
    telem_.tone_count       = (uint8_t)total_tones;
    telem_.core_count       = st.base_chord_cnt;
    telem_.root_pc          = (uint8_t)root_pc;
    telem_.active_strum_idx = 0u;
    for (int i = 0; i < total_tones; i++) telem_.midi_notes[i] = st.midi_notes[i];
}

void ChordEngine::render_sample(ChordVoiceState& st, const ChordParams& p,
                                float pitch_ratio, float shape_mod, float vel_norm,
                                float& out_l, float& out_r) {
    out_l = 0.0f;
    out_r = 0.0f;
    const int n = (int)st.tone_count;
    if (n <= 0 || n > CHORD_MAX_TONES) return;

    const int   snd  = (p.sound_model < CSND_COUNT) ? (int)p.sound_model : 0;
    const float warm = dsp::clampf(p.warmth + shape_mod * 0.5f, 0.0f, 1.0f);
    const float sprd = dsp::clampf(p.spread, 0.0f, 1.0f);
    const float bass_g = dsp::clampf(p.bass_level, 0.0f, 1.0f);

    /* Internal slow modulation LFO for Tape Keys flutter / Pad chorus / Organ rotary */
    const float lfo_hz = (snd == CSND_NEO_ORGAN) ? (2.2f + warm * 4.2f)
                       : (snd == CSND_TAPE_KEYS) ? 1.8f
                       : 0.65f;
    st.lfo_ph += lfo_hz * dsp::INV_SR;
    if (st.lfo_ph >= 1.0f) st.lfo_ph -= 1.0f;
    const float lfo_s = dsp::fast_sin01(st.lfo_ph);

    /* Per-sound-model fast multiplicative tine/pluck decay & stereo detune */
    const float tine_mul = (snd == CSND_NYLON_HARP) ? 0.99942f
                         : (snd == CSND_GLASS_BELL) ? 0.99968f
                         : (snd == CSND_ORCHID_EP)  ? 0.99955f
                         : 0.99975f;
    const float pluck_mul = (snd == CSND_NYLON_HARP) ? 0.999935f
                          : (snd == CSND_GLASS_BELL) ? 0.999955f
                          : 1.0f;
    const float det_b = (snd == CSND_NOPIA_PAD)  ? (1.0025f + sprd * 0.0045f)
                      : (snd == CSND_TAPE_KEYS)  ? (1.0018f + sprd * 0.0032f)
                      : (snd == CSND_NEO_ORGAN)  ? 2.0f /* 4' drawbar */
                      : (snd == CSND_GLASS_BELL) ? 3.004f /* FM chime modulator */
                      : 2.0f;

    float wow_mul = 1.0f;
    if (snd == CSND_TAPE_KEYS) {
        wow_mul = 1.0f + lfo_s * (0.0015f + warm * 0.0042f);
    }

    float sum_l = 0.0f;
    float sum_r = 0.0f;
    const float tone_norm = 1.0f / (1.8f + (float)(n - 1) * 0.55f);

    for (int i = 0; i < n; i++) {
        if (st.delay_rem[i] > 0u) {
            st.delay_rem[i]--;
            if (st.delay_rem[i] == 0u) {
                st.env[i]  = 0.02f;
                st.tine[i] = 1.0f;
                telem_.active_strum_idx = (uint8_t)i;
            } else {
                continue;
            }
        }
        /* Fast anti-click 2 ms per-tone strum attack ramp + optional natural harp/bell decay */
        if (st.env[i] < 1.0f && st.tine[i] > 0.85f) {
            st.env[i] += 0.012f;
            if (st.env[i] > 1.0f) st.env[i] = 1.0f;
        } else if (pluck_mul < 1.0f) {
            st.env[i] *= pluck_mul;
        }
        st.tine[i] *= tine_mul;

        float inc_a = st.base_inc[i] * pitch_ratio * wow_mul;
        st.ph_a[i] += inc_a;
        if (st.ph_a[i] >= 1.0f) st.ph_a[i] -= (float)((int)st.ph_a[i]);

        float inc_b = inc_a * det_b;
        st.ph_b[i] += inc_b;
        if (st.ph_b[i] >= 1.0f) st.ph_b[i] -= (float)((int)st.ph_b[i]);

        float s = 0.0f;
        if (i == 0) {
            /* Dedicated Bass Root Oscillator: warm sub-sine + gentle woody 2nd harmonic */
            if (bass_g <= 0.005f) continue;
            float b1 = dsp::fast_sin01(st.ph_a[0]);
            float b2 = dsp::fast_sin01(st.ph_a[0] * 2.0f);
            s = (b1 + b2 * (0.14f + warm * 0.24f)) * bass_g * st.env[0] * 0.72f;
            sum_l += s;
            sum_r += s;
            continue;
        }

        const float pa = st.ph_a[i];
        const float pb = st.ph_b[i];
        switch (snd) {
            case CSND_ORCHID_EP: {
                /* Warm Rhodes / Orchid Electric Piano: silky fundamental + velocity FM tine bell! */
                float p7 = pa * 7.015f;
                p7 -= (float)((int)p7);
                float body = dsp::fast_sin01(pa) + dsp::fast_sin01(pb) * (0.16f + warm * 0.22f);
                float bell = dsp::fast_sin01(p7) * st.tine[i] * (0.18f + vel_norm * 0.42f);
                s = (body * 0.85f + bell) * st.env[i];
                break;
            }
            case CSND_NOPIA_PAD: {
                /* Lush Detuned Juno/Nopia Poly-Pad: soft poly-saw + triangle twin */
                float saw_a = 2.0f * pa - 1.0f;
                float saw_b = 2.0f * pb - 1.0f;
                float tri_a = 4.0f * ((pa < 0.5f) ? pa : (1.0f - pa)) - 1.0f;
                float soft  = (saw_a + saw_b) * (0.28f + warm * 0.22f) + tri_a * 0.46f;
                s = soft * st.env[i];
                break;
            }
            case CSND_TAPE_KEYS: {
                /* Vintage Lo-Fi Cassette Flutter Keys */
                float p3 = pa * 3.0f; p3 -= (float)((int)p3);
                float raw = dsp::fast_sin01(pa) * 0.68f + dsp::fast_sin01(pb) * 0.24f +
                            dsp::fast_sin01(p3) * (0.12f + warm * 0.16f);
                s = dsp::fast_tanh(raw * (1.15f + warm * 0.75f)) * st.env[i];
                break;
            }
            case CSND_NYLON_HARP: {
                /* Plucked Acoustic Nylon Harp / Celesta: crisp bright attack decaying to pure warm tone */
                float p3 = pa * 3.0f; p3 -= (float)((int)p3);
                float p4 = pa * 4.0f; p4 -= (float)((int)p4);
                float pluck = dsp::fast_sin01(pa) * 0.75f +
                              (dsp::fast_sin01(pb) * 0.40f + dsp::fast_sin01(p3) * 0.25f + dsp::fast_sin01(p4) * 0.16f) *
                              (0.20f + 0.80f * st.tine[i]);
                s = pluck * st.env[i] * (0.75f + 0.35f * vel_norm);
                break;
            }
            case CSND_NEO_ORGAN: {
                /* Warm Rotary Gospel / Soul Drawbar Organ (8' + 4' + 2-2/3' + 2') */
                float p3 = pa * 3.0f; p3 -= (float)((int)p3);
                float p4 = pa * 4.0f; p4 -= (float)((int)p4);
                float org = dsp::fast_sin01(pa) * 0.52f + dsp::fast_sin01(pb) * 0.28f +
                            dsp::fast_sin01(p3) * (0.14f + warm * 0.18f) +
                            dsp::fast_sin01(p4) * (0.08f + warm * 0.12f);
                float rot = 0.88f + 0.12f * lfo_s;
                s = org * rot * st.env[i];
                break;
            }
            case CSND_GLASS_BELL:
            default: {
                /* Crystalline FM Chime Shimmer */
                float fm_idx = (0.25f + warm * 0.95f) * (0.25f + 0.75f * st.tine[i]) * (0.5f + 0.5f * vel_norm);
                float mod = dsp::fast_sin01(pb) * fm_idx;
                float cp = pa + mod * 0.22f;
                cp -= (float)((int)cp);
                if (cp < 0.0f) cp += 1.0f;
                s = (dsp::fast_sin01(cp) * 0.82f + dsp::fast_sin01(pa) * 0.28f) * st.env[i];
                break;
            }
        }

        s *= tone_norm;
        sum_l += s * st.pan_l[i];
        sum_r += s * st.pan_r[i];
    }

    if (warm > 0.08f) {
        const float drv = 1.0f + warm * 1.15f;
        const float inv = 1.0f / (0.76f + 0.24f * drv);
        sum_l = dsp::fast_tanh(sum_l * drv) * inv;
        sum_r = dsp::fast_tanh(sum_r * drv) * inv;
    }

    out_l = sum_l;
    out_r = sum_r;
}

} // namespace elz
