#pragma once

#include <stdint.h>
#include <stddef.h>

namespace elz {

/* Display geometry (verified upright portrait on ELZ_1 play hardware) */
static constexpr int LCD_W = 240;
static constexpr int LCD_H = 320;
static constexpr int SAMPLE_RATE = 48000;
static constexpr int AUDIO_BLOCK_FRAMES = 64;
static constexpr int NUM_KEYS = 37;
static constexpr int NUM_ENCODERS = 5;
static constexpr int NUM_TAPE_TRACKS = 4;

/* Logical buttons matching ui_spec.md */
enum ButtonId : uint8_t {
    /* 7 left-side view buttons above the encoders */
    BTN_VIEW_1 = 0,   /* Main Engine / Wave Synth / Sampler / Slicer */
    BTN_VIEW_2,       /* Layer / Slice Parameters */
    BTN_VIEW_3,       /* Over Time (Amp ADSR / Mod ADSR / LFO) */
    BTN_VIEW_4,       /* Filters (LP / HP / BP / Notch + Drive) */
    BTN_VIEW_5,       /* Settings */
    BTN_VIEW_6,       /* Saved Songs */
    BTN_VIEW_7,       /* Visual 3-Band EQ + FX (Delay / Reverb / Tape Sat) */

    /* Core workflow views */
    BTN_LOOP,         /* 4-Track Cassette Tape Recorder */
    BTN_PTN,          /* Pure OP-1 Endless Sequencer */
    BTN_MEM,          /* Unified Library & Memory Manager */
    BTN_SAVE,         /* Instant Context Save (FN+SAVE = Save As / Export WAV) */

    /* Tape track selection (supports chorded multi-track press!) */
    BTN_TRK_1,
    BTN_TRK_2,
    BTN_TRK_3,
    BTN_TRK_4,
    BTN_TRK_ALL,

    /* Transport & Unified Record/Overdub */
    BTN_PLAY,         /* Play / Stop tape or sequencer */
    BTN_REC,          /* Unified Record / Overdub (hold = punch-in, double-tap = count-in) */

    /* Tape editing & modifiers */
    BTN_X,            /* Split clip (FN+X = Delete w/ Undo) */
    BTN_Y,            /* Lift / Drop clip (FN+Y = Copy / Bounce) */
    BTN_FN,           /* Shift / Modifier */

    /* Value +/- & Utilities */
    BTN_PLUS,         /* Value + / Clip effect + */
    BTN_MINUS,        /* Value - / Clip effect - */
    BTN_OCT_DOWN,     /* Octave down */
    BTN_OCT_UP,       /* Octave up */
    BTN_METRONOME,    /* Metronome & Count-in popup */

    /* Dedicated Faceplate Navigation, Menu & Clear/Mute (exact 32 buttons!) */
    BTN_MENU,         /* Hamburger Menu button: Place / Edit Tape FX Clips */
    BTN_UP,           /* Physical UP arrow: Cycle FX type / list up */
    BTN_DOWN,         /* Physical DOWN arrow: Cycle FX type / list down */
    BTN_CLR,          /* Clear clip (tap release) or Track (hold CLR + 1..4/ALL) */
    BTN_MUTE,         /* Mute selected track(s) */

