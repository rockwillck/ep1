#pragma once

#include <stdint.h>
#include "../hal/hal_types.h"
#include "dsp_math.h"
#include "multisample_bank.h"
#include "macro_engine.h"
#include "chord_engine.h"

namespace elz {

static constexpr int SYNTH_MAX_VOICES = 8;
static constexpr int SYNTH_NUM_LAYERS = 3;

enum WaveShape : uint8_t {
    WAVE_SINE = 0,
    WAVE_TRI,
    WAVE_SAW,
    WAVE_SQUARE,
    WAVE_SUB,
    WAVE_NOISE,
    WAVE_COUNT
};

enum FilterMode : uint8_t {
    FILT_LP = 0,
    FILT_HP,
    FILT_BP,
    FILT_NOTCH,
    FILT_COUNT
};

enum ModTarget : uint8_t {
    MOD_CUTOFF = 0,
    MOD_RESONANCE,
    MOD_PITCH,
    MOD_SHAPE,
    MOD_LAYER_B,
    MOD_PAN,
    MOD_TARGET_COUNT
};

enum LfoShape : uint8_t {
    LFO_SINE = 0,
    LFO_TRI,
    LFO_SAW,
    LFO_SQUARE,
    LFO_COUNT
};

struct WaveLayerParams {
    WaveShape shape = WAVE_SAW;
    float level     = 0.7f;    /* 0..1 */
    int8_t octave   = 0;       /* -2..+2 */
    int8_t semi     = 0;       /* -12..+12 */
    float detune    = 0.0f;    /* -50..+50 cents */
    float pw_morph  = 0.5f;    /* 0.05..0.95 shape / pulse width */
};

struct AdsrParams {
    float attack  = 0.015f;    /* seconds: 0.002..3.0 */
    float decay   = 0.25f;     /* seconds: 0.01..4.0 */
    float sustain = 0.65f;     /* 0..1 */
    float release = 0.30f;     /* seconds: 0.01..5.0 */
};

struct LfoParams {
    LfoShape  shape  = LFO_SINE;
    ModTarget target = MOD_CUTOFF;
    float     rate   = 2.2f;   /* Hz: 0.1..20.0 */
    float     depth  = 0.0f;   /* -1..+1 */
};

struct FilterParams {
    FilterMode mode     = FILT_LP;
    float      cutoff   = 0.72f;  /* normalized 0..1 -> 40 Hz .. 16 kHz log */
    float      res      = 0.22f;  /* 0..1 */
    float      drive    = 0.15f;  /* 0..1 */
    float      keytrack = 0.35f;  /* 0..1 */
};

struct StringParams {
    float mode_bow   = 0.0f;   /* 0 = plucked, 1 = bowed */
    float damping    = 0.35f;  /* 0..1 high-freq decay */
    float body       = 0.55f;  /* 0..1 woody resonance */
    float brightness = 0.70f;  /* 0..1 exciter brightness */
};

struct SamplerParams {
    float start01;    /* 0..1 */
    float end01;      /* 0..1 */
    float tune_semi;  /* -24..+24 */
    bool  loop;
    bool  reverse;
    bool  warp;       /* false = classic TAPE repitch (default), true = constant-speed WARP */
    bool  recording;
    uint8_t selected_slice; /* 0..36 for Drum Slicer */
    float slice_start[NUM_KEYS];
    float slice_end[NUM_KEYS];
    float slice_pitch[NUM_KEYS];
    float slice_gain[NUM_KEYS];
};

struct WavetableParams {
    uint8_t table_a;   /* Low 8 bits of primary wavetable index (0..511; high nibble in pad0[3:0]) */
    uint8_t table_b;   /* Low 8 bits of secondary wavetable index (0..511; high nibble in pad0[7:4]) */
    int8_t  octave;    /* -2..+2: Main wavetable octave shift */
    uint8_t pad0;      /* High nibbles: [3:0] = table_a[11:8], [7:4] = table_b[11:8] (0 on legacy v3/v4!) */
    float   pos_a;     /* 0..1: Primary 64-frame morph position */
    float   pos_b;     /* 0..1: Secondary 64-frame morph position */
    float   blend;     /* 0..1: Crossfade blend Table A -> Table B */
    float   detune;    /* 0..1: Stereo unison detune & spread */
    float   sub_level; /* 0..1: -1 octave warm sub oscillator */
    float   warp;      /* 0..1: Phase bend / harmonic symmetry warp */

