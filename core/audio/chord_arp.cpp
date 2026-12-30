#include "chord_arp.h"
#include "synth_engine.h"
#include <string.h>

namespace elz {

void ChordArpParams::init_default() {
    enabled   = 0u;
    type      = CATYPE_DIA7;
    root_key  = 0u; /* C */
    scale     = CASCALE_MAJ;
    play_mode = CAPLAY_CHORD;
    voicing   = CAVOIC_AUTO;
    rate_div  = CARATE_1_16;
    octaves   = 1u;
    hold      = 0u;
    pad[0] = pad[1] = pad[2] = 0u;
    strum_amt = 0.28f;
    gate      = 0.72f;
}

void ChordArpParams::clamp_valid() {
    enabled = enabled ? 1u : 0u;
    hold    = hold ? 1u : 0u;
    if (type      >= (uint8_t)CATYPE_COUNT)  type      = CATYPE_DIA7;
    if (root_key  >= 12u)                    root_key  = 0u;
    if (scale     >= (uint8_t)CASCALE_COUNT) scale     = CASCALE_MAJ;
    if (play_mode >= (uint8_t)CAPLAY_COUNT)  play_mode = CAPLAY_CHORD;
    if (voicing   >= (uint8_t)CAVOIC_COUNT)  voicing   = CAVOIC_AUTO;
    if (rate_div  >= (uint8_t)CARATE_COUNT)  rate_div  = CARATE_1_16;
    if (octaves < 1u || octaves > 3u)        octaves   = 1u;
    strum_amt = dsp::clampf(strum_amt, 0.0f, 1.0f);
    gate      = dsp::clampf(gate, 0.15f, 0.95f);
}

const char* ChordArpProcessor::type_name(int t) {
    static const char* const N[CATYPE_COUNT] = {
        "DIAT", "DIA7", "DIA9",
        "MAJ", "MIN", "MAJ7", "MIN7", "DOM7",
        "MAJ9", "MIN9", "ADD9", "SUS2", "SUS4",
        "6/9", "DIM7", "AUG"
    };
    return N[(t >= 0 && t < CATYPE_COUNT) ? t : 0];
}

const char* ChordArpProcessor::key_name(int pc) {
    static const char* const N[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
    return N[((pc % 12) + 12) % 12];
}

const char* ChordArpProcessor::scale_name(int s) {
    static const char* const N[CASCALE_COUNT] = {"MAJ", "MIN", "DOR", "LYD", "MIX", "HMIN", "PENT", "NEO"};
    return N[(s >= 0 && s < CASCALE_COUNT) ? s : 0];
}

const char* ChordArpProcessor::play_name(int m) {
    static const char* const N[CAPLAY_COUNT] = {
        "CHRD", "STRM", "UP", "DOWN", "UPDN", "DNUP", "RAND", "CNVG"
    };
    return N[(m >= 0 && m < CAPLAY_COUNT) ? m : 0];
}

const char* ChordArpProcessor::voicing_name(int v) {
    static const char* const N[CAVOIC_COUNT] = {"AUTO", "CLOS", "INV1", "INV2", "OPEN", "WIDE"};
    return N[(v >= 0 && v < CAVOIC_COUNT) ? v : 0];
}

const char* ChordArpProcessor::rate_name(int r) {
    static const char* const N[CARATE_COUNT] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
    return N[(r >= 0 && r < CARATE_COUNT) ? r : 3];
}

bool ChordArpProcessor::is_arp_mode(int play_mode) {
    return (play_mode >= CAPLAY_ARP_UP && play_mode < CAPLAY_COUNT);
}

bool ChordArpProcessor::is_diatonic_type(int type) {
    return (type == CATYPE_DIAT || type == CATYPE_DIA7 || type == CATYPE_DIA9);
}

struct ScaleDef {
    uint8_t len;
    int8_t  pcs[7];
};

static const ScaleDef CA_SCALES[CASCALE_COUNT] = {
    { 7, {0, 2, 4, 5, 7, 9, 11} }, /* MAJ */
    { 7, {0, 2, 3, 5, 7, 8, 10} }, /* MIN */
    { 7, {0, 2, 3, 5, 7, 9, 10} }, /* DOR */
    { 7, {0, 2, 4, 6, 7, 9, 11} }, /* LYD */
    { 7, {0, 2, 4, 5, 7, 9, 10} }, /* MIX */
    { 7, {0, 2, 3, 5, 7, 8, 11} }, /* HMIN */
    { 5, {0, 3, 5, 7, 10, 0, 0} }, /* PENT */
    { 7, {0, 2, 3, 5, 7, 9, 10} }  /* NEO (Dorian + lush 9/11) */
};

bool ChordArpProcessor::is_note_in_scale(int pc, int key_pc, int scale) {
    const int sc_i = (scale >= 0 && scale < CASCALE_COUNT) ? scale : 0;
    const ScaleDef& sc = CA_SCALES[sc_i];
    const int rel = (((pc - key_pc) % 12) + 12) % 12;
    for (int i = 0; i < (int)sc.len; i++) {
        if (sc.pcs[i] == rel) return true;
    }
    return false;
}

static inline void append_cstr(char* dst, int cap, const char* src) {
    int l = 0;
    while (l < cap - 1 && dst[l]) l++;
    int i = 0;
    while (src && src[i] && l < cap - 1) dst[l++] = src[i++];
    dst[l] = '\0';
}

static void sort_u8_asc(uint8_t* arr, int n) {
    for (int i = 1; i < n; i++) {
        uint8_t k = arr[i];
        int j = i - 1;
        while (j >= 0 && arr[j] > k) { arr[j + 1] = arr[j]; j--; }
        arr[j + 1] = k;
    }
}

void ChordArpProcessor::init() {
    held_cnt_         = 0;
    active_root_      = -1;
    active_vel_       = 100u;
    latched_          = false;
    chord_cnt_        = 0;
    pool_cnt_         = 0;
    pattern_len_      = 0;
    prev_voicing_cnt_ = 0;
    sounding_cnt_     = 0;
    strum_cnt_        = 0;
    arp_step_         = 0;
    arp_last_rand_    = -1;
    arp_sample_acc_   = 0u;
    arp_gate_rem_     = 0u;
    arp_cur_note_     = -1;
    prev_enabled_     = 0u;
    prev_hold_        = 0u;
    prev_param_sig_   = 0u;
    rng_              = 0x13579BDFu;
    memset(&telem_, 0, sizeof(telem_));
    telem_.chord_name[0] = '-';
    telem_.chord_name[1] = '-';
    telem_.chord_name[2] = '\0';
}

void ChordArpProcessor::release_all_sounding(SoundEngine& sound) {
    for (int i = 0; i < sounding_cnt_; i++) {
        sound.note_off(sounding_[i]);
    }
    sounding_cnt_ = 0;
    strum_cnt_    = 0;
    if (arp_cur_note_ >= 0) {
        sound.note_off((uint8_t)arp_cur_note_);
        arp_cur_note_ = -1;
    }
    arp_gate_rem_     = 0u;
    telem_.active_note = 0u;
    telem_.is_sounding = false;
}

void ChordArpProcessor::add_sounding(uint8_t midi_note) {
    for (int i = 0; i < sounding_cnt_; i++) {
        if (sounding_[i] == midi_note) return;
    }
    if (sounding_cnt_ < MAX_SOUNDING) {
        sounding_[sounding_cnt_++] = midi_note;
    }
}

void ChordArpProcessor::remove_sounding(uint8_t midi_note) {
    for (int i = 0; i < sounding_cnt_; i++) {
        if (sounding_[i] == midi_note) {
            sounding_[i] = sounding_[--sounding_cnt_];
            return;
        }
    }
}

void ChordArpProcessor::reset(SoundEngine& sound) {
    release_all_sounding(sound);
    held_cnt_         = 0;
    active_root_      = -1;
    latched_          = false;
    prev_voicing_cnt_ = 0;
    chord_cnt_        = 0;
    pool_cnt_         = 0;
    pattern_len_      = 0;
    arp_step_         = 0;
    arp_last_rand_    = -1;
    memset(&telem_, 0, sizeof(telem_));
    telem_.chord_name[0] = '-';
    telem_.chord_name[1] = '-';
    telem_.chord_name[2] = '\0';
}

uint32_t ChordArpProcessor::calc_param_sig(const ChordArpParams& p) const {
    return ((uint32_t)p.type) |
           ((uint32_t)p.root_key  << 5) |
           ((uint32_t)p.scale     << 9) |
           ((uint32_t)p.play_mode << 13) |
           ((uint32_t)p.voicing   << 17) |
           ((uint32_t)p.octaves   << 21);
}

static int build_chord_intervals(int trig_pc, const ChordArpParams& p, int8_t out_iv[5], char out_suffix[8]) {
    out_suffix[0] = '\0';
    const int tp = (p.type < CATYPE_COUNT) ? (int)p.type : 0;

    if (ChordArpProcessor::is_diatonic_type(tp)) {
        const int key_pc = ((int)p.root_key % 12 + 12) % 12;
        const int sc_i   = (p.scale < CASCALE_COUNT) ? (int)p.scale : 0;
        const ScaleDef& sc = CA_SCALES[sc_i];
        const int rel = (((trig_pc - key_pc) % 12) + 12) % 12;

        int deg = -1;
        for (int i = 0; i < (int)sc.len; i++) {
            if (sc.pcs[i] == rel) { deg = i; break; }
        }

        int8_t iv3 = 4, iv5 = 7, iv7 = 11, iv9 = 14;
        if (deg >= 0 && sc.len == 7u) {
            auto step_iv = [&](int d_off) -> int8_t {
                int idx = deg + d_off;
                int oct = idx / 7;
                int rem = idx % 7;
                return (int8_t)(sc.pcs[rem] + oct * 12 - rel);
            };
            iv3 = step_iv(2);
            iv5 = step_iv(4);
            iv7 = step_iv(6);
            iv9 = step_iv(8);
        } else if (deg >= 0 && sc.len == 5u) {
            static const int8_t P3[5] = {3, 4, 3, 3, 4};
            static const int8_t P7[5] = {10, 11, 10, 10, 10};
            iv3 = P3[deg]; iv5 = 7; iv7 = P7[deg]; iv9 = 14;
        } else {
            /* Chromatic out-of-scale key -> musical borrowed / dim7 passing chord! */
            if (rel == 1 || rel == 6) {
                iv3 = 3; iv5 = 6; iv7 = 9; iv9 = 14;
            } else if (rel == 3 || rel == 8 || rel == 10) {
                iv3 = 4; iv5 = 7; iv7 = 11; iv9 = 14;
            } else {
                iv3 = 4; iv5 = 7; iv7 = 10; iv9 = 14;
            }
        }

        const bool is_dim = (iv3 == 3 && iv5 == 6);
        const bool is_aug = (iv3 == 4 && iv5 == 8);
        const bool is_min = (iv3 == 3 && iv5 == 7);
        int eff_tp = (sc_i == CASCALE_NEO && tp == CATYPE_DIAT) ? CATYPE_DIA9 : tp;

        out_iv[0] = 0; out_iv[1] = iv3; out_iv[2] = iv5;
        if (eff_tp == CATYPE_DIAT) {
            append_cstr(out_suffix, 8, is_dim ? "DIM" : (is_aug ? "AUG" : (is_min ? "M" : "")));
            return 3;
        } else if (eff_tp == CATYPE_DIA7) {
            out_iv[3] = iv7;
            if (is_dim)      append_cstr(out_suffix, 8, (iv7 == 9) ? "DIM7" : "M7B5");
            else if (is_min) append_cstr(out_suffix, 8, (iv7 == 11) ? "MMJ7" : "M7");
            else             append_cstr(out_suffix, 8, (iv7 == 11) ? "MAJ7" : "7");
            return 4;
        } else {
            out_iv[3] = iv7;
            out_iv[4] = iv9;
            if (is_dim)      append_cstr(out_suffix, 8, "M9B5");
            else if (is_min) append_cstr(out_suffix, 8, "M9");
            else             append_cstr(out_suffix, 8, (iv7 == 11) ? "MAJ9" : "9");
            return 5;
        }
    }

    /* Fixed Chord Type on any root key */
    out_iv[0] = 0;
    switch (tp) {
        case CATYPE_MAJ:  out_iv[1] = 4; out_iv[2] = 7; append_cstr(out_suffix, 8, "");     return 3;
        case CATYPE_MIN:  out_iv[1] = 3; out_iv[2] = 7; append_cstr(out_suffix, 8, "M");    return 3;
        case CATYPE_MAJ7: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 11; append_cstr(out_suffix, 8, "MAJ7"); return 4;
        case CATYPE_MIN7: out_iv[1] = 3; out_iv[2] = 7; out_iv[3] = 10; append_cstr(out_suffix, 8, "M7");   return 4;
        case CATYPE_DOM7: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 10; append_cstr(out_suffix, 8, "7");    return 4;
        case CATYPE_MAJ9: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 11; out_iv[4] = 14; append_cstr(out_suffix, 8, "MAJ9"); return 5;
        case CATYPE_MIN9: out_iv[1] = 3; out_iv[2] = 7; out_iv[3] = 10; out_iv[4] = 14; append_cstr(out_suffix, 8, "M9");   return 5;
        case CATYPE_ADD9: out_iv[1] = 4; out_iv[2] = 7; out_iv[3] = 14; append_cstr(out_suffix, 8, "ADD9"); return 4;
        case CATYPE_SUS2: out_iv[1] = 2; out_iv[2] = 7; append_cstr(out_suffix, 8, "SUS2"); return 3;
        case CATYPE_SUS4: out_iv[1] = 5; out_iv[2] = 7; append_cstr(out_suffix, 8, "SUS4"); return 3;
        case CATYPE_69:   out_iv[1] = 4; out_iv[2] = 9; out_iv[3] = 14; append_cstr(out_suffix, 8, "6/9");  return 4;
        case CATYPE_DIM7: out_iv[1] = 3; out_iv[2] = 6; out_iv[3] = 9;  append_cstr(out_suffix, 8, "DIM7"); return 4;
        case CATYPE_AUG:  out_iv[1] = 4; out_iv[2] = 8; append_cstr(out_suffix, 8, "AUG");  return 3;
        default:          out_iv[1] = 4; out_iv[2] = 7; return 3;
    }
}

void ChordArpProcessor::rebuild_pool_and_pattern(const ChordArpParams& p) {
    /* 1. Expand base chord across 1..3 octaves into sorted unique pool_notes_[] */
    int octs = dsp::clampi((int)p.octaves, 1, 3);
    pool_cnt_ = 0;
    for (int o = 0; o < octs; o++) {
        for (int i = 0; i < chord_cnt_ && pool_cnt_ < MAX_POOL; i++) {
            int n = (int)chord_notes_[i] + o * 12;
            if (n > 112) continue;
            bool dup = false;
            for (int k = 0; k < pool_cnt_; k++) {
                if (pool_notes_[k] == (uint8_t)n) { dup = true; break; }
            }
            if (!dup) pool_notes_[pool_cnt_++] = (uint8_t)n;
        }
    }
    sort_u8_asc(pool_notes_, pool_cnt_);

    /* 2. Build ordered arpeggiator step sequence pattern_notes_[] */
    pattern_len_ = 0;
    if (pool_cnt_ <= 0) {
        telem_.pool_cnt = 0u;
        telem_.active_step_total = 0u;
        return;
    }

    const int pm = (p.play_mode < CAPLAY_COUNT) ? (int)p.play_mode : 0;
    if (pm == CAPLAY_ARP_DOWN) {
        for (int i = pool_cnt_ - 1; i >= 0 && pattern_len_ < MAX_PATTERN; i--) {
            pattern_notes_[pattern_len_++] = pool_notes_[i];
        }
    } else if (pm == CAPLAY_ARP_UPDOWN) {
        for (int i = 0; i < pool_cnt_ && pattern_len_ < MAX_PATTERN; i++) {
            pattern_notes_[pattern_len_++] = pool_notes_[i];
        }
        for (int i = pool_cnt_ - 2; i >= 1 && pattern_len_ < MAX_PATTERN; i--) {
            pattern_notes_[pattern_len_++] = pool_notes_[i];
        }
    } else if (pm == CAPLAY_ARP_DOWNUP) {
        for (int i = pool_cnt_ - 1; i >= 0 && pattern_len_ < MAX_PATTERN; i--) {
            pattern_notes_[pattern_len_++] = pool_notes_[i];
        }
        for (int i = 1; i < pool_cnt_ - 1 && pattern_len_ < MAX_PATTERN; i++) {
            pattern_notes_[pattern_len_++] = pool_notes_[i];
        }
    } else if (pm == CAPLAY_ARP_CONVERGE) {
        int lo = 0, hi = pool_cnt_ - 1;
        while (lo <= hi && pattern_len_ < MAX_PATTERN) {
            pattern_notes_[pattern_len_++] = pool_notes_[lo++];
            if (lo <= hi && pattern_len_ < MAX_PATTERN) {
                pattern_notes_[pattern_len_++] = pool_notes_[hi--];
            }
        }
    } else {
        /* UP, RAND, CHRD, STRM -> ascending base pool */
        for (int i = 0; i < pool_cnt_ && pattern_len_ < MAX_PATTERN; i++) {
            pattern_notes_[pattern_len_++] = pool_notes_[i];
        }
    }

    telem_.pool_cnt = (uint8_t)pool_cnt_;
    for (int i = 0; i < pool_cnt_; i++) telem_.pool_notes[i] = pool_notes_[i];
    telem_.active_step_total = (uint8_t)((pattern_len_ > 0) ? pattern_len_ : 1);
}

void ChordArpProcessor::trigger_chord_for_root(uint8_t root_midi, uint8_t vel, const ChordArpParams& p,
                                               SoundEngine& sound, bool reset_arp_step) {
    const int root_pc = ((int)root_midi % 12 + 12) % 12;
    int8_t iv[5] = {0, 4, 7, 11, 14};
    char suffix[8];
    int n_chord = build_chord_intervals(root_pc, p, iv, suffix);
    if (n_chord < 3) n_chord = 3;
    if (n_chord > 5) n_chord = 5;

    /* Apply Voicing / Intelligent AUTO Voice-Leading */
    uint8_t voiced[5];
    const int voic = (p.voicing < CAVOIC_COUNT) ? (int)p.voicing : 0;
    if (voic == CAVOIC_AUTO) {
        int target_c = 64;
        if (prev_voicing_cnt_ > 0) {
            int sum = 0;
            for (int i = 0; i < prev_voicing_cnt_; i++) sum += (int)prev_voicing_[i];
            target_c = dsp::clampi(sum / prev_voicing_cnt_, 52, 76);
        }
        int best_cost = 1000000;
        for (int i = 0; i < n_chord; i++) voiced[i] = (uint8_t)dsp::clampi((int)root_midi + iv[i], 36, 96);
        for (int inv = 0; inv < n_chord; inv++) {
            for (int oct_try = -1; oct_try <= 1; oct_try++) {
                uint8_t cand[5];
                int c_sum = 0;
                for (int i = 0; i < n_chord; i++) {
                    int m = (int)root_midi + iv[i] + oct_try * 12 + ((i < inv) ? 12 : 0);
                    m = dsp::clampi(m, 45, 90);
                    cand[i] = (uint8_t)m;
                    c_sum += m;
                }
                sort_u8_asc(cand, n_chord);
                int c_avg = c_sum / n_chord;
                int cost = ((c_avg > target_c) ? (c_avg - target_c) : (target_c - c_avg)) * 2;
                if (prev_voicing_cnt_ > 0) {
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
                if (cand[0] < 50) cost += (50 - cand[0]) * 4;
                if (cand[n_chord - 1] > 82) cost += (cand[n_chord - 1] - 82) * 4;
                if (cost < best_cost) {
                    best_cost = cost;
                    for (int i = 0; i < n_chord; i++) voiced[i] = cand[i];
                }
            }
        }
    } else {
        for (int i = 0; i < n_chord; i++) {
            int m = (int)root_midi + iv[i];
            if (voic == CAVOIC_INV1 && i == 0) m += 12;
            else if (voic == CAVOIC_INV2 && i < 2) m += 12;
            else if (voic == CAVOIC_OPEN && (i == 1 || i == 3)) m += 12;
            else if (voic == CAVOIC_WIDE) {
                if (i == 1) m += 12;
                if (i >= 3) m += 12;
            }
            voiced[i] = (uint8_t)dsp::clampi(m, 36, 96);
        }
        sort_u8_asc(voiced, n_chord);
    }

    prev_voicing_cnt_ = n_chord;
    for (int i = 0; i < n_chord; i++) prev_voicing_[i] = voiced[i];

    chord_cnt_ = n_chord;
    for (int i = 0; i < n_chord; i++) chord_notes_[i] = voiced[i];

    /* Publish live chord name & voiced notes to telemetry */
    telem_.chord_name[0] = '\0';
    append_cstr(telem_.chord_name, sizeof(telem_.chord_name), key_name(root_pc));
    append_cstr(telem_.chord_name, sizeof(telem_.chord_name), suffix);
    telem_.chord_cnt = (uint8_t)n_chord;
    for (int i = 0; i < n_chord; i++) telem_.chord_notes[i] = voiced[i];

    rebuild_pool_and_pattern(p);

    /* Release prior sounding chord/arp cleanly before launching new chord */
    release_all_sounding(sound);
    telem_.is_sounding = true;

    const int pm = (p.play_mode < CAPLAY_COUNT) ? (int)p.play_mode : 0;
    if (pm == CAPLAY_CHORD) {
        /* All at once! */
        for (int i = 0; i < chord_cnt_; i++) {
            sound.note_on(chord_notes_[i], vel);
            add_sounding(chord_notes_[i]);
        }
        telem_.active_note     = chord_notes_[0];
        telem_.active_step_idx = 0u;
    } else if (pm == CAPLAY_STRUM) {
        /* Strummed cascade: fire note 0 immediately, schedule rest sample-accurately */
        uint32_t step_samps = (uint32_t)((5.0f + dsp::clampf(p.strum_amt, 0.0f, 1.0f) * 70.0f) * 48.0f);
        strum_cnt_ = chord_cnt_;
        for (int i = 0; i < chord_cnt_; i++) {
            strum_notes_[i] = chord_notes_[i];
            strum_delay_[i] = (uint32_t)i * step_samps;
            strum_fired_[i] = 0u;
        }
        if (strum_cnt_ > 0) {
            sound.note_on(strum_notes_[0], vel);
            add_sounding(strum_notes_[0]);
            strum_fired_[0] = 1u;
            telem_.active_note     = strum_notes_[0];
            telem_.active_step_idx = 0u;
        }
    } else {
        /* Arpeggiator mode: reset step & force immediate note trigger on first sample of block! */
        if (reset_arp_step) {
            arp_step_      = 0;
            arp_last_rand_ = -1;
        }
        arp_sample_acc_ = 0x7FFFFFFFu; /* Triggers step 0 immediately on next process_block()! */
        arp_gate_rem_   = 0u;
        arp_cur_note_   = -1;
    }
}

void ChordArpProcessor::note_on(uint8_t root_midi, uint8_t velocity, const ChordArpParams& p, SoundEngine& sound) {
    /* Track held root key (deduplicated) */
    bool exists = false;
    for (int i = 0; i < held_cnt_; i++) {
        if (held_roots_[i] == root_midi) { exists = true; break; }
    }
    if (!exists && held_cnt_ < MAX_HELD) {
        held_roots_[held_cnt_++] = root_midi;
    }

    active_root_    = (int8_t)root_midi;
    active_vel_     = (velocity > 0u) ? velocity : 100u;
    latched_        = (p.hold != 0u);
    prev_param_sig_ = calc_param_sig(p);

    trigger_chord_for_root(root_midi, active_vel_, p, sound, /*reset_arp_step=*/true);
}

void ChordArpProcessor::note_off(uint8_t root_midi, const ChordArpParams& p, SoundEngine& sound) {
    /* Remove from held stack */
    for (int i = 0; i < held_cnt_; i++) {
        if (held_roots_[i] == root_midi) {
            for (int j = i; j < held_cnt_ - 1; j++) held_roots_[j] = held_roots_[j + 1];
            held_cnt_--;
            break;
        }
    }

    if (p.hold != 0u && latched_) {
        /* Keep chord / arpeggio running hands-free while HOLD is ON! */
        return;
    }

    if (held_cnt_ > 0) {
        /* Smoothly fall back to the most recently held root key! */
        uint8_t prev_r = held_roots_[held_cnt_ - 1];
        if ((int8_t)prev_r != active_root_) {
            active_root_ = (int8_t)prev_r;
            trigger_chord_for_root(prev_r, active_vel_, p, sound, /*reset_arp_step=*/false);
        }
    } else {
        active_root_ = -1;
        release_all_sounding(sound);
    }
}

void ChordArpProcessor::process_block(const ChordArpParams& p, SoundEngine& sound, float bpm, uint32_t nframes) {
    /* 1. Handle live ON -> OFF bypass cleanly (zero stuck notes!) */
    if (!p.enabled) {
        if (prev_enabled_) {
            release_all_sounding(sound);
            held_cnt_    = 0;
            active_root_ = -1;
            latched_     = false;
        }
        prev_enabled_ = 0u;
        prev_hold_    = p.hold;
        return;
    }
    prev_enabled_ = 1u;

    /* 2. Handle live HOLD ON -> OFF release if no physical key is currently held */
    if (prev_hold_ && !p.hold) {
        latched_ = false;
        if (held_cnt_ == 0 && active_root_ >= 0) {
            active_root_ = -1;
            release_all_sounding(sound);
        }
    }
    prev_hold_ = p.hold;

    if (active_root_ < 0) return;

    /* 3. Live parameter update while holding / latching a chord or arp! */
    uint32_t sig = calc_param_sig(p);
    if (sig != prev_param_sig_) {
        prev_param_sig_ = sig;
        trigger_chord_for_root((uint8_t)active_root_, active_vel_, p, sound, /*reset_arp_step=*/false);
    }

    const int pm = (p.play_mode < CAPLAY_COUNT) ? (int)p.play_mode : 0;

    /* 4. STRM mode: fire scheduled cascade notes at sample-accurate intervals */
    if (pm == CAPLAY_STRUM) {
        for (int i = 0; i < strum_cnt_; i++) {
            if (strum_fired_[i]) continue;
            if (strum_delay_[i] <= nframes) {
                strum_delay_[i] = 0u;
                strum_fired_[i] = 1u;
                sound.note_on(strum_notes_[i], active_vel_);
                add_sounding(strum_notes_[i]);
                telem_.active_note     = strum_notes_[i];
                telem_.active_step_idx = (uint8_t)i;
            } else {
                strum_delay_[i] -= nframes;
            }
        }
        return;
    }

    if (!is_arp_mode(pm) || pattern_len_ <= 0) return;

    /* 5. Tempo-Synced Arpeggiator Engine (1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 @ tape.bpm!) */
    static const float DIV_BEATS[CARATE_COUNT] = {
        1.0f,        /* 1/4   */
        0.5f,        /* 1/8   */
        1.0f / 3.0f, /* 1/8T  */
        0.25f,       /* 1/16  */
        1.0f / 6.0f, /* 1/16T */
        0.125f       /* 1/32  */
    };
    const int r_i = (p.rate_div < CARATE_COUNT) ? (int)p.rate_div : CARATE_1_16;
    const float safe_bpm = dsp::clampf(bpm, 40.0f, 240.0f);
    uint32_t step_samps = (uint32_t)((60.0f / safe_bpm) * DIV_BEATS[r_i] * (float)SAMPLE_RATE);
    if (step_samps < 480u) step_samps = 480u; /* >= 10 ms safety floor */

    /* Gate-off countdown for currently playing arp note */
    if (arp_cur_note_ >= 0 && arp_gate_rem_ > 0u) {
        if (arp_gate_rem_ <= nframes) {
            sound.note_off((uint8_t)arp_cur_note_);
            remove_sounding((uint8_t)arp_cur_note_);
            arp_cur_note_ = -1;
            arp_gate_rem_ = 0u;
        } else {
            arp_gate_rem_ -= nframes;
        }
    }

    /* Advance arp step clock */
    if (arp_sample_acc_ >= 0x70000000u) {
        arp_sample_acc_ = step_samps; /* Instant trigger on fresh note_on */
    } else {
        arp_sample_acc_ += nframes;
    }

    if (arp_sample_acc_ >= step_samps) {
        arp_sample_acc_ -= step_samps;
        if (arp_sample_acc_ >= step_samps) arp_sample_acc_ = 0u;

        /* Release previous arp note before retriggering */
        if (arp_cur_note_ >= 0) {
            sound.note_off((uint8_t)arp_cur_note_);
            remove_sounding((uint8_t)arp_cur_note_);
            arp_cur_note_ = -1;
        }

        int pick = 0;
        if (pm == CAPLAY_ARP_RAND) {
            rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
            pick = (int)(rng_ % (uint32_t)pattern_len_);
            if (pattern_len_ > 1 && pick == arp_last_rand_) {
                pick = (pick + 1) % pattern_len_;
            }
            arp_last_rand_ = pick;
        } else {
            pick = arp_step_ % pattern_len_;
            arp_step_ = (arp_step_ + 1) % pattern_len_;
        }

        uint8_t n = pattern_notes_[pick];
        sound.note_on(n, active_vel_);
        add_sounding(n);
        arp_cur_note_ = (int8_t)n;
        uint32_t gate_s = (uint32_t)((float)step_samps * dsp::clampf(p.gate, 0.15f, 0.95f));
        if (gate_s < 128u) gate_s = 128u;
        arp_gate_rem_ = gate_s;

        telem_.active_note       = n;
        telem_.active_step_idx   = (uint8_t)pick;
        telem_.active_step_total = (uint8_t)pattern_len_;
        telem_.is_sounding       = true;
    }
}

} // namespace elz
