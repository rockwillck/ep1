#include "groovebox_app.h"
#include "../audio/wavetable_bank.h"
#include <string.h>
#include <math.h>

namespace elz {

/* ---------- Zero-Heap Static Serialization Buffers (in DDR2 .far, 0 B in ELZBOOT.BIN!) ---------- */
static constexpr uint32_t SD_XFER_CAP = 8u * 1024u * 1024u; /* 8 MiB atomic project/WAV transfer buffer */
alignas(8) static uint8_t g_sd_xfer_buf[SD_XFER_CAP];

static const char NAME_ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_- ";
static constexpr int NAME_ALPHA_LEN = 39;

static void copy_str(char* dst, int cap, const char* src) {
    int i = 0;
    while (src && src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static uint32_t simple_crc32(const void* data, uint32_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (crc & 1u) ? 0xEDB88320u : 0u;
            crc = (crc >> 1) ^ mask;
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void make_slot_name11(char out11[11], const char prefix6[6], int slot_0_based, const char ext3[3]) {
    for (int i = 0; i < 6; i++) out11[i] = prefix6[i];
    int n = slot_0_based + 1;
    out11[6] = (n >= 10) ? (char)('0' + (n / 10)) : '0';
    out11[7] = (char)('0' + (n % 10));
    out11[8] = ext3[0];
    out11[9] = ext3[1];
    out11[10] = ext3[2];
}

/* ---------- Persistent Binary Formats (CRC-32 Protected) ---------- */
static constexpr uint32_t STATE_MAGIC      = 0x31545345u; /* "EST1" */
static constexpr uint32_t PROJECT_MAGIC    = 0x31525045u; /* "EPR1" */
static constexpr uint32_t WT_CACHE24_MAGIC = 0x34325457u; /* "WT24" */
static constexpr uint32_t WT_CACHEU_MAGIC  = 0x31555457u; /* "WTU1" */
static constexpr int LEGACY_ENGINE_COUNT = 4;

struct WtCache24Blob {
    uint32_t magic;
    uint32_t crc32;
    uint32_t src_file_size;
    uint32_t count;
    char     names[WT_CONTENTS_TABLES][16];
    int16_t  pcm[WT_CONTENTS_TABLES * WT_NUM_FRAMES * WT_FRAME_LEN];
};
static_assert(sizeof(WtCache24Blob) <= SD_XFER_CAP, "WtCache24Blob exceeds SD_XFER_CAP!");

struct WtCacheUserBlob {
    uint32_t magic;
    uint32_t crc32;
    uint32_t dir_sig_hash;
    uint32_t count;
    char     names[WT_MAX_USER_TABLES][16];
    int16_t  pcm[WT_MAX_USER_TABLES * WT_NUM_FRAMES * WT_FRAME_LEN];
};
static constexpr uint32_t WT_USER_WAV_SCRATCH_OFF = 1048576u; /* 1 MiB reserved for WtCacheUserBlob, 7 MiB for WAV! */
static_assert(sizeof(WtCacheUserBlob) <= WT_USER_WAV_SCRATCH_OFF, "WtCacheUserBlob exceeds 1 MiB scratch split!");

struct SystemStateFileV1 {
    uint32_t        magic;
    uint32_t        crc32;
    uint32_t        version;
    EngineType      active_engine;
    uint8_t         active_song_idx;
    uint8_t         active_patch_idx;
    uint8_t         active_sample_idx;
    uint8_t         has_live_sample_wav; /* 1 = restore live recorded ELZLIVE.WAV automatically on boot! */
    float           bpm;
    MetronomeConfig metro;
    SettingsConfig  settings;
    InstrumentPatch engine_patches[LEGACY_ENGINE_COUNT];
    EqFxParams      engine_eq[LEGACY_ENGINE_COUNT];
    SongSlotMeta    songs[GrooveboxApp::MAX_SONGS];
    PatchSlotMeta   patches[GrooveboxApp::LEGACY_MAX_PATCHES];
    SampleSlotMeta  samples[GrooveboxApp::MAX_SAMPLES];
};

struct SystemStateFileV2 {
    SystemStateFileV1 v1;
    /* v2 full session restore fields (100% backwards-compatible with v1 ELZSTAT.BIN!) */
    int8_t            octave;
    uint8_t           active_view;
    uint8_t           selected_layer;
    uint8_t           mod_tab;
    uint8_t           eq_tab;
    uint8_t           mem_tab;
    uint8_t           sample_src;
    uint8_t           patch_dirty;
    uint8_t           sample_dirty;
    uint8_t           has_auto_workspace;
    uint8_t           pad_v2[2];
};

struct SystemStateFile {
    SystemStateFileV2 v2;
    /* v3: Stock Wavetable Engine rig + 4 extra patch slots (14..17), 100% compatible with v1/v2 SD cards! */
    InstrumentPatch   wt_engine_patch;
    EqFxParams        wt_engine_eq;
    PatchSlotMeta     extra_patches[GrooveboxApp::MAX_PATCHES - GrooveboxApp::LEGACY_MAX_PATCHES];
};

struct ProjectFileHeaderV1 {
    uint32_t        magic;
    uint32_t        crc32;
    uint32_t        version;
    float           bpm;
    EngineType      active_engine;
    uint8_t         seq_length;
    uint8_t         seq_div;
    uint8_t         pad0;
    float           seq_swing;
    float           seq_gate;
    int32_t         seq_root;
    EndlessStep     seq_steps[ENDLESS_MAX_STEPS];
    InstrumentPatch engine_patches[LEGACY_ENGINE_COUNT];
    EqFxParams      engine_eq[LEGACY_ENGINE_COUNT];
    TapeClip        clips[TAPE_MAX_CLIPS];
    TapeFxClip      fx_clips[TAPE_MAX_FX_CLIPS];
    float           track_vol[NUM_TAPE_TRACKS];
    uint32_t        audio_samples;
};

struct ProjectFileHeaderV2 {
    ProjectFileHeaderV1 v1;
    /* v2 complete project & tape/sequencer state (backwards-compatible with v1 ELZPRJxx.BIN!) */
    uint8_t         active_patch_idx;
    uint8_t         active_sample_idx;
    int8_t          octave;
    uint8_t         track_sel_mask;
    uint8_t         track_mute_mask;
    uint8_t         loop_enabled;
    uint8_t         snap_mode;
    uint8_t         last_fx_type;
    uint8_t         seq_step_rec;
    int8_t          seq_transpose;
    uint8_t         pad_v2[2];
    float           tape_speed;
    uint32_t        playhead_frame;
    uint32_t        loop_in;
    uint32_t        loop_out;
};

struct ProjectFileHeader {
    ProjectFileHeaderV2 v2;
    /* v3: Stock Wavetable Engine rig (100% backwards-compatible with v1 & v2 ELZPRJxx.BIN!) */
    InstrumentPatch     wt_engine_patch;
    EqFxParams          wt_engine_eq;
};

/* Compile-time guarantee: legacy v2 SD files (ELZSTAT.BIN = 15,368 B, ELZPRJ01.BIN = 7,232 B) stay byte-exact! */
static_assert(sizeof(SystemStateFileV2) == 15368u, "SystemStateFileV2 size changed — would break existing SD ELZSTAT.BIN!");
static_assert(sizeof(ProjectFileHeaderV2) == 7232u, "ProjectFileHeaderV2 size changed — would break existing SD ELZPRJxx.BIN!");

static constexpr int NUM_FACTORY_PATCHES = 14;

static const char* factory_patch_name(int f_idx) {
    static const char* FACT_NAMES[NUM_FACTORY_PATCHES] = {
        "WARM DRIFT SAW", "VELVET PAD", "LOFI EP KEYS", "ACOUSTIC PLUCK",
        "WARM CELLO BOW", "MELODIC TAPE", "BOOMBAP KIT", "SUB BASS",
        "BLINDING LEAD", "80S SYNTH BASS", "80S LINN KIT",
        "WT FORMANT PAD", "WT EP VINTAGE", "WT FM FOLD"
    };
    return (f_idx >= 0 && f_idx < NUM_FACTORY_PATCHES) ? FACT_NAMES[f_idx] : "USER PATCH";
}

static void populate_factory_patch(PatchSlotMeta& pm, int f_idx) {
    static const EngineType FACT_ENG[NUM_FACTORY_PATCHES] = {
        ENGINE_SYNTH, ENGINE_SYNTH, ENGINE_SYNTH, ENGINE_STRING,
        ENGINE_STRING, ENGINE_SAMPLER, ENGINE_DRUM_SLICER, ENGINE_SYNTH,
        ENGINE_SYNTH, ENGINE_SYNTH, ENGINE_DRUM_SLICER,
        ENGINE_WAVETABLE, ENGINE_WAVETABLE, ENGINE_WAVETABLE
    };
    pm.occupied       = true;
    pm.is_factory     = true;
    pm.has_sample_wav = false;
    copy_str(pm.name, 16, factory_patch_name(f_idx));
    pm.engine = FACT_ENG[f_idx];
    if (FACT_ENG[f_idx] == ENGINE_WAVETABLE) pm.patch.init_wavetable_defaults();
    else                                     pm.patch.init_default();
    pm.patch.engine = FACT_ENG[f_idx];
    pm.eq = EqFxParams{};

    if (f_idx == 1) {
        pm.patch.layers[0].shape = WAVE_SAW;  pm.patch.layers[0].level = 0.65f; pm.patch.layers[0].detune = -12.0f;
        pm.patch.layers[1].shape = WAVE_TRI;  pm.patch.layers[1].level = 0.65f; pm.patch.layers[1].detune = +12.0f;
        pm.patch.layers[2].shape = WAVE_SINE; pm.patch.layers[2].octave = -1;   pm.patch.layers[2].level = 0.55f;
        pm.patch.amp_env.attack = 0.55f; pm.patch.amp_env.release = 1.20f;
        pm.patch.filter.cutoff = 0.52f;  pm.patch.filter.res = 0.18f;
        pm.eq.reverb_mix = 0.45f;
    } else if (f_idx == 2) {
        pm.patch.layers[0].shape = WAVE_SINE; pm.patch.layers[0].level = 0.85f;
        pm.patch.layers[1].shape = WAVE_TRI;  pm.patch.layers[1].octave = 1;    pm.patch.layers[1].level = 0.28f;
        pm.patch.layers[2].shape = WAVE_NOISE;pm.patch.layers[2].level = 0.04f;
        pm.patch.amp_env.attack = 0.006f; pm.patch.amp_env.decay = 0.65f; pm.patch.amp_env.sustain = 0.25f;
        pm.patch.lfo.target = MOD_PITCH; pm.patch.lfo.rate = 3.8f; pm.patch.lfo.depth = 0.04f;
        pm.eq.tape_sat = 0.35f;
    } else if (f_idx == 3) {
        pm.patch.string_p.mode_bow = 0.0f; pm.patch.string_p.damping = 0.28f; pm.patch.string_p.body = 0.65f;
        pm.patch.amp_env.attack = 0.002f; pm.patch.amp_env.sustain = 0.95f; pm.patch.amp_env.release = 0.80f;
    } else if (f_idx == 4) {
        pm.patch.string_p.mode_bow = 0.92f; pm.patch.string_p.damping = 0.20f; pm.patch.string_p.body = 0.85f;
        pm.patch.amp_env.attack = 0.22f; pm.patch.amp_env.sustain = 0.95f; pm.patch.amp_env.release = 0.45f;
        pm.eq.reverb_mix = 0.38f;
    } else if (f_idx == 6) {
        /* BOOMBAP KIT: dry, tight & punchy */
        pm.patch.amp_env.attack  = 0.002f;
        pm.patch.amp_env.sustain = 1.0f;
        pm.patch.amp_env.release = 0.16f;
        pm.patch.filter.cutoff   = 0.92f;
        pm.patch.filter.res      = 0.10f;
        pm.eq.delay_mix  = 0.0f;
        pm.eq.reverb_mix = 0.0f;
        pm.eq.tape_sat   = 0.22f;
    } else if (f_idx == 7) {
        pm.patch.layers[0].shape = WAVE_SUB; pm.patch.layers[0].octave = -1; pm.patch.layers[0].level = 0.95f;
        pm.patch.layers[1].shape = WAVE_TRI; pm.patch.layers[1].level = 0.25f;
        pm.patch.layers[2].level = 0.0f;
        pm.patch.filter.cutoff = 0.35f; pm.patch.filter.drive = 0.30f;
        pm.eq.delay_mix  = 0.0f;
        pm.eq.reverb_mix = 0.0f;
    } else if (f_idx == 8) {
        /* BLINDING LEAD: Richly textured 80s Jupiter-8 / Juno-106 PWM-chorused Saw+Pulse brass lead! */
        pm.patch.layers[0].shape = WAVE_SAW;    pm.patch.layers[0].level = 0.90f; pm.patch.layers[0].octave = 0; pm.patch.layers[0].detune = -16.0f;
        pm.patch.layers[1].shape = WAVE_SQUARE; pm.patch.layers[1].level = 0.78f; pm.patch.layers[1].octave = 0; pm.patch.layers[1].detune = +16.0f; pm.patch.layers[1].pw_morph = 0.42f;
        pm.patch.layers[2].shape = WAVE_SAW;    pm.patch.layers[2].level = 0.40f; pm.patch.layers[2].octave = 1; pm.patch.layers[2].detune = +8.0f;
        pm.patch.drift = 0.56f;
        pm.patch.amp_env.attack  = 0.008f; pm.patch.amp_env.decay = 0.42f; pm.patch.amp_env.sustain = 0.84f; pm.patch.amp_env.release = 0.40f;
        pm.patch.mod_env.attack  = 0.008f; pm.patch.mod_env.decay = 0.22f; pm.patch.mod_env.sustain = 0.22f; pm.patch.mod_env.release = 0.28f;
        pm.patch.mod_env_target  = MOD_CUTOFF;
        pm.patch.mod_env_depth   = 0.44f;
        pm.patch.lfo.shape  = LFO_TRI; pm.patch.lfo.target = MOD_SHAPE; pm.patch.lfo.rate = 2.4f; pm.patch.lfo.depth = 0.54f;
        pm.patch.filter.mode     = FILT_LP; pm.patch.filter.cutoff = 0.46f; pm.patch.filter.res = 0.26f; pm.patch.filter.drive = 0.44f; pm.patch.filter.keytrack = 0.58f;
        pm.patch.master_gain     = 0.88f;
        pm.eq.eq_low_db  = 1.5f;  pm.eq.eq_mid_db = 2.2f; pm.eq.eq_high_db = 2.6f; pm.eq.eq_mid_hz = 1650.0f;
        pm.eq.tape_sat   = 0.48f;
        pm.eq.delay_mix  = 0.24f; pm.eq.delay_time = 0.175f; pm.eq.delay_fb = 0.34f; /* 1/8 note @ 171 BPM! */
        pm.eq.reverb_mix = 0.48f; pm.eq.reverb_size = 0.78f;
    } else if (f_idx == 9) {
        /* 80S SYNTH BASS: Gritty, chewy Moog/SH-101 octave-low Saw + PWM Pulse + Sub analog bass! */
        pm.patch.layers[0].shape = WAVE_SAW;    pm.patch.layers[0].level = 0.92f; pm.patch.layers[0].octave = -1; pm.patch.layers[0].detune = -11.0f;
        pm.patch.layers[1].shape = WAVE_SQUARE; pm.patch.layers[1].level = 0.84f; pm.patch.layers[1].octave = -1; pm.patch.layers[1].detune = +11.0f; pm.patch.layers[1].pw_morph = 0.38f;
        pm.patch.layers[2].shape = WAVE_SUB;    pm.patch.layers[2].level = 0.80f; pm.patch.layers[2].octave = -1; pm.patch.layers[2].detune = 0.0f;
        pm.patch.drift = 0.28f;
        pm.patch.amp_env.attack  = 0.003f; pm.patch.amp_env.decay = 0.20f; pm.patch.amp_env.sustain = 0.65f; pm.patch.amp_env.release = 0.12f;
        pm.patch.mod_env.attack  = 0.002f; pm.patch.mod_env.decay = 0.14f; pm.patch.mod_env.sustain = 0.06f; pm.patch.mod_env.release = 0.10f;
        pm.patch.mod_env_target  = MOD_CUTOFF;
        pm.patch.mod_env_depth   = 0.48f;
        pm.patch.lfo.shape = LFO_TRI; pm.patch.lfo.target = MOD_SHAPE; pm.patch.lfo.rate = 1.6f; pm.patch.lfo.depth = 0.28f;
        pm.patch.filter.mode     = FILT_LP; pm.patch.filter.cutoff = 0.24f; pm.patch.filter.res = 0.26f; pm.patch.filter.drive = 0.48f; pm.patch.filter.keytrack = 0.22f;
        pm.patch.master_gain     = 0.90f;
        pm.eq.eq_low_db  = 4.0f;  pm.eq.eq_mid_db = 1.5f; pm.eq.eq_high_db = -1.5f; pm.eq.eq_mid_hz = 900.0f;
        pm.eq.tape_sat   = 0.46f;
        pm.eq.delay_mix  = 0.0f;  pm.eq.reverb_mix = 0.0f;
    } else if (f_idx == 10) {
        /* 80S LINN KIT: Studio-grade LinnDrum/TR-707 kit with real Schroeder gated-reverb snare on D3! */
        pm.patch.amp_env.attack  = 0.002f; pm.patch.amp_env.decay = 0.40f; pm.patch.amp_env.sustain = 1.0f; pm.patch.amp_env.release = 0.35f;
        pm.patch.filter.mode     = FILT_LP; pm.patch.filter.cutoff = 0.96f; pm.patch.filter.res = 0.06f; pm.patch.filter.drive = 0.12f; pm.patch.filter.keytrack = 0.0f;
        pm.patch.master_gain     = 0.92f;
        for (int k = 0; k < NUM_KEYS; k++) pm.patch.sampler_p.slice_gain[k] = 1.0f;
        pm.patch.sampler_p.slice_gain[3]  = 0.68f; /* D#3 Clap layers smoothly behind gated snare */
        pm.patch.sampler_p.slice_gain[6]  = 0.72f; /* F#3 Closed Hat pocket balance for Endless chords */
        pm.patch.sampler_p.slice_gain[8]  = 0.80f; /* G#3 Accent Hat */
        pm.patch.sampler_p.slice_gain[10] = 0.78f; /* A#3 Open Hat */
        pm.eq.eq_low_db  = 2.5f;  pm.eq.eq_mid_db = 0.0f; pm.eq.eq_high_db = 1.5f; pm.eq.eq_mid_hz = 2000.0f;
        pm.eq.tape_sat   = 0.22f;
        pm.eq.delay_mix  = 0.0f;  pm.eq.reverb_mix = 0.0f;
    } else if (f_idx == 11) {
        /* WT FORMANT PAD: FORMANT + CHOIR (Contents) / FORMANT2 + V 3 AA 55 (Waldorf) / VOWEL FORM + CHOIR AA (fallback) */
        const bool has_c = WavetableBank::has_contents_bank();
        pm.patch.wt_p.table_a   = has_c ? 17u : 6u;
        pm.patch.wt_p.table_b   = has_c ? 10u : 11u;
        pm.patch.wt_p.pos_a     = 0.25f;
        pm.patch.wt_p.pos_b     = 0.42f;
        pm.patch.wt_p.blend     = 0.35f;
        pm.patch.wt_p.detune    = 0.52f;
        pm.patch.wt_p.sub_level = 0.24f;
        pm.patch.wt_p.warp      = 0.14f;
        pm.patch.amp_env.attack = 0.38f; pm.patch.amp_env.decay = 0.60f; pm.patch.amp_env.sustain = 0.85f; pm.patch.amp_env.release = 1.15f;
        pm.patch.mod_env.attack = 0.45f; pm.patch.mod_env.decay = 0.90f; pm.patch.mod_env.sustain = 0.40f; pm.patch.mod_env.release = 0.80f;
        pm.patch.mod_env_target = MOD_SHAPE; pm.patch.mod_env_depth = 0.38f;
        pm.patch.lfo.shape = LFO_SINE; pm.patch.lfo.target = MOD_SHAPE; pm.patch.lfo.rate = 0.42f; pm.patch.lfo.depth = 0.36f;
        pm.patch.filter.cutoff = 0.68f; pm.patch.filter.res = 0.18f; pm.patch.filter.drive = 0.12f;
        pm.eq.reverb_mix = 0.52f; pm.eq.reverb_size = 0.82f; pm.eq.delay_mix = 0.18f; pm.eq.tape_sat = 0.20f;
    } else if (f_idx == 12) {
        /* WT EP VINTAGE: EP VINTAGE + ELECTRIC PIANO (Contents) / EPNO2INHARM + PIANO SAX (Waldorf) */
        const bool has_c = WavetableBank::has_contents_bank();
        pm.patch.wt_p.table_a   = has_c ? 8u : 13u;
        pm.patch.wt_p.table_b   = has_c ? 7u : 9u;
        pm.patch.wt_p.pos_a     = 0.16f;
        pm.patch.wt_p.pos_b     = 0.28f;
        pm.patch.wt_p.blend     = 0.38f;
        pm.patch.wt_p.detune    = 0.22f;
        pm.patch.wt_p.sub_level = 0.14f;
        pm.patch.wt_p.warp      = 0.05f;
        pm.patch.amp_env.attack = 0.004f; pm.patch.amp_env.decay = 0.85f; pm.patch.amp_env.sustain = 0.24f; pm.patch.amp_env.release = 0.42f;
        pm.patch.mod_env.attack = 0.004f; pm.patch.mod_env.decay = 0.32f; pm.patch.mod_env.sustain = 0.05f; pm.patch.mod_env.release = 0.25f;
        pm.patch.mod_env_target = MOD_SHAPE; pm.patch.mod_env_depth = 0.42f;
        pm.patch.lfo.shape = LFO_SINE; pm.patch.lfo.target = MOD_PAN; pm.patch.lfo.rate = 3.2f; pm.patch.lfo.depth = 0.32f;
        pm.patch.filter.cutoff = 0.72f; pm.patch.filter.res = 0.12f; pm.patch.filter.drive = 0.18f;
        pm.eq.tape_sat = 0.36f; pm.eq.reverb_mix = 0.26f; pm.eq.delay_mix = 0.08f;
    } else if (f_idx == 13) {
        /* WT FM FOLD: FM+FOLD + FM+CRUSH (Contents) / CLIPPER + MW SYNC (Waldorf) */
        const bool has_c = WavetableBank::has_contents_bank();
        pm.patch.wt_p.table_a   = has_c ? 15u : 4u;
        pm.patch.wt_p.table_b   = has_c ? 14u : 7u;
        pm.patch.wt_p.pos_a     = 0.22f;
        pm.patch.wt_p.pos_b     = 0.45f;
        pm.patch.wt_p.blend     = 0.28f;
        pm.patch.wt_p.detune    = 0.34f;
        pm.patch.wt_p.sub_level = 0.46f;
        pm.patch.wt_p.warp      = 0.26f;
        pm.patch.amp_env.attack = 0.005f; pm.patch.amp_env.decay = 0.36f; pm.patch.amp_env.sustain = 0.62f; pm.patch.amp_env.release = 0.28f;
        pm.patch.mod_env.attack = 0.004f; pm.patch.mod_env.decay = 0.24f; pm.patch.mod_env.sustain = 0.12f; pm.patch.mod_env.release = 0.20f;
        pm.patch.mod_env_target = MOD_SHAPE; pm.patch.mod_env_depth = 0.68f;
        pm.patch.lfo.shape = LFO_TRI; pm.patch.lfo.target = MOD_CUTOFF; pm.patch.lfo.rate = 1.8f; pm.patch.lfo.depth = 0.14f;
        pm.patch.filter.cutoff = 0.58f; pm.patch.filter.res = 0.28f; pm.patch.filter.drive = 0.34f;
        pm.eq.tape_sat = 0.32f; pm.eq.delay_mix = 0.22f; pm.eq.delay_time = 0.26f; pm.eq.delay_fb = 0.35f; pm.eq.reverb_mix = 0.24f;
    }
}

static bool is_linn_kit_patch(const PatchSlotMeta& pm) {
    return pm.occupied && pm.is_factory && pm.engine == ENGINE_DRUM_SLICER &&
           pm.name[0] == '8' && pm.name[1] == '0' && pm.name[2] == 'S';
}

alignas(8) static uint8_t g_state_raw[sizeof(SystemStateFile)];

void GrooveboxApp::init(int16_t* tape_pool, uint32_t tape_pool_cap,
                        int16_t* sample_pool, uint32_t sample_pool_cap) {
    dsp::init_tables();
    WavetableBank::init_fallback();
    for (int e = 0; e < ENGINE_COUNT; e++) {
        if (e == ENGINE_WAVETABLE) engine_patches[e].init_wavetable_defaults();
        else                       engine_patches[e].init_default();
        engine_patches[e].engine = (EngineType)e;
        engine_eq[e] = EqFxParams{};
    }
    engine_eq[ENGINE_WAVETABLE].reverb_mix = 0.28f;
    engine_eq[ENGINE_WAVETABLE].delay_mix  = 0.14f;
    engine_eq[ENGINE_WAVETABLE].tape_sat   = 0.18f;
    engine_patches[ENGINE_STRING].amp_env.attack = 0.004f;
    engine_patches[ENGINE_STRING].amp_env.sustain = 0.92f;
    engine_patches[ENGINE_STRING].amp_env.release = 0.70f;
    engine_patches[ENGINE_SAMPLER].sampler_p.start01 = 0.0f;
    engine_patches[ENGINE_SAMPLER].sampler_p.end01   = 1.0f;
    engine_patches[ENGINE_DRUM_SLICER].amp_env.attack  = 0.002f;
    engine_patches[ENGINE_DRUM_SLICER].amp_env.sustain = 1.0f;
    engine_patches[ENGINE_DRUM_SLICER].amp_env.release = 0.12f;
    /* Keep Drum Slicer dry & punchy by default (no accidental delay/reverb wash!) */
    engine_eq[ENGINE_DRUM_SLICER].delay_mix  = 0.0f;
    engine_eq[ENGINE_DRUM_SLICER].reverb_mix = 0.0f;
    engine_eq[ENGINE_DRUM_SLICER].tape_sat   = 0.22f;

    active_engine = ENGINE_SYNTH;
    patch = engine_patches[active_engine];
    eq_fx = engine_eq[active_engine];

    sound.init(sample_pool, sample_pool_cap);
    fx_proc.init();
    tape.init(tape_pool, tape_pool_cap);
    seq.init();
    seq_midi_out_q_.clear();
    seq.set_midi_out_queue(&seq_midi_out_q_);
    note_q_.clear();
    memset(keys_held_, 0, sizeof(keys_held_));
    held_key_count_ = 0;
    memset(midi_held_, 0, sizeof(midi_held_));
    midi_held_count_ = 0;
    toast_msg[0] = '\0';
    toast_until_ms = 0;
    proj_status_str[0] = '\0';
    mem_status_str[0]  = '\0';

    active_view = VIEW_TAPE;
    active_popup = POPUP_NONE;
    octave = 0;
    selected_layer = 0;
    mod_tab = 0;
    eq_tab = 0;
    mem_tab = 0; /* 0 = PATCH, 1 = SMP, 2 = RAM */
    proj_mode = 0;
    proj_action_sel = 0;
    proj_list_sel = 0;
    project_dirty = false;
    patch_dirty = false;
    sample_dirty = false;
    active_song_idx = 0;
    active_patch_idx = 0;
    active_sample_idx = 0;
    has_live_sample = false;
    has_auto_workspace = false;
    clr_held_ = false;
    menu_held_ = false;
    fn_tap_armed = false;
    fn_last_tap_ms = 0u;
    last_hw_aux_gain_ = -1.0f;

    /* Initial Project Slots */
    for (int i = 0; i < MAX_SONGS; i++) {
        songs[i].name[0] = 'P'; songs[i].name[1] = 'R'; songs[i].name[2] = 'O'; songs[i].name[3] = 'J';
        songs[i].name[4] = '_'; songs[i].name[5] = '0';
        songs[i].name[6] = (char)('1' + i); songs[i].name[7] = '\0';
        songs[i].occupied = (i == 0);
        songs[i].bpm = 112.0f;
        songs[i].tracks_used_mask = 0x00u;
    }

    /* Populate Factory Patch Library (11 curated sounds + 3 free user slots!) */
    for (int i = 0; i < MAX_PATCHES; i++) {
        if (i < NUM_FACTORY_PATCHES) {
            populate_factory_patch(patches[i], i);
        } else {
            patches[i].occupied = false;
            patches[i].is_factory = false;
            patches[i].has_sample_wav = false;
            patches[i].name[0] = '\0';
            patches[i].engine = ENGINE_SYNTH;
            patches[i].patch.init_default();
            patches[i].eq = EqFxParams{};
        }
    }

    /* Populate Sample Library (Slot 0 = built-in demo drum kit, 1..7 = user SD WAV slots!) */
    for (int i = 0; i < MAX_SAMPLES; i++) {
        samples[i].occupied = (i == 0);
        samples[i].length_frames = (i == 0) ? sound.sample_buf().length : 0u;
        if (i == 0) copy_str(samples[i].name, 16, "DEMO KIT");
        else        samples[i].name[0] = '\0';
    }
}

void GrooveboxApp::sync_active_engine_rig() {
    engine_patches[active_engine] = patch;
    engine_eq[active_engine]      = eq_fx;
}

static bool write_sample_wav11(const char fn[11], const SampleBuffer& sb, uint32_t* out_samps);
static bool read_sample_wav11(const char fn[11], SampleBuffer& sb);

/* ==================== SD CARD FAT32 PERSISTENCE & WAV EXPORT ==================== */

void GrooveboxApp::restore_active_sample_audio(bool want_live_smp) {
    /* Priority 1: Live unsaved recorded sample (ELZLIVE.WAV) */
    if (want_live_smp && read_sample_wav11("ELZLIVE WAV", sound.sample_buf())) {
        has_live_sample = true;
        return;
    }
    has_live_sample = false;

    /* Priority 2: Explicitly loaded named user sample slot (ELZSMPxx.WAV) */
    if (active_sample_idx > 0 && active_sample_idx < MAX_SAMPLES && samples[active_sample_idx].occupied) {
        if (load_sample_slot(active_sample_idx)) return;
    }

    /* Priority 3: Sample audio bundled with the active saved SMP/DRM patch (ELZPS_xx.WAV) */
    if (active_patch_idx >= 0 && active_patch_idx < MAX_PATCHES &&
        patches[active_patch_idx].occupied && patches[active_patch_idx].has_sample_wav) {
        char fn[11];
        make_slot_name11(fn, "ELZPS_", active_patch_idx, "WAV");
        if (read_sample_wav11(fn, sound.sample_buf())) {
            sample_dirty = false;
            return;
        }
    }

    /* Fallback: built-in factory kit matching active patch (80S LINN KIT vs DEMO/BOOMBAP KIT) */
    if (active_patch_idx >= 0 && active_patch_idx < MAX_PATCHES &&
        is_linn_kit_patch(patches[active_patch_idx])) {
        sound.sample_buf().generate_80s_linn_kit();
    } else {
        sound.sample_buf().generate_demo_drum_loop();
    }
}

bool GrooveboxApp::save_project_file11(const char fn[11]) {
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) return false;

    sync_active_engine_rig();

    uint32_t max_audio_samps = (SD_XFER_CAP - (uint32_t)sizeof(ProjectFileHeader)) / 2u;

    ProjectFileHeader* hdr = (ProjectFileHeader*)g_sd_xfer_buf;
    memset((void*)hdr, 0, sizeof(ProjectFileHeader));
    hdr->v2.v1.magic         = PROJECT_MAGIC;
    hdr->v2.v1.version       = 3u;
    hdr->v2.v1.bpm           = tape.bpm;
    hdr->v2.v1.active_engine = active_engine;
    hdr->v2.v1.seq_length    = (uint8_t)seq.length;
    hdr->v2.v1.seq_div       = seq.step_div;
    hdr->v2.v1.seq_swing     = seq.swing;
    hdr->v2.v1.seq_gate      = seq.gate;
    hdr->v2.v1.seq_root      = seq.root_note;
    memcpy(hdr->v2.v1.seq_steps,      seq.steps,      sizeof(hdr->v2.v1.seq_steps));
    memcpy(hdr->v2.v1.engine_patches, engine_patches, sizeof(hdr->v2.v1.engine_patches));
    memcpy(hdr->v2.v1.engine_eq,      engine_eq,      sizeof(hdr->v2.v1.engine_eq));
    memcpy(hdr->v2.v1.clips,          tape.clips,     sizeof(hdr->v2.v1.clips));
    memcpy(hdr->v2.v1.fx_clips,       tape.fx_clips,  sizeof(hdr->v2.v1.fx_clips));
    memcpy(hdr->v2.v1.track_vol,      tape.track_vol, sizeof(hdr->v2.v1.track_vol));

    /* Compact & deduplicate ONLY active clips' PCM audio so deleted takes take 0 bytes
     * and copied/split clips share audio cleanly (faster SD writes + zero truncation!). */
    struct CompSpan { uint32_t orig_off; uint32_t orig_len; uint32_t new_off; };
    CompSpan spans[TAPE_MAX_CLIPS];
    int n_spans = 0;
    uint32_t audio_samps = 0u;
    int16_t* dst_pcm = (int16_t*)(g_sd_xfer_buf + sizeof(ProjectFileHeader));
    const int16_t* src_pool = tape.pool_data();
    const uint32_t src_cap  = tape.pool_cap();

    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        TapeClip& dc = hdr->v2.v1.clips[i];
        if (!dc.active || dc.pool_len == 0u || !src_pool || dc.pool_offset >= src_cap) {
            if (!dc.active) { dc.pool_offset = 0u; dc.pool_len = 0u; }
            continue;
        }
        uint32_t clen = dc.pool_len;
        if (dc.pool_offset + clen > src_cap) clen = src_cap - dc.pool_offset;
        int reused = -1;
        for (int s = 0; s < n_spans; s++) {
            if (dc.pool_offset >= spans[s].orig_off &&
                dc.pool_offset + clen <= spans[s].orig_off + spans[s].orig_len) {
                reused = s;
                break;
            }
        }
        if (reused >= 0) {
            dc.pool_offset = spans[reused].new_off + (dc.pool_offset - spans[reused].orig_off);
            dc.pool_len    = clen;
        } else if (audio_samps + clen <= max_audio_samps) {
            memcpy(dst_pcm + audio_samps, src_pool + dc.pool_offset, clen * 2u);
            spans[n_spans++] = CompSpan{dc.pool_offset, clen, audio_samps};
            dc.pool_offset = audio_samps;
            dc.pool_len    = clen;
            audio_samps   += clen;
        } else {
            dc.active = false;
            dc.pool_offset = 0u;
            dc.pool_len = 0u;
        }
    }
    hdr->v2.v1.audio_samples = audio_samps;

    /* v2 complete Tape/Sequencer/Instrument session state */
    hdr->v2.active_patch_idx  = (active_patch_idx >= 0 && active_patch_idx < MAX_PATCHES) ? (uint8_t)active_patch_idx : 0xFFu;
    hdr->v2.active_sample_idx = (active_sample_idx >= 0 && active_sample_idx < MAX_SAMPLES) ? (uint8_t)active_sample_idx : 0u;
    hdr->v2.octave            = octave;
    hdr->v2.track_sel_mask    = tape.track_sel_mask;
    hdr->v2.track_mute_mask   = tape.track_mute_mask;
    uint8_t lm                = (uint8_t)tape.loop_mode;
    if (lm == 0u && tape.loop_enabled) lm = (uint8_t)LOOP_ALL;
    hdr->v2.loop_enabled      = lm;
    hdr->v2.snap_mode         = (uint8_t)tape.snap_mode;
    hdr->v2.last_fx_type      = (uint8_t)tape.last_fx_type;
    hdr->v2.seq_step_rec      = seq.step_rec ? 1u : 0u;
    hdr->v2.seq_transpose     = (int8_t)dsp::clampi(seq.transpose, -24, 24);
    hdr->v2.tape_speed        = tape.tape_speed;
    hdr->v2.playhead_frame    = tape.playhead_frame();
    hdr->v2.loop_in           = tape.loop_in;
    hdr->v2.loop_out          = tape.loop_out;

    /* v3 Wavetable Engine rig */
    hdr->wt_engine_patch      = engine_patches[ENGINE_WAVETABLE];
    hdr->wt_engine_eq         = engine_eq[ENGINE_WAVETABLE];

    uint32_t total_bytes = (uint32_t)sizeof(ProjectFileHeader) + audio_samps * 2u;
    hdr->v2.v1.crc32 = 0u;
    hdr->v2.v1.crc32 = simple_crc32(g_sd_xfer_buf, total_bytes);

    return (elz_sd_write_file(fn, g_sd_xfer_buf, total_bytes) == 0);
}

bool GrooveboxApp::load_project_file11(const char fn[11], bool restore_synth) {
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) return false;

    uint32_t rd = 0u;
    if (elz_sd_read_file(fn, g_sd_xfer_buf, SD_XFER_CAP, &rd) != 0 || rd < sizeof(ProjectFileHeaderV1)) {
        return false;
    }

    ProjectFileHeaderV1* h1 = (ProjectFileHeaderV1*)g_sd_xfer_buf;
    if (h1->magic != PROJECT_MAGIC) return false;
    uint32_t saved_crc = h1->crc32;
    h1->crc32 = 0u;
    if (simple_crc32(g_sd_xfer_buf, rd) != saved_crc) return false;

    const bool is_v3 = (h1->version >= 3u && rd >= sizeof(ProjectFileHeader));
    const bool is_v2 = (h1->version >= 2u && rd >= sizeof(ProjectFileHeaderV2));
    const uint32_t hdr_size = is_v3 ? (uint32_t)sizeof(ProjectFileHeader)
                            : (is_v2 ? (uint32_t)sizeof(ProjectFileHeaderV2)
                                     : (uint32_t)sizeof(ProjectFileHeaderV1));
    const ProjectFileHeaderV2* h2 = is_v2 ? (const ProjectFileHeaderV2*)g_sd_xfer_buf : nullptr;
    const ProjectFileHeader*   h3 = is_v3 ? (const ProjectFileHeader*)g_sd_xfer_buf : nullptr;

    /* Always restore Tape & Sequencer from project file */
    seq.length    = dsp::clampi((int)h1->seq_length, 0, ENDLESS_MAX_STEPS);
    seq.step_div  = h1->seq_div & 3u;
    seq.swing     = h1->seq_swing;
    seq.gate      = h1->seq_gate;
    seq.root_note = h1->seq_root;
    memcpy(seq.steps,      h1->seq_steps, sizeof(seq.steps));
    memcpy(tape.clips,     h1->clips,     sizeof(tape.clips));
    memcpy(tape.fx_clips,  h1->fx_clips,  sizeof(tape.fx_clips));
    memcpy(tape.track_vol, h1->track_vol, sizeof(tape.track_vol));
    /* Migrate untouched legacy 85% default track volumes to unity 100% parity with live playing */
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (fabsf(tape.track_vol[t] - 0.85f) < 0.005f) tape.track_vol[t] = 1.0f;
    }

