/*
 * Gate 3: 48 kHz Stereo Audio Bring-Up & Playable Synth + Aux In Test (/ELZBOOT.BIN)
 *
 * Tests on real ELZ_1 play hardware:
 *   1. I2C0 -> TLV320AIC3106 codec init (shows exact ACK/ERR count)
 *   2. McASP0 + EDMA3 CC0 64-frame stereo ping-pong ISR @ 48 kHz (750 blocks/sec)
 *   3. 4-voice polyphonic playable synth on the 37 instrument keys (warm saw/sine)
 *   4. Toggleable 440 Hz Stereo Test Tone (Left / Right / Both / Off) via panel buttons
 *   5. Live Aux In stereo ADC capture + real-time L/R input peak meters + Aux monitor mix
 *   6. 5 rotary encoders:
 *        E0: Synth Volume (0..100%)
 *        E1: Wave Morph (Sine <-> Warm Filtered Saw)
 *        E2: Aux In Monitor Mix (0..100%)
 *        E3: Test Tone Mode (OFF / BOTH / LEFT / RIGHT)
 *        E4: Octave Shift (-2..+2)
 *   7. Clean hardware mute + Power button shutdown!
 */

#include <stdint.h>
#include <math.h>
#include "../../chainloader/elz_hw_ui.h"
#include "audio_hal.h"

/* 8-voice polyphonic bring-up synth state (written by main, read by ISR) */
#define MAX_VOICES 8

typedef struct {
    volatile int   active;
    volatile int   note;
    float          phase;
    float          inc;
    float          env;
    float          lp;
} voice_t;

static voice_t g_voices[MAX_VOICES];

/* Shared parameters between UI loop & 48 kHz audio ISR */
static volatile float   g_synth_vol  = 0.45f;
static volatile float   g_wave_morph = 0.35f; /* 0 = pure sine, 1 = warm filtered saw */
static volatile float   g_aux_mix    = 0.50f; /* Aux In monitor mix */
static volatile int32_t g_tone_mode  = 1;     /* 0=OFF, 1=440Hz BOTH, 2=LEFT, 3=RIGHT */
static volatile int32_t g_octave     = 0;     /* -2..+2 */

/* Live peak meters (updated by ISR, decayed by UI) */
static volatile float g_peak_out_l = 0.0f;
static volatile float g_peak_out_r = 0.0f;
static volatile float g_peak_in_l  = 0.0f;
static volatile float g_peak_in_r  = 0.0f;

static float g_tone_phase = 0.0f;

/* Fast 256-entry sine LUT (initialized once before starting audio) */
static float g_sin_lut[256];

static void init_sin_lut(void) {
    const float two_pi = 6.28318530718f;
    for (int i = 0; i < 256; i++) {
        g_sin_lut[i] = sinf(two_pi * ((float)i / 256.0f));
    }
}

static inline float fast_sin(float phase01) {
    float idx = phase01 * 256.0f;
    int i0 = (int)idx & 255;
    int i1 = (i0 + 1) & 255;
    float frac = idx - (float)((int)idx);
    return g_sin_lut[i0] + frac * (g_sin_lut[i1] - g_sin_lut[i0]);
}

/* MIDI note (0..127) -> phase increment per sample at 48 kHz */
static float midi_to_inc(int note) {
    float hz = 440.0f * powf(2.0f, ((float)(note - 69)) / 12.0f);
    return hz / 48000.0f;
}

static inline float clampf(float x, float lo, float hi) {
    return (x < lo) ? lo : ((x > hi) ? hi : x);
}

