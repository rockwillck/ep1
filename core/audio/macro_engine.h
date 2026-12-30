#pragma once
/*
 * Open-XY / Mutable Instruments-Inspired Multi-Machine Macro Synth Engine (C++14)
 *
 * Clean-room DSP inspired by open-source eurorack & Open-XY community machines:
 *   - Mutable Instruments Braids / Plaits (MIT, Emilie Gillet)
 *   - Open-XY Core Machines (MIT, etcetc000/open-xy-core-machines)
 *   - OP-XY-MNMD & OP-XY-Grains (mmockett) & opxy-machines (Gokux)
 *
 * 8 Polyphonic Stereo Machines driven by the universal 3-knob Macro paradigm
 * (HARMONICS / TIMBRE / MORPH) + Shape page (SUB/AUX, OCT, SPREAD, COLOR):
 *   0: BRAIDS CSW   — CS-80 / VA Dual-Saw Phase-Morph
 *   1: BRAIDS FLD   — West-Coast Buchla Wavefolder + Symmetry
 *   2: 2-OP FM      — Classic Open-XY 2-Operator FM (Ratio, Index, Feedback)
 *   3: 4-OP FM      — Lush Polyphonic 4-Operator TX81Z / DX EP & Brass
 *   4: CHORD        — Polyphonic 4-Voice Chord Machine (11 Musical Chords)
 *   5: SUPER DRONE  — Solar 7-Oscillator Detuned Stereo Swarm
 *   6: GRAINS       — Polyphonic Granular Cloud over live SampleBuffer
 *   7: MNMD PERC    — Machinedrum / Monomachine-Style FM + Metallic Perc
 */

#include <stdint.h>
#include "../hal/hal_types.h"
#include "dsp_math.h"

namespace elz {

enum MacroMachine : uint8_t {
    MACRO_BRAIDS_CSW = 0,
    MACRO_BRAIDS_FOLD,
    MACRO_FM_2OP,
    MACRO_FM_4OP,
    MACRO_CHORD,
    MACRO_SUPER_DRONE,
    MACRO_GRAINS,
    MACRO_MNMD_PERC,
    MACRO_MACHINE_COUNT
};

struct MacroParams {
    uint8_t machine;       /* MacroMachine 0..7 */
    int8_t  octave;        /* -2..+2 */
    int8_t  semi;          /* -12..+12 */
    uint8_t pad0;
    float   harmonics;     /* 0..1: Knob B (Harmonics / Ratio / Chord Type / Grain Size) */
    float   timbre;        /* 0..1: Knob C (Timbre / Fold / FM Index / Grain Position) */
    float   morph;         /* 0..1: Knob D (Morph / Feedback / Swarm / Grain Spray) */
    float   aux_sub;       /* 0..1: Shape A (Sub oscillator / secondary output mix) */
    float   spread;        /* 0..1: Shape C (Stereo spread / detune dispersion) */
    float   color;         /* 0..1: Shape D (Warm drive / harmonic brightness) */
};

struct MacroVoiceState {
    float    ph[7];        /* Multi-oscillator phases (used by Swarm / Chord / FM / Metallic) */
    float    sub_ph;       /* -1 octave sub-oscillator phase */
    float    fb_prev;      /* FM operator self-feedback memory */
    float    fb_prev2;     /* 4-Op secondary feedback memory */
    float    g_pos[2];     /* Dual overlapping granular read positions (in samples) */
    float    g_env[2];     /* Dual grain Hann window phase [0..1) */
    float    g_rate[2];    /* Per-grain playback pitch rate */
    float    perc_env;     /* Fast pitch-drop / transient punch envelope for MNMD Perc */
    uint32_t rng;          /* Fast per-voice xorshift PRNG for granular spray & perc noise */

    void reset(uint32_t seed);
};

struct SampleBuffer;

class MacroEngine {
public:
    static const char* machine_name(int m);
    static const char* chord_name(float harmonics01);

    /* Render 1 stereo audio sample for a single active voice (called at 48 kHz in SoundEngine) */
    static void render_sample(MacroVoiceState& st,
                              const MacroParams& p,
                              float base_inc,
                              float timbre_mod,
                              float morph_mod,
                              float vel_norm,
                              const SampleBuffer& sb,
                              float& out_l, float& out_r);
};

} // namespace elz