    inline int get_table_a() const { return (int)table_a | (((int)(pad0 & 0x0Fu)) << 8); }
    inline int get_table_b() const { return (int)table_b | (((int)((pad0 >> 4) & 0x0Fu)) << 8); }
    inline void set_table_a(int idx) {
        if (idx < 0) idx = 0;
        if (idx > 4095) idx = 4095;
        table_a = (uint8_t)(idx & 0xFF);
        pad0    = (uint8_t)((pad0 & 0xF0u) | (uint8_t)((idx >> 8) & 0x0F));
    }
    inline void set_table_b(int idx) {
        if (idx < 0) idx = 0;
        if (idx > 4095) idx = 4095;
        table_b = (uint8_t)(idx & 0xFF);
        pad0    = (uint8_t)((pad0 & 0x0Fu) | (uint8_t)(((idx >> 8) & 0x0F) << 4));
    }
};

struct InstrumentPatch {
    EngineType      engine = ENGINE_SYNTH;
    WaveLayerParams layers[SYNTH_NUM_LAYERS];
    float           drift = 0.18f;      /* Ableton Drift-style analog pitch/phase drift */
    AdsrParams      amp_env;
    AdsrParams      mod_env;
    ModTarget       mod_env_target = MOD_CUTOFF;
    float           mod_env_depth  = 0.28f;  /* -1..+1 */
    LfoParams       lfo;
    FilterParams    filter;
    StringParams    string_p;
    union {
        SamplerParams   sampler_p;
        WavetableParams wt_p;
        MultiParams     multi_p;
        MacroParams     macro_p;
        ChordParams     chord_p;
    };
    float           master_gain = 0.78f;

    void init_default();
    void init_wavetable_defaults();
    void init_multisample_defaults();
    void init_macro_defaults();
    void init_chord_defaults();
};

/* Shared Sample Buffer (Melodic Sampler & Drum Slicer, mono 48 kHz int16 up to 16 sec = 768k samples) */
static constexpr uint32_t SAMPLER_MAX_FRAMES = 48000u * 12u;

struct SampleBuffer {
    int16_t* data = nullptr;
    uint32_t capacity = 0;
    uint32_t length = 0;
    uint32_t rec_pos = 0;
    bool     is_recording = false;
    uint8_t  builtin_kit_id = 0; /* 0 = DEMO/BOOMBAP KIT, 1 = 80S LINN KIT, 255 = custom/user sample */
    float    peaks[120]; /* precomputed visual peaks for fast 60fps UI */

    void attach(int16_t* buf, uint32_t cap);
    void generate_demo_drum_loop();
    void generate_80s_linn_kit();
    void rebuild_peaks();
    void normalize_recorded();
};

class SoundEngine {
public:
    void init(int16_t* sample_mem, uint32_t sample_cap);

    void note_on(uint8_t midi_note, uint8_t velocity);
    void note_off(uint8_t midi_note);
    void all_notes_off();
    void set_velocity_curve(VelocityCurve c) { vel_curve_ = c; }
    static float eval_vel_gain(uint8_t vel, VelocityCurve c);

    /* Render 1 block (nframes) into stereo float buffers */
    void process(const InstrumentPatch& patch, const float* aux_in_l, const float* aux_in_r,
                 float* out_l, float* out_r, uint32_t nframes);

    /* Record stereo source (Ext USB/Aux OR 4-Track Tape mix!) into sample_ */
    void record_sample_block(const float* in_l, const float* in_r, uint32_t nframes);

    SampleBuffer& sample_buf() { return sample_; }
    const SampleBuffer& sample_buf() const { return sample_; }

