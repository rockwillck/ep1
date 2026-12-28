#include "tape_engine.h"
#include <string.h>
#include <math.h>

namespace elz {

void TapeFxClip::init_defaults(TapeFxType t) {
    type = t;
    switch (t) {
        /* SPEED: p0=0.75 -> 2.0x (0.0=0.25x, 0.25=0.5x, 0.5=1.0x, 0.75=2.0x, 1.0=4.0x!), p1=wow, p2=rev, p3=mix */
        case TFX_SPEED:  p[0] = 0.75f; p[1] = 0.12f; p[2] = 0.0f;  p[3] = 1.0f;  break;
        /* VOLUME: p0=0.75 -> 150% (0.0=0% mute, 0.5=100%, 1.0=200% 2x boost!), p1=pan, p2=trem depth, p3=trem Hz */
        case TFX_VOLUME: p[0] = 0.75f; p[1] = 0.50f; p[2] = 0.0f;  p[3] = 0.35f; break;
        /* GRAIN: vintage vinyl age/crackle, tape warmth/sat, flutter, tone */
        case TFX_GRAIN:  p[0] = 0.45f; p[1] = 0.48f; p[2] = 0.25f; p[3] = 0.55f; break;
        /* FILTER: unmistakable warm resonant LP sweep (220 Hz default, 55% res, LP, 100% wet) */
        case TFX_FILTER: p[0] = 0.28f; p[1] = 0.55f; p[2] = 0.0f;  p[3] = 1.0f;  break;
        /* CRUSH: retro bitcrush + sample-rate decimation + drive + mix */
        case TFX_CRUSH:  p[0] = 0.50f; p[1] = 0.40f; p[2] = 0.35f; p[3] = 0.90f; break;
        /* SPACE: lush stereo ping-pong space echo (70% mix, ~300 ms, 62% feedback, 60% tone) */
        case TFX_SPACE:  p[0] = 0.70f; p[1] = 0.44f; p[2] = 0.62f; p[3] = 0.60f; break;
        default:         p[0] = 0.5f;  p[1] = 0.5f;  p[2] = 0.5f;  p[3] = 0.5f;  break;
    }
}

float TapeEngine::fx_speed_from_norm(float p0) {
    /* Smooth piecewise-exponential 0.00->0.25x, 0.25->0.5x, 0.50->1.0x, 0.75->2.0x, 1.00->4.0x (zero powf in ISR!) */
    float x = dsp::clampf(p0, 0.0f, 1.0f) * 4.0f;
    if (x <= 1.0f) return 0.25f + x * 0.25f;
    if (x <= 2.0f) return 0.50f + (x - 1.0f) * 0.50f;
    if (x <= 3.0f) return 1.00f + (x - 2.0f) * 1.00f;
    return 2.00f + (x - 3.0f) * 2.00f;
}

void TapeEngine::init(int16_t* audio_pool, uint32_t pool_capacity_samples) {
    pool_ = audio_pool;
    pool_cap_ = pool_capacity_samples;
    pool_used_ = 0;
    playhead_ = 0.0;
    reel_angle_ = 0.0f;
    playing = false;
    recording = false;
    countin_active = false;
    countin_rem_beats = 0;
    bpm = 112.0f;
    snap_mode = SNAP_BEAT;
    snap_enabled = true;
    track_sel_mask = 0x01u;
    track_mute_mask = 0x00u;
    tape_speed = 1.0f;
    loop_enabled = false;
    loop_mode = LOOP_OFF;
    loop_in = 0;
    loop_out = (uint32_t)((60.0f / bpm) * 8.0f * (float)SAMPLE_RATE);
    selecting = false;
    has_selection = false;
    sel_start = sel_end = 0;
    fx_placing = false;
    fx_place_start = 0;
    last_fx_type = TFX_GRAIN;
    clipboard_has = false;
    clipboard_is_cut = false;
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) clips[i].active = false;
    for (int i = 0; i < TAPE_MAX_FX_CLIPS; i++) fx_clips[i].active = false;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        track_vol[t] = 1.0f;
        track_ph_[t] = 0.0;
        rec_clip_idx_[t] = -1;
        rec_overdub_[t] = false;
        fx_svf_[t].reset();
        fx_trem_ph_[t] = 0.0f;
        fx_space_lp_[t] = 0.0f;
        fx_hold_s_[t] = 0.0f;
        fx_hold_cnt_[t] = 0u;
        fx_echo_wr_[t] = 0u;
        for (uint32_t j = 0; j < FX_ECHO_LEN; j++) fx_echo_buf_[t][j] = 0;
    }
    preroll_wr_ = 0u;
    preroll_anchor_ = 0u;
    for (uint32_t j = 0; j < PREROLL_LEN; j++) preroll_buf_[j] = 0;
    undo_idx_ = 0;
    undo_avail_ = 0;
    redo_avail_ = 0;
    memcpy(undo_hist_[0].clips, clips, sizeof(clips));
    memcpy(undo_hist_[0].fx_clips, fx_clips, sizeof(fx_clips));
}

void TapeEngine::push_undo() {
    /* Store current state BEFORE mutating, then advance pointer so undo() pops back cleanly */
    memcpy(undo_hist_[undo_idx_].clips, clips, sizeof(clips));
    memcpy(undo_hist_[undo_idx_].fx_clips, fx_clips, sizeof(fx_clips));
    undo_idx_ = (undo_idx_ + 1) % TAPE_UNDO_DEPTH;
    if (undo_avail_ < TAPE_UNDO_DEPTH - 1) undo_avail_++;
    redo_avail_ = 0;
}

bool TapeEngine::undo() {
    if (undo_avail_ <= 0) return false;
    /* Save current state into current slot for Redo */
    memcpy(undo_hist_[undo_idx_].clips, clips, sizeof(clips));
    memcpy(undo_hist_[undo_idx_].fx_clips, fx_clips, sizeof(fx_clips));
    undo_idx_ = (undo_idx_ + TAPE_UNDO_DEPTH - 1) % TAPE_UNDO_DEPTH;
    memcpy(clips, undo_hist_[undo_idx_].clips, sizeof(clips));
    memcpy(fx_clips, undo_hist_[undo_idx_].fx_clips, sizeof(fx_clips));
    undo_avail_--;
    if (redo_avail_ < TAPE_UNDO_DEPTH - 1) redo_avail_++;
    return true;
}

bool TapeEngine::redo() {
    if (redo_avail_ <= 0) return false;
    undo_idx_ = (undo_idx_ + 1) % TAPE_UNDO_DEPTH;
    memcpy(clips, undo_hist_[undo_idx_].clips, sizeof(clips));
    memcpy(fx_clips, undo_hist_[undo_idx_].fx_clips, sizeof(fx_clips));
    redo_avail_--;
    if (undo_avail_ < TAPE_UNDO_DEPTH - 1) undo_avail_++;
    return true;
}

uint32_t TapeEngine::snap_grid_frames() const {
    if (!snap_enabled || (snap_mode != SNAP_BEAT && snap_mode != SNAP_BAR)) return 0u;
    float spb = (60.0f / dsp::clampf(bpm, 40.0f, 240.0f)) * (float)SAMPLE_RATE;
    float grid = (snap_mode == SNAP_BAR) ? (spb * 4.0f) : spb;
    uint32_t g = (uint32_t)(grid + 0.5f);
    return (g > 1024u) ? g : 1024u;
}

uint32_t TapeEngine::snap_frame(uint32_t frame) const {
    if (!snap_enabled || snap_mode == SNAP_OFF) return frame;
    if (snap_mode == SNAP_CLIP) {
        /* Snap to nearest clip start or end boundary across all active clips */
        uint32_t best = frame;
        uint32_t best_d = 48000u * 2u;
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            if (!clips[i].active) continue;
            uint32_t pts[2] = {clips[i].start_frame, clips[i].start_frame + clips[i].len_frames};
            for (int k = 0; k < 2; k++) {
                uint32_t d = (pts[k] > frame) ? (pts[k] - frame) : (frame - pts[k]);
                if (d < best_d) { best_d = d; best = pts[k]; }
            }
        }
        return best;
    }
    float spb = (60.0f / dsp::clampf(bpm, 40.0f, 240.0f)) * (float)SAMPLE_RATE;
    float grid = (snap_mode == SNAP_BAR) ? (spb * 4.0f) : spb;
    uint32_t idx = (uint32_t)((float)frame / grid + 0.5f);
    return (uint32_t)((float)idx * grid + 0.5f);
}

