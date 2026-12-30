#pragma once

#include <stdint.h>
#include "../hal/hal_types.h"
#include "../hal/input_events.h"
#include "../hal/storage_hal.h"
#include "../audio/synth_engine.h"
#include "../audio/fx_eq.h"
#include "../audio/sequencer.h"
#include "../tape/tape_engine.h"

namespace elz {

struct MetronomeConfig {
    bool    enabled       = false;
    uint8_t countin_beats = 4;      /* 0, 1, 2, 4, 8 */
    float   volume        = 0.65f;  /* 0..1 */
};

struct SettingsConfig {
    float         aux_in_gain   = 0.0f;   /* 0..1 -> 0 dB clean Line-In (default) .. +54 dB Mic Preamp! */
    uint8_t       midi_channel  = 1;      /* 1..16 */
    uint8_t       brightness    = 85;     /* 10..100% */
    bool          auto_recovery = true;   /* Auto-save state on power off & save actions */
    bool          aux_monitor   = true;   /* Live stereo Aux In thru to Speakers / HP / Line Out L/R */
    UiStyle       ui_style      = STYLE_RETRO;
    VelocityCurve vel_curve     = VEL_LINEAR; /* OFF / SOFT / LIN / HARD / WIDE */
};

struct SongSlotMeta {
    char    name[16];
    bool    occupied;
    float   bpm;
    uint8_t tracks_used_mask;
};

struct PatchSlotMeta {
    char            name[16];
    bool            occupied;
    bool            is_factory;
    bool            has_sample_wav; /* true if SMP/DRM patch owns a saved ELZPS_xx.WAV sample file! */
    EngineType      engine;
    InstrumentPatch patch;
    EqFxParams      eq;
};

struct SampleSlotMeta {
    char     name[16];
    bool     occupied;
    uint32_t length_frames;
};

enum NameEditKind : uint8_t {
    NAME_NONE = 0,
    NAME_PROJECT_RETITLE,
    NAME_PATCH_RENAME,
    NAME_PATCH_SAVE_NEW,
    NAME_SAMPLE_RENAME,
    NAME_SAMPLE_SAVE_NEW,
    NAME_MULTISAMPLE_SAVE
};

enum DeleteKind : uint8_t {
    DEL_NONE = 0,
    DEL_PROJECT,
    DEL_PATCH,
    DEL_SAMPLE
};

class GrooveboxApp {
public:
    void init(int16_t* tape_pool, uint32_t tape_pool_cap,
              int16_t* sample_pool, uint32_t sample_pool_cap,
              int16_t* multi_pool = nullptr, uint32_t multi_pool_cap = 0u);

    /* SD Card Persistence (call mount_and_load_sd() on boot & save_session_for_shutdown() on shutdown!) */
    bool mount_and_load_sd(elz_wt_progress_cb_t progress_cb = nullptr,
                           elz_boot_stage_cb_t stage_cb = nullptr);
    bool save_system_state();
    bool save_session_for_shutdown();
    bool save_project(int slot);
    bool load_project(int slot, bool persist_state = true, bool restore_synth = true);
    bool create_new_project(int target_slot = -1);
    bool delete_project(int slot);
    bool export_project_wav(int slot);

    bool save_current_patch_to(int slot, const char* title);
    void load_patch_slot(int slot);
    bool delete_patch_slot(int slot);

    bool save_current_sample_to(int slot, const char* title);
    bool load_sample_slot(int slot);
    bool delete_sample_slot(int slot);

    /* Called from UI/main loop at ~60 Hz */
    void tick(const InputFrame& in);

    /* Called from keyboard scanner (UI thread) to enqueue velocity notes safely */
    void key_event(int key_index_0_to_36, bool is_down, uint8_t velocity);

    /* Called from USB-C MIDI / 5-Pin DIN MIDI IN (accepts full 0..127 note range, CC 120/123, Prog Chg!) */
    void midi_rx_message(uint8_t status, uint8_t d1, uint8_t d2);

    /* Pop Sequencer MIDI OUT notes (produced in audio_process, drained in 1 kHz main loop) */
    bool pop_seq_midi_out(NoteEvent& ev) { return seq_midi_out_q_.pop(ev); }

