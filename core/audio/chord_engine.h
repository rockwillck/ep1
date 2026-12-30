#pragma once
/*
 * Dedicated Polyphonic Chord Machine Engine (Nopia / Telepathic Instruments Orchid Inspired)
 *
 * Designed specifically for immediate one-finger and split-hand chord performance on ELZ_1 play:
 *   - 3 Play Modes (X):
 *       DIAT (Nopia):  In-key diatonic chords across 8 scales; out-of-scale keys play smart borrowed/secondary chords
 *       FREE (Orchid): Any key is the root; Knob A picks chord quality (MAJ..m7b5) and Knob B adds extensions
 *       SPLT (Split):  Bottom octave (C3..B3) acts as live Orchid chord-quality/extension buttons; C4..C6 play roots
 *   - 8 Voicing / Inversion Shapes (C): AUTO (real-time minimal-distance voice leading!), CLOS, INV1, INV2, DRP2, OPEN, WIDE, SOUL
 *   - 6 Perform / Strum Styles (Y): BLK, DN, UP, ALT, HARP (2-octave cascading harp!), ROLL
 *   - 6 Dedicated Stereo Chord Sound Models (Btn 2 SHAPE): ORCHID EP, NOPIA PAD, TAPE KEYS, NYLON HARP, NEO ORGAN, GLASS BELL
 *   - Dedicated -1 Octave Bass Root Oscillator + Stereo Voicing Fan + Chord Hold / Latch (OK)
 */

#include <stdint.h>
#include "../hal/hal_types.h"
#include "dsp_math.h"

namespace elz {

static constexpr int CHORD_MAX_TONES = 8; /* Up to 1 Bass + 7 Chord/Harp voicing tones per polyphonic chord voice */

enum ChordPlayMode : uint8_t {
    CHORD_MODE_DIATONIC = 0,
    CHORD_MODE_FREE,
    CHORD_MODE_SPLIT,
    CHORD_MODE_COUNT
};

enum ChordScale : uint8_t {
    CSCALE_MAJOR = 0,
    CSCALE_MINOR,
    CSCALE_DORIAN,
    CSCALE_LYDIAN,
    CSCALE_MIXOLYDIAN,
    CSCALE_HARM_MIN,
    CSCALE_PENT_MIN,
    CSCALE_NEO_SOUL,
    CSCALE_COUNT
};

enum ChordQuality : uint8_t {
    CQUAL_MAJ = 0,
    CQUAL_MIN,
    CQUAL_MAJ7,
    CQUAL_MIN7,
    CQUAL_DOM7,
    CQUAL_MAJ9,
    CQUAL_MIN9,
    CQUAL_DOM9,
    CQUAL_SUS2,
    CQUAL_SUS4,
    CQUAL_69,
    CQUAL_DIM7,
    CQUAL_AUG,
    CQUAL_M7B5,
    CQUAL_COUNT
};

enum ChordExtension : uint8_t {
    CEXT_TRIAD = 0,
    CEXT_6TH,
    CEXT_7TH,
    CEXT_MAJ7,
    CEXT_ADD9,
    CEXT_9TH,
    CEXT_11TH,
    CEXT_SUS2,
    CEXT_SUS4,
    CEXT_NEO,
    CEXT_COUNT
};

enum ChordVoicing : uint8_t {
    CVOIC_AUTO = 0,
    CVOIC_CLOSED,
    CVOIC_INV1,
    CVOIC_INV2,
    CVOIC_DROP2,
    CVOIC_OPEN,
    CVOIC_WIDE,
    CVOIC_SOUL,
    CVOIC_COUNT
};

enum ChordStrumStyle : uint8_t {
    CSTRUM_BLOCK = 0,
    CSTRUM_DOWN,
    CSTRUM_UP,
    CSTRUM_ALT,
    CSTRUM_HARP,
    CSTRUM_ROLL,
    CSTRUM_COUNT
};

enum ChordSoundModel : uint8_t {
    CSND_ORCHID_EP = 0,
    CSND_NOPIA_PAD,
    CSND_TAPE_KEYS,
    CSND_NYLON_HARP,
    CSND_NEO_ORGAN,
    CSND_GLASS_BELL,
    CSND_COUNT
};

struct ChordParams {
    uint8_t mode;        /* ChordPlayMode 0..2 */
    uint8_t root_key;    /* 0..11 (C..B) in DIAT/SPLT; ChordQuality 0..13 in FREE */
    uint8_t scale;       /* ChordScale 0..7 */
    uint8_t extension;   /* ChordExtension 0..9 */
    uint8_t voicing;     /* ChordVoicing 0..7 */
    uint8_t strum_style; /* ChordStrumStyle 0..5 */
    uint8_t sound_model; /* ChordSoundModel 0..5 */
    int8_t  octave;      /* -2..+2 */
    float   strum_amt;   /* 0..1: Strum spread / harp cascade spacing */
    float   bass_level;  /* 0..1: Dedicated -1 octave root bass oscillator */
    float   spread;      /* 0..1: Stereo voicing fan & chorus detune */
    float   warmth;      /* 0..1: Analog warmth / harmonic color */
};

struct ChordVoiceState {
    uint8_t  tone_count;                    /* Total tones active (index 0 = bass, 1..tone_count-1 = chord/harp) */
    uint8_t  base_chord_cnt;                /* Core chord tone count (for UI coloring vs extensions/harp) */
    uint8_t  triggered;                     /* 1 once build_voice() latched this chord */
    uint8_t  pad0;
    uint8_t  midi_notes[CHORD_MAX_TONES];   /* MIDI pitch per tone */
    float    base_inc[CHORD_MAX_TONES];     /* Base phase increment at 48 kHz */
    float    ph_a[CHORD_MAX_TONES];         /* Primary oscillator phase [0..1) */
    float    ph_b[CHORD_MAX_TONES];         /* Detuned / FM modulator phase [0..1) */
    float    env[CHORD_MAX_TONES];          /* Per-tone strum attack/pluck envelope */
    float    tine[CHORD_MAX_TONES];         /* Per-tone transient bell/pluck overtone decay */
    float    pan_l[CHORD_MAX_TONES];        /* Per-tone stereo L gain */
    float    pan_r[CHORD_MAX_TONES];        /* Per-tone stereo R gain */
    uint32_t delay_rem[CHORD_MAX_TONES];    /* Remaining strum delay countdown in samples */
    float    lfo_ph;                        /* Gentle internal chorus/rotary/flutter LFO */
    uint32_t rng;                           /* Fast xorshift PRNG for humanized roll */