void TapeEngine::cycle_snap_mode() {
    snap_mode = (TapeSnapMode)(((int)snap_mode + 1) % SNAP_COUNT);
    snap_enabled = (snap_mode != SNAP_OFF);
    if (snap_enabled && !recording) {
        playhead_ = (double)snap_frame((uint32_t)playhead_);
    }
}

int TapeEngine::find_clip_at(uint8_t track, uint32_t frame) const {
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        if (clips[i].active && clips[i].track == track) {
            if (frame >= clips[i].start_frame && frame < clips[i].start_frame + clips[i].len_frames) {
                return i;
            }
        }
    }
    return -1;
}

int TapeEngine::active_clip_index() const {
    uint32_t ph = (uint32_t)playhead_;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if ((track_sel_mask >> t) & 1u) {
            int idx = find_clip_at((uint8_t)t, ph);
            if (idx >= 0) return idx;
        }
    }
    return -1;
}

TapeClip* TapeEngine::active_clip() {
    int idx = active_clip_index();
    return (idx >= 0) ? &clips[idx] : nullptr;
}

const TapeClip* TapeEngine::active_clip() const {
    int idx = active_clip_index();
    return (idx >= 0) ? &clips[idx] : nullptr;
}

int TapeEngine::find_fx_at(uint8_t track, uint32_t frame) const {
    for (int i = TAPE_MAX_FX_CLIPS - 1; i >= 0; i--) {
        if (fx_clips[i].active && fx_clips[i].track == track) {
            if (frame >= fx_clips[i].start_frame && frame < fx_clips[i].end_frame) {
                return i;
            }
        }
    }
    return -1;
}

TapeFxClip* TapeEngine::active_fx_clip() {
    uint32_t ph = (uint32_t)playhead_;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if ((track_sel_mask >> t) & 1u) {
            int idx = find_fx_at((uint8_t)t, ph);
            if (idx >= 0) return &fx_clips[idx];
        }
    }
    return nullptr;
}

const TapeFxClip* TapeEngine::active_fx_clip() const {
    uint32_t ph = (uint32_t)playhead_;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if ((track_sel_mask >> t) & 1u) {
            int idx = find_fx_at((uint8_t)t, ph);
            if (idx >= 0) return &fx_clips[idx];
        }
    }
    return nullptr;
}

bool TapeEngine::cycle_active_fx_type(int dir) {
    uint32_t ph = (uint32_t)playhead_;
    TapeFxClip* primary = active_fx_clip();
    if (!primary) {
        /* If currently placing an FX clip, cycle the type that will be placed! */
        if (fx_placing) {
            last_fx_type = (TapeFxType)(((int)last_fx_type + dir + TFX_COUNT) % TFX_COUNT);
            return true;
        }
        return false;
    }
    TapeFxType next_t = (TapeFxType)(((int)primary->type + dir + TFX_COUNT) % TFX_COUNT);
    last_fx_type = next_t;
    /* Sync FX type across ALL selected tracks hovering an FX clip (fixes ALL-track / multi-track FX!) */
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int idx = find_fx_at((uint8_t)t, ph);
        if (idx >= 0) fx_clips[idx].init_defaults(next_t);
    }
    return true;
}

bool TapeEngine::set_active_fx_param(int param_idx, float delta) {
    if (param_idx < 0 || param_idx >= 4) return false;
    uint32_t ph = (uint32_t)playhead_;
    bool any = false;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int idx = find_fx_at((uint8_t)t, ph);
        if (idx >= 0) {
            fx_clips[idx].p[param_idx] = dsp::clampf(fx_clips[idx].p[param_idx] + delta, 0.0f, 1.0f);
            any = true;
        }
    }
    return any;
}

void TapeEngine::begin_fx_place() {
    fx_placing = true;
    fx_place_start = snap_enabled ? snap_frame((uint32_t)playhead_) : (uint32_t)playhead_;
}

void TapeEngine::cancel_fx_place() {
    fx_placing = false;
}

bool TapeEngine::finish_fx_place() {
    if (!fx_placing) return false;
    fx_placing = false;
    uint32_t end_f = snap_enabled ? snap_frame((uint32_t)playhead_) : (uint32_t)playhead_;
    uint32_t s0 = (fx_place_start <= end_f) ? fx_place_start : end_f;
    uint32_t s1 = (fx_place_start <= end_f) ? end_f : fx_place_start;
    if (s1 < s0 + 4800u) s1 = s0 + (uint32_t)((60.0f / dsp::clampf(bpm, 40.0f, 240.0f)) * 4.0f * (float)SAMPLE_RATE);

    push_undo();
    bool placed = false;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int slot = -1;
        for (int i = 0; i < TAPE_MAX_FX_CLIPS; i++) {
            if (!fx_clips[i].active) { slot = i; break; }
        }
        if (slot < 0) break;
        fx_clips[slot].active = true;
        fx_clips[slot].track = (uint8_t)t;
        fx_clips[slot].start_frame = s0;
        fx_clips[slot].end_frame = s1;
        fx_clips[slot].init_defaults(last_fx_type);
        placed = true;
    }
    return placed;
}

bool TapeEngine::add_whole_track_fx(uint8_t track) {
    if (track >= NUM_TAPE_TRACKS) return false;
    fx_placing = false;
    int slot = -1;
    for (int i = 0; i < TAPE_MAX_FX_CLIPS; i++) {
        if (!fx_clips[i].active) { slot = i; break; }
    }
    if (slot < 0) return false;
    push_undo();
    fx_clips[slot].active = true;
    fx_clips[slot].track = track;
    fx_clips[slot].start_frame = 0u;
    fx_clips[slot].end_frame = (uint32_t)(TAPE_MAX_SECONDS * SAMPLE_RATE);
    fx_clips[slot].init_defaults(last_fx_type);
    track_sel_mask = (uint8_t)(1u << track); /* Immediately focus that track's FX! */
    return true;
}

bool TapeEngine::add_whole_all_fx() {
    fx_placing = false;
    push_undo();
    bool any = false;
    for (uint8_t t = 0; t < NUM_TAPE_TRACKS; t++) {
        int slot = -1;
        for (int i = 0; i < TAPE_MAX_FX_CLIPS; i++) {
            if (!fx_clips[i].active) { slot = i; break; }
        }
        if (slot < 0) break;
        fx_clips[slot].active = true;
        fx_clips[slot].track = t;
        fx_clips[slot].start_frame = 0u;
        fx_clips[slot].end_frame = (uint32_t)(TAPE_MAX_SECONDS * SAMPLE_RATE);
        fx_clips[slot].init_defaults(last_fx_type);
        any = true;
    }
    if (any) track_sel_mask = 0x0Fu; /* Focus ALL tracks so UP/DOWN & A/B/C/D edit all 4 together! */
    return any;
}

void TapeEngine::toggle_play() {
    if (playing || countin_active || recording) {
        stop();
    } else {
        TapeLoopMode eff_loop = (loop_mode == LOOP_OFF && loop_enabled) ? LOOP_ALL : loop_mode;
        if (eff_loop >= LOOP_TRK_1 && eff_loop <= LOOP_TRK_4) {
            uint8_t rt = (uint8_t)(eff_loop - LOOP_TRK_1);
            uint32_t ls = 0u, le = 0u;
            if (get_track_bounds(rt, ls, le) && (le - ls) > 1024u) {
                loop_in = ls; loop_out = le;
                if (playhead_ < (double)ls || playhead_ >= (double)le) {
                    playhead_ = (double)ls;
                }
            }
        }
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            if (eff_loop == LOOP_SINGLES) {
                uint32_t ts = 0u, te = 0u;
                if (get_track_bounds((uint8_t)t, ts, te) && (te - ts) > 1024u) {
                    if (playhead_ >= (double)ts && playhead_ < (double)te) track_ph_[t] = playhead_;
                    else                                                   track_ph_[t] = (double)ts;
                } else {
                    track_ph_[t] = playhead_;
                }
            } else {
                track_ph_[t] = playhead_;
            }
        }
        playing = true;
    }
}

