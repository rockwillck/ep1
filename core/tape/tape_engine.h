#pragma once

#include <stdint.h>
#include "../hal/hal_types.h"
#include "../audio/dsp_math.h"

namespace elz {

static constexpr int TAPE_MAX_CLIPS    = 64;
static constexpr int TAPE_MAX_FX_CLIPS = 32;
static constexpr int TAPE_MAX_SECONDS  = 120;
static constexpr int TAPE_UNDO_DEPTH   = 4;

/* Snap grid modes cycled by Y when no selection/paste is active */
enum TapeSnapMode : uint8_t {
    SNAP_OFF = 0,
    SNAP_BEAT,
    SNAP_BAR,
    SNAP_CLIP,
    SNAP_COUNT
};

/* Tape Loop Modes selected via Knob D (LOOP) on empty tape:
 *   OFF     : linear playback (no loop)
 *   ALL     : 0.0 .. last recorded audio across all 4 tracks
 *   SINGLES : each track loops independently on its own [start..end] span (polyrhythmic!)
 *   TRK 1-4 : all 4 tracks loop together on track 1/2/3/4's [start..end] span */
enum TapeLoopMode : uint8_t {
    LOOP_OFF = 0,
    LOOP_ALL,
    LOOP_SINGLES,
    LOOP_TRK_1,
    LOOP_TRK_2,
    LOOP_TRK_3,
    LOOP_TRK_4,
    LOOP_COUNT
};

/* Non-destructive Per-Track / Per-Region Tape Effects (placed via Hamburger Menu!) */
enum TapeFxType : uint8_t {
    TFX_SPEED = 0,   /* Varispeed / Half-time / Reverse / Wow */
    TFX_VOLUME,      /* Gain / Pan / Tremolo / Depth */
    TFX_GRAIN,       /* Vintage Tape Grain / Crackle / Warm Sat / Lo-Fi Tone */
    TFX_FILTER,      /* Resonant Tape LP / HP / BP Sweep */
    TFX_CRUSH,       /* Bitcrush & Sample-Rate Decimator */
    TFX_SPACE,       /* Lush Slapback Echo Wash */
    TFX_COUNT
};

/* Non-destructive NLE Tape Audio Clip */
struct TapeClip {
    bool     active      = false;
    uint8_t  track       = 0;        /* 0..3 */
    bool     reverse     = false;
    uint8_t  pad         = 0;
    uint32_t start_frame = 0;        /* timeline position (48 kHz frames) */
    uint32_t len_frames  = 0;        /* timeline duration */
    uint32_t pool_offset = 0;        /* start index in mono int16 audio pool */
    uint32_t pool_len    = 0;        /* source audio length in pool */

    float    gain        = 1.0f;     /* 0.0..2.0 */
    float    speed       = 1.0f;     /* 0.25..2.0 */
    float    pan         = 0.0f;     /* -1.0..+1.0 */
    float    fade_ms     = 5.0f;     /* 2..500 ms */
};

/* Non-destructive Effect Region layered on top of a tape track */
struct TapeFxClip {
    bool       active      = false;
    uint8_t    track       = 0;      /* 0..3 */
    TapeFxType type        = TFX_GRAIN;
    uint8_t    pad         = 0;
    uint32_t   start_frame = 0;
    uint32_t   end_frame   = 0;      /* exclusive; TAPE_MAX_SECONDS*48000 = whole track */
    float      p[4]        = {0.5f, 0.5f, 0.3f, 0.7f}; /* A, B, C, D params (0..1) */

    void init_defaults(TapeFxType t);
};

class TapeEngine {
public:
    void init(int16_t* audio_pool, uint32_t pool_capacity_samples);

    /* Transport & Recording */
    void toggle_play();
    void stop();
    void start_record(bool with_countin, uint8_t countin_beats);
    void mark_preroll_anchor();                             /* Stamp exact sample moment track button was pressed */
    void start_record_on_track(uint8_t track, bool use_preroll = false); /* Hold 1..4 to punch-in record (zero latency!) */
    void stop_record_and_transport();                       /* Stops BOTH recording & tape movement! */
    void scrub(int32_t delta_frames);