    BTN_COUNT
};

/* UI Aesthetic Style Toggle (Settings) */
enum UiStyle : uint8_t {
    STYLE_RETRO = 0,  /* 90s Space-Age Vintage Grainy Retrofuture Starfield + Glow */
    STYLE_MINIMAL     /* Pure #000000 Pitch-Black Minimalist */
};

/* RGB LED color (0..15 per channel to match hardware 15-level LED PWM) */
struct LedRgb {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

struct LedState {
    LedRgb btn[BTN_COUNT];
};

/* Active Sound Engine (selected on View 1) */
enum EngineType : uint8_t {
    ENGINE_SYNTH = 0,    /* 3-Layer Wave Synth (8 voices) */
    ENGINE_STRING,       /* Plucked & Bowed Physical String */
    ENGINE_SAMPLER,      /* Chromatic Melodic Sampler */
    ENGINE_DRUM_SLICER,  /* 37-Key Drum Kit / Slicer */
    ENGINE_WAVETABLE,    /* 99-Table Morphing Wavetable (Stock + Xfer Serum WAV) */
    ENGINE_MULTISAMPLE,  /* Velocity-Layered SD / SFZ Multisampler (16 MiB DDR2) */
    ENGINE_MACRO,        /* Open-XY / Mutable Instruments-Inspired Macro Machines */
    ENGINE_CHORD,        /* Polyphonic Chord Machine (Nopia / Orchid Inspired) */
    ENGINE_COUNT
};

/* Keyboard Velocity-to-Volume Response Curve */
enum VelocityCurve : uint8_t {
    VEL_OFF = 0,         /* Fixed full velocity (velocity sensitivity OFF) */
    VEL_SOFT,            /* Convex sqrt curve: easy loud, gentle touch */
    VEL_LINEAR,          /* Natural 1:1 linear response (default) */
    VEL_HARD,            /* Concave quadratic curve: expressive piano feel */
    VEL_WIDE,            /* Deep cubic curve: widest ghost-note to slam range */
    VEL_COUNT
};

/* Top-level active UI View */
enum ViewId : uint8_t {
    VIEW_ENGINE = 0,     /* Btn 1 */
    VIEW_LAYERS,         /* Btn 2 */
    VIEW_MOD,            /* Btn 3 */
    VIEW_FILTER,         /* Btn 4 */
    VIEW_SETTINGS,       /* Btn 5 */
    VIEW_SONGS,          /* Btn 6 */
    VIEW_EQ_FX,          /* Btn 7 */
    VIEW_TAPE,           /* LOOP */
    VIEW_SEQ,            /* PTN */
    VIEW_MEM,            /* MEM */
    VIEW_COUNT
};

/* Overlay Popups */
enum PopupId : uint8_t {
    POPUP_NONE = 0,
    POPUP_METRONOME,
    POPUP_SAVE_AS,
    POPUP_TOAST,
    POPUP_UNSAVED_PROMPT, /* OK: Save & Name current patch/sample | CLR: Discard & Load */
    POPUP_NAME_EDITOR,    /* Minimalist on-screen character picker for Project / Patch / Sample titles */
    POPUP_CONFIRM_DELETE, /* OK: Confirm Delete | CLR: Cancel */
    POPUP_CREDITS         /* Minimalist Credits & Open-Source Attributions screen (SETUP -> OK) */
};

/* Hardware RGB565 helper:
 * ELZ_1 play TFT panel (under stock MADCTL=0x40) is physically BGR565!
 * Swapping R & B on __TMS320C6X__ guarantees 100% 1:1 color alignment between
 * Desktop previews and the physical ELZ_1 play screen! */
static inline constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
#ifdef __TMS320C6X__
    return (uint16_t)((((uint16_t)(b & 0xF8u)) << 8) |
                      (((uint16_t)(g & 0xFCu)) << 3) |
                      (((uint16_t)(r & 0xF8u)) >> 3));
#else
    return (uint16_t)((((uint16_t)(r & 0xF8u)) << 8) |
                      (((uint16_t)(g & 0xFCu)) << 3) |
                      (((uint16_t)(b & 0xF8u)) >> 3));
#endif
}

/* Vibrant 90s Space-Age Retrofuture & Minimalist Palette */
namespace col {
    static constexpr uint16_t BG        = rgb565(0,   0,   0);    /* Pure #000000 black */
    static constexpr uint16_t SPACE_BG  = rgb565(5,   6,   12);   /* Deep velvety space black */
    static constexpr uint16_t SURFACE   = rgb565(14,  14,  22);   /* Subtle overlay */
    static constexpr uint16_t SURFACE2  = rgb565(24,  24,  34);
    static constexpr uint16_t GRID      = rgb565(74,  78,  94);   /* Crisp visible hairline on TFT */
    static constexpr uint16_t TEXT      = rgb565(255, 255, 255);  /* Pure crisp white */
    static constexpr uint16_t MUTED     = rgb565(184, 188, 204);  /* Bright silver-gray */
    static constexpr uint16_t DIM       = rgb565(132, 136, 152);  /* Readable inactive labels & outlines */

    /* Vibrant 4-Encoder Palette (Electric Cyan, Sunset Coral, Hot Neon Pink, Cosmic Violet) */
    static constexpr uint16_t ENC_BLUE  = rgb565(56,  216, 255);  /* #38D8FF Electric Cyan (A) */
    static constexpr uint16_t ENC_MINT  = rgb565(255, 134, 56);   /* #FF8638 Warm Sunset Orange (B) */
    static constexpr uint16_t ENC_WHITE = rgb565(255, 76,  168);  /* #FF4CA8 Hot Neon Pink/Magenta (C) */
    static constexpr uint16_t ENC_CORAL = rgb565(182, 124, 255);  /* #B67CFF Cosmic Violet (D) */

    /* Dedicated Expressive Colors (Organic Art + Status) */
    static constexpr uint16_t PINK      = rgb565(255, 84,  164);  /* Lush Pink (Lips / Blossoms) */
    static constexpr uint16_t ROSE      = rgb565(255, 138, 196);  /* Soft Rose Highlight */
    static constexpr uint16_t LEAF      = rgb565(64,  236, 148);  /* Fresh Botanical Green (Leaf / Frog) */
    static constexpr uint16_t CYAN      = rgb565(56,  216, 255);  /* Electric Cyan */
    static constexpr uint16_t ORANGE    = rgb565(255, 118, 42);   /* Fiery Space Orange */
    static constexpr uint16_t REC_RED   = rgb565(255, 38,  46);   /* Vivid Cassette Recording Red */
    static constexpr uint16_t AMBER     = rgb565(255, 204, 54);   /* Warm Gold */
    static constexpr uint16_t VIOLET    = rgb565(182, 124, 255);  /* Cosmic Violet */
    static constexpr uint16_t BLACK     = rgb565(0,   0,   0);

    /* 4 Tape Track Colors (Cyan, Hot Pink, Sunset Orange, Cosmic Violet) */
    static constexpr uint16_t TRACK[4] = {
        CYAN, PINK, ORANGE, VIOLET
    };
}

} // namespace elz