void TapeEngine::stop() {
    const bool was_singles = (playing && !recording && loop_mode == LOOP_SINGLES);
    stop_record_and_transport();
    countin_active = false;
    countin_rem_beats = 0;
    if (was_singles) {
        /* Keep linear playhead parked on the active selected track's current loop frame for instant editing! */
        uint32_t ts = 0u, te = 0u;
        bool snapped = false;
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            if (((track_sel_mask >> t) & 1u) && get_track_bounds((uint8_t)t, ts, te)) {
                playhead_ = track_ph_[t];
                snapped = true;
                break;
            }
        }
        if (!snapped) {
            for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                if (get_track_bounds((uint8_t)t, ts, te)) {
                    playhead_ = track_ph_[t];
                    break;
                }
            }
        }
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = playhead_;
    }
}

void TapeEngine::start_record(bool with_countin, uint8_t countin_beats) {
    if (!pool_ || pool_cap_ == 0) return;
    if (with_countin && countin_beats > 0) {
        /* IMPORTANT: Keep tape STATIONARY during countdown! */
        playing = false;
        recording = false;
        countin_active = true;
        countin_rem_beats = (int32_t)countin_beats;
        countin_samples_ = 0.0;
        metro_click_rem_ = 260;
        metro_accent_ = true;
        return;
    }

    push_undo();
    uint32_t ph = snap_enabled ? snap_frame((uint32_t)playhead_) : (uint32_t)playhead_;
    playhead_ = (double)ph;
    const bool is_sngl = (loop_mode == LOOP_SINGLES);

    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        rec_clip_idx_[t] = -1;
        rec_overdub_[t] = false;
        if (!((track_sel_mask >> t) & 1u)) {
            if (is_sngl) {
                uint32_t ts = 0u, te = 0u;
                if (get_track_bounds((uint8_t)t, ts, te) && (te - ts) > 1024u) {
                    track_ph_[t] = (ph >= ts && ph < te) ? (double)ph : (double)ts;
                } else {
                    track_ph_[t] = (double)ph;
                }
            } else {
                track_ph_[t] = (double)ph;
            }
            continue;
        }
        track_ph_[t] = (double)ph;

        int existing = find_clip_at((uint8_t)t, ph);
        if (existing >= 0) {
            rec_clip_idx_[t] = existing;
            rec_overdub_[t]  = true;
        } else {
            int slot = -1;
            for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
                if (!clips[i].active) { slot = i; break; }
            }
            if (slot >= 0 && pool_used_ + 48000u < pool_cap_) {
                TapeClip& c = clips[slot];
                c = TapeClip{};
                c.active = true;
                c.track = (uint8_t)t;
                c.start_frame = ph;
                c.len_frames = 0;
                c.pool_offset = pool_used_;
                c.pool_len = 0;
                rec_clip_idx_[t] = slot;
                rec_overdub_[t] = false;
            }
        }
    }

    recording = true;
    playing = true;
}

void TapeEngine::mark_preroll_anchor() {
    preroll_anchor_ = preroll_wr_;
}

void TapeEngine::start_record_on_track(uint8_t track, bool use_preroll) {
    if (track >= NUM_TAPE_TRACKS || !pool_ || pool_cap_ == 0) return;
    track_sel_mask = (uint8_t)(1u << track);
    countin_active = false;

    uint32_t wr_now = preroll_wr_;
    uint32_t avail  = use_preroll ? (wr_now - preroll_anchor_) : 0u;
    if (avail > 12000u) avail = 12000u; /* Cap at 250 ms max pre-roll */

    /* Check if audible input (pattern/synth/mic) arrived during the brief hold window */
    bool do_backfill = false;
    if (avail >= 64u) {
        if (playing) {
            do_backfill = true; /* Live punch-in over playing tape: ALWAYS capture exact press instant! */
        } else {
            int32_t peak = 0;
            for (uint32_t k = 0; k < avail; k += 4u) {
                int32_t v = preroll_buf_[(wr_now - avail + k) & (PREROLL_LEN - 1u)];
                if (v < 0) v = -v;
                if (v > peak) peak = v;
            }
            if (peak > 120) do_backfill = true; /* Non-silent pattern/note/mic already playing! */
        }
    }

    if (!do_backfill) {
        if (playing) {
            /* Live punch-in without transport jump */
            push_undo();
            uint32_t ph = (uint32_t)playhead_;
            for (int t = 0; t < NUM_TAPE_TRACKS; t++) { rec_clip_idx_[t] = -1; rec_overdub_[t] = false; }
            int existing = find_clip_at(track, ph);
            if (existing >= 0) {
                rec_clip_idx_[track] = existing;
                rec_overdub_[track]  = true;
            } else {
                int slot = -1;
                for (int i = 0; i < TAPE_MAX_CLIPS; i++) { if (!clips[i].active) { slot = i; break; } }
                if (slot >= 0 && pool_used_ + 48000u < pool_cap_) {
                    TapeClip& c = clips[slot];
                    c = TapeClip{};
                    c.track = track; c.start_frame = ph; c.len_frames = 0;
                    c.pool_offset = pool_used_; c.pool_len = 0;
                    rec_clip_idx_[track] = slot;
                    rec_overdub_[track]  = false;
                    c.active = true;
                }
            }
            recording = true;
            return;
        }
        start_record(false, 0);
        return;
    }

    /* Zero-latency Pre-Roll Back-Fill: seamlessly prepend audio from the exact instant button went down! */
    push_undo();
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) { rec_clip_idx_[t] = -1; rec_overdub_[t] = false; }

    const bool was_playing = playing;
    uint32_t start_ph = 0u;
    uint32_t fill_n   = avail;
    if (was_playing) {
        uint32_t cur_ph = (uint32_t)playhead_;
        start_ph = (cur_ph >= avail) ? (cur_ph - avail) : 0u;
        fill_n   = cur_ph - start_ph;
    } else {
        start_ph = snap_enabled ? snap_frame((uint32_t)playhead_) : (uint32_t)playhead_;
    }

    int existing = find_clip_at(track, start_ph);
    if (existing >= 0) {
        TapeClip& c = clips[existing];
        for (uint32_t k = 0; k < fill_n; k++) {
            uint32_t rel = (start_ph + k >= c.start_frame) ? (start_ph + k - c.start_frame) : 0u;
            uint32_t wp = c.pool_offset + (uint32_t)((float)rel * c.speed);
            if (rel < c.len_frames && wp < pool_cap_) {
                float old_s = (float)pool_[wp] * (1.0f / 32768.0f);
                float pre_s = (float)preroll_buf_[(wr_now - fill_n + k) & (PREROLL_LEN - 1u)] * (1.0f / 32768.0f);
                pool_[wp] = (int16_t)(dsp::fast_tanh(old_s + pre_s) * 32760.0f);
            }
        }
        rec_clip_idx_[track] = existing;
        rec_overdub_[track]  = true;
    } else {
        int slot = -1;
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            if (!clips[i].active) { slot = i; break; }
        }
        if (slot >= 0 && pool_used_ + fill_n + 48000u < pool_cap_) {
            TapeClip& c = clips[slot];
            c = TapeClip{};
            c.track       = track;
            c.start_frame = start_ph;
            c.pool_offset = pool_used_;
            for (uint32_t k = 0; k < fill_n; k++) {
                pool_[c.pool_offset + k] = preroll_buf_[(wr_now - fill_n + k) & (PREROLL_LEN - 1u)];
            }
            c.pool_len    = fill_n;
            c.len_frames  = fill_n;
            rec_clip_idx_[track] = slot;
            rec_overdub_[track]  = false;
            c.active = true;
        }
    }

    if (!was_playing) {
        playhead_ = (double)(start_ph + fill_n);
    }
    recording = true;
    playing   = true;
}