    /* Track Rewind / Snap-to-0.0 (Double-tap 1..4 or ALL) */
    void snap_track_to_zero(uint8_t track);
    void snap_all_to_zero();

    /* Range Selection & Lift/Drop Cut/Copy/Paste */
    void begin_selection();
    void update_selection();
    void end_selection();
    void clear_selection();
    bool select_hovered_clip();
    bool select_and_copy_hovered_clip();
    bool cut_hovered_clip();
    bool copy_selection();
    bool cut_selection();
    bool paste_clipboard();
    bool paste_clipboard_at(uint32_t target_frame, bool apply_snap);

    /* Clip & FX Editing */
    bool split_at_playhead();
    bool delete_at_playhead();       /* Tap CLR release: deletes hovered FX clip first, else audio clip */
    bool undo();                     /* FN + X */
    bool redo();                     /* FN + Y */
    void clear_track(uint8_t track); /* Hold CLR + 1..4 */
    void clear_all_tracks();         /* Hold CLR + ALL */
    void cycle_snap_mode();          /* Y when no selection/paste */
    void toggle_loop_region();
    void set_loop_mode(TapeLoopMode m);
    void step_loop_mode(int dir);
    bool get_track_bounds(uint8_t track, uint32_t& out_start, uint32_t& out_end) const;
    uint32_t recorded_end_frame() const; /* End of last recorded clip across all 4 tracks */

    /* Non-Destructive FX Lane Controls (Hamburger Menu + UP/DOWN + A/B/C/D) */
    void begin_fx_place();
    bool finish_fx_place();
    void cancel_fx_place();
    bool add_whole_track_fx(uint8_t track);
    bool add_whole_all_fx();
    int  find_fx_at(uint8_t track, uint32_t frame) const;
    TapeFxClip* active_fx_clip();
    const TapeFxClip* active_fx_clip() const;
    bool cycle_active_fx_type(int dir);
    bool set_active_fx_param(int param_idx, float delta);
    static float fx_speed_from_norm(float p0); /* 0..1 -> 0.25x .. 4.0x exponential! */

    /* Lookup helpers */
    int find_clip_at(uint8_t track, uint32_t frame) const;
    int active_clip_index() const;
    TapeClip* active_clip();
    const TapeClip* active_clip() const;

    /* Real-time 48 kHz Audio Block Processing */
    void process(const float* in_l, const float* in_r,
                 float* out_l, float* out_r,
                 uint32_t nframes,
                 bool metro_enabled, float metro_vol);

    /* UI Helpers */
    float    playhead_seconds() const { return (float)playhead_ * dsp::INV_SR; }
    uint32_t playhead_frame()   const { return (uint32_t)playhead_; }
    uint32_t track_playhead_frame(uint8_t t) const {
        if (t < NUM_TAPE_TRACKS && playing && loop_mode == LOOP_SINGLES && !(recording && rec_clip_idx_[t] >= 0)) {
            return (uint32_t)track_ph_[t];
        }
        return (uint32_t)playhead_;
    }
    float    reel_angle_rad()   const { return reel_angle_; }
    float    peak_at(const TapeClip& clip, uint32_t timeline_frame, uint32_t window_frames) const;
    float    peak_at_rel(const TapeClip& clip, uint32_t rel_frame, uint32_t window_frames) const;
    float    pool_usage01() const;
    int16_t*       pool_data()       { return pool_; }
    const int16_t* pool_data() const { return pool_; }
    uint32_t       pool_used() const { return pool_used_; }
    uint32_t       pool_cap()  const { return pool_cap_; }
    void           set_pool_used(uint32_t u) { pool_used_ = (u <= pool_cap_) ? u : pool_cap_; }
    void           reset_playhead() {
        playhead_ = 0.0;
        reel_angle_ = 0.0f;
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = 0.0;
    }
    void           set_playhead_frame(uint32_t frame) {
        uint32_t max_f = (uint32_t)(TAPE_MAX_SECONDS * SAMPLE_RATE - 1);
        if (frame > max_f) frame = max_f;
        playhead_ = (double)frame;
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = playhead_;
    }

