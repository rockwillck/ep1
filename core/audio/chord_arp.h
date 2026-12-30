#pragma once
/*
 * Additive Global Chord & Arpeggiator Processor (TONE -> CHD 5th Tab)
 *
 * Works additively on top of EVERY melodic engine (SYN, STR, SMP, WT, MLT, LAB)
 * and automatically bypasses on Drum Slicer (DRM).
 *
 *   - 16 Chord Types (Knob A): DIAT, DIA7, DIA9 (in-key diatonic across 8 scales!)
 *                              + MAJ, MIN, MAJ7, MIN7, DOM7, MAJ9, MIN9, ADD9, SUS2, SUS4, 6/9, DIM7, AUG
 *   - Key & Scale (Knob B / FN+B): 12 Keys (C..B) x 8 Scales (MAJ, MIN, DOR, LYD, MIX, HMIN, PENT, NEO)
 *   - 8 Play Modes (Knob C / Y): CHRD (all at once), STRM (strummed), UP, DOWN, UPDN, DNUP, RAND, CNVG
 *   - Tempo-Synced Arp Rate / Strum Spread (Knob D) + Gate (FN+D) + Octave Range 1..3 (FN+C) + Voicing (FN+A)
 *   - Instant ON/OFF Toggle (OK) + Hands-Free Hold Latch (X) + Panic/Reset (CLR)
 */

#include <stdint.h>
#include "../hal/hal_types.h"
#include "dsp_math.h"

namespace elz {

class SoundEngine;

enum ChordArpType : uint8_t {
    CATYPE_DIAT = 0,
    CATYPE_DIA7,
    CATYPE_DIA9,
    CATYPE_MAJ,
    CATYPE_MIN,
    CATYPE_MAJ7,
    CATYPE_MIN7,
    CATYPE_DOM7,
    CATYPE_MAJ9,
    CATYPE_MIN9,
    CATYPE_ADD9,
    CATYPE_SUS2,
    CATYPE_SUS4,
    CATYPE_69,
    CATYPE_DIM7,
    CATYPE_AUG,
    CATYPE_COUNT
};

enum ChordArpScale : uint8_t {
    CASCALE_MAJ = 0,
    CASCALE_MIN,
    CASCALE_DOR,
    CASCALE_LYD,
    CASCALE_MIX,
    CASCALE_HMIN,
    CASCALE_PENT,
    CASCALE_NEO,
    CASCALE_COUNT
};

enum ChordArpPlayMode : uint8_t {
    CAPLAY_CHORD = 0,     /* All chord tones at once */
    CAPLAY_STRUM,         /* Quick downward strum cascade, holds full chord */
    CAPLAY_ARP_UP,        /* Arpeggiate up */
    CAPLAY_ARP_DOWN,      /* Arpeggiate down */
    CAPLAY_ARP_UPDOWN,    /* Arpeggiate up then down */
    CAPLAY_ARP_DOWNUP,    /* Arpeggiate down then up */
    CAPLAY_ARP_RAND,      /* Random arpeggiator */
    CAPLAY_ARP_CONVERGE,  /* Converging outer-to-inner arpeggiator */
    CAPLAY_COUNT
};

enum ChordArpVoicing : uint8_t {
    CAVOIC_AUTO = 0,      /* Real-time minimal-distance voice leading */
    CAVOIC_CLOSED,        /* Root-position close voicing */
    CAVOIC_INV1,          /* 1st inversion */
    CAVOIC_INV2,          /* 2nd inversion */
    CAVOIC_OPEN,          /* Open spread voicing */
    CAVOIC_WIDE,          /* Wide cinematic voicing */
    CAVOIC_COUNT
};

enum ChordArpRate : uint8_t {
    CARATE_1_4 = 0,
    CARATE_1_8,
    CARATE_1_8T,
    CARATE_1_16,
    CARATE_1_16T,
    CARATE_1_32,
    CARATE_COUNT
};

struct ChordArpParams {
    uint8_t enabled   = 0u;              /* 0 = OFF (bypass), 1 = ON */
    uint8_t type      = CATYPE_DIA7;     /* ChordArpType 0..15 */
    uint8_t root_key  = 0u;              /* 0..11 (C..B) */
    uint8_t scale     = CASCALE_MAJ;     /* ChordArpScale 0..7 */
    uint8_t play_mode = CAPLAY_CHORD;    /* ChordArpPlayMode 0..7 */
    uint8_t voicing   = CAVOIC_AUTO;     /* ChordArpVoicing 0..5 */
    uint8_t rate_div  = CARATE_1_16;     /* ChordArpRate 0..5 */
    uint8_t octaves   = 1u;              /* 1..3 octaves for arp */
    uint8_t hold      = 0u;              /* 0 = momentary, 1 = HOLD latch */
    uint8_t pad[3]    = {0u, 0u, 0u};
    float   strum_amt = 0.28f;           /* 0..1 strum spread */
    float   gate      = 0.72f;           /* 0.15..0.95 arp gate fraction */