/* 48 kHz Stereo Audio Callback (runs inside EDMA3 CC0 INT5 ISR, 64 frames = 1.33 ms) */
static void audio_callback(const int32_t *rx, int32_t *tx, uint32_t nframes) {
    const float inv_i32 = 1.0f / 2147483648.0f;
    const float scale_out = 2147483520.0f;
    const float synth_vol = g_synth_vol;
    const float morph     = g_wave_morph;
    const float aux_mix   = g_aux_mix;
    const int32_t tmode   = g_tone_mode;
    const float tone_inc  = 440.0f / 48000.0f;

    float pl = g_peak_out_l;
    float pr = g_peak_out_r;
    float il = g_peak_in_l;
    float ir = g_peak_in_r;

    for (uint32_t i = 0; i < nframes; i++) {
        /* 1. Read stereo Aux In (even = L, odd = R) */
        float in_l = (float)rx[2u * i]     * inv_i32;
        float in_r = (float)rx[2u * i + 1u] * inv_i32;
        float al = (in_l < 0.0f) ? -in_l : in_l;
        float ar = (in_r < 0.0f) ? -in_r : in_r;
        if (al > il) il = al;
        if (ar > ir) ir = ar;

        /* 2. Synthesize 4 polyphonic voices */
        float sum = 0.0f;
        for (int v = 0; v < MAX_VOICES; v++) {
            voice_t *vc = &g_voices[v];
            if (vc->active) {
                vc->env += (1.0f - vc->env) * 0.004f;
            } else {
                vc->env *= 0.9992f;
            }
            if (vc->env > 0.0005f) {
                vc->phase += vc->inc;
                if (vc->phase >= 1.0f) vc->phase -= 1.0f;
                float s_sin = fast_sin(vc->phase);
                float s_saw = 2.0f * vc->phase - 1.0f;
                vc->lp += 0.14f * (s_saw - vc->lp);
                float w = s_sin * (1.0f - morph) + vc->lp * morph;
                sum += w * vc->env;
            }
        }
        sum *= synth_vol * 0.35f;

        /* 3. Optional 440 Hz stereo test tone */
        float tl = 0.0f, tr = 0.0f;
        if (tmode > 0) {
            g_tone_phase += tone_inc;
            if (g_tone_phase >= 1.0f) g_tone_phase -= 1.0f;
            float t = fast_sin(g_tone_phase) * 0.18f;
            if (tmode == 1 || tmode == 2) tl = t;
            if (tmode == 1 || tmode == 3) tr = t;
        }

        /* 4. Mix synth + test tone + Aux In monitor & soft clip */
        float out_l = clampf(sum + tl + in_l * aux_mix, -0.95f, 0.95f);
        float out_r = clampf(sum + tr + in_r * aux_mix, -0.95f, 0.95f);

        float ol = (out_l < 0.0f) ? -out_l : out_l;
        float or_ = (out_r < 0.0f) ? -out_r : out_r;
        if (ol > pl) pl = ol;
        if (or_ > pr) pr = or_;

        tx[2u * i]      = (int32_t)(out_l * scale_out);
        tx[2u * i + 1u] = (int32_t)(out_r * scale_out);
    }

    g_peak_out_l = pl;
    g_peak_out_r = pr;
    g_peak_in_l  = il;
    g_peak_in_r  = ir;
}

static void draw_meter(int x, int y, int w, int h, float val, uint16_t col) {
    fill_rect(x, y, w, h, COL_GRID);
    int fw = (int)(clampf(val, 0.0f, 1.0f) * (float)w);
    if (fw > 0) fill_rect(x, y, fw, h, (val > 0.85f) ? COL_RED : col);
}

static void draw_pct(int x, int y, int pct, uint16_t col) {
    char buf[12];
    dec_i32(pct, buf);
    int n = 0;
    while (buf[n]) n++;
    buf[n++] = '%';
    buf[n] = '\0';
    draw_str(x, y, buf, col, 1);
}