    uint32_t samps = h1->audio_samples;
    if (samps > tape.pool_cap()) samps = tape.pool_cap();
    if (hdr_size + samps * 2u > rd) samps = (rd - hdr_size) / 2u;
    if (samps > 0u && tape.pool_data()) {
        memcpy(tape.pool_data(), g_sd_xfer_buf + hdr_size, samps * 2u);
    }
    tape.set_pool_used(samps);

    if (is_v2) {
        tape.track_sel_mask  = (h2->track_sel_mask & 0x0Fu) ? (h2->track_sel_mask & 0x0Fu) : 0x01u;
        tape.track_mute_mask = h2->track_mute_mask & 0x0Fu;
        tape.tape_speed      = dsp::clampf(h2->tape_speed, -4.0f, 4.0f);
        tape.set_loop_mode((h2->loop_enabled < (uint8_t)LOOP_COUNT) ? (TapeLoopMode)h2->loop_enabled : LOOP_ALL);
        tape.loop_in         = h2->loop_in;
        tape.loop_out        = h2->loop_out;
        tape.snap_mode       = (h2->snap_mode < SNAP_COUNT) ? (TapeSnapMode)h2->snap_mode : SNAP_BEAT;
        tape.snap_enabled    = (tape.snap_mode != SNAP_OFF);
        tape.last_fx_type    = (h2->last_fx_type < TFX_COUNT) ? (TapeFxType)h2->last_fx_type : TFX_GRAIN;
        tape.set_playhead_frame(h2->playhead_frame);
        seq.step_rec         = (h2->seq_step_rec != 0u);
        seq.transpose        = dsp::clampi((int)h2->seq_transpose, -24, 24);
    } else {
        tape.reset_playhead();
    }