    int active_voice_count() const;
    uint32_t note_on_count() const { return voice_age_; }
    float lfo_value() const { return lfo_val_; }
    float lfo_phase() const { return lfo_phase_; }
    float last_env_value() const { return last_env_; }
    float wt_live_pos() const { return last_wt_pos_; }
    void copy_scope(float out_pts[96]) const;
    void copy_string_energy(float out_str[4]) const;
    void get_latest_env_state(bool is_mod, uint8_t& out_stage, float& out_val) const;
    void get_latest_note_info(uint8_t& out_note, float& out_env) const;

    static float norm_to_cutoff_hz(float norm01);

private:
    enum EnvStage : uint8_t { ENV_OFF = 0, ENV_ATK, ENV_DEC, ENV_SUS, ENV_REL };

    struct EnvState {
        EnvStage stage = ENV_OFF;
        float val = 0.0f;
        void trigger() { stage = ENV_ATK; }
        void release() { if (stage != ENV_OFF) stage = ENV_REL; }
        inline float step_fast(float atk_inc, float dec_k, float sus, float rel_k) {
            switch (stage) {
                case ENV_ATK:
                    val += atk_inc;
                    if (val >= 1.0f) { val = 1.0f; stage = ENV_DEC; }
                    break;
                case ENV_DEC:
                    val -= (val - sus) * dec_k + 0.00001f;
                    if (val <= sus + 0.0005f) { val = sus; stage = ENV_SUS; }
                    break;
                case ENV_SUS:
                    val += (sus - val) * 0.002f;
                    break;
                case ENV_REL:
                    val -= val * rel_k + 0.00002f;
                    if (val <= 0.0005f) { val = 0.0f; stage = ENV_OFF; }
                    break;
                default:
                    val = 0.0f;
                    break;
            }
            return val;
        }
    };

    struct Voice {
        bool     active = false;
        bool     held = false;
        uint8_t  note = 60;
        uint8_t  vel = 100;
        uint32_t age = 0;
        float    phase[SYNTH_NUM_LAYERS] = {0, 0, 0};
        float    drift_phase = 0.0f;
        EnvState amp_env;
        EnvState mod_env;
        dsp::SvfFilter filt;
        dsp::SvfFilter filt_r;

        /* String waveguide delay line (up to 1024 samples -> down to ~47 Hz) */
        static constexpr int KS_LEN = 1024;
        float    ks_buf[KS_LEN];
        int      ks_idx = 0;
        float    ks_lp = 0.0f;
        float    ks_body_lp = 0.0f;

        /* Sampler playback head + dual-grain OLA constant-speed pitch-shifter state */
        double   smp_pos      = 0.0;
        double   smp_gphase   = 0.0;
        double   smp_anchor_a = 0.0;
        double   smp_anchor_b = 0.0;
        uint32_t smp_start    = 0;
        uint32_t smp_end      = 0;

        /* Velocity-Layered Multisampler voice state */
        int      ms_zone_a    = -1;
        int      ms_zone_b    = -1;
        float    ms_pos_a     = 0.0f;
        float    ms_pos_b     = 0.0f;
        float    ms_blend_b   = 0.0f;
        bool     ms_triggered = false;

        /* Open-XY / Mutable Macro Machine voice state */
        MacroVoiceState macro_st;

        /* Dedicated Chord Machine voice state (up to 8 stereo strummed tones!) */
        ChordVoiceState chord_st;
    };

    Voice        voices_[SYNTH_MAX_VOICES];
    uint32_t      voice_age_ = 0;
    VelocityCurve vel_curve_ = VEL_LINEAR;
    dsp::Rng      rng_;
    SampleBuffer sample_;
    float        lfo_phase_ = 0.0f;
    float        lfo_val_ = 0.0f;
    float        last_env_ = 0.0f;
    float        last_wt_pos_ = 0.0f;
    float        scope_ring_[96];
    int          scope_wr_ = 0;
};

} // namespace elz
