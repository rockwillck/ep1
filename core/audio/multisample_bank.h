#pragma once
/*
 * Velocity-Layered SD / SFZ Multisampler Bank (16 MiB Dedicated Cached DDR2 Pool)
 *
 *   - 3 Built-In Studio Velocity-Layered Instruments (zero copyright issues, synthesized into RAM):
 *       01 VINTAGE EP  (3 velocity layers x 4 key zones: Soft Bell -> Woody Tine -> Barking Rhodes)
 *       02 TAPE TRON   (2 velocity layers x 4 key zones: Mellotron Vintage Flute -> Choir Strings)
 *       03 VEL GRAND   (3 velocity layers x 4 key zones: Felt Piano -> Acoustic Grand -> Fortissimo)
 *   - Up to 21 User SD Multisample Instruments loaded on demand from `SD:/MultiSamples/<Name>/`
 *     into the ~14.2 MiB active user slot (~148 seconds @ 48 kHz mono int16!):
 *       * Full SFZ `<group>` / `<region>` support (`sample=`, `pitch_keycenter=`, `lokey/hikey`,
 *         `lovel/hivel`, `loop_mode/loop_start/loop_end`, `tune`, `volume`)
 *       * Zero-config `.wav` filename auto-mapping (`Rhodes_C3_v1.wav`, `Piano_60_hard.wav`, etc.)
 *       * Supports 16/24/32-bit PCM & 32-bit float WAVs, mono/stereo, native sample-rate pitch lock
 *       * Supports both crisp Velocity Layer Switching and silky Velocity Layer Crossfading!
 */

#include <stdint.h>
#include "../hal/hal_types.h"
#include "../hal/storage_hal.h"

namespace elz {

static constexpr int MS_BUILTIN_INSTS = 3;
static constexpr int MS_MAX_INSTS     = 26; /* 3 built-ins + up to 21 user SD + optional LIVE DRAFT + EMPTY */
static constexpr int MS_MAX_ZONES     = 64;

struct MultiParams {
    uint8_t inst_idx;      /* 0..23: Active multisample instrument */
    uint8_t loop_mode;     /* 0 = AUTO, 1 = ON, 2 = OFF */
    uint8_t vel_xfade;     /* 0 = LAYER SWITCH, 1 = VELOCITY CROSSFADE */
    int8_t  octave;        /* -2..+2 */
    float   vel_bias;      /* -1..+1: Shifts velocity layer mapping softer (-1) or harder (+1) */
    float   start_offset;  /* 0..0.5: Sample start offset */
    float   tune_semi;     /* -12..+12: Pitch transpose */
    float   drift_warmth;  /* 0..1: Vintage tape wow/flutter & warmth */
};

struct MultiZone {
    uint32_t pool_offset;  /* Start offset in int16 pool_ */
    uint32_t length;       /* Length in samples */
    uint32_t loop_start;   /* Loop start (relative to zone start) */
    uint32_t loop_end;     /* Loop end (relative to zone start, 0 = no loop) */
    float    sr_ratio;     /* src_sample_rate / 48000.0f */
    float    gain;         /* Linear gain (from SFZ volume= or normalization) */
    float    tune_semi;    /* Fine tune in semitones */
    uint8_t  root_note;    /* MIDI 0..127 */
    uint8_t  lo_key;       /* MIDI 0..127 */
    uint8_t  hi_key;       /* MIDI 0..127 */
    uint8_t  lo_vel;       /* 0..127 */
    uint8_t  hi_vel;       /* 0..127 */
    uint8_t  vel_layer;    /* 0..3 layer index for UI strata visualization */
    uint8_t  loop_enabled; /* 1 = default looped */
    uint8_t  pad0;
};

class MultisampleBank {
public:
    static void init(int16_t* pool, uint32_t pool_cap);

    /* Scan SD:/MultiSamples/ folder names at boot (fast <15 ms, does not load WAVs until selected!) */
    static void scan_sd_instruments(uint8_t* probe_buf = nullptr, uint32_t probe_cap = 0u);

    /* Select and load instrument (built-in is instant; SD loads into user pool; EMPTY = blank 0-zone patch!) */
    static bool select_instrument(int idx, uint8_t* scratch_buf, uint32_t scratch_cap);

    static int         num_instruments()      { return inst_count_; }
    static int         num_saved_instruments(){ return empty_slot_; } /* Built-ins + saved SD (+ draft if present), excluding trailing EMPTY */
    static int         empty_instrument_idx() { return empty_slot_; }
    static int         draft_instrument_idx() { return draft_slot_; }
    static int         active_instrument()    { return active_inst_; }
    static bool        is_ready()             { return active_ready_; }
    static const char* instrument_name(int idx);
    static bool        is_empty_instrument(int idx) { return idx >= 0 && idx == empty_slot_; }
    static bool        is_draft_instrument(int idx) { return draft_slot_ >= 0 && idx == draft_slot_; }
    static bool        is_sd_instrument(int idx) {
        return idx >= MS_BUILTIN_INSTS && idx < empty_slot_ && idx != draft_slot_;
    }
    static int         active_zone_count()    { return active_zone_cnt_; }
    static int         active_vel_layers()    { return active_vel_layers_; }
    static const MultiZone* active_zones()    { return active_zones_; }
    static const int16_t*   pool_data()       { return pool_; }
    static uint32_t         pool_used_pct();