    /* Restore Synth / Patch / EQ / BPM / Octave ONLY on explicit project switch (NOT on boot where ELZSTAT.BIN is authoritative!) */
    if (restore_synth) {
        tape.bpm      = dsp::clampf(h1->bpm, 40.0f, 240.0f);
        active_engine = (h1->active_engine < ENGINE_COUNT) ? h1->active_engine : ENGINE_SYNTH;
        memcpy(engine_patches, h1->engine_patches, sizeof(h1->engine_patches));
        memcpy(engine_eq,      h1->engine_eq,      sizeof(h1->engine_eq));
        if (is_v3) {
            engine_patches[ENGINE_WAVETABLE] = h3->wt_engine_patch;
            engine_patches[ENGINE_WAVETABLE].engine = ENGINE_WAVETABLE;
            engine_eq[ENGINE_WAVETABLE]      = h3->wt_engine_eq;
        } else {
            engine_patches[ENGINE_WAVETABLE].init_wavetable_defaults();
            if (WavetableBank::has_contents_bank()) {
                engine_patches[ENGINE_WAVETABLE].wt_p.table_a = 0u;
                engine_patches[ENGINE_WAVETABLE].wt_p.table_b = 17u;
            }
            engine_eq[ENGINE_WAVETABLE] = EqFxParams{};
            engine_eq[ENGINE_WAVETABLE].reverb_mix = 0.28f;
            engine_eq[ENGINE_WAVETABLE].delay_mix  = 0.14f;
        }
        {
            const uint8_t max_wt = (uint8_t)WavetableBank::num_tables();
            if (engine_patches[ENGINE_WAVETABLE].wt_p.table_a >= max_wt) engine_patches[ENGINE_WAVETABLE].wt_p.table_a = 0u;
            if (engine_patches[ENGINE_WAVETABLE].wt_p.table_b >= max_wt) engine_patches[ENGINE_WAVETABLE].wt_p.table_b = 0u;
        }
        patch        = engine_patches[active_engine];
        patch.engine = active_engine;
        eq_fx        = engine_eq[active_engine];
        if (is_v2) {
            if (h2->active_patch_idx < (uint8_t)MAX_PATCHES && patches[h2->active_patch_idx].occupied) {
                active_patch_idx = (int)h2->active_patch_idx;
            } else if (h2->active_patch_idx == 0xFFu) {
                active_patch_idx = -1;
            }
            if (h2->active_sample_idx < (uint8_t)MAX_SAMPLES && samples[h2->active_sample_idx].occupied) {
                active_sample_idx = (int)h2->active_sample_idx;
            } else {
                active_sample_idx = 0;
            }
            octave = (int8_t)dsp::clampi((int)h2->octave, -2, 2);
        }
        restore_active_sample_audio(false);
    }
    return true;
}

static void align_wt_indices_for_loaded_bank(InstrumentPatch engine_patches[ENGINE_COUNT],
                                             InstrumentPatch& active_patch,
                                             EngineType active_engine,
                                             PatchSlotMeta patches[GrooveboxApp::MAX_PATCHES]) {
    const bool has_c = WavetableBank::has_contents_bank();
    const uint8_t nwt = (uint8_t)WavetableBank::num_tables();

    if (has_c) {
        /* Upgrade untouched 16-table initial defaults to authentic Sonicware Contents.bin tables
         * (starting directly on `01 TRI-PHASE` + `18 FORMANT`!) */
        auto& wtp = engine_patches[ENGINE_WAVETABLE].wt_p;
        if (wtp.table_a == 6u && wtp.table_b == 11u && fabsf(wtp.pos_a - 0.28f) < 0.005f) {
            wtp.table_a = 0u;   /* 01 TRI-PHASE */
            wtp.table_b = 17u;  /* 18 FORMANT */
        }
        for (int k = 0; k < GrooveboxApp::MAX_PATCHES; k++) {
            auto& pm = patches[k];
            if (!pm.occupied || !pm.is_factory || pm.engine != ENGINE_WAVETABLE) continue;
            if (strcmp(pm.name, "WT FORMANT PAD") == 0 && pm.patch.wt_p.table_a == 6u && pm.patch.wt_p.table_b == 11u) {
                pm.patch.wt_p.table_a = 17u; pm.patch.wt_p.table_b = 10u; /* FORMANT / CHOIR */
            } else if (strcmp(pm.name, "WT EP VINTAGE") == 0 && pm.patch.wt_p.table_a == 13u && pm.patch.wt_p.table_b == 9u) {
                pm.patch.wt_p.table_a = 8u;  pm.patch.wt_p.table_b = 7u;  /* EP VINTAGE / ELECTRIC PIANO */
            } else if (strcmp(pm.name, "WT FM FOLD") == 0 && pm.patch.wt_p.table_a == 4u && pm.patch.wt_p.table_b == 7u) {
                pm.patch.wt_p.table_a = 15u; pm.patch.wt_p.table_b = 14u; /* FM+FOLD / FM+CRUSH */
            }
        }
    }

    /* Always clamp all wavetable indices safely to [0 .. num_tables()-1] */
    if (engine_patches[ENGINE_WAVETABLE].wt_p.table_a >= nwt) engine_patches[ENGINE_WAVETABLE].wt_p.table_a = 0u;
    if (engine_patches[ENGINE_WAVETABLE].wt_p.table_b >= nwt) engine_patches[ENGINE_WAVETABLE].wt_p.table_b = 0u;
    for (int k = 0; k < GrooveboxApp::MAX_PATCHES; k++) {
        if (patches[k].occupied && patches[k].engine == ENGINE_WAVETABLE) {
            if (patches[k].patch.wt_p.table_a >= nwt) patches[k].patch.wt_p.table_a = 0u;
            if (patches[k].patch.wt_p.table_b >= nwt) patches[k].patch.wt_p.table_b = 0u;
        }
    }
    if (active_engine == ENGINE_WAVETABLE) {
        active_patch = engine_patches[ENGINE_WAVETABLE];
        active_patch.engine = ENGINE_WAVETABLE;
    }
}

bool GrooveboxApp::mount_and_load_sd(elz_wt_progress_cb_t progress_cb) {
    sd_ready = (elz_sd_mount() == 0);
    elz_hw_set_aux_gain(settings.aux_in_gain);
    last_hw_aux_gain_ = settings.aux_in_gain;
    if (!sd_ready) return false;

    /* Auto-load authentic manufacturer wavetables from the user's own SD card files (0 bytes embedded!):
     *   1) `ELZ_1 play Contents.bin` -> 24 Sonicware HD tables (`01 TRI-PHASE` .. `24 RANDOM`),
     *      cached in `ELZWT24.BIN` on SD after first boot so subsequent startups stay <0.5 s.
     *   2) `STOCK.BIN` (manufacturer `ELZ_1 play.bin`) -> 16 Waldorf PPG/Microwave tables (`RESONT 2` .. `ANOTHERWT`).
     *   3) Neither present -> cleanly stays on our 16 mathematically synthesized fallback wavetables! */
    {
        WavetableBank::begin_oem_load();

        uint32_t contents_sz = 0u;
        if (elz_sd_find_contents_wt24(&contents_sz) == 0) {
            WtCache24Blob* blob = reinterpret_cast<WtCache24Blob*>(g_sd_xfer_buf);
            bool cache_ok = false;
            uint32_t crd = 0u;
            if (elz_sd_read_file("ELZWT24 BIN", g_sd_xfer_buf, sizeof(WtCache24Blob), &crd) == 0 &&
                crd == sizeof(WtCache24Blob) &&
                blob->magic == WT_CACHE24_MAGIC &&
                blob->src_file_size == contents_sz &&
                blob->count == (uint32_t)WT_CONTENTS_TABLES) {
                uint32_t saved_crc = blob->crc32;
                blob->crc32 = 0u;
                if (simple_crc32(blob, sizeof(WtCache24Blob)) == saved_crc) {
                    cache_ok = true;
                }
            }
            if (!cache_ok) {
                memset(blob, 0, sizeof(WtCache24Blob));
                if (elz_sd_stream_contents_wt24(blob->names, blob->pcm, progress_cb) == 0) {
                    blob->magic         = WT_CACHE24_MAGIC;
                    blob->crc32         = 0u;
                    blob->src_file_size = contents_sz;
                    blob->count         = (uint32_t)WT_CONTENTS_TABLES;
                    blob->crc32         = simple_crc32(blob, sizeof(WtCache24Blob));
                    (void)elz_sd_write_file("ELZWT24 BIN", blob, sizeof(WtCache24Blob));
                    cache_ok = true;
                }
            }
            if (cache_ok) {
                (void)WavetableBank::append_contents_tables(blob->names, blob->pcm);
            }
        }

        uint32_t pwdd_sz = 0u;
        if (elz_sd_load_stock_wt_pwdd(g_sd_xfer_buf, SD_XFER_CAP, &pwdd_sz) == 0) {
            (void)WavetableBank::append_from_pwdd_wtls(g_sd_xfer_buf, pwdd_sz);
        }

        WavetableBank::finish_oem_load();

        /* 3) User Xfer Serum / WaveEdit `.wav` wavetables from `/WaveTableData/` (+ `/WAVETABLES/`, `/WT/`),
         *    cached locally in `ELZWTU.BIN` keyed by directory signature hash so boots stay instant! */
        {
            static elz_sd_wt_entry_t s_user_wt_list[WT_MAX_USER_TABLES];
            int user_n = 0;
            uint32_t user_sig = 0u;
            int max_u = WT_MAX_TABLES - WavetableBank::num_tables();
            if (max_u > WT_MAX_USER_TABLES) max_u = WT_MAX_USER_TABLES;

            if (max_u > 0 &&
                elz_sd_list_user_wt_wavs(s_user_wt_list, max_u, &user_n, &user_sig) == 0 &&
                user_n > 0) {
                WtCacheUserBlob* ublob = reinterpret_cast<WtCacheUserBlob*>(g_sd_xfer_buf);
                const uint32_t hdr_bytes = (uint32_t)((const uint8_t*)ublob->pcm - (const uint8_t*)ublob);
                const uint32_t tbl_bytes = (uint32_t)(WT_NUM_FRAMES * WT_FRAME_LEN) * (uint32_t)sizeof(int16_t);
                int decoded = 0;
                uint32_t urd = 0u;

                if (elz_sd_read_file("ELZWTU  BIN", g_sd_xfer_buf, sizeof(WtCacheUserBlob), &urd) == 0 &&
                    urd > hdr_bytes &&
                    ublob->magic == WT_CACHEU_MAGIC &&
                    ublob->dir_sig_hash == user_sig &&
                    ublob->count >= 1u &&
                    ublob->count <= (uint32_t)max_u) {
                    uint32_t exp_bytes = hdr_bytes + ublob->count * tbl_bytes;
                    if (urd == exp_bytes) {
                        uint32_t saved_crc = ublob->crc32;
                        ublob->crc32 = 0u;
                        if (simple_crc32(ublob, exp_bytes) == saved_crc) {
                            decoded = (int)ublob->count;
                        }
                    }
                }

                if (decoded == 0) {
                    memset(ublob, 0, sizeof(WtCacheUserBlob));
                    uint8_t* wav_buf = g_sd_xfer_buf + WT_USER_WAV_SCRATCH_OFF;
                    const uint32_t wav_cap = SD_XFER_CAP - WT_USER_WAV_SCRATCH_OFF;
                    if (progress_cb) progress_cb(0, user_n);
                    for (int i = 0; i < user_n && decoded < max_u; i++) {
                        uint32_t wsz = 0u;
                        if (elz_sd_read_user_wt_wav(&s_user_wt_list[i], wav_buf, wav_cap, &wsz) == 0 &&
                            WavetableBank::decode_serum_wav(wav_buf, wsz,
                                                            ublob->pcm + (size_t)decoded * (size_t)(WT_NUM_FRAMES * WT_FRAME_LEN))) {
                            copy_str(ublob->names[decoded], 16, s_user_wt_list[i].name);
                            decoded++;
                        }
                        if (progress_cb) progress_cb(i + 1, user_n);
                    }
                    if (decoded > 0) {
                        uint32_t used_bytes = hdr_bytes + (uint32_t)decoded * tbl_bytes;
                        ublob->magic        = WT_CACHEU_MAGIC;
                        ublob->crc32        = 0u;
                        ublob->dir_sig_hash = user_sig;
                        ublob->count        = (uint32_t)decoded;
                        ublob->crc32        = simple_crc32(ublob, used_bytes);
                        (void)elz_sd_write_file("ELZWTU  BIN", ublob, used_bytes);
                    }
                }

                if (decoded > 0) {
                    (void)WavetableBank::append_user_tables(decoded, ublob->names, ublob->pcm);
                }
            }
        }

        align_wt_indices_for_loaded_bank(engine_patches, patch, active_engine, patches);
    }

    SystemStateFile& g_state_blob = *reinterpret_cast<SystemStateFile*>(g_state_raw);
    uint32_t rd = 0u;
    if (elz_sd_read_file("ELZSTAT BIN", g_state_raw, sizeof(SystemStateFile), &rd) == 0 &&
        (rd == sizeof(SystemStateFile) || rd == sizeof(SystemStateFileV2) || rd == sizeof(SystemStateFileV1)) &&
        g_state_blob.v2.v1.magic == STATE_MAGIC) {
        uint32_t saved_crc = g_state_blob.v2.v1.crc32;
        g_state_blob.v2.v1.crc32 = 0u;
        if (simple_crc32(&g_state_blob, rd) == saved_crc) {
            const bool is_v3 = (g_state_blob.v2.v1.version >= 3u && rd == sizeof(SystemStateFile));
            const bool is_v2 = (g_state_blob.v2.v1.version >= 2u && rd >= sizeof(SystemStateFileV2));

            /* 1. Restore authoritative live Synth, Patch, EQ, Libraries, BPM & Settings from ELZSTAT.BIN */
            active_engine     = (g_state_blob.v2.v1.active_engine < ENGINE_COUNT) ? g_state_blob.v2.v1.active_engine : ENGINE_SYNTH;
            tape.bpm          = dsp::clampf(g_state_blob.v2.v1.bpm, 40.0f, 240.0f);
            metro             = g_state_blob.v2.v1.metro;
            settings          = g_state_blob.v2.v1.settings;
            memcpy(engine_patches, g_state_blob.v2.v1.engine_patches, sizeof(g_state_blob.v2.v1.engine_patches));
            memcpy(engine_eq,      g_state_blob.v2.v1.engine_eq,      sizeof(g_state_blob.v2.v1.engine_eq));
            if (is_v3) {
                engine_patches[ENGINE_WAVETABLE] = g_state_blob.wt_engine_patch;
                engine_patches[ENGINE_WAVETABLE].engine = ENGINE_WAVETABLE;
                engine_eq[ENGINE_WAVETABLE]      = g_state_blob.wt_engine_eq;
            } else {
                engine_patches[ENGINE_WAVETABLE].init_wavetable_defaults();
                engine_eq[ENGINE_WAVETABLE] = EqFxParams{};
                engine_eq[ENGINE_WAVETABLE].reverb_mix = 0.28f;
                engine_eq[ENGINE_WAVETABLE].delay_mix  = 0.14f;
                engine_eq[ENGINE_WAVETABLE].tape_sat   = 0.18f;
            }
            memcpy(songs,          g_state_blob.v2.v1.songs,          sizeof(songs));
            memcpy(patches,        g_state_blob.v2.v1.patches,        sizeof(g_state_blob.v2.v1.patches));
            if (is_v3) {
                memcpy(patches + LEGACY_MAX_PATCHES, g_state_blob.extra_patches, sizeof(g_state_blob.extra_patches));
            } else {
                for (int k = LEGACY_MAX_PATCHES; k < MAX_PATCHES; k++) {
                    patches[k].occupied = false;
                    patches[k].is_factory = false;
                    patches[k].has_sample_wav = false;
                    patches[k].name[0] = '\0';
                    patches[k].engine = ENGINE_SYNTH;
                    patches[k].patch.init_default();
                    patches[k].eq = EqFxParams{};
                }
            }
            memcpy(samples,        g_state_blob.v2.v1.samples,        sizeof(samples));

            /* Migrate untouched legacy AUX IN defaults (+35 dB mic boost & monitor OFF -> clean 0 dB stereo Line-In thru!) */
            if (fabsf(settings.aux_in_gain - 0.65f) < 0.005f && !settings.aux_monitor) {
                settings.aux_in_gain = 0.0f;
                settings.aux_monitor = true;
            }

            /* Migrate legacy factory BOOMBAP KIT / DRM defaults that accidentally baked 18% delay + 22% reverb */
            if (patches[6].occupied && patches[6].is_factory && patches[6].engine == ENGINE_DRUM_SLICER &&
                fabsf(patches[6].eq.delay_mix - 0.18f) < 0.005f &&
                fabsf(patches[6].eq.reverb_mix - 0.22f) < 0.005f) {
                patches[6].eq.delay_mix  = 0.0f;
                patches[6].eq.reverb_mix = 0.0f;
                patches[6].eq.tape_sat   = 0.22f;
                patches[6].patch.amp_env.attack  = 0.002f;
                patches[6].patch.amp_env.sustain = 1.0f;
                patches[6].patch.amp_env.release = 0.12f;
            }
            if (fabsf(engine_eq[ENGINE_DRUM_SLICER].delay_mix - 0.18f) < 0.005f &&
                fabsf(engine_eq[ENGINE_DRUM_SLICER].reverb_mix - 0.22f) < 0.005f) {
                engine_eq[ENGINE_DRUM_SLICER].delay_mix  = 0.0f;
                engine_eq[ENGINE_DRUM_SLICER].reverb_mix = 0.0f;
                engine_eq[ENGINE_DRUM_SLICER].tape_sat   = 0.22f;
            }

            /* Auto-populate newly added factory presets (80s + Stock Wavetable Slots 8..13) into
             * unoccupied slots on existing SD cards without ever overwriting user-saved patches! */
            for (int f = 8; f < NUM_FACTORY_PATCHES; f++) {
                const char* fname = factory_patch_name(f);
                bool exists = false;
                for (int k = 0; k < MAX_PATCHES; k++) {
                    if (patches[k].occupied && strcmp(patches[k].name, fname) == 0) { exists = true; break; }
                }
                if (!exists) {
                    int dst = !patches[f].occupied ? f : -1;
                    if (dst < 0) {
                        for (int k = 8; k < MAX_PATCHES; k++) if (!patches[k].occupied) { dst = k; break; }
                    }
                    if (dst >= 0) populate_factory_patch(patches[dst], f);
                }
            }

            active_patch_idx  = (g_state_blob.v2.v1.active_patch_idx < (uint8_t)MAX_PATCHES &&
                                 patches[g_state_blob.v2.v1.active_patch_idx].occupied)
                                ? (int)g_state_blob.v2.v1.active_patch_idx : -1;
            active_sample_idx = (g_state_blob.v2.v1.active_sample_idx < (uint8_t)MAX_SAMPLES &&
                                 samples[g_state_blob.v2.v1.active_sample_idx].occupied)
                                ? (int)g_state_blob.v2.v1.active_sample_idx : 0;

            patch        = engine_patches[active_engine];
            patch.engine = active_engine;
            eq_fx        = engine_eq[active_engine];
            align_wt_indices_for_loaded_bank(engine_patches, patch, active_engine, patches);
            elz_hw_set_aux_gain(settings.aux_in_gain);
            last_hw_aux_gain_ = settings.aux_in_gain;

            /* Capture flags & v2 session UI/state BEFORE loading project/sample files */
            const bool want_live_smp      = (g_state_blob.v2.v1.has_live_sample_wav != 0u);
            const bool want_auto_ws       = is_v2 && (g_state_blob.v2.has_auto_workspace != 0u);
            const bool saved_patch_dirty  = is_v2 && (g_state_blob.v2.patch_dirty != 0u);
            const bool saved_sample_dirty = is_v2 && (g_state_blob.v2.sample_dirty != 0u);
            if (is_v2) {
                octave         = (int8_t)dsp::clampi((int)g_state_blob.v2.octave, -2, 2);
                active_view    = (g_state_blob.v2.active_view < VIEW_COUNT) ? (ViewId)g_state_blob.v2.active_view : VIEW_TAPE;
                selected_layer = (uint8_t)(g_state_blob.v2.selected_layer % SYNTH_NUM_LAYERS);
                mod_tab        = (uint8_t)(g_state_blob.v2.mod_tab % 3u);
                eq_tab         = (uint8_t)(g_state_blob.v2.eq_tab % 3u);
                mem_tab        = (uint8_t)(g_state_blob.v2.mem_tab % 3u);
                sample_src     = (uint8_t)(g_state_blob.v2.sample_src & 1u);
            }

            /* 2. Restore active project's Tape & Sequencer WITHOUT clobbering ELZSTAT.BIN's live Patch/EQ/BPM! */
            int loaded_song = (g_state_blob.v2.v1.active_song_idx < (uint8_t)MAX_SONGS &&
                               songs[g_state_blob.v2.v1.active_song_idx].occupied)
                              ? (int)g_state_blob.v2.v1.active_song_idx : -1;
            if (loaded_song < 0) {
                for (int i = 0; i < MAX_SONGS; i++) {
                    if (songs[i].occupied) { loaded_song = i; break; }
                }
            }
            active_song_idx = loaded_song;
            has_auto_workspace = false;
            if (active_song_idx >= 0) {
                (void)load_project(active_song_idx, /*persist_state=*/false, /*restore_synth=*/false);
            } else if (want_auto_ws && load_project_file11("ELZAUTO BIN", /*restore_synth=*/false)) {
                has_auto_workspace = true;
            } else {
                tape.clear_all_tracks();
                tape.reset_playhead();
                seq.clear_sequence();
            }

            /* 3. Restore active sample audio (live recording -> named sample slot -> saved patch sample -> factory kit) */
            restore_active_sample_audio(want_live_smp);

            patch_dirty   = saved_patch_dirty;
            sample_dirty  = saved_sample_dirty;
            project_dirty = false;
            proj_mode     = (active_song_idx >= 0) ? 0u : 1u;
            return true;
        }
    }
    return false;
}