void TapeEngine::stop_record_and_transport() {
    if (recording) {
        recording = false;
        const bool snap_grid = snap_enabled && (snap_mode == SNAP_BEAT || snap_mode == SNAP_BAR);
        const bool snap_clip = snap_enabled && (snap_mode == SNAP_CLIP);
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            int idx = rec_clip_idx_[t];
            if (idx >= 0 && !rec_overdub_[t]) {
                TapeClip& c = clips[idx];
                if (c.len_frames < 256u) {
                    c.active = false;
                } else {
                    uint32_t raw_end = c.start_frame + c.len_frames;
                    if (snap_grid) {
                        /* Trim late-release overhang cleanly onto the snapped beat/bar boundary!
                         * (Early release preserves all audio while loop bounds snap out to the beat/bar!) */
                        uint32_t snapped_end = snap_frame(raw_end);
                        if (snapped_end > c.start_frame + 512u && snapped_end < raw_end) {
                            uint32_t new_len = snapped_end - c.start_frame;
                            c.len_frames = new_len;
                            if (c.pool_len > new_len) c.pool_len = new_len;
                        }
                    } else if (snap_clip) {
                        /* Snap recording end to nearest OTHER clip's boundary within 0.5 s! */
                        uint32_t best = raw_end;
                        uint32_t best_d = 24000u;
                        for (int oi = 0; oi < TAPE_MAX_CLIPS; oi++) {
                            if (oi == idx || !clips[oi].active || clips[oi].len_frames == 0u) continue;
                            uint32_t pts[2] = {clips[oi].start_frame, clips[oi].start_frame + clips[oi].len_frames};
                            for (int k = 0; k < 2; k++) {
                                uint32_t d = (pts[k] > raw_end) ? (pts[k] - raw_end) : (raw_end - pts[k]);
                                if (d < best_d) { best_d = d; best = pts[k]; }
                            }
                        }
                        if (best > c.start_frame + 512u && best != raw_end) {
                            uint32_t new_len = best - c.start_frame;
                            if (new_len < c.len_frames) {
                                c.len_frames = new_len;
                                if (c.pool_len > new_len) c.pool_len = new_len;
                            } else if (pool_ && c.pool_offset + new_len < pool_cap_) {
                                for (uint32_t p = c.pool_len; p < new_len; p++) pool_[c.pool_offset + p] = 0;
                                c.pool_len   = new_len;
                                c.len_frames = new_len;
                            }
                        }
                    }
                    pool_used_ = c.pool_offset + c.pool_len;
                }
            }
            rec_clip_idx_[t] = -1;
            rec_overdub_[t] = false;
        }
    }
    /* User spec: stopping recording stops the tape transport too! */
    playing = false;
    countin_active = false;
}

void TapeEngine::scrub(int32_t delta_frames) {
    if (recording) return;
    double np = playhead_ + (double)delta_frames;
    double max_f = (double)(TAPE_MAX_SECONDS * SAMPLE_RATE - 1);
    if (np < 0.0) np = 0.0;
    if (np > max_f) np = max_f;
    playhead_ = np;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = np;
    reel_angle_ += (float)delta_frames * 0.00018f;
    if (selecting) {
        sel_end = (uint32_t)playhead_;
        has_selection = true;
    }
}

void TapeEngine::snap_track_to_zero(uint8_t /*track*/) {
    /* Snapping ANY track to 0.0 cleanly aligns & rewinds all 4 tracks to 0.0! */
    snap_all_to_zero();
}

void TapeEngine::snap_all_to_zero() {
    uint32_t earliest = 0xFFFFFFFFu;
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        if (clips[i].active && clips[i].start_frame < earliest) {
            earliest = clips[i].start_frame;
        }
    }
    if (earliest != 0xFFFFFFFFu && earliest > 0u) {
        push_undo();
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            if (clips[i].active) {
                clips[i].start_frame = (clips[i].start_frame >= earliest) ? (clips[i].start_frame - earliest) : 0u;
            }
        }
    }
    playhead_ = 0.0;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = 0.0;
    reel_angle_ = 0.0f;
}

void TapeEngine::begin_selection() {
    selecting = true;
    sel_start = (uint32_t)playhead_;
    sel_end   = sel_start;
}

void TapeEngine::update_selection() {
    if (selecting) {
        sel_end = (uint32_t)playhead_;
        has_selection = (sel_end != sel_start);
    }
}

void TapeEngine::end_selection() {
    if (!selecting) return;
    selecting = false;
    uint32_t d = (sel_end > sel_start) ? (sel_end - sel_start) : (sel_start - sel_end);
    has_selection = (d >= 512u);
}

void TapeEngine::clear_selection() {
    selecting = false;
    has_selection = false;
    sel_start = sel_end = 0;
}

bool TapeEngine::select_hovered_clip() {
    const TapeClip* c = active_clip();
    if (!c || !c->active || c->len_frames < 256u) return false;
    selecting     = false;
    sel_start     = c->start_frame;
    sel_end       = c->start_frame + c->len_frames;
    has_selection = true;
    return true;
}

bool TapeEngine::select_and_copy_hovered_clip() {
    const TapeClip* c = active_clip();
    if (!c || !c->active || c->len_frames < 256u) return false;
    clipboard_clip   = *c;
    clipboard_has    = true;
    clipboard_is_cut = false;
    set_playhead_frame(c->start_frame); /* Align lifted bar cleanly directly above the source clip! */
    clear_selection();
    return true;
}

bool TapeEngine::cut_hovered_clip() {
    int idx = active_clip_index();
    if (idx < 0 || !clips[idx].active || clips[idx].len_frames < 256u) return false;
    push_undo();
    clipboard_clip   = clips[idx];
    clipboard_has    = true;
    clipboard_is_cut = true;
    uint32_t st = clips[idx].start_frame;
    clips[idx].active = false;
    set_playhead_frame(st); /* Lifted bar rises straight up from where the clip was cut! */
    clear_selection();
    return true;
}

bool TapeEngine::copy_selection() {
    if (!has_selection) return false;
    uint32_t s0 = (sel_start <= sel_end) ? sel_start : sel_end;
    uint32_t s1 = (sel_start <= sel_end) ? sel_end : sel_start;
    if (s1 <= s0 + 256u) return false;

    /* Find first overlapping clip on primary selected track and slice its exact pool sub-range */
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            const TapeClip& c = clips[i];
            if (!c.active || c.track != t) continue;
            uint32_t c0 = c.start_frame;
            uint32_t c1 = c.start_frame + c.len_frames;
            if (c1 <= s0 || c0 >= s1) continue;
            uint32_t o0 = (s0 > c0) ? s0 : c0;
            uint32_t o1 = (s1 < c1) ? s1 : c1;
            if (o1 <= o0 + 256u) continue;

            clipboard_clip = c;
            uint32_t new_len = o1 - o0;
            uint32_t src_off = 0u;
            uint32_t src_len = c.pool_len;
            if (o0 != c0 || o1 != c1) {
                uint32_t rel0 = o0 - c0;
                src_off = (uint32_t)((float)rel0 * c.speed);
                src_len = (uint32_t)((float)new_len * c.speed);
                if (src_off >= c.pool_len) src_off = 0u;
                if (src_off + src_len > c.pool_len) src_len = c.pool_len - src_off;
            }
            clipboard_clip.pool_offset = c.pool_offset + src_off;
            clipboard_clip.pool_len    = src_len;
            clipboard_clip.len_frames  = new_len;
            clipboard_has    = true;
            clipboard_is_cut = false;
            set_playhead_frame(o0); /* Align lifted copy bar directly over source start! */
            clear_selection();
            return true;
        }
    }
    return false;
}