    /* Called from 48 kHz real-time audio callback (ISR on ELZ_1 play, waveOut thread on Desktop) */
    void audio_process(const float* aux_in_l, const float* aux_in_r,
                       float* out_l, float* out_r, uint32_t nframes);

    /* Read live RGB LED colors for faceplate */
    void compute_leds(LedState& out, uint32_t now_ms) const;

    /* Toast stub (suppressed across UI per user preference) */
    void show_toast(const char* msg, uint32_t now_ms, uint32_t duration_ms = 1400u);

    /* Public State (read by UI renderer) */
    ViewId          active_view    = VIEW_TAPE;
    PopupId         active_popup   = POPUP_NONE;
    int8_t          octave         = 0;         /* -2..+2 */
    uint8_t         selected_layer = 0;         /* 0..2 */
    uint8_t         mod_tab        = 0;         /* 0=Amp, 1=Mod, 2=LFO */
    uint8_t         eq_tab         = 0;         /* 0=EQ, 1=Delay, 2=Reverb, 3=Mod FX */
    uint8_t         mem_tab        = 0;         /* 0=PATCH, 1=SMP, 2=RAM */
    uint8_t         settings_sel   = 0;
    uint8_t         song_sel       = 0;
    uint8_t         mem_sel        = 0;
    uint8_t         save_modal_sel = 0;
    bool            fn_held        = false;

    /* Redesigned Project View (Btn 6) State */
    uint8_t         proj_mode       = 0; /* 0 = Project Hub Actions, 1 = Switch Project Browser */
    uint8_t         proj_action_sel = 0; /* 0=SAVE, 1=RETITLE, 2=SWITCH, 3=EXPORT WAV, 4=DELETE */
    uint8_t         proj_list_sel   = 0; /* 0 = + NEW PROJECT, 1..MAX_SONGS = project slot */
    bool            project_dirty   = false;
    bool            sd_ready        = false;
    char            proj_status_str[20]; /* Short subtle status on Project view (e.g. "SAVED", "WAV OK") */
    char            mem_status_str[20];  /* Short inline error/status on MEM view (e.g. "SD WRITE ERR") */

    /* Redesigned Memory View (MEM) Dirty / Modal States */
    int             active_patch_idx  = 0;
    bool            patch_dirty       = false;
    int             active_sample_idx = 0;
    bool            sample_dirty      = false;
    bool            has_live_sample   = false; /* Auto-saved ELZLIVE.WAV flag so recorded samples survive power off! */
    bool            has_auto_workspace = false; /* Auto-saved ELZAUTO.BIN flag when no named project slot is active */

    /* Shared Unsaved-Changes Prompt, Name Editor & Delete Confirm Modal State */
    bool            unsaved_is_sample = false;
    int             pending_load_idx  = -1;

    NameEditKind    name_kind         = NAME_NONE;
    int             name_target_idx   = 0;
    char            name_buf[16];
    uint8_t         name_cursor       = 0;

    DeleteKind      del_kind          = DEL_NONE;
    int             del_target_idx    = 0;

    InstrumentPatch patch;
    EqFxParams      eq_fx;
    ModFxParams     mod_fx;
    InstrumentPatch engine_patches[ENGINE_COUNT];
    EqFxParams      engine_eq[ENGINE_COUNT];
    ModFxParams     engine_mod_fx[ENGINE_COUNT];
    EngineType      active_engine = ENGINE_SYNTH;
    MetronomeConfig metro;
    SettingsConfig  settings;

    void switch_engine(EngineType next_eng);
    void clear_sequencer() { note_q_.push(NoteEvent{CMD_SEQ_CLEAR, 0u, 0u, 0u}); }

    SoundEngine      sound;
    EqFxProcessor    fx_proc;
    TapeEngine       tape;
    EndlessSequencer seq;

    /* Project, Patch & Sample Libraries */
    static constexpr int MAX_SONGS          = 8;
    static constexpr int LEGACY_MAX_PATCHES = 14;
    static constexpr int V3_MAX_PATCHES     = 18;
    static constexpr int MAX_PATCHES        = 24;
    static constexpr int MAX_SAMPLES        = 8;
    SongSlotMeta   songs[MAX_SONGS];
    PatchSlotMeta  patches[MAX_PATCHES];
    ModFxParams    patch_mod_fx[MAX_PATCHES];
    SampleSlotMeta samples[MAX_SAMPLES];
    int            active_song_idx = 0;
    bool           has_recovery_checkpoint = true;