bool GrooveboxApp::save_system_state() {
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) return false;
    sync_active_engine_rig();

    SystemStateFile& g_state_blob = *reinterpret_cast<SystemStateFile*>(g_state_raw);
    memset(g_state_raw, 0, sizeof(SystemStateFile));
    g_state_blob.v2.v1.magic             = STATE_MAGIC;
    g_state_blob.v2.v1.version           = 3u;
    g_state_blob.v2.v1.active_engine     = active_engine;
    g_state_blob.v2.v1.active_song_idx   = (active_song_idx >= 0 && active_song_idx < MAX_SONGS)
                                         ? (uint8_t)active_song_idx : 0xFFu;
    g_state_blob.v2.v1.active_patch_idx  = (active_patch_idx >= 0 && active_patch_idx < MAX_PATCHES)
                                         ? (uint8_t)active_patch_idx : 0xFFu;
    g_state_blob.v2.v1.active_sample_idx = (active_sample_idx >= 0 && active_sample_idx < MAX_SAMPLES)
                                         ? (uint8_t)active_sample_idx : 0u;
    /* Auto-save live recorded sample audio (ELZLIVE.WAV) whenever user recorded/modified a sample! */
    bool live_saved = false;
    if ((sample_dirty || has_live_sample) && sound.sample_buf().length > 64u) {
        if (write_sample_wav11("ELZLIVE WAV", sound.sample_buf(), nullptr)) {
            live_saved = true;
            has_live_sample = true;
        }
    }
    g_state_blob.v2.v1.has_live_sample_wav = live_saved ? 1u : 0u;
    g_state_blob.v2.v1.bpm                 = tape.bpm;
    g_state_blob.v2.v1.metro               = metro;
    g_state_blob.v2.v1.settings            = settings;
    memcpy(g_state_blob.v2.v1.engine_patches, engine_patches, sizeof(g_state_blob.v2.v1.engine_patches));
    memcpy(g_state_blob.v2.v1.engine_eq,      engine_eq,      sizeof(g_state_blob.v2.v1.engine_eq));
    memcpy(g_state_blob.v2.v1.songs,          songs,          sizeof(songs));
    memcpy(g_state_blob.v2.v1.patches,        patches,        sizeof(g_state_blob.v2.v1.patches));
    memcpy(g_state_blob.v2.v1.samples,        samples,        sizeof(samples));

    /* v2 full session restore fields */
    g_state_blob.v2.octave             = octave;
    g_state_blob.v2.active_view        = (uint8_t)active_view;
    g_state_blob.v2.selected_layer     = selected_layer;
    g_state_blob.v2.mod_tab            = mod_tab;
    g_state_blob.v2.eq_tab             = eq_tab;
    g_state_blob.v2.mem_tab            = mem_tab;
    g_state_blob.v2.sample_src         = sample_src;
    g_state_blob.v2.patch_dirty        = patch_dirty ? 1u : 0u;
    g_state_blob.v2.sample_dirty       = sample_dirty ? 1u : 0u;
    g_state_blob.v2.has_auto_workspace = has_auto_workspace ? 1u : 0u;

    /* v3 Wavetable Engine rig + extra patch slots */
    g_state_blob.wt_engine_patch       = engine_patches[ENGINE_WAVETABLE];
    g_state_blob.wt_engine_eq          = engine_eq[ENGINE_WAVETABLE];
    memcpy(g_state_blob.extra_patches, patches + LEGACY_MAX_PATCHES, sizeof(g_state_blob.extra_patches));

    g_state_blob.v2.v1.crc32 = 0u;
    g_state_blob.v2.v1.crc32 = simple_crc32(&g_state_blob, sizeof(g_state_blob));

    return (elz_sd_write_file("ELZSTAT BIN", &g_state_blob, sizeof(g_state_blob)) == 0);
}

bool GrooveboxApp::save_session_for_shutdown() {
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) return false;

    /* Finalize any active tape or sample recording so zero audio is lost on power-off! */
    if (tape.recording || tape.countin_active) {
        tape.stop_record_and_transport();
    } else {
        tape.playing = false;
    }
    if (sound.sample_buf().is_recording) {
        sound.sample_buf().is_recording = false;
        sound.sample_buf().normalize_recorded();
        sample_dirty = true;
        has_live_sample = true;
    }

    sync_active_engine_rig();

    bool proj_ok = true;
    has_auto_workspace = false;
    if (active_song_idx >= 0 && active_song_idx < MAX_SONGS && songs[active_song_idx].occupied) {
        char fn[11];
        make_slot_name11(fn, "ELZPRJ", active_song_idx, "BIN");
        proj_ok = save_project_file11(fn);
        if (proj_ok) {
            uint8_t tmask = 0u;
            for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
                if (tape.clips[i].active) tmask |= (uint8_t)(1u << tape.clips[i].track);
            }
            songs[active_song_idx].bpm = tape.bpm;
            songs[active_song_idx].tracks_used_mask = tmask;
            project_dirty = false;
        }
    } else {
        bool any_work = (seq.length > 0);
        for (int i = 0; i < TAPE_MAX_CLIPS && !any_work; i++) if (tape.clips[i].active) any_work = true;
        for (int i = 0; i < TAPE_MAX_FX_CLIPS && !any_work; i++) if (tape.fx_clips[i].active) any_work = true;
        if (any_work) {
            proj_ok = save_project_file11("ELZAUTO BIN");
            has_auto_workspace = proj_ok;
        } else {
            (void)elz_sd_delete_file("ELZAUTO BIN");
        }
    }

    bool st_ok = save_system_state();
    return proj_ok && st_ok;
}

bool GrooveboxApp::save_project(int slot) {
    if (slot < 0) {
        /* If user deleted all projects then recorded/saved, claim first free slot cleanly */
        slot = 0;
        for (int i = 0; i < MAX_SONGS; i++) {
            if (!songs[i].occupied) { slot = i; break; }
        }
    }
    if (slot >= MAX_SONGS) return false;
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) { copy_str(proj_status_str, 20, "NO SD CARD"); return false; }

    tape.stop();
    sync_active_engine_rig();

    /* Compute active track mask for project badge */
    uint8_t tmask = 0u;
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        if (tape.clips[i].active) tmask |= (uint8_t)(1u << tape.clips[i].track);
    }

    char fn[11];
    make_slot_name11(fn, "ELZPRJ", slot, "BIN");
    bool ok = save_project_file11(fn);
    if (ok) {
        if (!songs[slot].name[0]) {
            songs[slot].name[0] = 'P'; songs[slot].name[1] = 'R'; songs[slot].name[2] = 'O'; songs[slot].name[3] = 'J';
            songs[slot].name[4] = '_'; songs[slot].name[5] = '0';
            songs[slot].name[6] = (char)('1' + slot); songs[slot].name[7] = '\0';
        }
        songs[slot].occupied = true;
        songs[slot].bpm = tape.bpm;
        songs[slot].tracks_used_mask = tmask;
        active_song_idx = slot;
        has_auto_workspace = false;
        project_dirty = false;
        (void)save_system_state();
        copy_str(proj_status_str, 20, "SAVED");
    } else {
        copy_str(proj_status_str, 20, "WRITE ERR");
    }
    return ok;
}

bool GrooveboxApp::load_project(int slot, bool persist_state, bool restore_synth) {
    if (slot < 0 || slot >= MAX_SONGS || !songs[slot].occupied) return false;
    tape.stop();
    seq.playing = false;
    seq.latched_playing = false;
    seq.hold_playing = false;
    seq.play_step = 0;

    /* Auto-save outgoing project before switching to a DIFFERENT project so patterns/tape tweaks are never lost! */
    if (persist_state && settings.auto_recovery && project_dirty &&
        active_song_idx >= 0 && active_song_idx < MAX_SONGS &&
        active_song_idx != slot && songs[active_song_idx].occupied) {
        (void)save_project(active_song_idx);
    }

    active_song_idx = slot;

    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    bool file_ok = false;
    if (sd_ready) {
        char fn[11];
        make_slot_name11(fn, "ELZPRJ", slot, "BIN");
        file_ok = load_project_file11(fn, restore_synth);
    }

    if (!file_ok) {
        /* Occupied slot has no saved .BIN on SD yet -> switch cleanly to blank tape/seq instead of leaking prior project! */
        tape.clear_all_tracks();
        tape.reset_playhead();
        seq.clear_sequence();
        if (restore_synth) {
            tape.bpm = dsp::clampf(songs[slot].bpm, 40.0f, 240.0f);
        }
    }

    project_dirty = false;
    if (restore_synth) patch_dirty = false;
    note_q_.push(NoteEvent{CMD_ALL_NOTES_OFF, 0u, 0u, 0u});
    if (restore_synth) note_q_.push(NoteEvent{CMD_FX_CLEAR, 0u, 0u, 0u});
    if (persist_state) (void)save_system_state();
    copy_str(proj_status_str, 20, file_ok ? "LOADED" : "READY");
    return true;
}

bool GrooveboxApp::create_new_project(int target_slot) {
    int slot = -1;
    if (target_slot >= 0 && target_slot < MAX_SONGS && !songs[target_slot].occupied) {
        slot = target_slot;
    } else {
        for (int i = 0; i < MAX_SONGS; i++) {
            if (!songs[i].occupied) { slot = i; break; }
        }
    }
    if (slot < 0) { copy_str(proj_status_str, 20, "SLOTS FULL"); return false; }

    /* Auto-save current project first so clicking + NEW PROJECT never discards unsaved work! */
    if (settings.auto_recovery && project_dirty &&
        active_song_idx >= 0 && active_song_idx < MAX_SONGS && songs[active_song_idx].occupied) {
        (void)save_project(active_song_idx);
    }

    tape.clear_all_tracks();
    tape.reset_playhead();
    tape.tape_speed = 1.0f;
    tape.set_loop_mode(LOOP_OFF);
    tape.track_mute_mask = 0u;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) tape.track_vol[t] = 1.0f;
    seq.clear_sequence();
    seq.step_rec = false;
    seq.transpose = 0;

    active_song_idx = slot;
    songs[slot].occupied = true;
    songs[slot].bpm = tape.bpm;
    songs[slot].tracks_used_mask = 0u;
    songs[slot].name[0] = 'P'; songs[slot].name[1] = 'R'; songs[slot].name[2] = 'O'; songs[slot].name[3] = 'J';
    songs[slot].name[4] = '_'; songs[slot].name[5] = '0';
    songs[slot].name[6] = (char)('1' + slot); songs[slot].name[7] = '\0';
    project_dirty = false;

    if (save_project(slot)) {
        copy_str(proj_status_str, 20, "NEW PROJ");
    } else {
        (void)save_system_state();
    }
    return true;
}

bool GrooveboxApp::delete_project(int slot) {
    if (slot < 0 || slot >= MAX_SONGS) return false;
    tape.stop();
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (sd_ready) {
        char fn[11];
        make_slot_name11(fn, "ELZPRJ", slot, "BIN");
        (void)elz_sd_delete_file(fn);
    }

    /* Completely wipe slot metadata (never leave stale title or occupied=true!) */
    songs[slot].occupied = false;
    songs[slot].name[0]  = '\0';
    songs[slot].tracks_used_mask = 0u;
    songs[slot].bpm = 112.0f;

    if (slot == active_song_idx) {
        tape.clear_all_tracks();
        tape.reset_playhead();
        seq.clear_sequence();
        project_dirty = false;

        int next_p = -1;
        for (int i = 0; i < MAX_SONGS; i++) {
            if (songs[i].occupied) { next_p = i; break; }
        }
        if (next_p >= 0) {
            (void)load_project(next_p, false, true);
            proj_list_sel = (uint8_t)(next_p + 1);
        } else {
            active_song_idx = -1;
            has_auto_workspace = false;
            if (sd_ready) (void)elz_sd_delete_file("ELZAUTO BIN");
            proj_list_sel = 0; /* Highlight "+ NEW PROJECT" when all slots are empty! */
        }
    } else {
        proj_list_sel = (active_song_idx >= 0) ? (uint8_t)(active_song_idx + 1) : 0u;
    }

    (void)save_system_state();

    /* Automatically take user straight to Switch Project screen after deleting! */
    active_view = VIEW_SONGS;
    proj_mode = 1;
    proj_status_str[0] = '\0';
    return true;
}

bool GrooveboxApp::export_project_wav(int slot) {
    if (slot < 0 || slot >= MAX_SONGS) return false;
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) { copy_str(proj_status_str, 20, "NO SD CARD"); return false; }

    tape.stop();
    uint32_t total_frames = tape.recorded_end_frame();
    uint32_t max_frames = (SD_XFER_CAP - 44u) / 4u; /* 16-bit stereo = 4 B/frame (~21.8 sec max) */
    if (total_frames > max_frames) total_frames = max_frames;
    if (total_frames < 4800u) total_frames = 4800u;

    /* Standard 44-byte RIFF PCM WAV header (48 kHz, 16-bit, Stereo) */
    uint32_t data_bytes = total_frames * 4u;
    uint32_t riff_bytes = 36u + data_bytes;
    uint8_t* h = g_sd_xfer_buf;
    auto w32 = [](uint8_t* p, uint32_t v) {
        p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
        p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
    };
    auto w16 = [](uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu); };
    memcpy(h + 0,  "RIFF", 4); w32(h + 4, riff_bytes); memcpy(h + 8,  "WAVE", 4);
    memcpy(h + 12, "fmt ", 4); w32(h + 16, 16u); w16(h + 20, 1u); w16(h + 22, 2u);
    w32(h + 24, 48000u); w32(h + 28, 48000u * 4u); w16(h + 32, 4u); w16(h + 34, 16u);
    memcpy(h + 36, "data", 4); w32(h + 40, data_bytes);

    /* Render 4-track tape mix + all real-time Tape FX offline cleanly! */
    TapeLoopMode saved_lm = (tape.loop_mode == LOOP_OFF && tape.loop_enabled) ? LOOP_ALL : tape.loop_mode;
    tape.set_loop_mode(LOOP_OFF);
    tape.reset_playhead();
    tape.playing = true;

    int16_t* pcm = (int16_t*)(g_sd_xfer_buf + 44);
    float zin[AUDIO_BLOCK_FRAMES] = {0};
    float ol[AUDIO_BLOCK_FRAMES], orr[AUDIO_BLOCK_FRAMES];
    uint32_t done = 0u;
    while (done < total_frames) {
        uint32_t n = (total_frames - done > AUDIO_BLOCK_FRAMES) ? AUDIO_BLOCK_FRAMES : (total_frames - done);
        tape.process(zin, zin, ol, orr, n, false, 0.0f);
        for (uint32_t i = 0; i < n; i++) {
            float fl = dsp::fast_tanh(ol[i]);
            float fr = dsp::fast_tanh(orr[i]);
            pcm[(done + i) * 2u]      = (int16_t)(dsp::clampf(fl, -0.99f, 0.99f) * 32760.0f);
            pcm[(done + i) * 2u + 1u] = (int16_t)(dsp::clampf(fr, -0.99f, 0.99f) * 32760.0f);
        }
        done += n;
    }
    tape.playing = false;
    tape.set_loop_mode(saved_lm);
    tape.reset_playhead();

    char fn[11];
    make_slot_name11(fn, "ELZEXP", slot, "WAV");
    bool ok = (elz_sd_write_file(fn, g_sd_xfer_buf, 44u + data_bytes) == 0);
    copy_str(proj_status_str, 20, ok ? "WAV SAVED" : "EXP ERR");
    return ok;
}

/* ==================== PATCH & SAMPLE LIBRARY OPERATIONS ==================== */

int GrooveboxApp::find_free_patch_slot() const {
    for (int i = 0; i < MAX_PATCHES; i++) if (!patches[i].occupied) return i;
    return MAX_PATCHES - 1;
}

