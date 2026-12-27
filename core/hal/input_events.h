#pragma once

#include <stdint.h>
#include "hal_types.h"

namespace elz {

/* Lock-free Single-Producer Single-Consumer (SPSC) Note & Sequencer Command Queue (UI -> Audio ISR) */
enum AudioCmdType : uint8_t {
    CMD_NOTE_OFF         = 0u,
    CMD_NOTE_ON          = 1u,
    CMD_ALL_NOTES_OFF    = 2u,
    CMD_SEQ_HOLD_DOWN    = 3u,
    CMD_SEQ_HOLD_UP      = 4u,
    CMD_SEQ_START_LATCH  = 5u,
    CMD_SEQ_STOP         = 6u,
    CMD_SEQ_QUEUE_TR     = 7u,
    CMD_SEQ_CLEAR        = 8u,
    CMD_FX_CLEAR         = 9u,
};

struct NoteEvent {
    uint8_t is_on;     /* AudioCmdType opcode */
    uint8_t note;      /* MIDI note 0..127 */
    uint8_t velocity;  /* 1..127 */
    uint8_t pad;
};

template <int N = 64>
class NoteEventQueue {
public:
    void clear() {
        head_ = 0;
        tail_ = 0;
    }

    bool push(const NoteEvent& ev) {
        uint32_t h = head_;
        uint32_t next = (h + 1u) & (N - 1u);
        if (next == tail_) return false;
        buf_[h] = ev;
        head_ = next;
        return true;
    }

    bool pop(NoteEvent& out) {
        uint32_t t = tail_;
        if (t == head_) return false;
        out = buf_[t];
        tail_ = (t + 1u) & (N - 1u);
        return true;
    }

private:
    volatile uint32_t head_ = 0;
    volatile uint32_t tail_ = 0;
    NoteEvent buf_[N];
};

/* Input frame passed to GrooveboxApp::tick() on each UI refresh (~60 Hz) */
struct InputFrame {
    uint32_t btn_held_mask;      /* bit i = BTN_i currently held */
    uint32_t btn_pressed_mask;   /* rising edges this tick */
    uint32_t btn_released_mask;  /* falling edges this tick */
    int8_t   enc_delta[NUM_ENCODERS]; /* detent clicks (-127..+127) */
    uint32_t now_ms;             /* monotonic millisecond clock */
    uint32_t dt_ms;              /* elapsed ms since previous tick */
};

} // namespace elz