    void reset(uint32_t seed);
};

struct ChordTelemetry {
    char    chord_name[12];                 /* e.g. "CMAJ9", "FM7", "DMIN11", "G13" */
    uint8_t tone_count;                     /* Active tones (0..CHORD_MAX_TONES) */
    uint8_t core_count;                     /* Core triad count (1=bass, 1..core=triad, core+1..=extensions) */
    uint8_t root_pc;                        /* 0..11 root pitch class */
    uint8_t active_strum_idx;               /* Most recently fired tone index for live strum animation */
    uint8_t midi_notes[CHORD_MAX_TONES];    /* Voiced MIDI notes for 3-octave mini piano display */
    uint8_t split_qual_override;            /* 0..13 active left-hand quality in SPLT mode */
    uint8_t split_ext_override;             /* 0..9 active left-hand extension in SPLT mode */
    bool    split_custom_active;            /* True when user tapped/held a Split modifier key */
};

class ChordEngine {
public:
    static const char* mode_name(int m);
    static const char* key_name(int pc);
    static const char* scale_name(int s);
    static const char* quality_name(int q);
    static const char* extension_name(int e);
    static const char* voicing_name(int v);
    static const char* strum_name(int st);
    static const char* sound_name(int snd);

    /* Reset voice-leading anchor & split modifier latches (called on CLR or patch load) */
    static void reset_session();

    /* Split Keyboard Mode (C3..B3 = key_idx 0..11 live Orchid chord-builder buttons!) */
    static void set_split_key(int key_idx_0_to_11, bool is_down);
    static void clear_split_override();

    /* Build a voiced chord + strum schedule into ChordVoiceState on Note-On (zero heap, zero powf!) */
    static void build_voice(ChordVoiceState& st, uint8_t trigger_midi, const ChordParams& p);

    /* Render 1 stereo audio sample for an active ChordVoiceState at 48 kHz */
    static void render_sample(ChordVoiceState& st, const ChordParams& p,
                              float pitch_ratio, float shape_mod, float vel_norm,
                              float& out_l, float& out_r);

    static const ChordTelemetry& telemetry() { return telem_; }

private:
    static ChordTelemetry telem_;
    static uint8_t        prev_voicing_[5];
    static int            prev_voicing_cnt_;
    static uint8_t        alt_dir_;
    static uint16_t       split_held_mask_;
    static uint8_t        split_qual_;
    static uint8_t        split_ext_;
    static bool           split_has_override_;
};

} // namespace elz