int GrooveboxApp::find_free_sample_slot() const {
    for (int i = 1; i < MAX_SAMPLES; i++) if (!samples[i].occupied) return i;
    return MAX_SAMPLES - 1;
}

static bool write_sample_wav11(const char fn[11], const SampleBuffer& sb, uint32_t* out_samps) {
    if (!sb.data || sb.length == 0u) return false;
    uint32_t max_samps = (SD_XFER_CAP - 44u) / 2u;
    uint32_t samps = (sb.length > max_samps) ? max_samps : sb.length;
    uint32_t data_bytes = samps * 2u;
    uint8_t* h = g_sd_xfer_buf;
    auto w32 = [](uint8_t* p, uint32_t v) {
        p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu);
        p[2] = (uint8_t)((v >> 16) & 0xFFu); p[3] = (uint8_t)((v >> 24) & 0xFFu);
    };
    auto w16 = [](uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFFu); p[1] = (uint8_t)((v >> 8) & 0xFFu); };
    memcpy(h + 0,  "RIFF", 4); w32(h + 4, 36u + data_bytes); memcpy(h + 8,  "WAVE", 4);
    memcpy(h + 12, "fmt ", 4); w32(h + 16, 16u); w16(h + 20, 1u); w16(h + 22, 1u); /* Mono 16-bit 48 kHz */
    w32(h + 24, 48000u); w32(h + 28, 48000u * 2u); w16(h + 32, 2u); w16(h + 34, 16u);
    memcpy(h + 36, "data", 4); w32(h + 40, data_bytes);
    memcpy(g_sd_xfer_buf + 44, sb.data, data_bytes);
    if (out_samps) *out_samps = samps;
    return (elz_sd_write_file(fn, g_sd_xfer_buf, 44u + data_bytes) == 0);
}

static bool read_sample_wav11(const char fn[11], SampleBuffer& sb) {
    if (!sb.data) return false;
    uint32_t rd = 0u;
    if (elz_sd_read_file(fn, g_sd_xfer_buf, SD_XFER_CAP, &rd) != 0 || rd <= 44u) return false;
    uint32_t samps = (rd - 44u) / 2u;
    if (samps > sb.capacity) samps = sb.capacity;
    memcpy(sb.data, g_sd_xfer_buf + 44, samps * 2u);
    sb.length = samps;
    sb.builtin_kit_id = 255u;
    sb.rebuild_peaks();
    return true;
}

bool GrooveboxApp::save_current_patch_to(int slot, const char* title) {
    if (slot < 0 || slot >= MAX_PATCHES) return false;
    sync_active_engine_rig();

    char fn[11];
    make_slot_name11(fn, "ELZPS_", slot, "WAV");
    bool is_smp_eng = (active_engine == ENGINE_SAMPLER || active_engine == ENGINE_DRUM_SLICER);
    if (is_smp_eng) {
        if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
        patches[slot].has_sample_wav = sd_ready ? write_sample_wav11(fn, sound.sample_buf(), nullptr) : false;
        if (patches[slot].has_sample_wav) {
            active_sample_idx = 0;
            sample_dirty = false;
            has_live_sample = false;
        }
    } else {
        if (patches[slot].has_sample_wav && sd_ready) (void)elz_sd_delete_file(fn);
        patches[slot].has_sample_wav = false;
    }

    patches[slot].occupied   = true;
    patches[slot].is_factory = false;
    patches[slot].engine     = active_engine;
    patches[slot].patch      = patch;
    patches[slot].eq         = eq_fx;
    copy_str(patches[slot].name, 16, (title && title[0]) ? title : "USER PATCH");
    active_patch_idx = slot;
    patch_dirty = false;
    (void)save_system_state();
    return true;
}

void GrooveboxApp::load_patch_slot(int slot) {
    if (slot < 0 || slot >= MAX_PATCHES || !patches[slot].occupied) return;
    active_engine = patches[slot].engine;
    patch         = patches[slot].patch;
    patch.engine  = active_engine;
    eq_fx         = patches[slot].eq;
    engine_patches[active_engine] = patch;
    engine_eq[active_engine]      = eq_fx;

    /* Restore sample audio owned by sample-dependent patches (SMP / DRM)! */
    if (active_engine == ENGINE_SAMPLER || active_engine == ENGINE_DRUM_SLICER) {
        if (patches[slot].has_sample_wav) {
            char fn[11];
            make_slot_name11(fn, "ELZPS_", slot, "WAV");
            if (read_sample_wav11(fn, sound.sample_buf())) {
                active_sample_idx = 0;
                sample_dirty = false;
                has_live_sample = false;
            }
        } else {
            /* Factory SMP/DRM patch: load the matching built-in kit (80S LINN KIT vs DEMO/BOOMBAP KIT)! */
            const bool want_linn = is_linn_kit_patch(patches[slot]);
            const uint8_t want_id = want_linn ? 1u : 0u;
            if (active_sample_idx != 0 || sample_dirty || has_live_sample ||
                sound.sample_buf().builtin_kit_id != want_id ||
                sound.sample_buf().length != 48000u * 4u) {
                if (want_linn) sound.sample_buf().generate_80s_linn_kit();
                else           sound.sample_buf().generate_demo_drum_loop();
            }
            active_sample_idx = 0;
            sample_dirty = false;
            has_live_sample = false;
        }
    }

    active_patch_idx = slot;
    patch_dirty = false;
    note_q_.push(NoteEvent{CMD_ALL_NOTES_OFF, 0u, 0u, 0u});
    note_q_.push(NoteEvent{CMD_FX_CLEAR, 0u, 0u, 0u});
}

bool GrooveboxApp::delete_patch_slot(int slot) {
    if (slot < 0 || slot >= MAX_PATCHES || !patches[slot].occupied) return false;
    if (patches[slot].has_sample_wav) {
        char fn[11];
        make_slot_name11(fn, "ELZPS_", slot, "WAV");
        (void)elz_sd_delete_file(fn);
        patches[slot].has_sample_wav = false;
    }
    patches[slot].occupied = false;
    patches[slot].name[0]  = '\0';
    if (slot == active_patch_idx) active_patch_idx = -1;
    (void)save_system_state();
    return true;
}

bool GrooveboxApp::save_current_sample_to(int slot, const char* title) {
    if (slot < 1 || slot >= MAX_SAMPLES) return false; /* Slot 0 = built-in demo kit */
    /* If sample recording was still active when user opened MEM/SAVE, finalize it cleanly first! */
    if (sound.sample_buf().is_recording) {
        sound.sample_buf().is_recording = false;
        if (tape_started_by_smp) {
            tape.playing = false;
            tape_started_by_smp = false;
        }
        sound.sample_buf().normalize_recorded();
    }
    if (!sd_ready) sd_ready = (elz_sd_mount() == 0);
    if (!sd_ready) {
        copy_str(mem_status_str, 20, "NO SD CARD");
        return false;
    }
    uint32_t samps = 0u;
    char fn[11];
    make_slot_name11(fn, "ELZSMP", slot, "WAV");
    if (!write_sample_wav11(fn, sound.sample_buf(), &samps)) {
        copy_str(mem_status_str, 20, "SD WRITE ERR");
        return false;
    }

    samples[slot].occupied      = true;
    samples[slot].length_frames = samps;
    copy_str(samples[slot].name, 16, (title && title[0]) ? title : "USER SMP");
    active_sample_idx = slot;
    sample_dirty = false;
    has_live_sample = false; /* Now cleanly stored in named slot ELZSMPxx.WAV */
    mem_status_str[0] = '\0';
    (void)save_system_state();
    return true;
}

bool GrooveboxApp::load_sample_slot(int slot) {
    if (slot < 0 || slot >= MAX_SAMPLES || !samples[slot].occupied) return false;
    SampleBuffer& sb = sound.sample_buf();
    if (slot == 0) {
        if (active_sample_idx != 0 || sample_dirty || has_live_sample ||
            sb.builtin_kit_id != 0u || sb.length != 48000u * 4u) {
            sb.generate_demo_drum_loop();
        }
        active_sample_idx = 0;
        sample_dirty = false;
        has_live_sample = false;
        return true;
    }
    char fn[11];
    make_slot_name11(fn, "ELZSMP", slot, "WAV");
    if (!read_sample_wav11(fn, sb)) return false;
    active_sample_idx = slot;
    sample_dirty = false;
    has_live_sample = false;
    return true;
}

bool GrooveboxApp::delete_sample_slot(int slot) {
    if (slot < 1 || slot >= MAX_SAMPLES || !samples[slot].occupied) return false;
    char fn[11];
    make_slot_name11(fn, "ELZSMP", slot, "WAV");
    (void)elz_sd_delete_file(fn);
    samples[slot].occupied = false;
    samples[slot].name[0]  = '\0';
    samples[slot].length_frames = 0u;
    if (slot == active_sample_idx) active_sample_idx = 0;
    (void)save_system_state();
    return true;
}

/* ==================== ON-SCREEN NAME EDITOR HELPERS ==================== */

void GrooveboxApp::open_name_editor(NameEditKind kind, int target_idx, const char* initial) {
    name_kind       = kind;
    name_target_idx = target_idx;
    copy_str(name_buf, 12, (initial && initial[0]) ? initial : "NEW_01");
    /* Pad with trailing spaces up to cursor range so user can add letters easily */
    int len = 0;
    while (name_buf[len] && len < 11) len++;
    if (len == 0) { name_buf[0] = 'A'; name_buf[1] = '\0'; len = 1; }
    name_cursor = (uint8_t)(len - 1);
    active_popup = POPUP_NAME_EDITOR;
}

void GrooveboxApp::commit_name_editor() {
    /* Trim trailing spaces */
    int len = 0;
    while (name_buf[len] && len < 12) len++;
    while (len > 1 && name_buf[len - 1] == ' ') name_buf[--len] = '\0';

    if (name_kind == NAME_PROJECT_RETITLE) {
        if (name_target_idx >= 0 && name_target_idx < MAX_SONGS) {
            copy_str(songs[name_target_idx].name, 16, name_buf);
            (void)save_system_state();
            copy_str(proj_status_str, 20, "RETITLED");
        }
    } else if (name_kind == NAME_PATCH_RENAME) {
        if (name_target_idx >= 0 && name_target_idx < MAX_PATCHES) {
            copy_str(patches[name_target_idx].name, 16, name_buf);
            (void)save_system_state();
        }
    } else if (name_kind == NAME_PATCH_SAVE_NEW) {
        (void)save_current_patch_to(name_target_idx, name_buf);
        if (pending_load_idx >= 0) {
            load_patch_slot(pending_load_idx);
            pending_load_idx = -1;
        }
    } else if (name_kind == NAME_SAMPLE_RENAME) {
        if (name_target_idx >= 0 && name_target_idx < MAX_SAMPLES) {
            copy_str(samples[name_target_idx].name, 16, name_buf);
            (void)save_system_state();
        }
    } else if (name_kind == NAME_SAMPLE_SAVE_NEW) {
        (void)save_current_sample_to(name_target_idx, name_buf);
        if (pending_load_idx >= 0) {
            (void)load_sample_slot(pending_load_idx);
            pending_load_idx = -1;
        }
    }
    name_kind = NAME_NONE;
    active_popup = POPUP_NONE;
}

void GrooveboxApp::switch_engine(EngineType next_eng) {
    if (next_eng >= ENGINE_COUNT || next_eng == active_engine) return;
    engine_patches[active_engine] = patch;
    engine_eq[active_engine]      = eq_fx;
    active_engine = next_eng;
    patch = engine_patches[active_engine];
    patch.engine = active_engine;
    eq_fx = engine_eq[active_engine];
    note_q_.push(NoteEvent{CMD_ALL_NOTES_OFF, 0u, 0u, 0u});
    note_q_.push(NoteEvent{CMD_FX_CLEAR, 0u, 0u, 0u});
}

void GrooveboxApp::show_toast(const char* /*msg*/, uint32_t /*now_ms*/, uint32_t /*duration_ms*/) {
    toast_msg[0] = '\0';
    toast_until_ms = 0u;
}

void GrooveboxApp::apply_preset_patch(int idx) {
    load_patch_slot(idx);
}

void GrooveboxApp::key_event(int key_idx, bool is_down, uint8_t velocity) {
    if (key_idx < 0 || key_idx >= NUM_KEYS) return;
    if (keys_held_[key_idx] == is_down) return;
    keys_held_[key_idx] = is_down;

    int midi_note = 48 + key_idx + (int)octave * 12;
    midi_note = dsp::clampi(midi_note, 12, 116);

    if (is_down) {
        uint8_t eff_vel = (settings.vel_curve == VEL_OFF) ? 100u : (velocity ? velocity : 100u);
        last_key_vel = eff_vel;
        if (patch.engine == ENGINE_DRUM_SLICER) {
            patch.sampler_p.selected_slice = (uint8_t)key_idx;
        }
        /* Zero-latency hold-to-record: if user is holding Track 1..4 on TAPE and plays a key, start recording IMMEDIATELY! */
        if (active_view == VIEW_TAPE && !tape.recording && !tape.countin_active &&
            trk_rec_held < 0 && !fn_held && !clr_held_ && !menu_held_) {
            for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                if (held_trk_mask == (uint8_t)(1u << t) && trk_down_ms[t] > 0u) {
                    trk_rec_held = (int8_t)t;
                    tape.start_record_on_track((uint8_t)t, false);
                    project_dirty = true;
                    break;
                }
            }
        }
        if (active_view == VIEW_SEQ) {
            if (seq.step_rec) {
                seq.push_note_step((uint8_t)midi_note, eff_vel, (held_key_count_ + midi_held_count_) > 0);
                project_dirty = true;
                held_key_count_++;
                note_q_.push(NoteEvent{CMD_NOTE_ON, (uint8_t)midi_note, eff_vel, 0u});
            } else if (seq.latched_playing) {
                held_key_count_++;
                note_q_.push(NoteEvent{CMD_SEQ_QUEUE_TR, (uint8_t)midi_note, 0u, 0u});
            } else {
                held_key_count_++;
                note_q_.push(NoteEvent{CMD_SEQ_HOLD_DOWN, (uint8_t)midi_note, 0u, 0u});
            }
            return;
        }

        held_key_count_++;
        note_q_.push(NoteEvent{CMD_NOTE_ON, (uint8_t)midi_note, eff_vel, 0u});
    } else {
        if (held_key_count_ > 0) held_key_count_--;
        if (active_view == VIEW_SEQ && !seq.step_rec) {
            note_q_.push(NoteEvent{CMD_SEQ_HOLD_UP, (uint8_t)midi_note, 0u, 0u});
            return;
        }
        note_q_.push(NoteEvent{CMD_NOTE_OFF, (uint8_t)midi_note, 0u, 0u});
    }
}

void GrooveboxApp::midi_rx_message(uint8_t status, uint8_t d1, uint8_t d2) {
    uint8_t hi = (uint8_t)(status & 0xF0u);
    if (hi == 0x90u && d2 > 0u) {
        uint8_t raw_note = (uint8_t)(d1 & 0x7Fu);
        if (midi_held_[raw_note]) return;
        midi_held_[raw_note] = 1u;

        int midi_note = dsp::clampi((int)raw_note, 12, 116);
        uint8_t eff_vel = (settings.vel_curve == VEL_OFF) ? 100u : d2;
        last_key_vel = eff_vel;

        if (patch.engine == ENGINE_DRUM_SLICER) {
            int sl = (int)raw_note - 48;
            if (sl < 0) sl = ((sl % 12) + 12) % 12;
            else if (sl >= NUM_KEYS) sl = sl % NUM_KEYS;
            patch.sampler_p.selected_slice = (uint8_t)sl;
        }
        /* Support zero-latency hold-to-record on TAPE from external MIDI controllers too! */
        if (active_view == VIEW_TAPE && !tape.recording && !tape.countin_active &&
            trk_rec_held < 0 && !fn_held && !clr_held_ && !menu_held_) {
            for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                if (held_trk_mask == (uint8_t)(1u << t) && trk_down_ms[t] > 0u) {
                    trk_rec_held = (int8_t)t;
                    tape.start_record_on_track((uint8_t)t, false);
                    project_dirty = true;
                    break;
                }
            }
        }
        if (active_view == VIEW_SEQ) {
            if (seq.step_rec) {
                seq.push_note_step((uint8_t)midi_note, eff_vel, (held_key_count_ + midi_held_count_) > 0);
                project_dirty = true;
                midi_held_count_++;
                note_q_.push(NoteEvent{CMD_NOTE_ON, (uint8_t)midi_note, eff_vel, 0u});
            } else if (seq.latched_playing) {
                midi_held_count_++;
                note_q_.push(NoteEvent{CMD_SEQ_QUEUE_TR, (uint8_t)midi_note, 0u, 0u});
            } else {
                midi_held_count_++;
                note_q_.push(NoteEvent{CMD_SEQ_HOLD_DOWN, (uint8_t)midi_note, 0u, 0u});
            }
            return;
        }
        midi_held_count_++;
        note_q_.push(NoteEvent{CMD_NOTE_ON, (uint8_t)midi_note, eff_vel, 0u});
    } else if (hi == 0x80u || (hi == 0x90u && d2 == 0u)) {
        uint8_t raw_note = (uint8_t)(d1 & 0x7Fu);
        int midi_note = dsp::clampi((int)raw_note, 12, 116);
        if (midi_held_[raw_note]) {
            midi_held_[raw_note] = 0u;
            if (midi_held_count_ > 0) midi_held_count_--;
        }
        if (active_view == VIEW_SEQ && !seq.step_rec) {
            note_q_.push(NoteEvent{CMD_SEQ_HOLD_UP, (uint8_t)midi_note, 0u, 0u});
            return;
        }
        note_q_.push(NoteEvent{CMD_NOTE_OFF, (uint8_t)midi_note, 0u, 0u});
    } else if (hi == 0xB0u) {
        if (d1 == 120u || d1 == 123u) {
            memset(midi_held_, 0, sizeof(midi_held_));
            midi_held_count_ = 0;
            note_q_.push(NoteEvent{CMD_ALL_NOTES_OFF, 0u, 0u, 0u});
        }
    } else if (hi == 0xC0u) {
        int slot = (int)(d1 & 0x7Fu);
        if (slot >= 0 && slot < MAX_PATCHES && patches[slot].occupied) {
            load_patch_slot(slot);
        }
    }
}

static int step_wt_table_index(int cur, int dir, bool fn_jump) {
    const int nt = WavetableBank::num_tables();
    if (nt <= 1) return 0;
    const int d = (dir > 0) ? 1 : -1;
    if (!fn_jump) {
        return (cur + d + nt) % nt;
    }
    /* FN + Knob: jump cleanly between bank starts (Sonicware / Waldorf / User Serum), or +/-8 inside User bank */
    int stops[3];
    int ns = 0;
    stops[ns++] = 0;
    const int ws = WavetableBank::waldorf_start();
    const int us = WavetableBank::user_start();
    if (ws > 0 && ws < nt) stops[ns++] = ws;
    if (us > 0 && us < nt && us != ws) stops[ns++] = us;

    if (d > 0) {
        if (us > 0 && cur >= us && cur + 8 < nt) return cur + 8;
        for (int i = 0; i < ns; i++) if (stops[i] > cur) return stops[i];
        return 0;
    } else {
        if (us > 0 && cur > us) return (cur - 8 > us) ? (cur - 8) : us;
        for (int i = ns - 1; i >= 0; i--) if (stops[i] < cur) return stops[i];
        return stops[ns - 1];
    }
}

