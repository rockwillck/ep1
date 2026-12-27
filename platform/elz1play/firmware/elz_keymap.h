#pragma once

#include <stdint.h>
#include "../../../core/hal/hal_types.h"

namespace elz {
namespace hw {

/*
 * 100% Hardware-Verified ELZ_1 play Faceplate Map (from hw_mapper on real device)
 *
 *   Row 0 = scan_panel_row(0) = R5 (GP0[5]) -> bits 0..15 = LEDs 13..28
 *   Row 1 = scan_panel_row(1) = R6 (GP0[6]) -> bits 0..7, 9..13 = LEDs 0..12
 *
 *   RGB LED Matrix (GP4[8..13] active-low rows x GP5[0..14] active-high cols):
 *     led_idx 0..28 -> row = led_idx / 5, col_base = (led_idx % 5) * 3
 *     CH0 (col_base + 0) = BLUE
 *     CH1 (col_base + 1) = RED
 *     CH2 (col_base + 2) = GREEN
 */

struct BtnMapEntry {
    ButtonId logical;
    uint8_t  row;      /* 0 = R5, 1 = R6 */
    uint8_t  bit;      /* 0..15 */
    uint8_t  led_idx;  /* 0..28 */
};

static constexpr BtnMapEntry BTN_MAP[] = {
    /* 7 Left-Side View Buttons above the encoders */
    { BTN_VIEW_1,    1,  0,  0 },
    { BTN_VIEW_2,    1,  1,  1 },
    { BTN_VIEW_3,    1,  2,  2 },
    { BTN_VIEW_4,    1,  3,  3 },
    { BTN_VIEW_5,    1,  4,  4 },
    { BTN_VIEW_6,    1,  5,  5 },
    { BTN_VIEW_7,    1,  6,  6 },

    /* Physical Arrows & Hamburger Menu */
    { BTN_UP,        1,  7, 255 }, /* Hardware-verified R6:B7 = UP arrow */
    { BTN_MENU,      1,  8,  7  }, /* Hamburger Menu button (LED 7) */
    { BTN_DOWN,      0,  0, 255 }, /* Hardware-verified R5:B0 = DOWN arrow */

    /* Workflow Views + Value -/+ + Save */
    { BTN_MEM,       1,  9,  8 },
    { BTN_PTN,       1, 10,  9 },
    { BTN_LOOP,      1, 11, 10 },
    { BTN_MINUS,     1, 12, 11 },
    { BTN_PLUS,      1, 13, 12 },
    { BTN_SAVE,      1, 14, 13 }, /* Hardware-verified R6:BE = SAVE */

    /* Clear, OK (Count-in Rec), Mute, Play, X, Y, Metronome */
    { BTN_CLR,       0,  1, 14 },
    { BTN_REC,       0,  2, 15 }, /* Physical OK button */
    { BTN_MUTE,      0,  3, 16 },
    { BTN_PLAY,      0,  4, 17 }, /* Physical PLAY PTN button */
    { BTN_X,         0,  5, 18 },
    { BTN_Y,         0,  6, 19 },
    { BTN_METRONOME, 0,  7, 20 },

    /* Tape Tracks 1..4 + ALL (supports chorded multi-track selection) */
    { BTN_TRK_1,     0,  8, 21 },
    { BTN_TRK_2,     0,  9, 22 },
    { BTN_TRK_3,     0, 10, 23 },
    { BTN_TRK_4,     0, 11, 24 },
    { BTN_TRK_ALL,   0, 12, 25 },

    /* Octave & Shift */
    { BTN_OCT_DOWN,  0, 13, 26 },
    { BTN_OCT_UP,    0, 14, 27 },
    { BTN_FN,        0, 15, 28 },
};

/* Extra dedicated hardware shortcut reference constants */
static constexpr uint8_t RAW_CLR_ROW  = 0, RAW_CLR_BIT  = 1, RAW_CLR_LED  = 14;
static constexpr uint8_t RAW_MUTE_ROW = 0, RAW_MUTE_BIT = 3, RAW_MUTE_LED = 16;

} // namespace hw
} // namespace elz