bool TapeEngine::cut_selection() {
    if (!has_selection) return false;
    uint32_t s0 = (sel_start <= sel_end) ? sel_start : sel_end;
    uint32_t s1 = (sel_start <= sel_end) ? sel_end : sel_start;
    if (s1 <= s0 + 256u) return false;

    /* Find overlapping clip on primary selected track, lift its exact sub-range, and carve it cleanly out! */
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            TapeClip& c = clips[i];
            if (!c.active || c.track != t) continue;
            uint32_t c0 = c.start_frame;
            uint32_t c1 = c.start_frame + c.len_frames;
            if (c1 <= s0 || c0 >= s1) continue;
            uint32_t o0 = (s0 > c0) ? s0 : c0;
            uint32_t o1 = (s1 < c1) ? s1 : c1;
            if (o1 <= o0 + 256u) continue;

            push_undo();

            /* Populate lifted clipboard with exact carved sub-span */
            clipboard_clip = c;
            uint32_t new_len = o1 - o0;
            uint32_t src_off = 0u;
            uint32_t src_len = c.pool_len;
            if (o0 != c0 || o1 != c1) {
                uint32_t rel0 = o0 - c0;
                src_off = (uint32_t)((float)rel0 * c.speed);
                src_len = (uint32_t)((float)new_len * c.speed);
                if (src_off >= c.pool_len) src_off = 0u;
                if (src_off + src_len > c.pool_len) src_len = c.pool_len - src_off;
            }
            clipboard_clip.pool_offset = c.pool_offset + src_off;
            clipboard_clip.pool_len    = src_len;
            clipboard_clip.len_frames  = new_len;
            clipboard_has    = true;
            clipboard_is_cut = true;

            /* Carve [o0..o1] out of original clip cleanly (preserving left/right remainders!) */
            bool has_left  = (o0 > c0 + 256u);
            bool has_right = (c1 > o1 + 256u);
            if (!has_left && !has_right) {
                c.active = false;
            } else if (has_left && !has_right) {
                uint32_t l_len = o0 - c0;
                uint32_t l_src = (uint32_t)((float)l_len * c.speed);
                if (l_src > c.pool_len) l_src = c.pool_len;
                c.len_frames = l_len;
                c.pool_len   = l_src;
            } else if (!has_left && has_right) {
                uint32_t trim_len = o1 - c0;
                uint32_t trim_src = (uint32_t)((float)trim_len * c.speed);
                if (trim_src >= c.pool_len) {
                    c.active = false;
                } else {
                    c.start_frame  = o1;
                    c.len_frames   = c1 - o1;
                    c.pool_offset += trim_src;
                    c.pool_len    -= trim_src;
                }
            } else {
                /* Middle cut: keep left piece in-place and place right remainder in a free clip slot */
                TapeClip right = c;
                uint32_t r_off_tl = o1 - c0;
                uint32_t r_src = (uint32_t)((float)r_off_tl * c.speed);
                if (r_src < c.pool_len) {
                    right.start_frame  = o1;
                    right.len_frames   = c1 - o1;
                    right.pool_offset  = c.pool_offset + r_src;
                    right.pool_len     = c.pool_len - r_src;
                    for (int s = 0; s < TAPE_MAX_CLIPS; s++) {
                        if (!clips[s].active) { clips[s] = right; break; }
                    }
                }
                uint32_t l_len = o0 - c0;
                uint32_t l_src = (uint32_t)((float)l_len * c.speed);
                if (l_src > c.pool_len) l_src = c.pool_len;
                c.len_frames = l_len;
                c.pool_len   = l_src;
            }

            set_playhead_frame(o0); /* Lifted cut bar sits cleanly above the gap it left! */
            clear_selection();
            return true;
        }
    }
    return false;
}

bool TapeEngine::paste_clipboard_at(uint32_t target_frame, bool apply_snap) {
    if (!clipboard_has) return false;
    uint32_t ph = apply_snap ? snap_frame(target_frame) : target_frame;
    uint32_t max_f = (uint32_t)(TAPE_MAX_SECONDS * SAMPLE_RATE - 1);
    if (ph > max_f) ph = max_f;
    push_undo();
    bool pasted = false;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int slot = -1;
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            if (!clips[i].active) { slot = i; break; }
        }
        if (slot < 0) break;
        clips[slot] = clipboard_clip;
        clips[slot].active = true;
        clips[slot].track = (uint8_t)t;
        clips[slot].start_frame = ph;
        pasted = true;
    }
    clear_selection();
    return pasted;
}

bool TapeEngine::paste_clipboard() {
    return paste_clipboard_at((uint32_t)playhead_, snap_enabled);
}

bool TapeEngine::split_at_playhead() {
    uint32_t ph = snap_enabled ? snap_frame((uint32_t)playhead_) : (uint32_t)playhead_;
    bool did_any = false;
    push_undo();

    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int idx = find_clip_at((uint8_t)t, ph);
        if (idx < 0) continue;
        TapeClip& left = clips[idx];
        if (ph <= left.start_frame + 512u || ph >= left.start_frame + left.len_frames - 512u) continue;

        int slot = -1;
        for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
            if (!clips[i].active) { slot = i; break; }
        }
        if (slot < 0) break;

        uint32_t cut_rel = ph - left.start_frame;
        uint32_t right_len = left.len_frames - cut_rel;

        TapeClip right = left;
        right.start_frame = ph;
        right.len_frames = right_len;
        uint32_t src_cut = (uint32_t)((float)cut_rel * left.speed);
        if (src_cut >= left.pool_len) src_cut = left.pool_len / 2u;
        right.pool_offset = left.pool_offset + src_cut;
        right.pool_len = left.pool_len - src_cut;

        left.len_frames = cut_rel;
        left.pool_len = src_cut;

        clips[slot] = right;
        did_any = true;
    }
    return did_any;
}

bool TapeEngine::delete_at_playhead() {
    uint32_t ph = (uint32_t)playhead_;
    /* First delete any hovered FX clip on selected track(s), else delete hovered audio clip */
    bool did_any = false;
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int fxi = find_fx_at((uint8_t)t, ph);
        if (fxi >= 0) {
            if (!did_any) push_undo();
            fx_clips[fxi].active = false;
            did_any = true;
        }
    }
    if (did_any) return true;

    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (!((track_sel_mask >> t) & 1u)) continue;
        int idx = find_clip_at((uint8_t)t, ph);
        if (idx >= 0) {
            if (!did_any) push_undo();
            clips[idx].active = false;
            did_any = true;
        }
    }
    return did_any;
}

void TapeEngine::clear_track(uint8_t track) {
    if (track >= NUM_TAPE_TRACKS) return;
    stop_record_and_transport();
    push_undo();
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        if (clips[i].active && clips[i].track == track) clips[i].active = false;
    }
    for (int i = 0; i < TAPE_MAX_FX_CLIPS; i++) {
        if (fx_clips[i].active && fx_clips[i].track == track) fx_clips[i].active = false;
    }
}

void TapeEngine::clear_all_tracks() {
    stop_record_and_transport();
    push_undo();
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) clips[i].active = false;
    for (int i = 0; i < TAPE_MAX_FX_CLIPS; i++) fx_clips[i].active = false;
    pool_used_ = 0;
}

bool TapeEngine::get_track_bounds(uint8_t track, uint32_t& out_start, uint32_t& out_end) const {
    if (track >= NUM_TAPE_TRACKS) { out_start = 0u; out_end = 0u; return false; }
    uint32_t mn = 0xFFFFFFFFu;
    uint32_t mx = 0u;
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        if (!clips[i].active || clips[i].track != track || clips[i].len_frames == 0u) continue;
        if (clips[i].start_frame < mn) mn = clips[i].start_frame;
        uint32_t e = clips[i].start_frame + clips[i].len_frames;
        if (e > mx) mx = e;
    }
    if (mn == 0xFFFFFFFFu || mx <= mn) { out_start = 0u; out_end = 0u; return false; }
    uint32_t grid = snap_grid_frames();
    if (grid > 0u) {
        uint32_t s0 = snap_frame(mn);
        uint32_t s1 = snap_frame(mx);
        if (s1 <= s0) s1 = s0 + grid;
        out_start = s0;
        out_end   = s1;
    } else {
        out_start = mn;
        out_end   = mx;
    }
    return true;
}

uint32_t TapeEngine::recorded_end_frame() const {
    uint32_t max_end = 0u;
    for (int i = 0; i < TAPE_MAX_CLIPS; i++) {
        if (!clips[i].active) continue;
        uint32_t e = clips[i].start_frame + clips[i].len_frames;
        if (e > max_end) max_end = e;
    }
    if (max_end < 4800u) {
        float spb = (60.0f / dsp::clampf(bpm, 40.0f, 240.0f)) * (float)SAMPLE_RATE;
        return (uint32_t)(spb * 8.0f);
    }
    uint32_t grid = snap_grid_frames();
    if (grid > 0u) {
        uint32_t s1 = snap_frame(max_end);
        if (s1 < grid) s1 = grid;
        return s1;
    }
    return max_end;
}

void TapeEngine::set_loop_mode(TapeLoopMode m) {
    if (m >= LOOP_COUNT) m = LOOP_OFF;
    loop_mode    = m;
    loop_enabled = (m != LOOP_OFF);
    if (m == LOOP_ALL) {
        loop_in  = 0u;
        loop_out = recorded_end_frame();
    } else if (m >= LOOP_TRK_1 && m <= LOOP_TRK_4) {
        uint32_t ls = 0u, le = 0u;
        if (get_track_bounds((uint8_t)(m - LOOP_TRK_1), ls, le)) {
            loop_in  = ls;
            loop_out = le;
        }
    } else if (m == LOOP_SINGLES) {
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            uint32_t ts = 0u, te = 0u;
            if (get_track_bounds((uint8_t)t, ts, te) && (te - ts) > 1024u) {
                if (playhead_ >= (double)ts && playhead_ < (double)te) track_ph_[t] = playhead_;
                else                                                   track_ph_[t] = (double)ts;
            } else {
                track_ph_[t] = playhead_;
            }
        }
    }
}