void GrooveboxApp::handle_plus_minus(int dir, uint32_t /*now_ms*/) {
    if (active_popup == POPUP_NAME_EDITOR) {
        int nc = (int)name_cursor + dir;
        int len = 0;
        while (name_buf[len] && len < 11) len++;
        if (nc >= len && len < 11) {
            name_buf[len] = 'A';
            name_buf[len + 1] = '\0';
            name_cursor = (uint8_t)len;
        } else {
            name_cursor = (uint8_t)dsp::clampi(nc, 0, (len > 0 ? len - 1 : 0));
        }
        return;
    }
    if (active_popup == POPUP_METRONOME) {
        static const uint8_t CI_OPTS[5] = {0, 1, 2, 4, 8};
        int cur = 3;
        for (int i = 0; i < 5; i++) if (CI_OPTS[i] == metro.countin_beats) cur = i;
        cur = dsp::clampi(cur + dir, 0, 4);
        metro.countin_beats = CI_OPTS[cur];
        return;
    }
    switch (active_view) {
        case VIEW_ENGINE: {
            int e = ((int)active_engine + dir + ENGINE_COUNT) % ENGINE_COUNT;
            switch_engine((EngineType)e);
            break;
        }
        case VIEW_LAYERS:
            if (patch.engine == ENGINE_SYNTH) {
                selected_layer = (uint8_t)((selected_layer + dir + SYNTH_NUM_LAYERS) % SYNTH_NUM_LAYERS);
            } else if (patch.engine == ENGINE_DRUM_SLICER) {
                int s = dsp::clampi((int)patch.sampler_p.selected_slice + dir, 0, NUM_KEYS - 1);
                patch.sampler_p.selected_slice = (uint8_t)s;
            } else if (patch.engine == ENGINE_WAVETABLE) {
                patch.wt_p.table_b = (uint8_t)step_wt_table_index((int)patch.wt_p.table_b, dir, fn_held);
                patch_dirty = true;
            }
            break;
        case VIEW_MOD:
            mod_tab = (uint8_t)((mod_tab + dir + 3) % 3);
            break;
        case VIEW_FILTER:
            patch.filter.mode = (FilterMode)(((int)patch.filter.mode + dir + FILT_COUNT) % FILT_COUNT);
            patch_dirty = true;
            break;
        case VIEW_EQ_FX:
            eq_tab = (uint8_t)((eq_tab + dir + 3) % 3);
            break;
        case VIEW_TAPE: {
            TapeClip* c = tape.active_clip();
            if (c) {
                switch (tape.selected_clip_param) {
                    case 0:
                        c->speed = dsp::clampf(c->speed + dir * 0.05f, 0.25f, 4.0f);
                        /* Scale visual timeline length inversely with speed so faster clips visibly shorten! */
                        c->len_frames = (uint32_t)((float)c->pool_len / c->speed);
                        if (c->len_frames < 512u) c->len_frames = 512u;
                        break;
                    case 1: c->gain  = dsp::clampf(c->gain  + dir * 0.10f, 0.0f,  2.0f); break;
                    case 2: c->pan   = dsp::clampf(c->pan   + dir * 0.10f, -1.0f, 1.0f); break;
                    case 3: c->fade_ms = dsp::clampf(c->fade_ms + dir * 10.0f, 2.0f, 500.0f); break;
                    case 4: c->reverse = !c->reverse; break;
                }
                project_dirty = true;
            } else {
                tape.bpm = dsp::clampf(tape.bpm + dir * 1.0f, 40.0f, 240.0f);
            }
            break;
        }
        case VIEW_SEQ:
            if (dir > 0) {
                if (held_key_count_ > 0 && seq.length > 0) seq.push_tie();
                else                                       seq.push_rest();
            } else {
                seq.pop_step();
            }
            project_dirty = true;
            break;
        case VIEW_MEM:
            mem_tab = (uint8_t)((mem_tab + dir + 3) % 3);
            mem_sel = 0;
            mem_status_str[0] = '\0';
            break;
        case VIEW_SONGS:
            if (proj_mode == 0) proj_action_sel = (uint8_t)((proj_action_sel + dir + 5) % 5);
            else                proj_list_sel   = (uint8_t)((proj_list_sel   + dir + (MAX_SONGS + 1)) % (MAX_SONGS + 1));
            break;
        case VIEW_SETTINGS:
            settings_sel = (uint8_t)((settings_sel + dir + 5) % 5);
            break;
        default: break;
    }
}

void GrooveboxApp::handle_encoder(int enc, int delta, uint32_t /*now_ms*/) {
    if (delta == 0) return;
    const float fine = fn_held ? 0.25f : 1.0f;
    const float step = (float)delta * 0.03f * fine;

    /* On-Screen Character Name Editor: TYPE or A = pick letter, B = move cursor! */
    if (active_popup == POPUP_NAME_EDITOR) {
        if (enc == 4 || enc == 0) {
            char cur = name_buf[name_cursor];
            int idx = 0;
            for (int i = 0; i < NAME_ALPHA_LEN; i++) if (NAME_ALPHABET[i] == cur) { idx = i; break; }
            idx = (idx + (delta > 0 ? 1 : -1) + NAME_ALPHA_LEN) % NAME_ALPHA_LEN;
            name_buf[name_cursor] = NAME_ALPHABET[idx];
        } else if (enc == 1) {
            handle_plus_minus(delta > 0 ? +1 : -1, 0u);
        }
        return;
    }

    if (active_popup == POPUP_UNSAVED_PROMPT || active_popup == POPUP_CONFIRM_DELETE) {
        return;
    }

    /* Metronome Popup: TYPE=CLICK, A=BPM, B=COUNT, C=SNAP, D=VOL */
    if (active_popup == POPUP_METRONOME) {
        if (enc == 4) metro.enabled = (delta > 0);
        else if (enc == 0) tape.bpm = dsp::clampf(tape.bpm + delta * (fn_held ? 0.5f : 1.0f), 40.0f, 240.0f);
        else if (enc == 1) {
            static const uint8_t CI[5] = {0, 1, 2, 4, 8};
            int cur = 3;
            for (int i = 0; i < 5; i++) if (CI[i] == metro.countin_beats) cur = i;
            cur = dsp::clampi(cur + (delta > 0 ? 1 : -1), 0, 4);
            metro.countin_beats = CI[cur];
        } else if (enc == 2) {
            tape.snap_enabled = (delta > 0);
            if (delta > 0 && tape.snap_mode == SNAP_OFF) tape.snap_mode = SNAP_BEAT;
            else if (delta < 0)                          tape.snap_mode = SNAP_OFF;
        } else if (enc == 3) {
            metro.volume = dsp::clampf(metro.volume + step, 0.0f, 1.0f);
        }
        return;
    }

    switch (active_view) {
        case VIEW_ENGINE:
            if (enc == 4) {
                int e = ((int)active_engine + (delta > 0 ? 1 : -1) + ENGINE_COUNT) % ENGINE_COUNT;
                switch_engine((EngineType)e);
            } else if (patch.engine == ENGINE_SYNTH) {
                if (enc == 0) patch.layers[0].level = dsp::clampf(patch.layers[0].level + step, 0.0f, 1.0f);
                if (enc == 1) patch.layers[1].level = dsp::clampf(patch.layers[1].level + step, 0.0f, 1.0f);
                if (enc == 2) patch.layers[2].level = dsp::clampf(patch.layers[2].level + step, 0.0f, 1.0f);
                if (enc == 3) patch.drift = dsp::clampf(patch.drift + step, 0.0f, 1.0f);
                patch_dirty = true;
            } else if (patch.engine == ENGINE_STRING) {
                if (enc == 0) patch.string_p.mode_bow   = dsp::clampf(patch.string_p.mode_bow + step, 0.0f, 1.0f);
                if (enc == 1) patch.string_p.damping    = dsp::clampf(patch.string_p.damping + step, 0.0f, 1.0f);
                if (enc == 2) patch.string_p.body       = dsp::clampf(patch.string_p.body + step, 0.0f, 1.0f);
                if (enc == 3) patch.string_p.brightness = dsp::clampf(patch.string_p.brightness + step, 0.0f, 1.0f);
                patch_dirty = true;
            } else if (patch.engine == ENGINE_WAVETABLE) {
                if (enc == 0) {
                    patch.wt_p.table_a = (uint8_t)step_wt_table_index((int)patch.wt_p.table_a, delta, fn_held);
                }
                if (enc == 1) patch.wt_p.pos_a     = dsp::clampf(patch.wt_p.pos_a     + step, 0.0f, 1.0f);
                if (enc == 2) patch.wt_p.detune    = dsp::clampf(patch.wt_p.detune    + step, 0.0f, 1.0f);
                if (enc == 3) patch.wt_p.sub_level = dsp::clampf(patch.wt_p.sub_level + step, 0.0f, 1.0f);
                patch_dirty = true;
            } else if (patch.engine == ENGINE_SAMPLER) {
                if (enc == 0) patch.sampler_p.start01 = dsp::clampf(patch.sampler_p.start01 + step * 0.5f, 0.0f, patch.sampler_p.end01 - 0.02f);
                if (enc == 1) patch.sampler_p.end01   = dsp::clampf(patch.sampler_p.end01 + step * 0.5f, patch.sampler_p.start01 + 0.02f, 1.0f);
                if (enc == 2) patch.sampler_p.tune_semi = dsp::clampf(patch.sampler_p.tune_semi + delta * (fn_held ? 0.1f : 1.0f), -24.0f, 24.0f);
                if (enc == 3) patch.sampler_p.loop = (delta > 0);
                patch_dirty = true;
            } else {
                uint8_t s = patch.sampler_p.selected_slice;
                if (enc == 0) patch.sampler_p.slice_start[s] = dsp::clampf(patch.sampler_p.slice_start[s] + step * 0.3f, 0.0f, patch.sampler_p.slice_end[s] - 0.01f);
                if (enc == 1) patch.sampler_p.slice_end[s]   = dsp::clampf(patch.sampler_p.slice_end[s] + step * 0.3f, patch.sampler_p.slice_start[s] + 0.01f, 1.0f);
                if (enc == 2) patch.sampler_p.slice_pitch[s] = dsp::clampf(patch.sampler_p.slice_pitch[s] + delta * 0.5f, -24.0f, 24.0f);
                if (enc == 3) patch.sampler_p.slice_gain[s]  = dsp::clampf(patch.sampler_p.slice_gain[s] + step, 0.0f, 1.5f);
                patch_dirty = true;
            }
            break;

        case VIEW_LAYERS:
            if (patch.engine == ENGINE_SYNTH) {
                WaveLayerParams& L = patch.layers[selected_layer];
                if (enc == 4) {
                    selected_layer = (uint8_t)((selected_layer + (delta > 0 ? 1 : 2)) % SYNTH_NUM_LAYERS);
                } else if (enc == 0) {
                    int w = ((int)L.shape + (delta > 0 ? 1 : -1) + WAVE_COUNT) % WAVE_COUNT;
                    L.shape = (WaveShape)w; patch_dirty = true;
                } else if (enc == 1) {
                    if (fn_held) L.semi = (int8_t)dsp::clampi((int)L.semi + delta, -12, 12);
                    else         L.octave = (int8_t)dsp::clampi((int)L.octave + (delta > 0 ? 1 : -1), -2, 2);
                    patch_dirty = true;
                } else if (enc == 2) {
                    L.detune = dsp::clampf(L.detune + delta * (fn_held ? 1.0f : 3.0f), -50.0f, 50.0f); patch_dirty = true;
                } else if (enc == 3) {
                    L.pw_morph = dsp::clampf(L.pw_morph + step, 0.08f, 0.92f); patch_dirty = true;
                }
            } else if (patch.engine == ENGINE_DRUM_SLICER) {
                if (enc == 4) {
                    patch.sampler_p.selected_slice = (uint8_t)dsp::clampi((int)patch.sampler_p.selected_slice + delta, 0, NUM_KEYS - 1);
                } else {
                    uint8_t s = patch.sampler_p.selected_slice;
                    if (enc == 0) patch.sampler_p.slice_start[s] = dsp::clampf(patch.sampler_p.slice_start[s] + step * 0.3f, 0.0f, patch.sampler_p.slice_end[s] - 0.01f);
                    if (enc == 1) patch.sampler_p.slice_end[s]   = dsp::clampf(patch.sampler_p.slice_end[s] + step * 0.3f, patch.sampler_p.slice_start[s] + 0.01f, 1.0f);
                    if (enc == 2) patch.sampler_p.slice_pitch[s] = dsp::clampf(patch.sampler_p.slice_pitch[s] + delta * 0.5f, -24.0f, 24.0f);
                    if (enc == 3) patch.sampler_p.slice_gain[s]  = dsp::clampf(patch.sampler_p.slice_gain[s] + step, 0.0f, 1.5f);
                    patch_dirty = true;
                }
            } else if (patch.engine == ENGINE_WAVETABLE) {
                if (enc == 4 || enc == 0) {
                    patch.wt_p.table_b = (uint8_t)step_wt_table_index((int)patch.wt_p.table_b, delta, fn_held);
                } else if (enc == 1) {
                    patch.wt_p.pos_b = dsp::clampf(patch.wt_p.pos_b + step, 0.0f, 1.0f);
                } else if (enc == 2) {
                    patch.wt_p.blend = dsp::clampf(patch.wt_p.blend + step, 0.0f, 1.0f);
                } else if (enc == 3) {
                    if (fn_held) patch.wt_p.octave = (int8_t)dsp::clampi((int)patch.wt_p.octave + (delta > 0 ? 1 : -1), -2, 2);
                    else         patch.wt_p.warp   = dsp::clampf(patch.wt_p.warp + step, 0.0f, 1.0f);
                }
                patch_dirty = true;
            } else {
                if (patch.engine == ENGINE_STRING) {
                    if (enc == 0) patch.string_p.mode_bow   = dsp::clampf(patch.string_p.mode_bow + step, 0.0f, 1.0f);
                    if (enc == 1) patch.string_p.damping    = dsp::clampf(patch.string_p.damping + step, 0.0f, 1.0f);
                    if (enc == 2) patch.string_p.body       = dsp::clampf(patch.string_p.body + step, 0.0f, 1.0f);
                    if (enc == 3) patch.string_p.brightness = dsp::clampf(patch.string_p.brightness + step, 0.0f, 1.0f);
                } else {
                    if (enc == 0) patch.sampler_p.start01   = dsp::clampf(patch.sampler_p.start01 + step * 0.4f, 0.0f, patch.sampler_p.end01 - 0.02f);
                    if (enc == 1) patch.sampler_p.end01     = dsp::clampf(patch.sampler_p.end01 + step * 0.4f, patch.sampler_p.start01 + 0.02f, 1.0f);
                    if (enc == 2) patch.sampler_p.reverse   = (delta > 0);
                    if (enc == 3) {
                        if (fn_held) patch.sampler_p.loop = (delta > 0);
                        else         patch.sampler_p.warp = (delta > 0);
                    }
                }
                patch_dirty = true;
            }
            break;

        case VIEW_MOD:
            if (enc == 4) {
                if (fn_held) {
                    if (mod_tab == 1) patch.mod_env_target = (ModTarget)(((int)patch.mod_env_target + (delta > 0 ? 1 : -1) + MOD_TARGET_COUNT) % MOD_TARGET_COUNT);
                    if (mod_tab == 2) patch.lfo.target     = (ModTarget)(((int)patch.lfo.target + (delta > 0 ? 1 : -1) + MOD_TARGET_COUNT) % MOD_TARGET_COUNT);
                    patch_dirty = true;
                } else {
                    mod_tab = (uint8_t)((mod_tab + (delta > 0 ? 1 : 2)) % 3);
                }
            } else if (mod_tab == 0 || mod_tab == 1) {
                AdsrParams& E = (mod_tab == 0) ? patch.amp_env : patch.mod_env;
                if (enc == 0) E.attack  = dsp::clampf(E.attack  + step * 0.6f, 0.002f, 2.5f);
                if (enc == 1) E.decay   = dsp::clampf(E.decay   + step * 0.8f, 0.01f,  3.0f);
                if (enc == 2) {
                    if (mod_tab == 1 && fn_held) patch.mod_env_depth = dsp::clampf(patch.mod_env_depth + step * 1.4f, -1.0f, 1.0f);
                    else E.sustain = dsp::clampf(E.sustain + step, 0.0f, 1.0f);
                }
                if (enc == 3) {
                    if (mod_tab == 1 && !fn_held) patch.mod_env_depth = dsp::clampf(patch.mod_env_depth + step * 1.4f, -1.0f, 1.0f);
                    else E.release = dsp::clampf(E.release + step * 0.9f, 0.01f, 4.0f);
                }
                patch_dirty = true;
            } else {
                if (enc == 0) patch.lfo.rate   = dsp::clampf(patch.lfo.rate + delta * (fn_held ? 0.1f : 0.4f), 0.1f, 18.0f);
                if (enc == 1) patch.lfo.depth  = dsp::clampf(patch.lfo.depth + step * 1.3f, -1.0f, 1.0f);
                if (enc == 2) patch.lfo.shape  = (LfoShape)(((int)patch.lfo.shape + (delta > 0 ? 1 : -1) + LFO_COUNT) % LFO_COUNT);
                if (enc == 3) patch.lfo.target = (ModTarget)(((int)patch.lfo.target + (delta > 0 ? 1 : -1) + MOD_TARGET_COUNT) % MOD_TARGET_COUNT);
                patch_dirty = true;
            }
            break;

        case VIEW_FILTER:
            if (enc == 4) patch.filter.mode = (FilterMode)(((int)patch.filter.mode + (delta > 0 ? 1 : -1) + FILT_COUNT) % FILT_COUNT);
            if (enc == 0) patch.filter.cutoff   = dsp::clampf(patch.filter.cutoff + step, 0.0f, 1.0f);
            if (enc == 1) patch.filter.res      = dsp::clampf(patch.filter.res + step, 0.0f, 0.96f);
            if (enc == 2) patch.filter.drive    = dsp::clampf(patch.filter.drive + step, 0.0f, 1.0f);
            if (enc == 3) patch.filter.keytrack = dsp::clampf(patch.filter.keytrack + step, 0.0f, 1.0f);
            patch_dirty = true;
            break;

        case VIEW_EQ_FX:
            if (enc == 4) {
                eq_tab = (uint8_t)((eq_tab + (delta > 0 ? 1 : 2)) % 3);
            } else if (eq_tab == 0) {
                if (enc == 0) eq_fx.eq_low_db  = dsp::clampf(eq_fx.eq_low_db  + delta * 0.5f, -12.0f, 12.0f);
                if (enc == 1) eq_fx.eq_mid_db  = dsp::clampf(eq_fx.eq_mid_db  + delta * 0.5f, -12.0f, 12.0f);
                if (enc == 2) eq_fx.eq_high_db = dsp::clampf(eq_fx.eq_high_db + delta * 0.5f, -12.0f, 12.0f);
                if (enc == 3) eq_fx.eq_mid_hz  = dsp::clampf(eq_fx.eq_mid_hz  + delta * 80.0f, 250.0f, 4500.0f);
                patch_dirty = true;
            } else if (eq_tab == 1) {
                if (enc == 0) eq_fx.delay_mix  = dsp::clampf(eq_fx.delay_mix  + step, 0.0f, 0.90f);
                if (enc == 1) eq_fx.delay_time = dsp::clampf(eq_fx.delay_time + step * 0.4f, 0.05f, 0.84f);
                if (enc == 2) eq_fx.delay_fb   = dsp::clampf(eq_fx.delay_fb   + step, 0.0f, 0.86f);
                if (enc == 3) eq_fx.tape_sat   = dsp::clampf(eq_fx.tape_sat   + step, 0.0f, 1.0f);
                patch_dirty = true;
            } else {
                if (enc == 0) eq_fx.reverb_mix  = dsp::clampf(eq_fx.reverb_mix  + step, 0.0f, 0.85f);
                if (enc == 1) eq_fx.reverb_size = dsp::clampf(eq_fx.reverb_size + step, 0.0f, 1.0f);
                if (enc == 2) eq_fx.tape_sat    = dsp::clampf(eq_fx.tape_sat    + step, 0.0f, 1.0f);
                if (enc == 3) patch.master_gain = dsp::clampf(patch.master_gain + step, 0.1f, 1.0f);
                patch_dirty = true;
            }
            break;

        case VIEW_TAPE: {
            TapeFxClip* fx = tape.active_fx_clip();
            TapeClip* c = tape.active_clip();
            if (enc == 4) {
                if (fn_held) fn_scrolled = true;
                int32_t scrub_samps = delta * (fn_held ? 6000 : 12000);
                tape.scrub(scrub_samps);
            } else if (fx && !tape.recording) {
                if (enc >= 0 && enc < 4) {
                    if (tape.set_active_fx_param(enc, step * 1.3f)) project_dirty = true;
                }
            } else if (c && !tape.recording) {
                if (enc == 0) {
                    c->speed = dsp::clampf(c->speed + delta * (fn_held ? 0.01f : 0.05f), 0.25f, 4.0f);
                    c->len_frames = (uint32_t)((float)c->pool_len / c->speed);
                    if (c->len_frames < 512u) c->len_frames = 512u;
                    tape.selected_clip_param = 0;
                }
                if (enc == 1) { c->gain = dsp::clampf(c->gain + step * 2.0f, 0.0f, 2.0f); tape.selected_clip_param = 1; }
                if (enc == 2) { c->pan  = dsp::clampf(c->pan  + step * 1.5f, -1.0f, 1.0f); tape.selected_clip_param = 2; }
                if (enc == 3) {
                    if (fn_held) { c->reverse = (delta < 0); tape.selected_clip_param = 4; }
                    else         { c->fade_ms = dsp::clampf(c->fade_ms + delta * 10.0f, 2.0f, 500.0f); tape.selected_clip_param = 3; }
                }
                project_dirty = true;
            } else {
                /* Aligned with Clip knobs: A=SPD, B=VOL, C=POS, D=LOOP (TYPE also always scrubs!) */
                if (enc == 0) { tape.tape_speed = dsp::clampf(tape.tape_speed + delta * 0.05f, -4.0f, 4.0f); project_dirty = true; }
                if (enc == 1) {
                    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                        if ((tape.track_sel_mask >> t) & 1u) {
                            tape.track_vol[t] = dsp::clampf(tape.track_vol[t] + step * 2.0f, 0.0f, 2.0f);
                        }
                    }
                    project_dirty = true;
                }
                if (enc == 2) tape.scrub(delta * 12000);
                if (enc == 3) { tape.step_loop_mode(delta > 0 ? +1 : -1); project_dirty = true; }
            }
            break;
        }

        case VIEW_SEQ:
            if (enc == 0) { seq.step_div = (uint8_t)dsp::clampi((int)seq.step_div + (delta > 0 ? 1 : -1), 0, 3); project_dirty = true; }
            if (enc == 1) { seq.swing    = dsp::clampf(seq.swing + step * 0.6f, 0.0f, 0.45f); project_dirty = true; }
            if (enc == 2) { seq.gate     = dsp::clampf(seq.gate + step, 0.10f, 0.98f); project_dirty = true; }
            if (enc == 3) { tape.bpm     = dsp::clampf(tape.bpm + delta * 1.0f, 40.0f, 240.0f); project_dirty = true; }
            if (enc == 4) { seq.step_rec = (delta > 0); project_dirty = true; }
            break;

        case VIEW_MEM:
            if (enc == 4 || enc == 1) {
                mem_tab = (uint8_t)((mem_tab + (delta > 0 ? 1 : 2)) % 3);
                mem_sel = 0;
            } else if (enc == 0) {
                int max_n = (mem_tab == 0) ? MAX_PATCHES : ((mem_tab == 1) ? MAX_SAMPLES : 1);
                if (max_n > 1) mem_sel = (uint8_t)((mem_sel + (delta > 0 ? 1 : max_n - 1)) % max_n);
            }
            break;

        case VIEW_SONGS:
            if (enc == 4 || enc == 0) {
                if (proj_mode == 0) proj_action_sel = (uint8_t)((proj_action_sel + (delta > 0 ? 1 : 4)) % 5);
                else                proj_list_sel   = (uint8_t)((proj_list_sel   + (delta > 0 ? 1 : MAX_SONGS)) % (MAX_SONGS + 1));
            } else if (enc == 3) {
                settings.auto_recovery = (delta > 0);
            }
            break;

        case VIEW_SETTINGS:
            /* Direct 1-knob-per-setting: TYPE=TEMPO, A=AUX/MIC (FN+A=MON), B=MIDI CH, C=VEL CURVE (FN+C=STYLE), D=AUTO SAVE */
            if (enc == 4) tape.bpm = dsp::clampf(tape.bpm + delta * (fn_held ? 0.5f : 1.0f), 40.0f, 240.0f);
            if (enc == 0) {
                if (fn_held) {
                    settings.aux_monitor = (delta > 0);
                    usb_monitor          = (delta > 0);
                } else {
                    settings.aux_in_gain = dsp::clampf(settings.aux_in_gain + step, 0.0f, 1.0f);
                }
            }
            if (enc == 1) settings.midi_channel = (uint8_t)dsp::clampi((int)settings.midi_channel + delta, 1, 16);
            if (enc == 2) {
                if (fn_held) {
                    settings.ui_style = (delta > 0) ? STYLE_MINIMAL : STYLE_RETRO;
                } else {
                    int vc = dsp::clampi((int)settings.vel_curve + (delta > 0 ? 1 : -1), 0, (int)VEL_COUNT - 1);
                    settings.vel_curve = (VelocityCurve)vc;
                }
            }
            if (enc == 3) settings.auto_recovery = (delta > 0);
            break;

        default: break;
    }
}