    /* OP-XY-Style Live On-Device Multisampling (1Z..4Z, FN+X zone split, FN multi-zone arm toggle, auto-saved LIVE DRAFT!) */
    static bool     split_zone_at_note(uint8_t target_note, int8_t kb_octave, uint8_t layer_mode);
    static bool     toggle_zone_at_cursor(uint8_t target_note, uint8_t target_vel, uint8_t layer_mode);
    static uint64_t armed_zone_mask()        { return armed_mask_; }
    static uint64_t rec_armed_zone_mask()    { return live_rec_active_ ? rec_armed_mask_ : 0ULL; }
    static bool     is_zone_armed(int zi) {
        return (zi >= 0 && zi < active_zone_cnt_) && (((armed_mask_ >> (unsigned)zi) & 1ULL) != 0ULL);
    }
    static bool     is_zone_recording(int zi) {
        return live_rec_active_ && (zi >= 0 && zi < active_zone_cnt_) && (((rec_armed_mask_ >> (unsigned)zi) & 1ULL) != 0ULL);
    }
    static int      armed_zone_count();
    static void     clear_armed_zones()      { armed_mask_ = 0ULL; }

    static bool     start_live_rec(uint8_t target_note, uint8_t vel_layer_mode);
    static void     feed_live_rec_block(const float* in_l, const float* in_r, uint32_t nframes);
    static bool     stop_live_rec();
    static void     cancel_live_rec();
    /* Repartition active key into 1/2/3/4 stacked velocity zones (no FULL mode!) */
    static bool     set_key_vel_layers(uint8_t target_note, uint8_t mode);
    /* Scroll bottom cutoff (lo_vel) of active highlighted zone; raising bottom-most zone creates silence below! */
    static bool     adjust_active_zone_floor(int delta);
    static uint8_t  active_zone_lo_vel();
    static int      active_key_layer_count();
    /* Delete the currently highlighted active zone (last_zone_idx_) — works on live, SD, and built-in (copy-on-write)! */
    static bool     delete_active_zone(uint8_t fallback_note);
    /* Clear all zones into a blank LIVE MULTI workspace (FN + CLR) */
    static void     clear_all_zones();
    /* Temporarily auto-save live edits into RAM top-of-pool draft (instant!) + optional SD /MultiSamples/TMPDRAFT/! */
    static int      save_live_draft(uint8_t* xfer_buf, uint32_t xfer_cap, bool flush_sd);
    static void     clear_live_draft(uint8_t* xfer_buf = nullptr, uint32_t xfer_cap = 0u);
    static bool     has_live_draft()         { return has_ram_draft_ || sd_has_draft_; }
    static bool     is_live_recording()      { return live_rec_active_; }
    static uint32_t live_rec_frames()        { return rec_pos_; }
    static uint32_t live_rec_max_frames()    { return rec_max_len_; }
    static uint8_t  live_rec_root_note()     { return rec_root_note_; }
    static uint8_t  live_rec_layer_mode()    { return rec_layer_mode_; }
    static void     live_rec_bounds(uint8_t& lo_k, uint8_t& hi_k, uint8_t& lo_v, uint8_t& hi_v) {
        lo_k = rec_lo_key_; hi_k = rec_hi_key_; lo_v = rec_lo_vel_; hi_v = rec_hi_vel_;
    }
    static bool     is_live_workspace()      { return live_workspace_active_; }
    static bool     has_live_edits()         { return live_dirty_; }
    /* Writes standard INSTR.SFZ + Z01.WAV..Z64.WAV to SD:/MultiSamples/<inst_name>/ (or /MS/) and returns slot idx */
    static int      save_active_to_sd(const char* inst_name, uint8_t* xfer_buf, uint32_t xfer_cap);

    /* Real-time voice lookup (called on Note-On inside SoundEngine — zero heap, zero SD I/O!) */
    static int find_zones(uint8_t note, uint8_t vel, bool allow_xfade,
                          int& out_zone_a, int& out_zone_b, float& out_blend_b);