void TapeEngine::step_loop_mode(int dir) {
    int cur = (int)((loop_mode == LOOP_OFF && loop_enabled) ? LOOP_ALL : loop_mode);
    int nxt = dsp::clampi(cur + (dir > 0 ? 1 : -1), 0, (int)LOOP_COUNT - 1);
    set_loop_mode((TapeLoopMode)nxt);
}

void TapeEngine::toggle_loop_region() {
    set_loop_mode((loop_mode == LOOP_OFF && !loop_enabled) ? LOOP_ALL : LOOP_OFF);
}

float TapeEngine::pool_usage01() const {
    if (pool_cap_ == 0) return 0.0f;
    return dsp::clampf((float)pool_used_ / (float)pool_cap_, 0.0f, 1.0f);
}

float TapeEngine::peak_at_rel(const TapeClip& c, uint32_t rel, uint32_t window_frames) const {
    if (!pool_ || !c.active || c.pool_len == 0 || rel >= c.len_frames) return 0.0f;
    uint32_t src = (uint32_t)((float)rel * c.speed);
    if (c.reverse) src = (src < c.pool_len) ? (c.pool_len - 1u - src) : 0u;
    uint32_t p0 = c.pool_offset + src;
    uint32_t p1 = p0 + (window_frames > 0 ? window_frames : 1u);
    if (p0 >= pool_cap_) return 0.0f;
    if (p1 > c.pool_offset + c.pool_len) p1 = c.pool_offset + c.pool_len;
    if (p1 > pool_cap_) p1 = pool_cap_;
    int32_t mx = 0;
    uint32_t stride = (p1 - p0) / 16u;
    if (stride < 1u) stride = 1u;
    for (uint32_t i = p0; i < p1; i += stride) {
        int32_t a = pool_[i];
        if (a < 0) a = -a;
        if (a > mx) mx = a;
    }
    return (float)mx * (1.0f / 32768.0f);
}

float TapeEngine::peak_at(const TapeClip& c, uint32_t timeline_frame, uint32_t window_frames) const {
    if (timeline_frame < c.start_frame || timeline_frame >= c.start_frame + c.len_frames) return 0.0f;
    return peak_at_rel(c, timeline_frame - c.start_frame, window_frames);
}