void GrooveboxApp::tick(const InputFrame& in) {
    auto pressed  = [&](ButtonId b) { return ((in.btn_pressed_mask  >> b) & 1u) != 0u; };
    auto released = [&](ButtonId b) { return ((in.btn_released_mask >> b) & 1u) != 0u; };
    auto held     = [&](ButtonId b) { return ((in.btn_held_mask     >> b) & 1u) != 0u; };

    fn_held = held(BTN_FN);

    /* Sync TLV320AIC3106 hardware Aux/Mic Preamp + MICBIAS whenever AUX GAIN changes! */
    if (fabsf(settings.aux_in_gain - last_hw_aux_gain_) > 0.008f) {
        elz_hw_set_aux_gain(settings.aux_in_gain);
        last_hw_aux_gain_ = settings.aux_in_gain;
    }

    /* ---------- MODAL INTERCEPTION (Name Editor, Unsaved Prompt, Delete Confirm) ---------- */
    if (active_popup == POPUP_NAME_EDITOR) {
        if (pressed(BTN_REC))  { commit_name_editor(); return; }
        if (pressed(BTN_CLR)) {
            int len = 0; while (name_buf[len] && len < 12) len++;
            if (len > 1 && name_cursor == (uint8_t)(len - 1)) {
                name_buf[len - 1] = '\0';
                name_cursor = (uint8_t)(len - 2);
            } else {
                name_kind = NAME_NONE;
                pending_load_idx = -1;
                active_popup = POPUP_NONE;
            }
            return;
        }
        if (pressed(BTN_UP))    handle_encoder(0, +1, in.now_ms);
        if (pressed(BTN_DOWN))  handle_encoder(0, -1, in.now_ms);
        if (pressed(BTN_PLUS))  handle_plus_minus(+1, in.now_ms);
        if (pressed(BTN_MINUS)) handle_plus_minus(-1, in.now_ms);
        for (int e = 0; e < NUM_ENCODERS; e++) if (in.enc_delta[e] != 0) handle_encoder(e, in.enc_delta[e], in.now_ms);
        return;
    }

    if (active_popup == POPUP_UNSAVED_PROMPT) {
        if (pressed(BTN_CLR)) {
            /* Discard unsaved changes & load target immediately! */
            int tgt = pending_load_idx;
            bool is_smp = unsaved_is_sample;
            pending_load_idx = -1;
            active_popup = POPUP_NONE;
            if (tgt >= 0) {
                if (is_smp) (void)load_sample_slot(tgt);
                else        load_patch_slot(tgt);
            }
            return;
        }
        if (pressed(BTN_REC)) {
            /* Save current patch/sample first (opening Name Editor!), then auto-load pending_load_idx! */
            if (unsaved_is_sample) {
                int free_s = find_free_sample_slot();
                char defn[12] = {'M','I','C','_','0',(char)('0' + free_s),'\0'};
                open_name_editor(NAME_SAMPLE_SAVE_NEW, free_s, defn);
            } else {
                int free_p = find_free_patch_slot();
                char defn[12] = {'P','A','T','_','0',(char)('1' + (free_p % 9)),'\0'};
                open_name_editor(NAME_PATCH_SAVE_NEW, free_p, defn);
            }
            return;
        }
        return;
    }

    if (active_popup == POPUP_CONFIRM_DELETE) {
        if (pressed(BTN_REC)) {
            if (del_kind == DEL_PROJECT) (void)delete_project(del_target_idx);
            else if (del_kind == DEL_PATCH)  (void)delete_patch_slot(del_target_idx);
            else if (del_kind == DEL_SAMPLE) (void)delete_sample_slot(del_target_idx);
            del_kind = DEL_NONE;
            active_popup = POPUP_NONE;
            return;
        }
        if (pressed(BTN_CLR)) {
            del_kind = DEL_NONE;
            active_popup = POPUP_NONE;
            return;
        }
        return;
    }

    /* 1. Left-side 7 View Buttons + LOOP / PTN / MEM */
    if (pressed(BTN_VIEW_1)) { active_view = VIEW_ENGINE;   active_popup = POPUP_NONE; }
    if (pressed(BTN_VIEW_2)) { active_view = VIEW_LAYERS;   active_popup = POPUP_NONE; }
    if (pressed(BTN_VIEW_3)) { active_view = VIEW_MOD;      active_popup = POPUP_NONE; }
    if (pressed(BTN_VIEW_4)) { active_view = VIEW_FILTER;   active_popup = POPUP_NONE; }
    if (pressed(BTN_VIEW_5)) { active_view = VIEW_SETTINGS; active_popup = POPUP_NONE; }
    if (pressed(BTN_VIEW_6)) {
        active_view = VIEW_SONGS;
        active_popup = POPUP_NONE;
        proj_status_str[0] = '\0';
        bool has_active = (active_song_idx >= 0 && active_song_idx < MAX_SONGS && songs[active_song_idx].occupied);
        proj_mode = has_active ? 0u : 1u;
        if (!has_active) proj_list_sel = 0u;
    }
    if (pressed(BTN_VIEW_7)) { active_view = VIEW_EQ_FX;    active_popup = POPUP_NONE; }
    if (pressed(BTN_LOOP))   {
        if (active_view == VIEW_TAPE && active_popup == POPUP_NONE) {
            int nxt = ((int)tape.loop_mode + 1) % (int)LOOP_COUNT;
            tape.set_loop_mode((TapeLoopMode)nxt);
            project_dirty = true;
        } else {
            active_view = VIEW_TAPE;
            active_popup = POPUP_NONE;
        }
    }
    if (pressed(BTN_PTN))    { active_view = VIEW_SEQ;      active_popup = POPUP_NONE; }
    if (pressed(BTN_MEM))    { active_view = VIEW_MEM;      active_popup = POPUP_NONE; mem_status_str[0] = '\0'; }

    /* 2. Metronome Popup Toggle */
    if (pressed(BTN_METRONOME)) {
        active_popup = (active_popup == POPUP_METRONOME) ? POPUP_NONE : POPUP_METRONOME;
    }

    /* 3. SAVE Button: Instant Context Save to SD Card! */
    if (pressed(BTN_SAVE)) {
        if (active_view == VIEW_TAPE || active_view == VIEW_SONGS || active_view == VIEW_SEQ) {
            (void)save_project(active_song_idx);
        } else if (active_view == VIEW_MEM && mem_tab == 1) {
            int cur_s = (int)(mem_sel % MAX_SAMPLES);
            int target_s = (cur_s >= 1) ? cur_s : find_free_sample_slot();
            char defn[16];
            if (samples[target_s].occupied && samples[target_s].name[0]) copy_str(defn, 16, samples[target_s].name);
            else { defn[0]='S'; defn[1]='M'; defn[2]='P'; defn[3]='_'; defn[4]='0'; defn[5]=(char)('0' + target_s); defn[6]='\0'; }
            open_name_editor(NAME_SAMPLE_SAVE_NEW, target_s, defn);
        } else if (active_view == VIEW_ENGINE && (patch.engine == ENGINE_SAMPLER || patch.engine == ENGINE_DRUM_SLICER) && (sample_dirty || fn_held)) {
            int free_s = find_free_sample_slot();
            char defn[12] = {'S','M','P','_','0',(char)('0' + free_s),'\0'};
            open_name_editor(NAME_SAMPLE_SAVE_NEW, free_s, defn);
        } else {
            int slot = (active_patch_idx >= 0 && !patches[active_patch_idx].is_factory) ? active_patch_idx : find_free_patch_slot();
            char defn[16];
            if (patches[slot].occupied && patches[slot].name[0]) copy_str(defn, 16, patches[slot].name);
            else { defn[0]='P'; defn[1]='A'; defn[2]='T'; defn[3]='_'; defn[4]='0'; defn[5]=(char)('1'+(slot%9)); defn[6]='\0'; }
            open_name_editor(NAME_PATCH_SAVE_NEW, slot, defn);
        }
    }

    /* 4. Octave - / + */
    if (pressed(BTN_OCT_DOWN)) {
        octave = (int8_t)dsp::clampi((int)octave - 1, -2, 2);
        note_q_.push(NoteEvent{CMD_ALL_NOTES_OFF, 0u, 0u, 0u});
    }
    if (pressed(BTN_OCT_UP)) {
        octave = (int8_t)dsp::clampi((int)octave + 1, -2, 2);
        note_q_.push(NoteEvent{CMD_ALL_NOTES_OFF, 0u, 0u, 0u});
    }

    /* 5. Redesigned Looper Controls + Track Selection + FX Lane */
    const bool clr_held  = held(BTN_CLR);
    const bool menu_held = held(BTN_MENU);
    clr_held_  = clr_held;
    menu_held_ = menu_held;

    if (pressed(BTN_CLR)) {
        clr_combo_used = false;
        /* FN + CLR over a clip on TAPE cuts (lifts) that whole clip into the lifted bar! */
        if (fn_held && active_view == VIEW_TAPE && !tape.has_selection) {
            if (tape.cut_hovered_clip()) {
                fn_combo_used = true;
                clr_combo_used = true;
                project_dirty = true;
            }
        }
    }
    if (pressed(BTN_MENU)) menu_combo_used = false;
    if (pressed(BTN_FN)) {
        fn_scrolled = false;
        fn_combo_used = false;
        if (active_view == VIEW_TAPE) {
            if (fn_tap_armed && (in.now_ms - fn_last_tap_ms) < 380u) {
                const TapeClip* hover = tape.active_clip();
                if (hover) {
                    if (!tape.clipboard_has) {
                        /* Double-tap FN #1 over clip -> select & copy whole clip immediately! */
                        (void)tape.select_and_copy_hovered_clip();
                    } else {
                        /* Double-tap FN #2 over clip -> paste copied clip right at the back of hovered clip! */
                        uint32_t paste_pos = hover->start_frame + hover->len_frames;
                        if (tape.paste_clipboard_at(paste_pos, false)) {
                            tape.clipboard_has = false;
                            tape.clipboard_is_cut = false;
                            tape.set_playhead_frame(paste_pos);
                            project_dirty = true;
                        }
                    }
                    fn_combo_used = true;
                    fn_tap_armed  = false;
                } else {
                    fn_tap_armed   = true;
                    fn_last_tap_ms = in.now_ms;
                    tape.begin_selection();
                }
            } else {
                fn_tap_armed   = true;
                fn_last_tap_ms = in.now_ms;
                tape.begin_selection();
            }
        }
    }
    if (released(BTN_FN)) {
        if (active_view == VIEW_TAPE) {
            if (fn_scrolled && !fn_combo_used) {
                tape.end_selection();
                fn_tap_armed = false;
            } else {
                tape.selecting = false;
                if (fn_combo_used) fn_tap_armed = false;
            }
        }
    }

    /* Track buttons 1..4 */
    uint8_t cur_trk_held = 0;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        ButtonId tb = (ButtonId)(BTN_TRK_1 + t);
        if (held(tb)) cur_trk_held |= (uint8_t)(1u << t);

        if (pressed(tb)) {
            bool was_tape = (active_view == VIEW_TAPE);
            active_view = VIEW_TAPE;
            active_popup = POPUP_NONE;

            /* User spec: tapping 1/2/3/4 while recording on OK also stops recording & tape! */
            if (was_tape && (tape.recording || tape.countin_active) && trk_rec_held < 0) {
                tape.stop_record_and_transport();
                project_dirty = true;
                trk_down_ms[t] = 0u;
                continue;
            }

            if (clr_held) {
                tape.clear_track((uint8_t)t);
                clr_combo_used = true;
                project_dirty = true;
            } else if (menu_held) {
                tape.add_whole_track_fx((uint8_t)t);
                menu_combo_used = true;
                project_dirty = true;
            } else if (fn_held) {
                fn_combo_used = true;
                tape.track_mute_mask ^= (uint8_t)(1u << t);
            } else {
                if (was_tape && (in.now_ms - trk_last_tap_ms[t]) < 340u) {
                    tape.snap_all_to_zero();
                    trk_last_tap_ms[t] = 0u;
                } else {
                    trk_last_tap_ms[t] = in.now_ms;
                }
                if (held_trk_mask == 0u) tape.track_sel_mask = (uint8_t)(1u << t);
                else                     tape.track_sel_mask |= (uint8_t)(1u << t);
                if (was_tape) {
                    tape.mark_preroll_anchor();
                    trk_down_ms[t] = (in.now_ms != 0u) ? in.now_ms : 1u;
                } else {
                    trk_down_ms[t] = 0u; /* Tapping 1..4 from another view only switches to Looper */
                }
            }
        }

        if (active_view == VIEW_TAPE && held(tb) && !clr_held && !menu_held && !fn_held && trk_down_ms[t] > 0u) {
            if (trk_rec_held < 0 && !tape.recording && !tape.countin_active && (in.now_ms - trk_down_ms[t]) >= 110u) {
                trk_rec_held = (int8_t)t;
                tape.start_record_on_track((uint8_t)t, true);
                project_dirty = true;
            }
        }

        if (released(tb)) {
            trk_down_ms[t] = 0u;
            if (trk_rec_held == t) {
                trk_rec_held = -1;
                tape.stop_record_and_transport();
            }
        }
    }
    held_trk_mask = cur_trk_held;

    /* Track ALL button */
    if (pressed(BTN_TRK_ALL)) {
        bool was_tape = (active_view == VIEW_TAPE);
        active_view = VIEW_TAPE;
        active_popup = POPUP_NONE;
        if (was_tape && (tape.recording || tape.countin_active) && trk_rec_held < 0) {
            tape.stop_record_and_transport();
            project_dirty = true;
        } else if (clr_held) {
            tape.clear_all_tracks();
            clr_combo_used = true;
            project_dirty = true;
        } else if (menu_held) {
            tape.add_whole_all_fx();
            menu_combo_used = true;
            project_dirty = true;
        } else if (fn_held) {
            fn_combo_used = true;
            tape.track_mute_mask = 0u;
        } else {
            if (was_tape && (in.now_ms - all_last_tap_ms) < 340u) {
                tape.snap_all_to_zero();
                all_last_tap_ms = 0u;
            } else {
                all_last_tap_ms = in.now_ms;
            }
            tape.track_sel_mask = 0x0Fu;
        }
    }

    if (pressed(BTN_MUTE)) {
        tape.track_mute_mask ^= tape.track_sel_mask;
        project_dirty = true;
    }

    /* CLR button action fires on RELEASE */
    if (released(BTN_CLR) && !clr_combo_used) {
        if (active_view == VIEW_TAPE) {
            if (tape.fx_placing)          tape.cancel_fx_place();
            else if (tape.has_selection)  tape.clear_selection();
            else if (tape.clipboard_has)  { tape.clipboard_has = false; tape.clipboard_is_cut = false; }
            else if (tape.delete_at_playhead()) project_dirty = true;
        } else if (active_view == VIEW_SEQ) {
            note_q_.push(NoteEvent{CMD_SEQ_CLEAR, 0u, 0u, 0u});
            project_dirty = true;
        } else if (active_view == VIEW_SONGS && proj_mode == 1) {
            if (active_song_idx >= 0 && active_song_idx < MAX_SONGS && songs[active_song_idx].occupied) {
                proj_mode = 0; /* Back from Project Switcher to Project Hub only if an active project exists */
            }
        }
    }

    /* Hamburger MENU button: FX Lane placement on VIEW_TAPE */
    if (released(BTN_MENU) && !menu_combo_used) {
        if (active_view == VIEW_TAPE) {
            if (!tape.fx_placing) tape.begin_fx_place();
            else if (tape.finish_fx_place()) project_dirty = true;
        }
    }

    /* UP / DOWN navigation */
    if (pressed(BTN_UP)) {
        if (active_view == VIEW_TAPE) {
            if (tape.cycle_active_fx_type(-1)) project_dirty = true;
        } else if (active_view == VIEW_SONGS) {
            if (proj_mode == 0) proj_action_sel = (uint8_t)((proj_action_sel + 4) % 5);
            else                proj_list_sel   = (uint8_t)((proj_list_sel + MAX_SONGS) % (MAX_SONGS + 1));
        } else if (active_view == VIEW_MEM) {
            int max_n = (mem_tab == 0) ? MAX_PATCHES : ((mem_tab == 1) ? MAX_SAMPLES : 1);
            if (max_n > 1) mem_sel = (uint8_t)((mem_sel + max_n - 1) % max_n);
        }
    }
    if (pressed(BTN_DOWN)) {
        if (active_view == VIEW_TAPE) {
            if (tape.cycle_active_fx_type(+1)) project_dirty = true;
        } else if (active_view == VIEW_SONGS) {
            if (proj_mode == 0) proj_action_sel = (uint8_t)((proj_action_sel + 1) % 5);
            else                proj_list_sel   = (uint8_t)((proj_list_sel + 1) % (MAX_SONGS + 1));
        } else if (active_view == VIEW_MEM) {
            int max_n = (mem_tab == 0) ? MAX_PATCHES : ((mem_tab == 1) ? MAX_SAMPLES : 1);
            if (max_n > 1) mem_sel = (uint8_t)((mem_sel + 1) % max_n);
        }
    }

    /* 6. Transport PLAY & View-Specific OK (BTN_REC) */
    if (pressed(BTN_PLAY)) {
        if (active_popup == POPUP_METRONOME) {
            metro.enabled = !metro.enabled;
        } else if (active_view == VIEW_SEQ) {
            if (seq.playing) note_q_.push(NoteEvent{CMD_SEQ_STOP, 0u, 0u, 0u});
            else             note_q_.push(NoteEvent{CMD_SEQ_START_LATCH, 0u, 0u, 0u});
        } else {
            tape.toggle_play();
        }
    }

    if (pressed(BTN_REC)) {
        if (active_view == VIEW_ENGINE && (patch.engine == ENGINE_SAMPLER || patch.engine == ENGINE_DRUM_SLICER)) {
            if (!sound.sample_buf().is_recording) {
                sound.sample_buf().rec_pos = 0;
                sound.sample_buf().length  = 0;
                sound.sample_buf().is_recording = true;
                /* Sample from Tape: auto-start Tape playback cleanly when OK is pressed! */
                if (sample_src == 1 && !tape.playing) {
                    tape.playing = true;
                    tape_started_by_smp = true;
                }
            } else {
                sound.sample_buf().is_recording = false;
                if (tape_started_by_smp) {
                    tape.playing = false;
                    tape_started_by_smp = false;
                }
                sound.sample_buf().normalize_recorded();
                patch.sampler_p.start01 = 0.0f;
                patch.sampler_p.end01   = 1.0f;
                sample_dirty = true;
                has_live_sample = true;
            }
        } else if (active_view == VIEW_SEQ) {
            seq.step_rec = !seq.step_rec;
        } else if (active_view == VIEW_TAPE) {
            if (tape.recording || tape.countin_active) {
                tape.stop_record_and_transport();
                project_dirty = true;
            } else {
                uint8_t ci = metro.countin_beats;
                tape.start_record(ci > 0, ci);
                project_dirty = true;
            }
        } else if (active_view == VIEW_SONGS) {
            /* PROJECT View OK Actions! */
            if (proj_mode == 0) {
                if (active_song_idx < 0 || active_song_idx >= MAX_SONGS || !songs[active_song_idx].occupied) {
                    proj_mode = 1;
                    proj_list_sel = 0;
                } else {
                    switch (proj_action_sel) {
                        case 0: (void)save_project(active_song_idx); break;
                        case 1: open_name_editor(NAME_PROJECT_RETITLE, active_song_idx, songs[active_song_idx].name); break;
                        case 2: proj_mode = 1; proj_list_sel = (uint8_t)(active_song_idx + 1); break;
                        case 3: (void)export_project_wav(active_song_idx); break;
                        case 4: del_kind = DEL_PROJECT; del_target_idx = active_song_idx; active_popup = POPUP_CONFIRM_DELETE; break;
                    }
                }
            } else {
                if (proj_list_sel == 0) {
                    if (create_new_project(-1)) {
                        proj_mode = 0;
                        proj_action_sel = 0;
                    }
                } else {
                    int slot = (int)proj_list_sel - 1;
                    if (songs[slot].occupied) {
                        if (load_project(slot)) {
                            proj_mode = 0;
                            proj_action_sel = 0;
                        }
                    } else {
                        if (create_new_project(slot)) {
                            proj_mode = 0;
                            proj_action_sel = 0;
                        }
                    }
                }
            }
        } else if (active_view == VIEW_MEM) {
            /* MEM View OK Actions: Select Patch or Sample (prompting if current has unsaved changes!) */
            if (mem_tab == 0) {
                int slot = (int)(mem_sel % MAX_PATCHES);
                if (patches[slot].occupied) {
                    if (patch_dirty) {
                        unsaved_is_sample = false;
                        pending_load_idx  = slot;
                        active_popup      = POPUP_UNSAVED_PROMPT;
                    } else {
                        load_patch_slot(slot);
                    }
                } else {
                    /* Empty slot -> name & save current patch right into it! */
                    char defn[12] = {'P','A','T','_','0',(char)('1' + (slot % 9)),'\0'};
                    open_name_editor(NAME_PATCH_SAVE_NEW, slot, defn);
                }
            } else if (mem_tab == 1) {
                int slot = (int)(mem_sel % MAX_SAMPLES);
                if (samples[slot].occupied) {
                    if (sample_dirty) {
                        unsaved_is_sample = true;
                        pending_load_idx  = slot;
                        active_popup      = POPUP_UNSAVED_PROMPT;
                    } else {
                        (void)load_sample_slot(slot);
                    }
                } else if (slot > 0) {
                    char defn[12] = {'S','M','P','_','0',(char)('0' + slot),'\0'};
                    open_name_editor(NAME_SAMPLE_SAVE_NEW, slot, defn);
                }
            }
        }
    }

    /* 7. X / Y Editing (View-Scoped: Sampler SRC toggle + Tape + Seq + MEM Patch/Sample Delete & Rename!) */
    if (pressed(BTN_X)) {
        if (active_view == VIEW_ENGINE && (patch.engine == ENGINE_SAMPLER || patch.engine == ENGINE_DRUM_SLICER)) {
            sample_src = (uint8_t)(sample_src ^ 1u); /* Toggle 0=EXT (USB/Mic/Aux) <-> 1=TAPE (Sample from Tape!) */
        } else if (active_view == VIEW_TAPE) {
            if (fn_held) { fn_combo_used = true; (void)tape.undo(); }
            else if (tape.has_selection) { (void)tape.copy_selection(); }
            else { if (tape.split_at_playhead()) project_dirty = true; }
        } else if (active_view == VIEW_SEQ) {
            if (fn_held) note_q_.push(NoteEvent{CMD_SEQ_CLEAR, 0u, 0u, 0u});
            else         seq.pop_step();
            project_dirty = true;
        } else if (active_view == VIEW_SONGS && proj_mode == 1 && proj_list_sel > 0) {
            int s = (int)proj_list_sel - 1;
            if (songs[s].occupied) {
                del_kind = DEL_PROJECT;
                del_target_idx = s;
                active_popup = POPUP_CONFIRM_DELETE;
            }
        } else if (active_view == VIEW_MEM) {
            if (mem_tab == 0 && patches[mem_sel % MAX_PATCHES].occupied) {
                del_kind = DEL_PATCH;
                del_target_idx = (int)(mem_sel % MAX_PATCHES);
                active_popup = POPUP_CONFIRM_DELETE;
            } else if (mem_tab == 1 && (mem_sel % MAX_SAMPLES) > 0 && samples[mem_sel % MAX_SAMPLES].occupied) {
                del_kind = DEL_SAMPLE;
                del_target_idx = (int)(mem_sel % MAX_SAMPLES);
                active_popup = POPUP_CONFIRM_DELETE;
            }
        }
    }
    if (pressed(BTN_Y)) {
        if (active_view == VIEW_TAPE) {
            if (fn_held) {
                fn_combo_used = true;
                (void)tape.redo();
            } else if (tape.has_selection) {
                /* Y with a range selected cuts (lifts) that exact segment into the lifted bar above! */
                if (tape.cut_selection()) project_dirty = true;
            } else if (tape.clipboard_has) {
                if (tape.paste_clipboard()) {
                    tape.clipboard_has = false;
                    tape.clipboard_is_cut = false;
                    project_dirty = true;
                }
            } else {
                tape.cycle_snap_mode();
                project_dirty = true;
            }
        } else if (active_view == VIEW_SEQ) {
            seq.push_rest();
            project_dirty = true;
        } else if (active_view == VIEW_SONGS && proj_mode == 1 && proj_list_sel > 0) {
            int s = (int)proj_list_sel - 1;
            if (songs[s].occupied) {
                open_name_editor(NAME_PROJECT_RETITLE, s, songs[s].name);
            }
        } else if (active_view == VIEW_MEM) {
            if (mem_tab == 0 && patches[mem_sel % MAX_PATCHES].occupied) {
                int s = (int)(mem_sel % MAX_PATCHES);
                open_name_editor(NAME_PATCH_RENAME, s, patches[s].name);
            } else if (mem_tab == 1 && samples[mem_sel % MAX_SAMPLES].occupied) {
                int s = (int)(mem_sel % MAX_SAMPLES);
                open_name_editor(NAME_SAMPLE_RENAME, s, samples[s].name);
            }
        }
    }

    if (pressed(BTN_PLUS))  handle_plus_minus(+1, in.now_ms);
    if (pressed(BTN_MINUS)) handle_plus_minus(-1, in.now_ms);

    for (int e = 0; e < NUM_ENCODERS; e++) {
        if (in.enc_delta[e] != 0) handle_encoder(e, in.enc_delta[e], in.now_ms);
    }

    peak_out_l *= 0.84f;
    peak_out_r *= 0.84f;
    peak_in_l  *= 0.84f;
    peak_in_r  *= 0.84f;
}

