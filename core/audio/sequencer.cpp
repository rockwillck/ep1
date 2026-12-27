#include "sequencer.h"

namespace elz {

void EndlessSequencer::init() {
    clear_sequence();
    /* Pre-populate a tasteful 8-step arpeggio so pressing Play on PTN sounds awesome immediately! */
    static const uint8_t DEMO[8] = {60, 64, 67, 71, 72, 71, 67, 64};
    for (int i = 0; i < 8; i++) {
        steps[i].count = 1;
        steps[i].notes[0] = DEMO[i];
        steps[i].vel = 96;
    }
    length = 8;
    root_note = 60;
    transpose = 0;
    step_rec = false;
    playing = false;
    latched_playing = false;
    hold_playing = false;
    has_pending_tr = false;
    pending_transpose = 0;
    swing = 0.08f;
    gate = 0.70f;
    step_div = 2; /* 1/16 */
}

void EndlessSequencer::clear_sequence() {
    for (int i = 0; i < ENDLESS_MAX_STEPS; i++) {
        steps[i].count = 0;
        steps[i].tie = false;
    }
    length = 0;
    play_step = 0;
    transpose = 0;
    sample_acc_ = 0.0;
    gate_open_ = false;
    sounding_cnt_ = 0;
}

void EndlessSequencer::push_note_step(uint8_t midi_note, uint8_t vel, bool add_to_chord) {
    if (add_to_chord && length > 0) {
        EndlessStep& st = steps[length - 1];
        /* Ignore duplicate pitch on the same chord step */
        for (int i = 0; i < st.count; i++) {
            if (st.notes[i] == midi_note) return;
        }
        if (st.count < ENDLESS_MAX_CHORD) {
            st.notes[st.count++] = midi_note;
        }
        return;
    }
    if (length >= ENDLESS_MAX_STEPS) return;
    if (length == 0) root_note = (int)midi_note;
    EndlessStep& st = steps[length++];
    st.count = 1;
    st.notes[0] = midi_note;
    st.vel = vel ? vel : 100;
    st.tie = false;
}

void EndlessSequencer::push_rest() {
    if (length >= ENDLESS_MAX_STEPS) return;
    steps[length].count = 0;
    steps[length].tie = false;
    length++;
}

void EndlessSequencer::push_tie() {
    if (length <= 0 || length >= ENDLESS_MAX_STEPS) return;
    steps[length].count = 0;
    steps[length].tie = true;
    length++;
}

void EndlessSequencer::pop_step() {
    if (length > 0) {
        length--;
        steps[length].count = 0;
        steps[length].tie = false;
        if (play_step >= length) play_step = 0;
    }
}

void EndlessSequencer::queue_transpose_on_repeat(uint8_t midi_note) {
    pending_transpose = dsp::clampi((int)midi_note - root_note, -24, 24);
    has_pending_tr = true;
}

void EndlessSequencer::hold_key_down(uint8_t midi_note) {
    if (length <= 0) return;
    /* Ignore duplicate held note */
    for (int i = 0; i < hold_count; i++) {
        if (hold_notes[i] == midi_note) return;
    }
    if (hold_count < MAX_HOLD_TRANSPOSE) {
        hold_notes[hold_count++] = midi_note;
    }
    transpose = dsp::clampi((int)hold_notes[0] - root_note, -24, 24);
    has_pending_tr = false;

    /* Only reset playhead when transitioning from stopped -> playing!
     * Adding a 2nd/3rd concurrent key keeps the sequence locked in sync! */
    if (!hold_playing) {
        hold_playing = true;
        latched_playing = false;
        playing = true;
        play_step = 0;
        sample_acc_ = 0.0;
        gate_open_ = false;
    }
}

void EndlessSequencer::hold_key_up(uint8_t midi_note, SoundEngine& engine) {
    int idx = -1;
    for (int i = 0; i < hold_count; i++) {
        if (hold_notes[i] == midi_note) { idx = i; break; }
    }
    if (idx >= 0) {
        for (int i = idx; i < hold_count - 1; i++) hold_notes[i] = hold_notes[i + 1];
        hold_count--;
    }
    if (hold_count > 0) {
        transpose = dsp::clampi((int)hold_notes[0] - root_note, -24, 24);
    } else if (hold_playing) {
        hold_playing = false;
        if (!latched_playing) {
            playing = false;
            release_sounding(engine);
            play_step = 0;
            sample_acc_ = 0.0;
        }
    }
}

void EndlessSequencer::start_latched_play() {
    if (length <= 0) return;
    latched_playing = true;
    hold_playing = false;
    hold_count = 0;
    step_rec = false;
    playing = true;
    play_step = 0;
    sample_acc_ = 0.0;
    gate_open_ = false;
}

void EndlessSequencer::stop(SoundEngine& engine) {
    playing = false;
    latched_playing = false;
    hold_playing = false;
    hold_count = 0;
    has_pending_tr = false;
    release_sounding(engine);
    play_step = 0;
    sample_acc_ = 0.0;
}

void EndlessSequencer::release_sounding(SoundEngine& engine) {
    for (int i = 0; i < sounding_cnt_; i++) {
        engine.note_off(sounding_notes_[i]);
        if (midi_out_q_) {
            midi_out_q_->push(NoteEvent{CMD_NOTE_OFF, sounding_notes_[i], 0u, 0u});
        }
    }
    sounding_cnt_ = 0;
    gate_open_ = false;
}

void EndlessSequencer::trigger_current_step(SoundEngine& engine) {
    const EndlessStep& st = steps[play_step % length];
    sounding_cnt_ = 0;
    if (hold_playing && hold_count > 0) {
        /* Play synced across ALL currently held transpositions! */
        for (int h = 0; h < hold_count; h++) {
            int tr = dsp::clampi((int)hold_notes[h] - root_note, -24, 24);
            for (int i = 0; i < st.count && sounding_cnt_ < SYNTH_MAX_VOICES; i++) {
                uint8_t n = (uint8_t)dsp::clampi((int)st.notes[i] + tr, 12, 116);
                /* Avoid double-triggering identical pitch */
                bool dup = false;
                for (int j = 0; j < sounding_cnt_; j++) if (sounding_notes_[j] == n) { dup = true; break; }
                if (!dup) {
                    engine.note_on(n, st.vel);
                    if (midi_out_q_) midi_out_q_->push(NoteEvent{CMD_NOTE_ON, n, st.vel, 0u});
                    sounding_notes_[sounding_cnt_++] = n;
                }
            }
        }
    } else {
        for (int i = 0; i < st.count && sounding_cnt_ < SYNTH_MAX_VOICES; i++) {
            uint8_t n = (uint8_t)dsp::clampi((int)st.notes[i] + transpose, 12, 116);
            engine.note_on(n, st.vel);
            if (midi_out_q_) midi_out_q_->push(NoteEvent{CMD_NOTE_ON, n, st.vel, 0u});
            sounding_notes_[sounding_cnt_++] = n;
        }
    }
    gate_open_ = true;
}

void EndlessSequencer::process_block(SoundEngine& engine, float bpm, uint32_t nframes) {
    if (!playing || length <= 0) return;

    static const float DIV_BEATS[4] = {1.0f, 0.5f, 0.25f, 0.125f};
    float spb = (60.0f / dsp::clampf(bpm, 40.0f, 240.0f)) * (float)SAMPLE_RATE;
    double step_len = (double)(spb * DIV_BEATS[step_div & 3u]);

    double swing_mult = (play_step & 1) ? (1.0 - (double)swing) : (1.0 + (double)swing);
    double cur_len = step_len * swing_mult;
    if (cur_len < 400.0) cur_len = 400.0;

    if (sample_acc_ == 0.0 && !gate_open_) {
        trigger_current_step(engine);
    }

    sample_acc_ += (double)nframes;

    int next_step = (play_step + 1 < length) ? (play_step + 1) : 0;
    bool next_is_tie = (length > 1) && steps[next_step].tie;

    /* Hold gate open seamlessly when the following step is a TIE (extended note),
     * and enforce a crisp minimum articulation gap (<= 0.90) on non-tied steps so
     * repeated notes (A A) ALWAYS sound clearly distinct from one extended note (A—)! */
    float eff_gate = (gate > 0.90f) ? 0.90f : gate;
    if (gate_open_ && !next_is_tie && sample_acc_ >= cur_len * (double)eff_gate) {
        release_sounding(engine);
    }

    if (sample_acc_ >= cur_len) {
        sample_acc_ -= cur_len;
        if (!next_is_tie && gate_open_) release_sounding(engine);
        play_step++;
        if (play_step >= length) {
            play_step = 0;
            if (has_pending_tr) {
                transpose = pending_transpose;
                has_pending_tr = false;
            }
        }
        /* Tied step keeps currently sounding notes held cleanly without re-triggering! */
        if (!steps[play_step % length].tie) {
            trigger_current_step(engine);
        }
    }
}

} // namespace elz