void TapeEngine::process(const float* in_l, const float* in_r,
                         float* out_l, float* out_r,
                         uint32_t nframes,
                         bool metro_enabled, float metro_vol) {
    const float spb = (60.0f / dsp::clampf(bpm, 40.0f, 240.0f)) * (float)SAMPLE_RATE;
    const float inv_spb = 1.0f / spb;

    /* Pre-filter active audio clips & active FX clips ONCE per block */
    int block_clips[16];
    int n_block_clips = 0;
    int trk_fx_idx[NUM_TAPE_TRACKS] = {-1, -1, -1, -1};
    const TapeLoopMode eff_loop = (loop_mode == LOOP_OFF && loop_enabled) ? LOOP_ALL : loop_mode;
    const bool is_singles = (eff_loop == LOOP_SINGLES);
    uint32_t ph0 = (uint32_t)playhead_;

    uint32_t t_start[NUM_TAPE_TRACKS] = {0u, 0u, 0u, 0u};
    uint32_t t_end[NUM_TAPE_TRACKS]   = {0u, 0u, 0u, 0u};
    bool     t_has[NUM_TAPE_TRACKS]   = {false, false, false, false};
    uint32_t trk_ph0[NUM_TAPE_TRACKS] = {ph0, ph0, ph0, ph0};
    uint32_t ref_ls = 0u, ref_le = 0u;
    bool     ref_has = false;

    if (playing) {
        if (is_singles) {
            for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                t_has[t] = get_track_bounds((uint8_t)t, t_start[t], t_end[t]) && ((t_end[t] - t_start[t]) > 1024u);
                if (recording && rec_clip_idx_[t] >= 0) {
                    track_ph_[t] = playhead_;
                } else if (t_has[t]) {
                    if (track_ph_[t] < (double)t_start[t] || track_ph_[t] >= (double)t_end[t]) {
                        track_ph_[t] = (double)t_start[t];
                    }
                }
                trk_ph0[t] = (uint32_t)track_ph_[t];
            }
        } else if (eff_loop >= LOOP_TRK_1 && eff_loop <= LOOP_TRK_4) {
            ref_has = get_track_bounds((uint8_t)(eff_loop - LOOP_TRK_1), ref_ls, ref_le) && ((ref_le - ref_ls) > 1024u);
        }
    }

    if (playing && pool_) {
        for (int ci = 0; ci < TAPE_MAX_CLIPS && n_block_clips < 16; ci++) {
            const TapeClip& c = clips[ci];
            if (!c.active || c.pool_len < 4u) continue;
            if ((track_mute_mask >> c.track) & 1u) continue;
            if (recording && rec_clip_idx_[c.track] == ci && !rec_overdub_[c.track]) continue;

            uint32_t cph = trk_ph0[c.track];
            bool near_cur = (cph + 384u >= c.start_frame && cph <= c.start_frame + c.len_frames + 384u);
            /* Also include loop-start / loop-end clip when a track wraps mid-block! */
            bool near_wrap = false;
            if (is_singles && t_has[c.track] && !(recording && rec_clip_idx_[c.track] >= 0)) {
                if (cph + 384u >= t_end[c.track] && c.start_frame <= t_start[c.track] + 384u) near_wrap = true;
                if (cph <= t_start[c.track] + 384u && c.start_frame + c.len_frames + 384u >= t_end[c.track]) near_wrap = true;
            } else if (eff_loop == LOOP_ALL && !recording) {
                uint32_t ae = recorded_end_frame();
                if (cph + 384u >= ae && c.start_frame <= 384u) near_wrap = true;
            } else if (ref_has && !recording) {
                if (cph + 384u >= ref_le && c.start_frame <= ref_ls + 384u && c.start_frame + c.len_frames >= ref_ls) near_wrap = true;
                if (cph <= ref_ls + 384u && c.start_frame + c.len_frames + 384u >= ref_le && c.start_frame <= ref_le) near_wrap = true;
            }
            if (!near_cur && !near_wrap) continue;
            block_clips[n_block_clips++] = ci;
        }
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            trk_fx_idx[t] = find_fx_at((uint8_t)t, trk_ph0[t]);
            if (trk_fx_idx[t] >= 0) {
                const TapeFxClip& fx = fx_clips[trk_fx_idx[t]];
                if (fx.type == TFX_FILTER) {
                    fx_svf_[t].set_params_norm(fx.p[0], fx.p[1] * 0.92f);
                } else if (fx.type == TFX_GRAIN) {
                    fx_svf_[t].set_params_norm(0.22f + (1.0f - fx.p[3]) * 0.65f, 0.18f);
                }
            }
        }
    }

    /* Advance shared FX LFO & per-track Tremolo LFOs cleanly */
    fx_lfo_ph_ += 3.2f * ((float)nframes * dsp::INV_SR);
    if (fx_lfo_ph_ >= 1.0f) fx_lfo_ph_ -= 1.0f;
    const float fx_lfo_val = dsp::fast_sin01(fx_lfo_ph_);

    float trk_trem_val[NUM_TAPE_TRACKS] = {1.0f, 1.0f, 1.0f, 1.0f};
    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        if (trk_fx_idx[t] >= 0 && fx_clips[trk_fx_idx[t]].type == TFX_VOLUME) {
            const TapeFxClip& fx = fx_clips[trk_fx_idx[t]];
            float rate_hz = 1.0f + fx.p[3] * 13.0f; /* 1..14 Hz rhythmic tremolo */
            fx_trem_ph_[t] += rate_hz * ((float)nframes * dsp::INV_SR);
            if (fx_trem_ph_[t] >= 1.0f) fx_trem_ph_[t] -= (float)((int)fx_trem_ph_[t]);
            float lfo01 = 0.5f + 0.5f * dsp::fast_sin01(fx_trem_ph_[t]);
            trk_trem_val[t] = 1.0f - fx.p[2] * lfo01;
        }
    }

    for (uint32_t i = 0; i < nframes; i++) {
        float mix_l = 0.0f;
        float mix_r = 0.0f;

        /* Continuously capture live input into 341 ms pre-roll ring for zero-latency hold-to-record! */
        const float mono_in = 0.5f * (in_l[i] + in_r[i]);
        preroll_buf_[preroll_wr_ & (PREROLL_LEN - 1u)] = (int16_t)(dsp::clampf(mono_in, -0.99f, 0.99f) * 32760.0f);
        preroll_wr_++;

        /* 1. Count-In Countdown (TAPE STAYS 100% STATIONARY DURING COUNTDOWN!) */
        if (countin_active) {
            countin_samples_ += 1.0;
            if (countin_samples_ >= (double)spb) {
                countin_samples_ -= (double)spb;
                countin_rem_beats--;
                if (countin_rem_beats <= 0) {
                    countin_active = false;
                    start_record(false, 0);
                } else {
                    metro_click_rem_ = 220;
                    metro_accent_ = (countin_rem_beats == 1);
                }
            }
        }

        /* 2. Tape Playback + Per-Track Non-Destructive FX + Record/Overdub */
        if (playing) {
            uint32_t ph = (uint32_t)playhead_;

            float trk_l[NUM_TAPE_TRACKS] = {0.0f, 0.0f, 0.0f, 0.0f};
            float trk_r[NUM_TAPE_TRACKS] = {0.0f, 0.0f, 0.0f, 0.0f};

            for (int bi = 0; bi < n_block_clips; bi++) {
                const TapeClip& c = clips[block_clips[bi]];
                double c_playhead = (is_singles && !(recording && rec_clip_idx_[c.track] >= 0))
                                  ? track_ph_[c.track] : playhead_;
                uint32_t cph = (uint32_t)c_playhead;
                if (cph < c.start_frame || cph >= c.start_frame + c.len_frames) continue;

                float rel = (float)(c_playhead - (double)c.start_frame);
                const float plen_f = (float)(c.pool_len - 1u);

                auto read_pool_sample = [&](float pos_f, bool wrap) -> float {
                    if (wrap && plen_f > 2.0f) {
                        if (pos_f < 0.0f || pos_f >= plen_f) {
                            int32_t k = (int32_t)(pos_f / plen_f);
                            pos_f -= (float)k * plen_f;
                            if (pos_f < 0.0f) pos_f += plen_f;
                            if (pos_f >= plen_f) pos_f -= plen_f;
                        }
                    } else {
                        if (pos_f < 0.0f || pos_f >= plen_f) return 0.0f;
                    }
                    uint32_t p0 = c.pool_offset + (uint32_t)pos_f;
                    if (p0 + 1u >= pool_cap_) return 0.0f;
                    float frac = pos_f - (float)((uint32_t)pos_f);
                    float s0 = (float)pool_[p0] * (1.0f / 32768.0f);
                    float s1 = (float)pool_[p0 + 1u] * (1.0f / 32768.0f);
                    return s0 + frac * (s1 - s0);
                };

                /* Base clip sample */
                float base_pos = rel * c.speed;
                if (c.reverse) base_pos = plen_f - base_pos;

                float smp = 0.0f;
                /* Non-Destructive SPEED FX (0.25x..4.0x, anchored at FX start, wraps smoothly so 2x/4x NEVER goes silent!) */
                if (trk_fx_idx[c.track] >= 0 && fx_clips[trk_fx_idx[c.track]].type == TFX_SPEED) {
                    const TapeFxClip& fx = fx_clips[trk_fx_idx[c.track]];
                    float spd_mul = fx_speed_from_norm(fx.p[0]); /* 0.25x .. 4.0x! */
                    bool  fx_rev  = (fx.p[2] > 0.5f) ? !c.reverse : c.reverse;
                    float fx_anchor_rel = (fx.start_frame > c.start_frame)
                                        ? (float)(fx.start_frame - c.start_frame) : 0.0f;
                    float fx_elapsed = (float)(c_playhead - (double)(fx.start_frame > c.start_frame ? fx.start_frame : c.start_frame));
                    if (fx_elapsed < 0.0f) fx_elapsed = 0.0f;
                    float wow_off = fx_lfo_val * fx.p[1] * 220.0f; /* lush tape wow/flutter! */
                    float anchor_src = fx_anchor_rel * c.speed;
                    float fx_pos = fx_rev
                                 ? (plen_f - anchor_src - fx_elapsed * c.speed * spd_mul + wow_off)
                                 : (anchor_src + fx_elapsed * c.speed * spd_mul + wow_off);
                    float wet = read_pool_sample(fx_pos, true);
                    float mix = fx.p[3];
                    if (mix < 0.99f) {
                        float dry = read_pool_sample(base_pos, false);
                        smp = dry * (1.0f - mix) + wet * mix;
                    } else {
                        smp = wet;
                    }
                } else {
                    /* Optional subtle vinyl flutter when GRAIN p[2] > 0 */
                    if (trk_fx_idx[c.track] >= 0 && fx_clips[trk_fx_idx[c.track]].type == TFX_GRAIN) {
                        base_pos += fx_lfo_val * fx_clips[trk_fx_idx[c.track]].p[2] * 90.0f;
                    }
                    smp = read_pool_sample(base_pos, false);
                }

                float fade_samps = dsp::clampf(c.fade_ms, 2.0f, 500.0f) * 48.0f;
                float env = 1.0f;
                if (rel < fade_samps) env = rel / fade_samps;
                float rem = (float)(c.len_frames) - rel;
                if (rem < fade_samps) {
                    float e2 = rem / fade_samps;
                    if (e2 < env) env = e2;
                }
                if (env < 0.0f) env = 0.0f;

                /* Unity center pan law (1.0f at center) -> exact 1:1 playback volume parity with live playing! */
                float g = c.gain * track_vol[c.track] * env;
                float pl = (c.pan > 0.0f) ? (1.0f - c.pan) : 1.0f;
                float pr = (c.pan < 0.0f) ? (1.0f + c.pan) : 1.0f;
                trk_l[c.track] += smp * g * pl;
                trk_r[c.track] += smp * g * pr;
            }

            /* Apply Per-Track Non-Destructive FX Regions! */
            for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                float sl = trk_l[t];
                float sr = trk_r[t];
                if (trk_fx_idx[t] >= 0) {
                    const TapeFxClip& fx = fx_clips[trk_fx_idx[t]];
                    switch (fx.type) {
                        case TFX_VOLUME: {
                            /* VOL: 0%..200% (0.0x..2.0x), PAN: true hard stereo L..R, TRM: depth, SPD: 1..14 Hz! */
                            float gain = fx.p[0] * 2.0f;
                            float pan = (fx.p[1] - 0.5f) * 2.0f; /* -1..+1 */
                            float gl = (pan > 0.0f) ? (1.0f - pan) : 1.0f;
                            float gr = (pan < 0.0f) ? (1.0f + pan) : 1.0f;
                            float tr = trk_trem_val[t];
                            sl *= gain * tr * gl;
                            sr *= gain * tr * gr;
                            break;
                        }
                        case TFX_GRAIN: {
                            /* Vintage vinyl crackle + hiss + warm tape saturation + lo-fi tone */
                            float n = fx_rng_.next_bipolar();
                            float pop = (n > 0.9960f) ? (n * fx.p[0] * 0.50f) : (n * fx.p[0] * 0.020f);
                            float drv = 1.0f + fx.p[1] * 3.8f;
                            float m = dsp::fast_tanh((0.5f * (sl + sr) + pop) * drv);
                            float flt = fx_svf_[t].process(m, 0);
                            sl = sl * 0.25f + flt * 0.75f;
                            sr = sr * 0.25f + flt * 0.75f;
                            break;
                        }
                        case TFX_FILTER: {
                            /* Expressive DJ / Resonant Sweep Filter: LP / HP / BP (40 Hz..16 kHz) */
                            int mode = (fx.p[2] < 0.33f) ? 0 : ((fx.p[2] < 0.66f) ? 1 : 2);
                            float drv_in = dsp::fast_tanh(0.5f * (sl + sr) * 1.25f);
                            float m = fx_svf_[t].process(drv_in, mode);
                            float mix = fx.p[3];
                            sl = sl * (1.0f - mix) + m * mix;
                            sr = sr * (1.0f - mix) + m * mix;
                            break;
                        }
                        case TFX_CRUSH: {
                            uint32_t hold_n = 1u + (uint32_t)(fx.p[1] * 32.0f);
                            if (++fx_hold_cnt_[t] >= hold_n) {
                                fx_hold_cnt_[t] = 0u;
                                float levels = 2.0f + (1.0f - fx.p[0]) * 26.0f;
                                float m = dsp::fast_tanh(0.5f * (sl + sr) * (1.0f + fx.p[2] * 3.5f));
                                fx_hold_s_[t] = (float)((int)(m * levels)) / levels;
                            }
                            float mix = fx.p[3];
                            sl = sl * (1.0f - mix) + fx_hold_s_[t] * mix;
                            sr = sr * (1.0f - mix) + fx_hold_s_[t] * mix;
                            break;
                        }
                        case TFX_SPACE: {
                            /* Lush Stereo Ping-Pong Space Echo (up to 680 ms + warm damped feedback tail!) */
                            uint32_t dly_l = 960u + (uint32_t)(fx.p[1] * (float)(FX_ECHO_LEN - 1200u));
                            uint32_t dly_r = (dly_l * 7u) / 10u; /* offset stereo ping-pong tap! */
                            uint32_t rd_l  = (fx_echo_wr_[t] - dly_l) & (FX_ECHO_LEN - 1u);
                            uint32_t rd_r  = (fx_echo_wr_[t] - dly_r) & (FX_ECHO_LEN - 1u);
                            float es_l = (float)fx_echo_buf_[t][rd_l] * (1.0f / 32768.0f);
                            float es_r = (float)fx_echo_buf_[t][rd_r] * (1.0f / 32768.0f);
                            /* Warm 1-pole tape tone LP inside feedback loop controlled by p[3] TON */
                            float lp_c = 0.08f + fx.p[3] * 0.72f;
                            float fb_in = 0.5f * (es_l + es_r);
                            fx_space_lp_[t] = dsp::flush_denormal(fx_space_lp_[t] + lp_c * (fb_in - fx_space_lp_[t]));
                            float fb_g = fx.p[2] * 0.86f;
                            float w = dsp::fast_tanh(0.5f * (sl + sr) + fx_space_lp_[t] * fb_g);
                            fx_echo_buf_[t][fx_echo_wr_[t]] = (int16_t)(w * 32760.0f);
                            fx_echo_wr_[t] = (fx_echo_wr_[t] + 1u) & (FX_ECHO_LEN - 1u);
                            float wet = fx.p[0];
                            sl = sl * (1.0f - wet * 0.35f) + es_l * wet * 1.15f;
                            sr = sr * (1.0f - wet * 0.35f) + es_r * wet * 1.15f;
                            break;
                        }
                        default: break;
                    }
                }
                mix_l += sl;
                mix_r += sr;
            }

            /* Unified Record / Overdub write into audio pool */
            if (recording && pool_) {
                for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                    int idx = rec_clip_idx_[t];
                    if (idx < 0) continue;
                    TapeClip& c = clips[idx];
                    if (rec_overdub_[t]) {
                        uint32_t rel = (ph >= c.start_frame) ? (ph - c.start_frame) : 0u;
                        uint32_t wp = c.pool_offset + (uint32_t)((float)rel * c.speed);
                        if (rel < c.len_frames && wp < pool_cap_) {
                            float old_s = (float)pool_[wp] * (1.0f / 32768.0f);
                            float mixed = dsp::fast_tanh(old_s + mono_in);
                            pool_[wp] = (int16_t)(mixed * 32760.0f);
                        }
                    } else {
                        uint32_t wp = c.pool_offset + c.pool_len;
                        if (wp < pool_cap_) {
                            pool_[wp] = (int16_t)(dsp::clampf(mono_in, -0.99f, 0.99f) * 32760.0f);
                            c.pool_len++;
                            c.len_frames = c.pool_len;
                        } else {
                            stop_record_and_transport();
                        }
                    }
                }
            }

            if (metro_enabled) {
                uint32_t b_prev = (uint32_t)((float)playhead_ * inv_spb);
                uint32_t b_next = (uint32_t)(((float)playhead_ + tape_speed) * inv_spb);
                if (b_next != b_prev) {
                    metro_click_rem_ = 220;
                    metro_accent_ = ((b_next & 3u) == 0u);
                }
            }

            double step = recording ? 1.0 : (double)tape_speed;
            playhead_ += step;
            reel_angle_ += (float)step * 0.00014f;
            if (reel_angle_ > dsp::TWO_PI) reel_angle_ -= dsp::TWO_PI;
            if (reel_angle_ < 0.0f) reel_angle_ += dsp::TWO_PI;

            if (is_singles) {
                /* Each non-recording track loops independently on its own [t_start..t_end] span! */
                for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
                    if (recording && rec_clip_idx_[t] >= 0) {
                        track_ph_[t] = playhead_;
                    } else if (t_has[t]) {
                        double tlen = (double)(t_end[t] - t_start[t]);
                        track_ph_[t] += step;
                        while (track_ph_[t] >= (double)t_end[t])   track_ph_[t] -= tlen;
                        while (track_ph_[t] <  (double)t_start[t]) track_ph_[t] += tlen;
                    } else {
                        track_ph_[t] = playhead_;
                    }
                }
                /* Keep global playhead cleanly bounded over [0 .. recorded_end_frame()] without disturbing track_ph_[] */
                if (!recording) {
                    uint32_t end_f = recorded_end_frame();
                    if (end_f > 1024u) {
                        if (playhead_ >= (double)end_f) playhead_ -= (double)end_f;
                        if (playhead_ < 0.0)            playhead_ += (double)end_f;
                        if (playhead_ < 0.0 || playhead_ >= (double)end_f) playhead_ = 0.0;
                    }
                }
            } else if (!recording) {
                if (eff_loop == LOOP_ALL) {
                    /* Loop cleanly from 0.0 to the last recorded audio across all 4 tracks! */
                    loop_in = 0u;
                    uint32_t end_f = recorded_end_frame();
                    loop_out = end_f;
                    if (end_f > 1024u) {
                        if (playhead_ >= (double)end_f) playhead_ -= (double)end_f;
                        if (playhead_ < 0.0)            playhead_ += (double)end_f;
                        if (playhead_ < 0.0 || playhead_ >= (double)end_f) playhead_ = 0.0;
                    }
                } else if (ref_has) {
                    /* Loop all 4 tracks together on Track 1/2/3/4's exact [start..end] interval! */
                    loop_in  = ref_ls;
                    loop_out = ref_le;
                    double rlen = (double)(ref_le - ref_ls);
                    if (playhead_ >= (double)ref_le) {
                        playhead_ -= rlen;
                        if (playhead_ < (double)ref_ls || playhead_ >= (double)ref_le) playhead_ = (double)ref_ls;
                    } else if (playhead_ < (double)ref_ls && step < 0.0) {
                        playhead_ += rlen;
                        if (playhead_ < (double)ref_ls || playhead_ >= (double)ref_le) playhead_ = (double)ref_le - 1.0;
                    }
                }
                for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = playhead_;
            } else {
                for (int t = 0; t < NUM_TAPE_TRACKS; t++) track_ph_[t] = playhead_;
            }

            if (playhead_ < 0.0) playhead_ = 0.0;
            if (playhead_ >= (double)(TAPE_MAX_SECONDS * SAMPLE_RATE)) {
                playhead_ = 0.0;
                if (recording) stop_record_and_transport();
            }
        }

        /* 3. Audible Crisp Woodblock Metronome Click */
        if (metro_click_rem_ > 0) {
            float hz = metro_accent_ ? 1480.0f : 980.0f;
            metro_phase_ += hz * dsp::INV_SR;
            if (metro_phase_ >= 1.0) metro_phase_ -= 1.0;
            float env = (float)metro_click_rem_ * (1.0f / 260.0f);
            float click = dsp::fast_sin01((float)metro_phase_) * env * metro_vol * 0.45f;
            mix_l += click;
            mix_r += click;
            metro_click_rem_--;
        }

        out_l[i] = mix_l;
        out_r[i] = mix_r;
    }
}

} // namespace elz