void GrooveboxApp::audio_process(const float* aux_in_l, const float* aux_in_r,
                                 float* out_l, float* out_r, uint32_t nframes) {
    NoteEvent ev;
    while (note_q_.pop(ev)) {
        switch (ev.is_on) {
            case CMD_NOTE_ON:         sound.note_on(ev.note, ev.velocity); break;
            case CMD_NOTE_OFF:        sound.note_off(ev.note); break;
            case CMD_ALL_NOTES_OFF:   sound.all_notes_off(); break;
            case CMD_SEQ_HOLD_DOWN:   seq.hold_key_down(ev.note); break;
            case CMD_SEQ_HOLD_UP:     seq.hold_key_up(ev.note, sound); break;
            case CMD_SEQ_START_LATCH: seq.start_latched_play(); break;
            case CMD_SEQ_STOP:        seq.stop(sound); break;
            case CMD_SEQ_QUEUE_TR:    seq.queue_transpose_on_repeat(ev.note); break;
            case CMD_SEQ_CLEAR:       seq.stop(sound); seq.clear_sequence(); break;
            case CMD_FX_CLEAR:        fx_proc.clear_tails(); break;
            default: break;
        }
    }

    seq.process_block(sound, tape.bpm, nframes);
    sound.set_velocity_curve(settings.vel_curve);
    /* When sampling EXT (USB/Aux/Mic), record directly from aux_in; when sampling TAPE, record post-tape below! */
    const float* smp_in_l = (sample_src == 0) ? aux_in_l : nullptr;
    const float* smp_in_r = (sample_src == 0) ? aux_in_r : nullptr;
    sound.process(patch, smp_in_l, smp_in_r, tmp_synth_l_, tmp_synth_r_, nframes);
    fx_proc.process(eq_fx, tmp_synth_l_, tmp_synth_r_, nframes);

    float aux_g = (settings.aux_monitor || (usb_audio_rx_active && usb_monitor)) ? 1.0f : 0.0f;
    float in_pk_l = peak_in_l, in_pk_r = peak_in_r;
    for (uint32_t i = 0; i < nframes; i++) {
        float al = aux_in_l ? aux_in_l[i] : 0.0f;
        float ar = aux_in_r ? aux_in_r[i] : 0.0f;
        if (sample_src == 0) {
            float aal = al < 0 ? -al : al;
            float aar = ar < 0 ? -ar : ar;
            if (aal > in_pk_l) in_pk_l = aal;
            if (aar > in_pk_r) in_pk_r = aar;
        }
        tmp_synth_l_[i] += al * aux_g;
        tmp_synth_r_[i] += ar * aux_g;
    }

    tape.process(tmp_synth_l_, tmp_synth_r_, tmp_tape_l_, tmp_tape_r_,
                 nframes, metro.enabled, metro.volume);

    /* Sample from Tape (4-Track Tape mix + all active Tape FX!): record & meter tmp_tape_l_/r! */
    if (sample_src == 1) {
        sound.record_sample_block(tmp_tape_l_, tmp_tape_r_, nframes);
        for (uint32_t i = 0; i < nframes; i++) {
            float tl = tmp_tape_l_[i] < 0 ? -tmp_tape_l_[i] : tmp_tape_l_[i];
            float tr = tmp_tape_r_[i] < 0 ? -tmp_tape_r_[i] : tmp_tape_r_[i];
            if (tl > in_pk_l) in_pk_l = tl;
            if (tr > in_pk_r) in_pk_r = tr;
        }
    }
    peak_in_l = in_pk_l;
    peak_in_r = in_pk_r;

    float pk_l = peak_out_l, pk_r = peak_out_r;
    for (uint32_t i = 0; i < nframes; i++) {
        float ml = dsp::fast_tanh(tmp_synth_l_[i] + tmp_tape_l_[i]);
        float mr = dsp::fast_tanh(tmp_synth_r_[i] + tmp_tape_r_[i]);
        out_l[i] = ml;
        out_r[i] = mr;
        float aol = ml < 0 ? -ml : ml;
        float aor = mr < 0 ? -mr : mr;
        if (aol > pk_l) pk_l = aol;
        if (aor > pk_r) pk_r = aor;
    }
    peak_out_l = pk_l;
    peak_out_r = pk_r;
}

void GrooveboxApp::compute_leds(LedState& out, uint32_t now_ms) const {
    for (int i = 0; i < BTN_COUNT; i++) out.btn[i] = LedRgb{0, 0, 0};
    const bool blink = ((now_ms / 240u) & 1u) != 0u;

    switch (active_view) {
        case VIEW_ENGINE:   out.btn[BTN_VIEW_1] = {0,  0,  15}; break;
        case VIEW_LAYERS:   out.btn[BTN_VIEW_2] = {0,  15, 0};  break;
        case VIEW_MOD:      out.btn[BTN_VIEW_3] = {15, 15, 0};  break;
        case VIEW_FILTER:   out.btn[BTN_VIEW_4] = {15, 0,  0};  break;
        case VIEW_SETTINGS: out.btn[BTN_VIEW_5] = {15, 15, 15}; break;
        case VIEW_SONGS:    out.btn[BTN_VIEW_6] = {15, 0,  15}; break;
        case VIEW_EQ_FX:    out.btn[BTN_VIEW_7] = {0,  15, 15}; break;
        case VIEW_TAPE:     out.btn[BTN_LOOP]   = {15, 15, 0};  break;
        case VIEW_SEQ:      out.btn[BTN_PTN]    = {0,  0,  15}; break;
        case VIEW_MEM:      out.btn[BTN_MEM]    = {15, 15, 15}; break;
        default: break;
    }

    /* Match on-screen col::TRACK[4] palette (Electric Cyan, Hot Pink, Sunset Orange, Cosmic Violet) */
    static const LedRgb TRK_COL[4] = {
        { 0, 15, 15}, /* Track 1: Cyan */
        {15,  0,  6}, /* Track 2: Hot Pink */
        {15,  5,  0}, /* Track 3: Sunset Orange */
        { 6,  0, 15}  /* Track 4: Cosmic Violet */
    };
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        bool sel  = ((tape.track_sel_mask  >> t) & 1u) != 0u;
        bool mute = ((tape.track_mute_mask >> t) & 1u) != 0u;
        if (sel && (tape.recording || tape.countin_active)) {
            out.btn[BTN_TRK_1 + t] = blink ? LedRgb{15, 0, 0} : LedRgb{0, 0, 0};
        } else if (sel) {
            out.btn[BTN_TRK_1 + t] = mute ? LedRgb{0, 0, 0} : TRK_COL[t];
        }
    }
    if (tape.track_sel_mask == 0x0Fu) out.btn[BTN_TRK_ALL] = {15, 15, 15};

    if (tape.playing || seq.playing) out.btn[BTN_PLAY] = {0, 15, 0};
    if (tape.recording || tape.countin_active || sound.sample_buf().is_recording) {
        out.btn[BTN_REC] = blink ? LedRgb{15, 0, 0} : LedRgb{0, 0, 0};
    }
    if (tape.fx_placing || tape.active_fx_clip() != nullptr) {
        out.btn[BTN_MENU] = tape.fx_placing ? (blink ? LedRgb{15, 0, 15} : LedRgb{0, 0, 0}) : LedRgb{0, 15, 15};
    }
    if (tape.has_selection || tape.clipboard_has || active_view == VIEW_MEM) {
        out.btn[BTN_X] = {0, 15, 15};
        out.btn[BTN_Y] = {15, 0, 15};
    }
    if (metro.enabled || active_popup == POPUP_METRONOME) out.btn[BTN_METRONOME] = {15, 15, 0};
    if (octave == -1) out.btn[BTN_OCT_DOWN] = {0,  15, 15};
    if (octave <= -2) out.btn[BTN_OCT_DOWN] = {0,  0,  15};
    if (octave == +1) out.btn[BTN_OCT_UP]   = {15, 15, 0};
    if (octave >= +2) out.btn[BTN_OCT_UP]   = {15, 0,  0};
    if (fn_held)      out.btn[BTN_FN]       = {15, 15, 15};
}

} // namespace elz