    /* Hardware Power Source & Battery Telemetry (GP4[14] AC/Batt + SPI1 8-bit ADC) */
    bool           power_plugged_in = true;
    uint8_t        battery_level    = 4;   /* 0..4 bars (stock thresholds 141/148/157/174) */
    uint8_t        battery_raw_adc  = 185; /* Latest smoothed 8-bit ADC reading */
    uint8_t        last_key_vel     = 100; /* Latest played velocity (for SETUP live curve dot) */

    /* Live Meters & Diagnostics */
    volatile float peak_out_l = 0.0f;
    volatile float peak_out_r = 0.0f;
    volatile float peak_in_l  = 0.0f;
    volatile float peak_in_r  = 0.0f;
    volatile bool  usb_connected       = false;
    volatile bool  usb_audio_rx_active = false;
    volatile bool  sync_in_locked      = false; /* True while external 2 PPQN SYNC IN drives BPM! */
    bool           usb_monitor         = true; /* Auto-monitor incoming phone/PC USB-C audio! */
    uint8_t        sample_src          = 0;    /* 0 = EXT (USB-C / Aux / Mic), 1 = TAPE (4-Track Tape resample!) */
    bool           tape_started_by_smp = false;
    uint8_t        mlt_target_note     = 60u;  /* Target MIDI root note for OP-XY live multisampling on MLT */
    uint8_t        mlt_target_vel      = 96u;  /* Target velocity for instant FN zone arm toggling on MLT */
    uint8_t        mlt_rec_layer       = 1u;   /* 1=1Z, 2=2Z, 3=3Z, 4=4Z stacked velocity zones */
    bool           tape_started_by_mlt = false;
    bool           chord_hold          = false;/* Chord Machine Hold / Latch toggle (OK on CHD) */
    int8_t         chord_latched_note  = -1;   /* Active latched root MIDI note while chord_hold ON */
    char           toast_msg[40];
    uint32_t       toast_until_ms = 0;
    char           hw_diag_line1[40];
    char           hw_diag_line2[40];

    /* Redesigned Looper gesture tracking */
    uint8_t        held_trk_mask     = 0;
    uint32_t       trk_down_ms[4]    = {0, 0, 0, 0};
    uint32_t       trk_last_tap_ms[4]= {0, 0, 0, 0};
    uint32_t       all_last_tap_ms   = 0;
    int8_t         trk_rec_held      = -1;
    bool           clr_combo_used    = false;
    bool           menu_combo_used   = false;
    bool           clr_held_         = false;
    bool           menu_held_        = false;
    bool           fn_scrolled       = false;
    bool           fn_combo_used     = false;
    bool           fn_tap_armed      = false;
    uint32_t       fn_last_tap_ms    = 0;

private:
    void handle_encoder(int enc_idx, int delta, uint32_t now_ms);
    void handle_plus_minus(int dir, uint32_t now_ms);
    void apply_preset_patch(int idx);
    void open_name_editor(NameEditKind kind, int target_idx, const char* initial);
    void commit_name_editor();
    int  find_free_patch_slot() const;
    int  find_free_sample_slot() const;
    void sync_active_engine_rig();
    void sync_mlt_layer_mode();
    bool save_project_file11(const char fn[11]);
    bool load_project_file11(const char fn[11], bool restore_synth);
    void restore_active_sample_audio(bool want_live_smp);

    NoteEventQueue<64> note_q_;
    NoteEventQueue<64> seq_midi_out_q_;
    bool    keys_held_[NUM_KEYS];
    int     held_key_count_ = 0;
    uint8_t midi_held_[128];
    int     midi_held_count_ = 0;
    float   last_hw_aux_gain_ = -1.0f;

    /* Temporary block scratch buffers (zero heap!) */
    float tmp_synth_l_[AUDIO_BLOCK_FRAMES];
    float tmp_synth_r_[AUDIO_BLOCK_FRAMES];
    float tmp_tape_l_[AUDIO_BLOCK_FRAMES];
    float tmp_tape_r_[AUDIO_BLOCK_FRAMES];
};

} // namespace elz