    void init_default();
    void clamp_valid();
};

struct ChordArpTelemetry {
    char    chord_name[12];
    uint8_t chord_cnt;
    uint8_t chord_notes[6];
    uint8_t pool_cnt;
    uint8_t pool_notes[16];
    uint8_t active_note;
    uint8_t active_step_idx;
    uint8_t active_step_total;
    bool    is_sounding;
};

class ChordArpProcessor {
public:
    static const char* type_name(int t);
    static const char* key_name(int pc);
    static const char* scale_name(int s);
    static const char* play_name(int m);
    static const char* voicing_name(int v);
    static const char* rate_name(int r);
    static bool        is_arp_mode(int play_mode);
    static bool        is_diatonic_type(int type);
    static bool        is_note_in_scale(int pc, int key_pc, int scale);

    void init();
    void reset(SoundEngine& sound);

    /* Called from 48 kHz audio thread when ChordArp is active on a melodic engine */
    void note_on(uint8_t root_midi, uint8_t velocity, const ChordArpParams& p, SoundEngine& sound);
    void note_off(uint8_t root_midi, const ChordArpParams& p, SoundEngine& sound);

    /* Sample-accurate strum / arpeggiator clock tick called every audio block (64 frames @ 48 kHz) */
    void process_block(const ChordArpParams& p, SoundEngine& sound, float bpm, uint32_t nframes);

    const ChordArpTelemetry& telemetry() const { return telem_; }

private:
    static constexpr int MAX_HELD     = 8;
    static constexpr int MAX_SOUNDING = 16;
    static constexpr int MAX_POOL     = 16;
    static constexpr int MAX_PATTERN  = 32;

    void release_all_sounding(SoundEngine& sound);
    void add_sounding(uint8_t midi_note);
    void remove_sounding(uint8_t midi_note);
    void trigger_chord_for_root(uint8_t root_midi, uint8_t vel, const ChordArpParams& p,
                                SoundEngine& sound, bool reset_arp_step);
    void rebuild_pool_and_pattern(const ChordArpParams& p);
    uint32_t calc_param_sig(const ChordArpParams& p) const;

    uint8_t  held_roots_[MAX_HELD];
    int      held_cnt_         = 0;
    int8_t   active_root_      = -1;
    uint8_t  active_vel_       = 100u;
    bool     latched_          = false;

    uint8_t  chord_notes_[6];
    int      chord_cnt_        = 0;
    uint8_t  pool_notes_[MAX_POOL];
    int      pool_cnt_         = 0;
    uint8_t  pattern_notes_[MAX_PATTERN];
    int      pattern_len_      = 0;

    /* Voice-leading anchor memory */
    uint8_t  prev_voicing_[5];
    int      prev_voicing_cnt_ = 0;

    /* Sounding note tracker (guarantees zero stuck notes!) */
    uint8_t  sounding_[MAX_SOUNDING];
    int      sounding_cnt_     = 0;

    /* Pending strum note schedule (STRM mode) */
    uint8_t  strum_notes_[6];
    uint32_t strum_delay_[6];
    uint8_t  strum_fired_[6];
    int      strum_cnt_        = 0;

    /* Arpeggiator timing state */
    int      arp_step_         = 0;
    int      arp_last_rand_    = -1;
    uint32_t arp_sample_acc_   = 0u;
    uint32_t arp_gate_rem_     = 0u;
    int8_t   arp_cur_note_     = -1;

    uint8_t  prev_enabled_     = 0u;
    uint8_t  prev_hold_        = 0u;
    uint32_t prev_param_sig_   = 0u;
    uint32_t rng_              = 0x13579BDFu;

    ChordArpTelemetry telem_{};
};

} // namespace elz