int main(void) {
    /* 1. Prepare sine table, inputs, and upright 240x320 LCD (already initialized by chainloader) */
    init_sin_lut();
    inputs_init_all();

    for (int v = 0; v < MAX_VOICES; v++) {
        g_voices[v].active = 0;
        g_voices[v].note   = -1;
        g_voices[v].phase  = 0.0f;
        g_voices[v].inc    = 0.0f;
        g_voices[v].env    = 0.0f;
        g_voices[v].lp     = 0.0f;
    }

    /* 2. Start 48 kHz Stereo Audio (I2C0 TLV320AIC3106 + McASP0 + EDMA3 CC0) */
    fill_rect(0, 0, LCD_W, LCD_H, COL_BG);
    draw_str(16, 140, "INIT AUDIO CODEC & MCASP0...", COL_CYAN, 1);
    lcd_flush();

    int audio_rc = audio_hal_init(audio_callback);

    static const int8_t QDEC[16] = {
         0, -1, +1,  0,
        +1,  0,  0, -1,
        -1,  0,  0, +1,
         0, +1, -1,  0
    };
    uint8_t enc_prev[5];
    int32_t enc_acc[5] = {0, 0, 0, 0, 0};
    uint32_t g2_init = gpio_read_bank(2u);
    for (int i = 0; i < 5; i++) enc_prev[i] = (uint8_t)((g2_init >> (2 * i)) & 3u);

    uint16_t prev_p0 = 0u, prev_p1 = 0u;
    uint32_t pwr_idle = gpio_read_pin(1u, 3u);
    uint32_t pwr_hold = 0u;
    uint32_t frame = 0u;
    int last_note = -1;

    for (;;) {
        /* 1. Poll 5 encoders at ~2 kHz over ~20 ms */
        for (int s = 0; s < 40; s++) {
            uint32_t g2 = gpio_read_bank(2u);
            for (int i = 0; i < 5; i++) {
                uint8_t cur = (uint8_t)((g2 >> (2 * i)) & 3u);
                if (cur != enc_prev[i]) {
                    int8_t d = QDEC[(enc_prev[i] << 2) | cur];
                    enc_acc[i] += d;
                    enc_prev[i] = cur;
                }
            }
            delay_us(450u);
        }

        /* Apply encoder detents (every 2 steps = 1 click) */
        if (enc_acc[0] >= 2 || enc_acc[0] <= -2) {
            int steps = enc_acc[0] / 2; enc_acc[0] %= 2;
            g_synth_vol = clampf(g_synth_vol + steps * 0.05f, 0.0f, 1.0f);
        }
        if (enc_acc[1] >= 2 || enc_acc[1] <= -2) {
            int steps = enc_acc[1] / 2; enc_acc[1] %= 2;
            g_wave_morph = clampf(g_wave_morph + steps * 0.05f, 0.0f, 1.0f);
        }
        if (enc_acc[2] >= 2 || enc_acc[2] <= -2) {
            int steps = enc_acc[2] / 2; enc_acc[2] %= 2;
            g_aux_mix = clampf(g_aux_mix + steps * 0.05f, 0.0f, 1.0f);
        }
        if (enc_acc[3] >= 2 || enc_acc[3] <= -2) {
            int steps = enc_acc[3] / 2; enc_acc[3] %= 2;
            int32_t m = g_tone_mode + (steps > 0 ? 1 : -1);
            if (m < 0) m = 3;
            if (m > 3) m = 0;
            g_tone_mode = m;
        }
        if (enc_acc[4] >= 2 || enc_acc[4] <= -2) {
            int steps = enc_acc[4] / 2; enc_acc[4] %= 2;
            int32_t o = g_octave + (steps > 0 ? 1 : -1);
            if (o < -2) o = -2;
            if (o > 2)  o = 2;
            g_octave = o;
        }

        /* 2. Panel buttons: pressing any panel button cycles 440 Hz Test Tone (OFF/BOTH/L/R) */
        uint16_t p0 = scan_panel_row(0u);
        uint16_t p1 = scan_panel_row(1u);
        uint16_t rising = (uint16_t)((p0 & ~prev_p0) | (p1 & ~prev_p1));
        prev_p0 = p0;
        prev_p1 = p1;
        if (rising != 0u) {
            g_tone_mode = (g_tone_mode + 1) & 3;
        }

        /* 3. Scan 37-key keyboard (5 rows x 16 bits = 8 pairs per row = 40 key slots) */
        int pressed_notes[MAX_VOICES];
        int npressed = 0;
        for (uint32_t r = 0; r < 5u; r++) {
            uint16_t kr = scan_key_row(r);
            for (int pair = 0; pair < 8; pair++) {
                if ((kr >> (pair * 2)) & 3u) {
                    int key_idx = (int)(r * 8u + (uint32_t)pair);
                    int note = 48 + key_idx + g_octave * 12;
                    if (note < 24) note = 24;
                    if (note > 108) note = 108;
                    if (npressed < MAX_VOICES) {
                        pressed_notes[npressed++] = note;
                    }
                    last_note = note;
                }
            }
        }

        /* Assign pressed notes to our 4 voices */
        for (int v = 0; v < MAX_VOICES; v++) {
            if (v < npressed) {
                int n = pressed_notes[v];
                if (!g_voices[v].active || g_voices[v].note != n) {
                    g_voices[v].note = n;
                    g_voices[v].inc  = midi_to_inc(n);
                }
                g_voices[v].active = 1;
            } else {
                g_voices[v].active = 0;
            }
        }

        /* 4. Render upright 240x320 Audio Bring-Up Dashboard */
        fill_rect(0, 0, LCD_W, LCD_H, COL_BG);
        fill_rect(0, 0, LCD_W, 30, COL_PANEL);
        draw_str(6, 5,  "GATE 3: 48KHZ AUDIO LIVE", (audio_rc == 0) ? COL_GREEN : COL_RED, 1);
        draw_str(6, 17, "AIC3106 + MCASP0 + EDMA3", COL_DIM, 1);

        /* Codec & EDMA3 real-time status */
        char nbuf[16];
        char rb[5];
        draw_str(6, 36, "I2C:", COL_DIM, 1);
        dec_i32(g_audio_status.i2c_writes_ok, nbuf);
        draw_str(30, 36, nbuf, COL_GREEN, 1);
        draw_str(50, 36, "E:", COL_DIM, 1);
        dec_i32(g_audio_status.i2c_writes_err, nbuf);
        draw_str(62, 36, nbuf, g_audio_status.i2c_writes_err ? COL_RED : COL_WHITE, 1);
        draw_str(84, 36, "R3:", COL_DIM, 1);
        hex16(g_audio_status.reg3_readback, rb);
        draw_str(102, 36, rb + 2, (g_audio_status.reg3_readback == 0xA2u) ? COL_GREEN : COL_RED, 1);
        draw_str(126, 36, "R8:", COL_DIM, 1);
        hex16(g_audio_status.reg8_readback, rb);
        draw_str(144, 36, rb + 2, (g_audio_status.reg8_readback == 0xD0u) ? COL_GREEN : COL_RED, 1);

        draw_str(6, 50, "EDMA:", COL_DIM, 1);
        dec_i32((int32_t)g_audio_status.isr_blocks, nbuf);
        draw_str(40, 50, nbuf, (g_audio_status.isr_blocks > 0u) ? COL_CYAN : COL_RED, 1);

        {
            uint32_t gbl, xs, ipr, xc, bc;
            audio_hal_debug_regs(&gbl, &xs, &ipr, &xc, &bc);
            char h4[5];
            draw_str(108, 50, "G:", COL_DIM, 1);
            hex16((uint16_t)gbl, h4); draw_str(120, 50, h4, COL_WHITE, 1);
            draw_str(152, 50, "XS:", COL_DIM, 1);
            hex16((uint16_t)xs, h4); draw_str(170, 50, h4, COL_WHITE, 1);

            draw_str(6, 61, "IPR:", COL_DIM, 1);
            hex16((uint16_t)ipr, h4); draw_str(30, 61, h4, COL_AMBER, 1);
            draw_str(64, 61, "XC:", COL_DIM, 1);
            dec_i32((int32_t)xc, nbuf); draw_str(84, 61, nbuf, COL_CYAN, 1);
            draw_str(118, 61, "BC:", COL_DIM, 1);
            dec_i32((int32_t)bc, nbuf); draw_str(138, 61, nbuf, COL_GREEN, 1);
        }

        /* Stereo Output Peak Meters */
        draw_str(6, 72, "OUT L", COL_WHITE, 1);
        draw_meter(44, 71, 188, 9, g_peak_out_l, COL_GREEN);
        draw_str(6, 86, "OUT R", COL_WHITE, 1);
        draw_meter(44, 85, 188, 9, g_peak_out_r, COL_GREEN);

        /* Stereo Aux In Peak Meters */
        draw_str(6, 106, "AUX L", COL_AMBER, 1);
        draw_meter(44, 105, 188, 9, g_peak_in_l, COL_BLUE);
        draw_str(6, 120, "AUX R", COL_AMBER, 1);
        draw_meter(44, 119, 188, 9, g_peak_in_r, COL_BLUE);

        /* Decay peaks smoothly */
        g_peak_out_l *= 0.80f;
        g_peak_out_r *= 0.80f;
        g_peak_in_l  *= 0.80f;
        g_peak_in_r  *= 0.80f;

        /* Test Tone Banner */
        static const char *TONE_NAMES[4] = {
            "440HZ TONE: OFF (PLAY KEYS!)",
            "440HZ TONE: BOTH L+R",
            "440HZ TONE: LEFT ONLY",
            "440HZ TONE: RIGHT ONLY"
        };
        fill_rect(6, 140, LCD_W - 12, 22, COL_PANEL);
        draw_str(12, 147, TONE_NAMES[g_tone_mode & 3], (g_tone_mode > 0) ? COL_ORANGE : COL_CYAN, 1);

        /* 5 Encoder Controls */
        draw_str(6, 172, "E0 SYNTH VOL:", COL_DIM, 1);
        draw_pct(102, 172, (int)(g_synth_vol * 100.0f + 0.5f), COL_WHITE);

        draw_str(6, 186, "E1 WAVE SAW :", COL_DIM, 1);
        draw_pct(102, 186, (int)(g_wave_morph * 100.0f + 0.5f), COL_WHITE);

        draw_str(6, 200, "E2 AUX MIX  :", COL_DIM, 1);
        draw_pct(102, 200, (int)(g_aux_mix * 100.0f + 0.5f), COL_AMBER);

        draw_str(6, 214, "E3 TONE MODE:", COL_DIM, 1);
        draw_str(102, 214, (g_tone_mode == 0) ? "OFF" : (g_tone_mode == 1) ? "BOTH" : (g_tone_mode == 2) ? "LEFT" : "RIGHT", COL_ORANGE, 1);

        draw_str(6, 228, "E4 OCTAVE   :", COL_DIM, 1);
        dec_i32(g_octave, nbuf);
        draw_str(102, 228, nbuf, COL_CYAN, 1);

        /* Active Voices & Keys */
        draw_str(6, 248, "VOICES:", COL_DIM, 1);
        for (int v = 0; v < MAX_VOICES; v++) {
            fill_rect(54 + v * 10, 247, 8, 10, g_voices[v].active ? COL_GREEN : COL_GRID);
        }
        if (last_note >= 0) {
            draw_str(142, 248, "MIDI:", COL_DIM, 1);
            dec_i32(last_note, nbuf);
            draw_str(176, 248, nbuf, COL_AMBER, 1);
        }

        /* Footer */
        fill_rect(6, 266, LCD_W - 12, 1, COL_GRID);
        uint32_t hp  = gpio_read_pin(1u, 2u);
        uint32_t pwr = gpio_read_pin(1u, 3u);
        draw_str(6,  274, hp ? "HP:PLUGGED" : "HP:SPEAKER", COL_BLUE, 1);
        draw_str(90, 274, "ANY BTN=CYCLE TONE", COL_DIM, 1);
        draw_str(6,  290, "PLAY 37 KEYS FOR 8-VOICE SYNTH", COL_WHITE, 1);
        draw_str(6,  304, "HOLD PWR = MUTE + SHUTDOWN", COL_DIM, 1);

        lcd_flush();

        if (pwr != pwr_idle) {
            pwr_hold++;
            if (pwr_hold >= 30u) {
                audio_hal_mute(1);
                delay_ms(20u);
                power_shutdown();
            }
        } else {
            pwr_hold = 0u;
        }
        frame++;
    }
}
