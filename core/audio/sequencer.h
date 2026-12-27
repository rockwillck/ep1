#pragma once

#include <stdint.h>
#include "../hal/hal_types.h"
#include "../hal/input_events.h"
#include "../audio/synth_engine.h"

namespace elz {

static constexpr int ENDLESS_MAX_STEPS = 64;
static constexpr int ENDLESS_MAX_CHORD = 8;

struct EndlessStep {
    uint8_t count = 0; /* 0 = rest (unless tie=true), 1..8 = polyphonic chord notes */
    uint8_t notes[ENDLESS_MAX_CHORD] = {0, 0, 0, 0, 0, 0, 0, 0};
    uint8_t vel = 100;
    bool    tie = false; /* true = extend/sustain previous step's notes without re-triggering! */
};

/* Pure OP-1 Endless Sequencer (step-by-step chord/note entry + live key transpose) */
class EndlessSequencer {
public:
    void init();

    /* Step entry (when recording steps on PTN view) */
    void clear_sequence();
    void push_note_step(uint8_t midi_note, uint8_t vel, bool add_to_chord);
    void push_rest();
    void push_tie();
    void pop_step();

    /* Live playback & OP-1 Endless multi-transpose/hold */
    void queue_transpose_on_repeat(uint8_t midi_note); /* While PLAY PTN active: transpose on next wrap */
    void hold_key_down(uint8_t midi_note);             /* While stopped: play synced at ALL held transpositions */
    void hold_key_up(uint8_t midi_note, SoundEngine& engine);
    void start_latched_play();
    void stop(SoundEngine& engine);

    /* Called once per audio block (64 frames @ 48 kHz) */
    void process_block(SoundEngine& engine, float bpm, uint32_t nframes);

    /* Optional lock-free MIDI OUT sink (pushed from audio thread, drained by main loop!) */
    void set_midi_out_queue(NoteEventQueue<64>* q) { midi_out_q_ = q; }

    /* Public State */
    static constexpr int MAX_HOLD_TRANSPOSE = 4;
    bool    playing           = false;
    bool    latched_playing   = false; /* Started by PLAY PTN button */
    bool    hold_playing      = false; /* Started by holding 1..4 keys while stopped */
    uint8_t hold_notes[MAX_HOLD_TRANSPOSE] = {};
    int     hold_count        = 0;
    bool    step_rec          = false; /* Toggle via OK/REC to record polyphonic steps */
    int     length            = 0;     /* 0..64 active steps */
    int     play_step         = 0;
    int     root_note         = 60;    /* First note entered (reference for transpose) */
    int     transpose         = 0;     /* Active transpose semitones (-24..+24) */
    bool    has_pending_tr    = false; /* Queued transpose waiting for next sequence repeat */
    int     pending_transpose = 0;
    float   swing             = 0.0f;  /* 0..0.45 */
    float   gate              = 0.72f; /* 0.1..0.98 */
    uint8_t step_div          = 2;     /* 0=1/4, 1=1/8, 2=1/16, 3=1/32 */
    EndlessStep steps[ENDLESS_MAX_STEPS];

private:
    void release_sounding(SoundEngine& engine);
    void trigger_current_step(SoundEngine& engine);

    double  sample_acc_   = 0.0;
    bool    gate_open_    = false;
    uint8_t sounding_cnt_ = 0;
    uint8_t sounding_notes_[SYNTH_MAX_VOICES] = {};
    NoteEventQueue<64>* midi_out_q_ = nullptr;
};

} // namespace elz