    /* Fast inline real-time interpolated read for a single zone (inlined at full -O2 in synth_engine!) */
    static inline float read_zone_sample(int zone_idx, float& pos, float inc, uint8_t loop_override, bool& ended) {
        if (!active_ready_ || !pool_ || zone_idx < 0 || zone_idx >= active_zone_cnt_) {
            ended = true;
            return 0.0f;
        }
        const MultiZone& z = active_zones_[zone_idx];
        if (z.length < 4u) { ended = true; return 0.0f; }

        const bool do_loop = (loop_override == 1u) ? (z.length > 64u)
                           : (loop_override == 2u) ? false
                           : (z.loop_enabled != 0u && z.loop_end > z.loop_start + 32u);
        const float l_start = (z.loop_end > z.loop_start + 32u) ? (float)z.loop_start : (float)(z.length >> 1);
        const float l_end   = (z.loop_end > z.loop_start + 32u) ? (float)z.loop_end   : (float)(z.length - 2u);
        const float l_len   = (l_end > l_start + 16.0f) ? (l_end - l_start) : 16.0f;

        if (pos >= (float)(z.length - 2u)) {
            if (do_loop) {
                while (pos >= l_end) pos -= l_len;
            } else {
                ended = true;
                return 0.0f;
            }
        }
        if (do_loop && pos >= l_end) {
            while (pos >= l_end) pos -= l_len;
        }

        uint32_t i0 = (uint32_t)pos;
        if (i0 >= z.length - 1u) i0 = z.length - 2u;
        float frac = pos - (float)i0;
        const int16_t* base = pool_ + z.pool_offset;
        float s0 = (float)base[i0];
        float s1 = (float)base[i0 + 1u];
        pos += inc;
        return (s0 + frac * (s1 - s0)) * (1.0f / 32768.0f) * z.gain;
    }

    /* Telemetry for live UI velocity strata & waveform display */
    static uint8_t last_hit_note()    { return last_hit_note_; }
    static uint8_t last_hit_vel()     { return last_hit_vel_; }
    static uint8_t last_hit_raw_vel() { return last_hit_raw_vel_; }
    static uint8_t last_hit_layer()   { return last_hit_layer_; }
    static bool    last_hit_silent()  { return last_hit_silent_; }
    static int     last_zone_idx()    { return last_zone_idx_; }
    static void    record_hit(uint8_t note, uint8_t adj_vel, uint8_t raw_vel, uint8_t layer, int zidx) {
        last_hit_note_    = note;
        last_hit_vel_     = adj_vel;
        last_hit_raw_vel_ = raw_vel;
        last_hit_layer_   = layer;
        last_hit_silent_  = false;
        last_zone_idx_    = zidx;
    }
    static void    record_silent_hit(uint8_t note, uint8_t adj_vel, uint8_t raw_vel);

private:
    static void ensure_builtin_built(int idx);
    static void rebuild_inst_table();
    static bool load_sd_entry(const elz_sd_ms_inst_t& entry, uint8_t* scratch_buf, uint32_t scratch_cap);
    static int  write_active_sfz_to_sd(const char* folder_name, uint8_t* xfer_buf, uint32_t xfer_cap);
    static void recompute_vel_layer_count();
    static bool save_ram_draft();
    static bool restore_ram_draft();

    static int16_t*         pool_;
    static uint32_t         pool_cap_;
    static uint32_t         builtin_end_;
    static uint32_t         active_end_;

    static char             inst_names_[MS_MAX_INSTS][16];
    static elz_sd_ms_inst_t sd_insts_[MS_MAX_INSTS];
    static int              sd_saved_cnt_;
    static bool             sd_has_draft_;
    static elz_sd_ms_inst_t sd_draft_entry_;
    static int              draft_slot_;
    static int              empty_slot_;
    static int              inst_count_;
    static int              active_inst_;
    static volatile bool    active_ready_;

    static MultiZone        builtin_zones_[MS_BUILTIN_INSTS][16];
    static int              builtin_zone_cnt_[MS_BUILTIN_INSTS];
    static int              builtin_vel_layers_[MS_BUILTIN_INSTS];
    static uint32_t         builtin_pool_off_[MS_BUILTIN_INSTS];
    static bool             builtin_built_[MS_BUILTIN_INSTS];

    static MultiZone        active_zones_[MS_MAX_ZONES];
    static int              active_zone_cnt_;
    static int              active_vel_layers_;

    /* Dedicated In-RAM Temporary Live Draft (PCM packed cleanly at top of 16 MiB DDR2 pool!) */
    static MultiZone        ram_draft_zones_[MS_MAX_ZONES];
    static int              ram_draft_cnt_;
    static int              ram_draft_vel_layers_;
    static uint32_t         draft_pool_start_;
    static bool             has_ram_draft_;

    static volatile uint8_t last_hit_note_;
    static volatile uint8_t last_hit_vel_;
    static volatile uint8_t last_hit_raw_vel_;
    static volatile uint8_t last_hit_layer_;
    static volatile bool    last_hit_silent_;
    static volatile int     last_zone_idx_;

    static uint64_t         armed_mask_;
    static uint64_t         rec_armed_mask_;
    static bool             rec_was_auto_armed_;
    static volatile bool    live_rec_active_;
    static bool             live_workspace_active_;
    static bool             live_dirty_;
    static int              rec_target_zone_;
    static uint8_t          rec_root_note_;
    static uint8_t          rec_layer_mode_;
    static uint8_t          rec_lo_key_;
    static uint8_t          rec_hi_key_;
    static uint8_t          rec_lo_vel_;
    static uint8_t          rec_hi_vel_;
    static uint8_t          rec_vel_layer_;
    static uint32_t         rec_start_off_;
    static volatile uint32_t rec_pos_;
    static uint32_t         rec_max_len_;
};

} // namespace elz