    /* Public State */
    bool         playing           = false;
    bool         recording         = false;
    bool         countin_active    = false;
    int32_t      countin_rem_beats = 0;
    float        bpm               = 112.0f;
    bool         snap_enabled      = true;
    TapeSnapMode snap_mode         = SNAP_BEAT;
    uint8_t      track_sel_mask    = 0x01u;
    uint8_t      track_mute_mask   = 0x00u;
    float        track_vol[NUM_TAPE_TRACKS] = {1.0f, 1.0f, 1.0f, 1.0f};
    float        tape_speed        = 1.0f;

    bool         loop_enabled      = false;
    TapeLoopMode loop_mode         = LOOP_OFF;
    uint32_t     loop_in           = 0;
    uint32_t     loop_out          = 48000u * 4u;

    /* FN + Scrub Range Selection */
    bool         selecting         = false;
    bool         has_selection     = false;
    uint32_t     sel_start         = 0;
    uint32_t     sel_end           = 0;

    /* Hamburger Menu FX Placement */
    bool         fx_placing        = false;
    uint32_t     fx_place_start    = 0;
    TapeFxType   last_fx_type      = TFX_GRAIN;

    TapeClip     clips[TAPE_MAX_CLIPS];
    TapeFxClip   fx_clips[TAPE_MAX_FX_CLIPS];
    bool         clipboard_has     = false;
    bool         clipboard_is_cut  = false;
    TapeClip     clipboard_clip;
    uint8_t      selected_clip_param = 0;

private:
    struct UndoSnapshot {
        TapeClip   clips[TAPE_MAX_CLIPS];
        TapeFxClip fx_clips[TAPE_MAX_FX_CLIPS];
    };

    void     push_undo();
    uint32_t snap_grid_frames() const;
    uint32_t snap_frame(uint32_t frame) const;

    int16_t* pool_       = nullptr;
    uint32_t pool_cap_   = 0;
    uint32_t pool_used_  = 0;

    double   playhead_        = 0.0;
    double   track_ph_[NUM_TAPE_TRACKS] = {0.0, 0.0, 0.0, 0.0};
    float    reel_angle_      = 0.0f;
    double   countin_samples_ = 0.0;
    double   metro_phase_     = 0.0;
    int      metro_click_rem_ = 0;
    bool     metro_accent_    = false;

    int      rec_clip_idx_[NUM_TAPE_TRACKS] = {-1, -1, -1, -1};
    bool     rec_overdub_[NUM_TAPE_TRACKS]  = {false, false, false, false};

    /* Per-track real-time FX DSP states (Filter, Crush, Grain, Space Stereo Echo, Tremolo) */
    dsp::SvfFilter fx_svf_[NUM_TAPE_TRACKS];
    dsp::Rng       fx_rng_;
    float          fx_lfo_ph_ = 0.0f;
    float          fx_trem_ph_[NUM_TAPE_TRACKS] = {};
    float          fx_space_lp_[NUM_TAPE_TRACKS] = {};
    float          fx_hold_s_[NUM_TAPE_TRACKS] = {};
    uint32_t       fx_hold_cnt_[NUM_TAPE_TRACKS] = {};
    static constexpr uint32_t FX_ECHO_LEN = 32768u; /* 682 ms stereo ping-pong space echo per track! */
    int16_t        fx_echo_buf_[NUM_TAPE_TRACKS][FX_ECHO_LEN];
    uint32_t       fx_echo_wr_[NUM_TAPE_TRACKS] = {};

    /* Continuous 341 ms mono input pre-roll ring buffer for zero-latency hold-to-record! */
    static constexpr uint32_t PREROLL_LEN = 16384u;
    int16_t        preroll_buf_[PREROLL_LEN];
    volatile uint32_t preroll_wr_     = 0u;
    uint32_t       preroll_anchor_    = 0u;

    /* Multi-step Undo/Redo ring buffer */
    UndoSnapshot   undo_hist_[TAPE_UNDO_DEPTH];
    int            undo_idx_   = 0; /* points to current state in ring */
    int            undo_avail_ = 0; /* how many steps we can undo */
    int            redo_avail_ = 0; /* how many steps we can redo */
};

} // namespace elz
