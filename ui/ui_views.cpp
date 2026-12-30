#include "ui_views.h"
#include "art_sprites.h"
#include "../core/audio/wavetable_bank.h"
#include "../core/audio/multisample_bank.h"
#include "../core/audio/macro_engine.h"
#include "../core/audio/chord_engine.h"
#include <math.h>

namespace elz {
namespace ui {

static const char* WAVE_NAMES[WAVE_COUNT]      = {"SINE", "TRI", "SAW", "SQR", "SUB", "NOISE"};
static const char* MOD_NAMES[MOD_TARGET_COUNT] = {"CUT", "RES", "PCH", "SHP", "LYB", "PAN"};
static const char* LFO_NAMES[LFO_COUNT]        = {"SIN", "TRI", "SAW", "SQR"};
static const char* ENG_SHORT[ENGINE_COUNT]     = {"SYN", "STR", "SMP", "DRM", "WT", "MLT", "LAB", "CHD"};

/* Whisper-minimal top status strip floating directly on pure #000000 black */
static void draw_minimal_header(Canvas& g, const GrooveboxApp& app, const char* title, uint32_t now_ms) {
    g.text(10, 8, title, col::TEXT, 1);

    /* Subtle Octave indicator when shifted */
    if (app.octave != 0) {
        char ob[8] = {'O', 'C', 'T', (app.octave > 0) ? '+' : '-', (char)('0' + (app.octave > 0 ? app.octave : -app.octave)), '\0'};
        g.text(80, 8, ob, col::ENC_MINT, 1);
    }

    /* Right side: Metronome glyph + BPM + subtle transport dot + minimalist Plugged-In / Battery glyph */
    char bpm_s[8];
    Canvas::fmt_int((int32_t)(app.tape.bpm + 0.5f), bpm_s, sizeof(bpm_s));
    const bool metro_on = app.metro.enabled;
    const uint16_t bpm_c   = metro_on ? col::AMBER : col::DIM;
    const uint16_t m_body  = metro_on ? col::MUTED : col::DIM;
    const uint16_t m_arm   = metro_on ? col::AMBER : col::MUTED;

    g.text_right(194, 8, bpm_s, bpm_c, 1);

    /* Minimalist Pyramid Metronome Icon right beside the BPM readout (ticks at BPM when click is ON!) */
    int bpm_w = g.text_width(bpm_s, 1);
    int mx = 194 - bpm_w - 11; /* clean 6 px gap between icon right edge (mx+5) and first BPM digit */
    g.hline(mx - 1, 7,  3, m_body);              /* apex cap */
    g.line(mx - 1,  7,  mx - 5, 16, m_body);     /* left sloped edge */
    g.line(mx + 1,  7,  mx + 5, 16, m_body);     /* right sloped edge */
    g.hline(mx - 5, 16, 11, m_body);             /* base */
    g.hline(mx - 3, 14, 7, m_body);              /* lower wooden ledge */
    int swing_x = 5;
    if (metro_on) {
        float ph = (float)now_ms * 0.001f * (app.tape.bpm / 60.0f) * dsp::PI;
        swing_x = (int)(sinf(ph) * 5.6f);
    }
    g.line(mx, 14, mx + swing_x, 7, m_arm);      /* diagonal pendulum arm extending cleanly past silhouette */
    g.fill_circle(mx + (swing_x * 4) / 5, 8, 1, m_arm); /* crisp metronome weight bob */

    if (app.tape.recording || app.tape.countin_active) {
        bool blink = ((now_ms / 220u) & 1u) != 0u;
        if (blink) g.fill_circle(203, 11, 3, col::REC_RED);
        else       g.circle(203, 11, 3, col::REC_RED);
    } else if (app.tape.playing || app.seq.playing) {
        g.fill_circle(203, 11, 3, col::ENC_MINT);
    }

    /* Minimalist Hardware Power / Battery Indicator at top-right (x=213..231, y=7..15) */
    if (app.power_plugged_in) {
        /* Crisp 2-prong power plug glyph (horizontal: prongs left -> body -> cord right) */
        const uint16_t pc = col::ENC_BLUE;
        g.hline(213, 9,  4, pc); /* top prong */
        g.hline(213, 13, 4, pc); /* bottom prong */
        g.fill_rect(217, 7, 7, 9, pc); /* plug body */
        g.fill_rect(219, 9, 3, 5, col::BG); /* hollow clean center */
        g.fill_rect(224, 9, 3, 5, pc); /* strain relief */
        g.hline(227, 11, 4, pc); /* power cord */
    } else {
        /* Minimalist 4-bar battery outline + terminal nub */
        const uint8_t lvl = (app.battery_level <= 4u) ? app.battery_level : 4u;
        bool low_blink = (lvl == 0u) && (((now_ms / 380u) & 1u) != 0u);
        uint16_t frame_c = (lvl == 0u) ? (low_blink ? col::REC_RED : col::DIM) : col::MUTED;
        uint16_t fill_c  = (lvl >= 3u) ? col::ENC_MINT : ((lvl == 2u) ? col::AMBER : ((lvl == 1u) ? col::ENC_CORAL : col::REC_RED));
        g.stroke_rect(213, 7, 15, 9, frame_c);
        g.fill_rect(228, 9, 2, 5, frame_c); /* positive terminal nub */
        for (uint8_t b = 0; b < lvl; b++) {
            g.fill_rect(215 + (int)b * 3, 9, 2, 5, fill_c);
        }
        if (lvl == 0u && low_blink) {
            g.fill_rect(215, 9, 2, 5, col::REC_RED);
        }
    }
}

/* Bare minimal tab strip floating on pure #000000 black (no underlines!) */
static void draw_min_tabs(Canvas& g, const char* const* labels, int count, int active, uint16_t accent) {
    int pad = (count >= 8) ? 4 : ((count >= 6) ? 6 : 10);
    int slot_w = (LCD_W - pad * 2) / count;
    for (int i = 0; i < count; i++) {
        int cx = pad + i * slot_w + slot_w / 2;
        bool act = (i == active);
        g.text_center(cx, 26, labels[i], act ? accent : col::DIM, 1);
    }
}

/* ==================== VIEW 1: ENGINE (PURE BLACK OP-1 VECTOR GRAPHICS) ==================== */
static void draw_view_engine(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "ENGINE", now_ms);
    draw_min_tabs(g, ENG_SHORT, ENGINE_COUNT, (int)app.patch.engine, col::ENC_BLUE);

    char b0[10], b1[10], b2[10], b3[10];

    if (app.patch.engine == ENGINE_SYNTH) {
        /* Visually Intelligible 3D Cylinder <-> Torus with Clean Front-Face Synth Waves!
         * Strict Color Map: A(CYAN)=Layer A wave, B(ORANGE)=Layer B wave, C(PINK)=Layer C wave,
         *                   D(VIOLET)=DRIFT (smoothly bends straight cylinder -> open C-arch -> closed 3D torus!) */
        const int cx = 120, cy = 152;
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const float drift = dsp::clampf(app.patch.drift, 0.0f, 1.0f);

        float scope[96];
        app.sound.copy_scope(scope);
        bool playing_now = false;
        for (int i = 0; i < 96; i++) if (scope[i] > 0.015f || scope[i] < -0.015f) { playing_now = true; break; }

        /* Gentle rhythmic sway (never tumbles edge-on, so the 3D form & waves stay 100% readable!) */
        const float rot_y = sinf((float)now_ms * 0.00065f) * 0.34f;
        const float tilt  = 0.44f;
        const float ct = cosf(tilt), st = sinf(tilt);
        const float cr = cosf(rot_y), sr = sinf(rot_y);

        auto proj_torus = [&](float u, float v, float radial_boost, int& ox, int& oy, float& oz) {
            float a_v = v * dsp::TWO_PI;
            float tube_r = 22.0f + radial_boost;
            float kappa = 0.02f + drift * (dsp::TWO_PI - 0.02f);
            float spine_len = 138.0f + drift * 156.0f;
            float R_bend = spine_len / kappa;
            float theta = (u - 0.5f) * kappa;

            float cth = cosf(theta), sth = sinf(theta);
            float radial = R_bend + tube_r * cosf(a_v);
            float half_k = kappa * 0.5f;
            float arc_centroid = R_bend * ((half_k > 0.02f) ? (sinf(half_k) / half_k) : 1.0f);
            float x3 = radial * sth;
            float y3 = radial * cth - arc_centroid;
            float z3 = tube_r * sinf(a_v);

            float rx = x3 * cr - z3 * sr;
            float rz = x3 * sr + z3 * cr;
            float ry = y3 * ct - rz * st;
            float fz = y3 * st + rz * ct;
            float persp = 240.0f / (240.0f - fz * 0.38f);
            ox = cx + (int)(rx * persp);
            oy = cy + (int)(ry * persp);
            oz = fz;
        };

        /* VIOLET (D = DRIFT): Clean architectural 3D glass ribs (back ribs dimmed, front ribs crisp!) */
        const int u_rings = 9;
        const int v_segs  = 14;
        for (int ri = 0; ri <= u_rings; ri++) {
            if (drift > 0.96f && ri == u_rings) break;
            float u = (float)ri / (float)u_rings;
            int px = 0, py = 0; float pz = 0.0f;
            for (int vi = 0; vi <= v_segs; vi++) {
                int sx, sy; float sz;
                proj_torus(u, (float)vi / (float)v_segs, 0.0f, sx, sy, sz);
                if (vi > 0) {
                    bool front = (sz + pz) > -8.0f;
                    uint16_t rc = front ? ((drift > 0.04f) ? col::ENC_CORAL : col::DIM) : col::GRID;
                    g.line(px, py, sx, sy, rc);
                }
                px = sx; py = sy; pz = sz;
            }
        }
        /* Two sleek outer contour rails so cylinder/torus silhouette reads immediately */
        for (int rail = 0; rail < 2; rail++) {
            float v = (rail == 0) ? 0.0f : 0.5f;
            int px = 0, py = 0;
            for (int ui = 0; ui <= 32; ui++) {
                int sx, sy; float sz;
                proj_torus((float)ui / 32.0f, v, 0.0f, sx, sy, sz);
                if (ui > 0) g.line(px, py, sx, sy, (drift > 0.05f) ? col::ENC_CORAL : col::MUTED);
                px = sx; py = sy;
            }
        }

        /* 3 Clean Luminous Synth Layer Waveforms riding neatly side-by-side along the FRONT surface! */
        const uint16_t lcol[3] = {col::ENC_BLUE, col::ENC_MINT, col::ENC_WHITE};
        static const float FRONT_V[3] = {0.16f, 0.25f, 0.34f};
        for (int l = 2; l >= 0; l--) {
            float lvl = app.patch.layers[l].level;
            if (lvl < 0.02f) continue;
            float freq_mult = (app.patch.layers[l].octave < 0) ? 2.0f : (app.patch.layers[l].octave > 0 ? 4.0f : 3.0f);
            float phase_off = (float)l * 0.25f + (float)now_ms * 0.0005f;
            int px = 0, py = 0;
            for (int i = 0; i <= 56; i++) {
                float u = (float)i / 56.0f;
                float ph = u * freq_mult + phase_off;
                float p = ph - (float)((int)ph);
                if (p < 0.0f) p += 1.0f;
                float w = 0.0f;
                switch (app.patch.layers[l].shape) {
                    case WAVE_SINE:   w = sinf(p * dsp::TWO_PI); break;
                    case WAVE_TRI:    w = (p < 0.5f) ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p); break;
                    case WAVE_SAW:    w = 2.0f * p - 1.0f; break;
                    case WAVE_SQUARE: w = (p < app.patch.layers[l].pw_morph) ? 1.0f : -1.0f; break;
                    case WAVE_SUB:    w = sinf(p * dsp::PI); break;
                    case WAVE_NOISE:  w = sinf((float)i * 19.7f) * 0.7f; break;
                    default: break;
                }
                if (playing_now) {
                    w = w * 0.45f + dsp::clampf(scope[(i * 95) / 56], -1.0f, 1.0f) * 0.85f;
                }
                int sx, sy; float sz;
                proj_torus(u, FRONT_V[l], 4.0f + w * lvl * 13.0f, sx, sy, sz);
                if (i > 0) {
                    if (retro) g.line_glow(px, py, sx, sy, lcol[l], lcol[l]);
                    else       g.line_thick(px, py, sx, sy, lcol[l]);
                }
                px = sx; py = sy;
            }
        }

        Canvas::fmt_pct(app.patch.layers[0].level, b0, sizeof(b0));
        Canvas::fmt_pct(app.patch.layers[1].level, b1, sizeof(b1));
        Canvas::fmt_pct(app.patch.layers[2].level, b2, sizeof(b2));
        Canvas::fmt_pct(app.patch.drift,           b3, sizeof(b3));
        g.draw_knob_min(0, "A",     b0, col::ENC_BLUE);
        g.draw_knob_min(1, "B",     b1, col::ENC_MINT);
        g.draw_knob_min(2, "C",     b2, col::ENC_WHITE);
        g.draw_knob_min(3, "DRIFT", b3, col::ENC_CORAL);

    } else if (app.patch.engine == ENGINE_STRING) {
        /* Pure black minimalist acoustic body + pitch-responsive strings + vertical bow + bridge damper
         * Strict Color Map: BLUE=BOW, MINT=DAMP, WHITE=BODY, CORAL=TONE */
        const int cx = 120, cy = 158;
        const float bow_amt  = dsp::clampf(app.patch.string_p.mode_bow,   0.0f, 1.0f);
        const float damp_amt = dsp::clampf(app.patch.string_p.damping,    0.0f, 1.0f);
        const float body_amt = dsp::clampf(app.patch.string_p.body,       0.0f, 1.0f);
        const float tone_amt = dsp::clampf(app.patch.string_p.brightness, 0.0f, 1.0f);

        /* WHITE (C = BODY): Clean minimalist acoustic body resonance rings grow with BODY */
        int body_r = 22 + (int)(body_amt * 36.0f);
        g.circle(cx, cy, body_r, col::ENC_WHITE);
        if (body_r > 12) g.circle(cx, cy, body_r - 8, col::DIM);
        if (body_amt > 0.35f) g.circle(cx, cy, body_r + 6, col::GRID);

        /* 4 neutral strings (brighten + shimmer with CORAL overtones proportional to D = TONE!) */
        float str_e[4];
        app.sound.copy_string_energy(str_e);
        float max_e = 0.0f;
        for (int s = 0; s < 4; s++) if (str_e[s] > max_e) max_e = str_e[s];
        bool note_playing = (max_e > 0.015f);

        static const float STR_FREQ[4] = {0.038f, 0.030f, 0.023f, 0.017f};
        for (int s = 0; s < 4; s++) {
            int sy = 114 + s * 29;
            float amp = str_e[s] * 7.5f;
            uint16_t scol = (amp > 0.25f) ? col::TEXT : col::MUTED;
            if (amp < 0.25f) {
                g.hline(18, sy, 204, scol);
            } else {
                int px = 18, py = sy;
                float phase = (float)now_ms * STR_FREQ[s] + (float)s * 1.9f;
                float vib = sinf(phase);
                for (int x = 18; x <= 222; x += 6) {
                    float u = (float)(x - 18) / 204.0f;
                    int dy = (int)(sinf(u * dsp::PI) * amp * vib);
                    g.line(px, py, x, sy + dy, scol);
                    /* CORAL (D = TONE): crisp 2nd-harmonic shimmer trace along active string */
                    if (tone_amt > 0.15f && (x % 12) == 0) {
                        int hdy = (int)(sinf(u * dsp::TWO_PI) * amp * tone_amt * 0.7f * (-vib));
                        g.pixel(x, sy + hdy, col::ENC_CORAL);
                        g.pixel(x + 1, sy + hdy, col::ENC_CORAL);
                    }
                    px = x; py = sy + dy;
                }
            }
        }

        /* CORAL (D = TONE): Bright harmonic star / treble bridge glints scaling with TONE */
        int tone_r = 2 + (int)(tone_amt * 10.0f);
        g.vline(218, 158 - tone_r * 3, tone_r * 6, col::ENC_CORAL);
        for (int s = 0; s < 4; s++) {
            int sy = 114 + s * 29;
            int gl = 1 + (int)(tone_amt * 6.0f);
            g.hline(218 - gl, sy, gl * 2 + 1, col::ENC_CORAL);
        }

        /* MINT (B = DAMP): Felt damper pad clamping onto the strings near the bridge */
        int damp_w = 2 + (int)(damp_amt * 18.0f);
        int damp_x = 196 - damp_w / 2;
        g.stroke_rect(damp_x, 106, damp_w, 104, col::ENC_MINT);
        for (int s = 0; s < 4; s++) {
            int sy = 114 + s * 29;
            g.fill_rect(damp_x + 1, sy - 2, (damp_w > 2) ? (damp_w - 2) : 1, 5, col::ENC_MINT);
        }

        /* BLUE (A = BOW): Vertical bow, thickness 1..5px scales with BOW, strokes up/down ONLY when playing! */
        const int bow_w = 1 + (int)(bow_amt * 4.0f + 0.25f);
        const int bow_x = 64 - bow_w / 2;
        const int bow_h = 116;
        int bow_y = 100;
        if (note_playing) {
            float stroke = sinf((float)now_ms * 0.0065f) * (8.0f + bow_amt * 18.0f);
            bow_y += (int)stroke;
        }
        uint16_t bow_col = (bow_amt > 0.02f) ? col::ENC_BLUE : col::DIM;
        g.fill_rect(bow_x, bow_y, bow_w, bow_h, bow_col);
        g.fill_rect(bow_x - 1, bow_y + bow_h - 6, bow_w + 2, 6, bow_col);

        Canvas::fmt_pct(app.patch.string_p.mode_bow,   b0, sizeof(b0));
        Canvas::fmt_pct(app.patch.string_p.damping,    b1, sizeof(b1));
        Canvas::fmt_pct(app.patch.string_p.body,       b2, sizeof(b2));
        Canvas::fmt_pct(app.patch.string_p.brightness, b3, sizeof(b3));
        g.draw_knob_min(0, "BOW",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, "DAMP", b1, col::ENC_MINT);
        g.draw_knob_min(2, "BODY", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "TONE", b3, col::ENC_CORAL);

    } else if (app.patch.engine == ENGINE_WAVETABLE) {
        /* 3D Isometric Wavetable Waterfall of Authentic Stock ELZ_1 play Wavetables!
         * Strict Color Map: CYAN(A)=TBL, ORANGE(B)=POS (live morph slice!), PINK(C)=DET (unison ribbon),
         *                   VIOLET(D)=SUB (-1 oct sub baseline) */
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const int wt_n   = WavetableBank::num_tables();
        const int ta_raw = app.patch.wt_p.get_table_a();
        const int tbl_a  = (ta_raw >= 0 && ta_raw < wt_n) ? ta_raw : 0;
        const float pos_knob = dsp::clampf(app.patch.wt_p.pos_a, 0.0f, 1.0f);
        const float pos_live = dsp::clampf(app.sound.wt_live_pos(), 0.0f, 1.0f);
        const float det_amt  = dsp::clampf(app.patch.wt_p.detune, 0.0f, 1.0f);
        const float sub_amt  = dsp::clampf(app.patch.wt_p.sub_level, 0.0f, 1.0f);
        const float warp_amt = dsp::clampf(app.patch.wt_p.warp, 0.0f, 1.0f);
        const float warp_k   = 0.5f - warp_amt * 0.42f;
        const float inv_wk   = 0.5f / warp_k;
        const float inv_1mwk = 0.5f / (1.0f - warp_k);

        /* Crisp Wavetable Header Badge (2-digit "07 FORMANT" or 3-digit "150 SERUM BASS" up to 512!) */
        char hdr_lbl[24];
        int n1 = tbl_a + 1;
        int hi = 0;
        if (n1 >= 100) {
            hdr_lbl[hi++] = (char)('0' + ((n1 / 100) % 10));
            hdr_lbl[hi++] = (char)('0' + ((n1 / 10) % 10));
            hdr_lbl[hi++] = (char)('0' + (n1 % 10));
        } else {
            hdr_lbl[hi++] = (char)('0' + (n1 / 10));
            hdr_lbl[hi++] = (char)('0' + (n1 % 10));
        }
        hdr_lbl[hi++] = ' ';
        const char* nm = WavetableBank::table_name(tbl_a);
        for (int k = 0; nm[k] && hi < 22; k++) hdr_lbl[hi++] = nm[k];
        hdr_lbl[hi] = '\0';
        g.text_center(120, 46, hdr_lbl, col::ENC_BLUE, 1);

        /* Isometric perspective projection for waterfall:
         * z=0 (front, pos=0): x=[18..182], base_y=208
         * z=1 (back,  pos=1): x=[56..220], base_y=94 */
        auto proj_wt = [](float u, float z, float amp_px, int& ox, int& oy) {
            const float x0 = 18.0f + z * 38.0f;
            const float w  = 164.0f;
            const float by = 208.0f - z * 114.0f;
            ox = (int)(x0 + u * w);
            oy = (int)(by - amp_px);
        };

        auto eval_wt_vis = [&](int tbl, float pos, float u) -> float {
            float ph = u;
            if (warp_amt > 0.005f) {
                ph = (ph < warp_k) ? (ph * inv_wk) : (0.5f + (ph - warp_k) * inv_1mwk);
            }
            return WavetableBank::sample_bilinear(tbl, pos, ph);
        };

        /* Receding isometric side rails (frame the 3D wavetable plane cleanly) */
        int rlx0, rly0, rlx1, rly1, rrx0, rry0, rrx1, rry1;
        proj_wt(0.0f, 0.0f, 0.0f, rlx0, rly0);
        proj_wt(0.0f, 1.0f, 0.0f, rlx1, rly1);
        proj_wt(1.0f, 0.0f, 0.0f, rrx0, rry0);
        proj_wt(1.0f, 1.0f, 0.0f, rrx1, rry1);
        g.line(rlx0, rly0, rlx1, rly1, col::GRID);
        g.line(rrx0, rry0, rrx1, rry1, col::GRID);

        /* Draw 9 receding background slices (back-to-front) from real STOCK_WT_DATA */
        const int NUM_SLICES = 9;
        const int SEGS = 44;
        for (int s = NUM_SLICES - 1; s >= 0; s--) {
            float z = (float)s / (float)(NUM_SLICES - 1);
            float dist = z - pos_live;
            if (dist < 0.0f) dist = -dist;
            uint16_t sc = (dist < 0.14f) ? col::MUTED : ((s < 4) ? col::DIM : col::GRID);
            int px = 0, py = 0;
            for (int i = 0; i <= SEGS; i++) {
                float u = (float)i / (float)SEGS;
                float w = eval_wt_vis(tbl_a, z, u);
                int sx, sy;
                proj_wt(u, z, w * 22.0f, sx, sy);
                if (i > 0) g.line(px, py, sx, sy, sc);
                px = sx; py = sy;
            }
        }

        /* VIOLET (D = SUB): Clean -1 octave sub-oscillator sine ribbon beneath the front floor */
        {
            const int sub_y = 236;
            const uint16_t sub_col = (sub_amt > 0.02f) ? col::ENC_CORAL : col::GRID;
            const float sub_h = 1.5f + sub_amt * 11.5f;
            const float sub_ph = (float)now_ms * 0.0014f;
            int px = 18, py = sub_y;
            for (int i = 0; i <= 56; i++) {
                float u = (float)i / 56.0f;
                int sx = 18 + (i * 204) / 56;
                int sy = sub_y - (int)(sinf(u * dsp::TWO_PI * 2.0f + sub_ph) * sub_h);
                if (i > 0) {
                    if (sub_amt > 0.25f) g.line_thick(px, py, sx, sy, sub_col);
                    else                 g.line(px, py, sx, sy, sub_col);
                }
                px = sx; py = sy;
            }
        }

        /* PINK (C = DET): Stereo unison detuned ghost ribbon shadowing the active morph slice! */
        if (det_amt > 0.02f) {
            const float det_dx = 2.0f + det_amt * 11.0f;
            const float det_dy = 1.0f + det_amt * 6.0f;
            for (int side = -1; side <= 1; side += 2) {
                int px = 0, py = 0;
                for (int i = 0; i <= SEGS; i++) {
                    float u = (float)i / (float)SEGS;
                    float w = eval_wt_vis(tbl_a, pos_live, u + (float)side * det_amt * 0.045f);
                    int sx, sy;
                    proj_wt(u, pos_live, w * 26.0f, sx, sy);
                    sx += (int)((float)side * det_dx);
                    sy += (int)((float)side * det_dy * 0.5f);
                    if (i > 0) g.line(px, py, sx, sy, col::ENC_WHITE);
                    px = sx; py = sy;
                }
            }
        }

        /* ORANGE (B = POS): Active slice baseline rail + glowing left/right position markers! */
        int alx, aly, arx, ary;
        proj_wt(0.0f, pos_live, 0.0f, alx, aly);
        proj_wt(1.0f, pos_live, 0.0f, arx, ary);
        g.line(alx, aly, arx, ary, col::ENC_MINT);
        g.fill_circle(alx, aly, 3, col::ENC_MINT);
        g.fill_circle(arx, ary, 3, col::ENC_MINT);
        /* Show static knob position marker if LFO/ModEnv is actively sweeping away from knob */
        if (fabsf(pos_live - pos_knob) > 0.03f) {
            int klx, kly;
            proj_wt(0.0f, pos_knob, 0.0f, klx, kly);
            g.circle(klx, kly, 3, col::ENC_MINT);
        }

        /* CYAN (A = TBL): Hero active stock wavetable waveform floating on the selected morph slice! */
        {
            int px = 0, py = 0;
            for (int i = 0; i <= 56; i++) {
                float u = (float)i / 56.0f;
                float w = eval_wt_vis(tbl_a, pos_live, u);
                int sx, sy;
                proj_wt(u, pos_live, w * 28.0f, sx, sy);
                if (i > 0) {
                    if (retro) g.line_glow(px, py, sx, sy, col::ENC_BLUE, col::ENC_BLUE);
                    else       g.line_thick(px, py, sx, sy, col::ENC_BLUE);
                }
                px = sx; py = sy;
            }
        }

        if (n1 >= 100) {
            b0[0] = (char)('0' + ((n1 / 100) % 10));
            b0[1] = (char)('0' + ((n1 / 10) % 10));
            b0[2] = (char)('0' + (n1 % 10));
            b0[3] = '\0';
        } else {
            b0[0] = (char)('0' + (n1 / 10)); b0[1] = (char)('0' + (n1 % 10)); b0[2] = '\0';
        }
        Canvas::fmt_pct(pos_knob, b1, sizeof(b1));
        Canvas::fmt_pct(det_amt,  b2, sizeof(b2));
        Canvas::fmt_pct(sub_amt,  b3, sizeof(b3));
        g.draw_knob_min(0, "TBL", b0, col::ENC_BLUE);
        g.draw_knob_min(1, "POS", b1, col::ENC_MINT);
        g.draw_knob_min(2, "DET", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "SUB", b3, col::ENC_CORAL);

    } else if (app.patch.engine == ENGINE_MULTISAMPLE) {
        /* Velocity-Layered SD / SFZ + OP-XY Live Multisampler: 2D Key x Velocity Strata Matrix!
         * Strict Color Map: CYAN(A)=INST, ORANGE(B)=V.BS (velocity bias split heights),
         *                   PINK(C)=WARM (vintage tape flutter wave), VIOLET(D)=CUT (active zone bottom cutoff) */
        const int n_inst = MultisampleBank::num_instruments();
        const int inst   = ((int)app.patch.multi_p.inst_idx < n_inst) ? (int)app.patch.multi_p.inst_idx : 0;
        const float vbias = dsp::clampf(app.patch.multi_p.vel_bias, -1.0f, 1.0f);
        const float warm  = dsp::clampf(app.patch.multi_p.drift_warmth, 0.0f, 1.0f);
        const bool is_live_ws  = MultisampleBank::is_live_workspace();
        const bool is_live_rec = MultisampleBank::is_live_recording();
        const bool has_edits   = MultisampleBank::has_live_edits();
        const bool is_empty    = MultisampleBank::is_empty_instrument(inst);
        const bool is_draft    = MultisampleBank::is_draft_instrument(inst);
        const int  armed_cnt   = MultisampleBank::armed_zone_count();

        /* Instrument Header Badge (e.g. "01 VINTAGE EP", "04 LIVE DRAFT *", or "05 EMPTY") */
        char hdr_lbl[24];
        int n1 = inst + 1;
        hdr_lbl[0] = (char)('0' + (n1 / 10));
        hdr_lbl[1] = (char)('0' + (n1 % 10));
        hdr_lbl[2] = ' ';
        const char* nm = is_empty ? "EMPTY" : (is_draft ? "LIVE DRAFT" : (is_live_ws ? "LIVE DRAFT" : MultisampleBank::instrument_name(inst)));
        int hi = 3;
        while (nm[hi - 3] && hi < 20) { hdr_lbl[hi] = nm[hi - 3]; hi++; }
        if (has_edits && !is_empty && hi < 22) { hdr_lbl[hi++] = ' '; hdr_lbl[hi++] = '*'; }
        hdr_lbl[hi] = '\0';
        g.text_center(120, 42, hdr_lbl, is_live_rec ? col::REC_RED : (is_draft ? col::ENC_WHITE : col::ENC_BLUE), 1);
        if (!is_live_ws && MultisampleBank::is_sd_instrument(inst)) {
            g.text_right(228, 42, "SD", col::ENC_MINT, 1);
        } else if (is_draft) {
            g.text_right(228, 42, "TMP", col::ENC_WHITE, 1);
        }

        /* Compact OP-XY Live Sampling Status Strip at y=56 (X:SRC, live level bar / ARM:N, Target Key + Y:1Z..4Z!) */
        {
            float in_lvl = dsp::clampf((app.peak_in_l > app.peak_in_r ? app.peak_in_l : app.peak_in_r) * 1.35f, 0.0f, 1.0f);
            bool tape_src = (app.sample_src == 1);
            bool usb_in   = (!tape_src && app.usb_audio_rx_active);
            bool mic_mode = (app.settings.aux_in_gain > 0.45f);
            const char* src_lbl = tape_src ? "X:TAPE" : (usb_in ? "X:USB" : (mic_mode ? "X:MIC" : "X:AUX"));
            uint16_t src_col = is_live_rec ? col::REC_RED : (tape_src ? col::AMBER : col::ENC_BLUE);
            g.text(16, 56, src_lbl, src_col, 1);

            if (!is_live_rec && armed_cnt > 0) {
                char atag[12];
                atag[0] = 'A'; atag[1] = 'R'; atag[2] = 'M'; atag[3] = ':';
                Canvas::fmt_int(armed_cnt, atag + 4, 4);
                g.text(68, 56, atag, col::REC_RED, 1);
            } else {
                const int lmx = 66, lmw = 50, lmy = 59;
                g.hline(lmx, lmy, lmw, col::GRID);
                int mf = (int)(in_lvl * (float)lmw);
                if (mf > 0) {
                    uint16_t mcol = (in_lvl > 0.90f) ? col::REC_RED : (tape_src ? col::AMBER : col::ENC_BLUE);
                    g.fill_rect(lmx, lmy - 1, mf, 3, mcol);
                }
            }

            static const char* const NNAMES[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
            static const char* const LNAMES[4]  = {"Y:1Z", "Y:2Z", "Y:3Z", "Y:4Z"};
            static const uint16_t LCOLS[4]      = {col::TEXT, col::ENC_BLUE, col::ENC_MINT, col::ENC_WHITE};
            int tgt_n = is_live_rec ? (int)MultisampleBank::live_rec_root_note() : (int)app.mlt_target_note;
            int oct_n = (tgt_n / 12) - 1;
            const char* nn = NNAMES[tgt_n % 12];
            uint8_t yl = (app.mlt_rec_layer >= 1u && app.mlt_rec_layer <= 4u) ? (uint8_t)(app.mlt_rec_layer - 1u) : 0u;
            char rtag[16];
            int ri = 0;
            if (is_live_rec) {
                rtag[ri++] = 'R'; rtag[ri++] = 'E'; rtag[ri++] = 'C'; rtag[ri++] = ' ';
            }
            for (int k = 0; nn[k] && ri < 12; k++) rtag[ri++] = nn[k];
            if (oct_n < 0) { rtag[ri++] = '-'; oct_n = -oct_n; }
            rtag[ri++] = (char)('0' + (oct_n % 10));
            if (!is_live_rec) {
                rtag[ri++] = ' ';
                const char* ln = LNAMES[yl];
                for (int k = 0; ln[k] && ri < 15; k++) rtag[ri++] = ln[k];
            }
            rtag[ri] = '\0';
            uint16_t rcol = is_live_rec ? col::REC_RED : LCOLS[yl];
            g.text_right(224, 56, rtag, rcol, 1);
        }

        /* 2D Key (X: MIDI 36..96) x Velocity (Y: 0..127) Strata Canvas */
        const int mx = 16, my = 70, mw = 208, mh = 144;
        g.stroke_rect(mx, my, mw, mh, col::GRID);

        /* Subtle 5-octave keyboard ticks along bottom edge of strata */
        for (int oct = 0; oct <= 5; oct++) {
            int kx = mx + (oct * mw) / 5;
            g.vline(kx, my + mh + 2, 5, col::DIM);
        }

        /* Draw every loaded MultiZone as crisp velocity-layered strata blocks! */
        const int nz = MultisampleBank::active_zone_count();
        const MultiZone* zs = MultisampleBank::active_zones();
        const int last_z = MultisampleBank::last_zone_idx();
        static const uint16_t LAYER_COL[4] = {col::DIM, col::ENC_BLUE, col::ENC_MINT, col::ENC_WHITE};

        auto note_to_x = [&](int midi_n) -> int {
            float u = dsp::clampf(((float)midi_n - 36.0f) / 60.0f, 0.0f, 1.0f);
            return mx + (int)(u * (float)mw + 0.5f);
        };
        auto vel_to_y = [&](int vel) -> int {
            float v = dsp::clampf((float)vel / 127.0f, 0.0f, 1.0f);
            return my + mh - (int)(v * (float)mh + 0.5f);
        };

        /* Subtle target-key recording caret along bottom keyboard rail (OP-XY style!) */
        {
            int tx = note_to_x((int)(is_live_rec ? MultisampleBank::live_rec_root_note() : app.mlt_target_note));
            uint16_t tc = is_live_rec ? col::REC_RED : col::ENC_BLUE;
            g.vline(tx, my + mh + 1, 7, tc);
            g.fill_circle(tx, my + mh + 4, 2, tc);
        }

        if (nz == 0 && !is_live_rec) {
            g.text_center(120, my + mh / 2 - 4, "FN:ARM  OK:REC", col::MUTED, 1);
        }

        /* Effective physical velocity bounds shifted by ORANGE (B = V.BS: adj_v = raw_v + bias_i -> raw_v = v - bias_i)! */
        const int vbias_i = (int)(vbias * 48.0f);
        auto bias_vel_y = [&](int v, bool is_lo) -> int {
            if (is_lo && v <= 0)    return vel_to_y(0);
            if (!is_lo && v >= 127) return vel_to_y(127);
            return vel_to_y(dsp::clampi(v - vbias_i, 0, 127));
        };

        auto stroke_dashed_rect = [&](int rx, int ry, int rw, int rh, uint16_t c) {
            if (rw <= 1 || rh <= 1) return;
            for (int px = rx; px < rx + rw; px += 6) {
                int seg = (px + 3 <= rx + rw) ? 3 : (rx + rw - px);
                g.hline(px, ry, seg, c);
                g.hline(px, ry + rh - 1, seg, c);
            }
            for (int py = ry; py < ry + rh; py += 6) {
                int seg = (py + 3 <= ry + rh) ? 3 : (ry + rh - py);
                g.vline(rx, py, seg, c);
                g.vline(rx + rw - 1, py, seg, c);
            }
        };

        int split_ys[6];
        int n_splits = 0;
        for (int zi = 0; zi < nz; zi++) {
            const MultiZone& z = zs[zi];
            int x0 = note_to_x((int)z.lo_key);
            int x1 = note_to_x((int)z.hi_key + 1);
            int y1 = bias_vel_y((int)z.lo_vel, true);
            int y0 = bias_vel_y((int)z.hi_vel, false);
            if (x1 <= x0 + 2) x1 = x0 + 3;

            /* If this is the bottom-most zone on its key column and lo_vel > 0, shade the SILENCE floor below it! */
            if (z.lo_vel > 0u && y1 < my + mh - 1) {
                bool has_below = false;
                for (int oi = 0; oi < nz; oi++) {
                    if (oi != zi && zs[oi].lo_key == z.lo_key && zs[oi].hi_key == z.hi_key && zs[oi].lo_vel < z.lo_vel) {
                        has_below = true;
                        break;
                    }
                }
                if (!has_below) {
                    int fy0 = (y1 > my) ? (y1 + 2) : (my + 2);
                    int fy1 = my + mh - 1;
                    for (int hy = fy0; hy < fy1; hy += 4) {
                        for (int hx = x0 + 2 + ((hy & 4) ? 2 : 0); hx < x1 - 2; hx += 6) {
                            int sw = (hx + 3 < x1 - 1) ? 3 : (x1 - 1 - hx);
                            if (sw > 0) g.hline(hx, hy, sw, rgb565(34, 18, 46));
                        }
                    }
                }
            }

            if (y1 <= y0 + 1) continue; /* Zone completely biased past floor/ceiling */
            const bool hit   = (zi == last_z);
            const bool armed = MultisampleBank::is_zone_armed(zi);
            const bool empty = (z.length < 4u);
            uint16_t lc = armed ? col::REC_RED : (hit ? col::TEXT : LAYER_COL[z.vel_layer & 3u]);
            if ((hit || armed) && y1 > y0 + 2) {
                uint16_t fill_c = armed ? rgb565(56, 12, 24)
                                        : (empty ? rgb565(12, 20, 30) : rgb565(18, 30, 42));
                g.fill_rect(x0 + 1, y0 + 1, x1 - x0 - 2, y1 - y0 - 2, fill_c);
            }
            if (empty && !armed) {
                stroke_dashed_rect(x0, y0, x1 - x0, y1 - y0, lc);
                if (x1 - x0 >= 14 && y1 - y0 >= 12) {
                    g.fill_circle((x0 + x1) / 2, (y0 + y1) / 2, 1, hit ? col::ENC_BLUE : col::DIM);
                }
            } else {
                g.stroke_rect(x0, y0, x1 - x0, y1 - y0, lc);
                if (armed && x1 - x0 >= 6 && y1 - y0 >= 6) {
                    /* Crisp armed corner pip so toggled zones pop immediately! */
                    g.fill_rect(x0 + 2, y0 + 2, 3, 3, col::REC_RED);
                }
                if (!empty) {
                    /* Root pitch center pip along zone floor */
                    int rx = note_to_x((int)z.root_note);
                    if (rx > x0 + 1 && rx < x1 - 1 && y1 - y0 >= 6) {
                        g.vline(rx, y1 - 4, 3, hit ? col::ENC_BLUE : col::GRID);
                    }
                }
            }
            /* Collect interior velocity split thresholds for ORANGE (B = V.BS) edge handles */
            if (z.hi_vel < 127u && y0 > my + 2 && y0 < my + mh - 2 && n_splits < 6) {
                bool dup = false;
                for (int k = 0; k < n_splits; k++) if (split_ys[k] == y0) { dup = true; break; }
                if (!dup) split_ys[n_splits++] = y0;
            }
        }

        /* VIOLET (D = CUT): Bold bottom-cutoff bar on the currently highlighted zone (active in all 1Z..4Z modes!) */
        if (!is_live_rec && last_z >= 0 && last_z < nz) {
            const MultiZone& az = zs[last_z];
            int ax0 = note_to_x((int)az.lo_key);
            int ax1 = note_to_x((int)az.hi_key + 1);
            if (ax1 <= ax0 + 2) ax1 = ax0 + 3;
            int ay1 = bias_vel_y((int)az.lo_vel, true);
            int ay0 = bias_vel_y((int)az.hi_vel, false);
            if (ay1 > ay0 + 1) {
                g.hline(ax0, ay1, ax1 - ax0, col::ENC_CORAL);
                if (ay1 - 1 > ay0) g.hline(ax0 + 1, ay1 - 1, ax1 - ax0 - 2, col::ENC_CORAL);
                g.fill_rect(ax0, ay1 - 2, 3, 3, col::ENC_CORAL);
                if (ax1 - 3 >= ax0) g.fill_rect(ax1 - 3, ay1 - 2, 3, 3, col::ENC_CORAL);
            }
        }

        /* Live Recording Red Progress Sweep: renders simultaneously across EVERY armed zone being recorded! */
        if (is_live_rec) {
            uint32_t maxf = MultisampleBank::live_rec_max_frames();
            float prog = (maxf > 0u) ? dsp::clampf((float)MultisampleBank::live_rec_frames() / (float)maxf, 0.0f, 1.0f) : 0.0f;
            for (int zi = 0; zi < nz; zi++) {
                if (!MultisampleBank::is_zone_recording(zi)) continue;
                const MultiZone& rz = zs[zi];
                int rx0 = note_to_x((int)rz.lo_key);
                int rx1 = note_to_x((int)rz.hi_key + 1);
                if (rx1 <= rx0 + 3) rx1 = rx0 + 4;
                int ry1 = bias_vel_y((int)rz.lo_vel, true);
                int ry0 = bias_vel_y((int)rz.hi_vel, false);
                if (ry1 > ry0 + 2) {
                    int inner_w = rx1 - rx0 - 2;
                    int rw = (int)(prog * (float)inner_w + 0.5f);
                    if (rw < 2 && MultisampleBank::live_rec_frames() > 0u) rw = 2;
                    if (rw > inner_w) rw = inner_w;
                    if (rw > 0) {
                        g.fill_rect(rx0 + 1, ry0 + 1, rw, ry1 - ry0 - 2, rgb565(96, 16, 22));
                        g.vline(rx0 + 1 + rw - 1, ry0 + 1, ry1 - ry0 - 2, col::REC_RED);
                    }
                    g.stroke_rect(rx0, ry0, rx1 - rx0, ry1 - ry0, col::REC_RED);
                }
            }
        }

        /* ORANGE (B = V.BS): Crisp split-threshold edge handles sliding live with velocity band heights! */
        for (int k = 0; k < n_splits; k++) {
            int sy = split_ys[k];
            g.fill_rect(mx - 4, sy - 1, 5, 3, col::ENC_MINT);
            g.fill_rect(mx + mw - 1, sy - 1, 5, 3, col::ENC_MINT);
        }

        /* PINK (C = WARM): Vintage tape wow/warmth ripple ribbon along the bottom rail (y=234) */
        {
            const int wy = 234;
            const float wh = 1.5f + warm * 8.5f;
            const float wph = (float)now_ms * 0.0022f;
            int px = mx, py = wy;
            for (int i = 0; i <= 48; i++) {
                float u = (float)i / 48.0f;
                int sx = mx + (i * mw) / 48;
                int sy = wy - (int)(sinf(u * dsp::TWO_PI * 3.0f + wph) * wh);
                if (i > 0) g.line(px, py, sx, sy, (warm > 0.03f) ? col::ENC_WHITE : col::GRID);
                px = sx; py = sy;
            }
        }

        /* Live Played Note / Physical-Velocity Crosshair (dim violet X when velocity falls into silence floor!) */
        if (!is_live_rec) {
            uint8_t hn = MultisampleBank::last_hit_note();
            uint8_t hv = MultisampleBank::last_hit_raw_vel();
            int hx = note_to_x((int)hn);
            int hy = vel_to_y((int)hv);
            if (MultisampleBank::last_hit_silent()) {
                g.circle(hx, hy, 4, col::ENC_CORAL);
                g.line(hx - 2, hy - 2, hx + 2, hy + 2, col::DIM);
                g.line(hx - 2, hy + 2, hx + 2, hy - 2, col::DIM);
            } else {
                g.circle(hx, hy, 5, col::ENC_BLUE);
                g.fill_circle(hx, hy, 2, col::TEXT);
            }
        }

        /* Compact Zone/Layer Info Tag at top-right of strata */
        {
            char zinfo[14];
            Canvas::fmt_int(MultisampleBank::active_vel_layers(), zinfo, 4);
            int l = 0; while (zinfo[l]) l++;
            zinfo[l++] = 'L'; zinfo[l++] = ' ';
            Canvas::fmt_int(nz, zinfo + l, 4);
            while (zinfo[l]) l++;
            zinfo[l++] = 'Z'; zinfo[l] = '\0';
            g.text_right(mx + mw - 3, my + 4, zinfo, col::MUTED, 1);
            if (app.patch.multi_p.vel_xfade) {
                g.text(mx + 4, my + 4, "XFADE", col::ENC_BLUE, 1);
            }
        }

        if (is_empty) {
            b0[0] = 'E'; b0[1] = 'M'; b0[2] = 'P'; b0[3] = '\0';
        } else if (is_draft || is_live_ws) {
            b0[0] = 'T'; b0[1] = 'M'; b0[2] = 'P'; b0[3] = '\0';
        } else {
            b0[0] = (char)('0' + (n1 / 10)); b0[1] = (char)('0' + (n1 % 10)); b0[2] = '\0';
        }
        Canvas::fmt_signed((int32_t)(vbias * 100.0f), b1, sizeof(b1));
        Canvas::fmt_pct(warm, b2, sizeof(b2));
        if (nz == 0) {
            b3[0] = '-'; b3[1] = '-'; b3[2] = '-'; b3[3] = '\0';
        } else {
            Canvas::fmt_int((int32_t)MultisampleBank::active_zone_lo_vel(), b3, sizeof(b3));
        }
        g.draw_knob_min(0, "INST", b0, col::ENC_BLUE);
        g.draw_knob_min(1, "V.BS", b1, col::ENC_MINT);
        g.draw_knob_min(2, "WARM", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "CUT",  b3, col::ENC_CORAL);

    } else if (app.patch.engine == ENGINE_MACRO) {
        /* Open-XY / Mutable Instruments-Inspired 8-Machine Macro Synth!
         * Strict Color Map: CYAN(A)=MCHN, ORANGE(B)=HARM, PINK(C)=TIMB, VIOLET(D)=MRPH */
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const int mach = ((int)app.patch.macro_p.machine < (int)MACRO_MACHINE_COUNT)
                       ? (int)app.patch.macro_p.machine : 0;
        const float harm = dsp::clampf(app.patch.macro_p.harmonics, 0.0f, 1.0f);
        const float timb = dsp::clampf(app.patch.macro_p.timbre,    0.0f, 1.0f);
        const float mrph = dsp::clampf(app.patch.macro_p.morph,     0.0f, 1.0f);
        const float live = app.sound.last_env_value();
        const float t_s  = (float)now_ms * 0.001f;

        /* Crisp Machine Header (e.g. "02 BRAIDS FLD") */
        char hdr_lbl[24];
        int m1 = mach + 1;
        hdr_lbl[0] = '0';
        hdr_lbl[1] = (char)('0' + m1);
        hdr_lbl[2] = ' ';
        const char* mnm = MacroEngine::machine_name(mach);
        int hi = 3;
        while (mnm[hi - 3] && hi < 22) { hdr_lbl[hi] = mnm[hi - 3]; hi++; }
        hdr_lbl[hi] = '\0';
        g.text_center(120, 44, hdr_lbl, col::ENC_BLUE, 1);

        const int cx = 120, cy = 152;

        if (mach == MACRO_BRAIDS_CSW) {
            /* 1. BRAIDS CSW: Twin Interlocking CS-80 Dual-Saw Phase-Morph Ribbons */
            const int ox = 18, ow = 204;
            g.hline(ox, cy, ow, col::GRID);
            const float cyc = 2.0f + harm * 2.0f;
            const float asym = 0.08f + mrph * 0.84f;
            for (int w = 0; w < 2; w++) {
                uint16_t wc = (w == 0) ? col::ENC_WHITE : col::ENC_BLUE;
                float shift = (w == 0) ? 0.0f : (0.12f + timb * 0.38f + t_s * 0.15f);
                int px = ox, py = cy;
                for (int i = 0; i <= 64; i++) {
                    float u = (float)i / 64.0f;
                    float p = u * cyc + shift;
                    p -= (float)((int)p);
                    float tri = (p < asym) ? (p / asym) : ((1.0f - p) / (1.0f - asym));
                    float v = (tri * 2.0f - 1.0f) * (1.0f - 0.35f * (float)w);
                    int sx = ox + (i * ow) / 64;
                    int sy = cy - (int)(v * (42.0f + live * 16.0f));
                    if (i > 0) {
                        if (w == 0 && retro) g.line_glow(px, py, sx, sy, wc, wc);
                        else                 g.line_thick(px, py, sx, sy, wc);
                    }
                    px = sx; py = sy;
                }
            }
            /* ORANGE (HARM) interval ticks + VIOLET (MRPH) symmetry cursor */
            int mx = ox + (int)(asym * (float)ow / cyc);
            g.vline(mx, cy - 58, 116, col::ENC_CORAL);
            g.fill_circle(mx, cy, 3, col::ENC_CORAL);
            g.fill_circle(ox + (int)(harm * (float)ow), cy + 56, 3, col::ENC_MINT);

        } else if (mach == MACRO_BRAIDS_FOLD) {
            /* 2. BRAIDS FLD: West-Coast Buchla Wavefolder Folding Between Violet Threshold Rails! */
            const int ox = 18, ow = 204;
            const int rail_h = 54 - (int)(timb * 20.0f);
            g.hline(ox, cy - rail_h, ow, col::ENC_CORAL);
            g.hline(ox, cy + rail_h, ow, col::ENC_CORAL);
            g.hline(ox, cy, ow, col::GRID);
            const float gain = 1.0f + timb * 4.5f + live * 0.8f;
            const float bias = (mrph - 0.5f) * 1.1f;
            int px = ox, py = cy;
            for (int i = 0; i <= 72; i++) {
                float u = (float)i / 72.0f;
                float s = sinf(u * dsp::TWO_PI * (1.0f + harm * 1.5f) + t_s * 0.8f) * gain + bias;
                /* Authentic triangle wavefolder reflection */
                while (s > 1.0f || s < -1.0f) {
                    if (s > 1.0f)  s = 2.0f - s;
                    if (s < -1.0f) s = -2.0f - s;
                }
                int sx = ox + (i * ow) / 72;
                int sy = cy - (int)(s * (float)rail_h);
                if (i > 0) {
                    if (retro) g.line_glow(px, py, sx, sy, col::ENC_WHITE, col::ENC_BLUE);
                    else       g.line_thick(px, py, sx, sy, col::ENC_WHITE);
                }
                px = sx; py = sy;
            }
            /* ORANGE (HARM) harmonic harmonic marker */
            int hx = ox + (int)(harm * (float)ow);
            g.fill_circle(hx, cy - rail_h, 3, col::ENC_MINT);

        } else if (mach == MACRO_FM_2OP) {
            /* 3. 2-OP FM: Orbital Carrier + Modulator Lissajous Phase-Modulation Diagram! */
            const float ratio = 1.0f + (float)((int)(harm * 5.0f + 0.5f));
            const float idx   = 0.4f + timb * 3.8f + live * 0.6f;
            g.circle(cx, cy, 56, col::GRID);
            g.circle(cx, cy, 24 + (int)(mrph * 22.0f), col::ENC_CORAL);
            int px = 0, py = 0;
            for (int i = 0; i <= 72; i++) {
                float a = ((float)i / 72.0f) * dsp::TWO_PI;
                float pm = a + idx * sinf(a * ratio + t_s * 1.2f);
                float r  = 40.0f + 22.0f * cosf(pm);
                int sx = cx + (int)(cosf(a) * r);
                int sy = cy + (int)(sinf(a) * r);
                if (i > 0) {
                    if (retro) g.line_glow(px, py, sx, sy, col::ENC_WHITE, col::ENC_BLUE);
                    else       g.line_thick(px, py, sx, sy, col::ENC_WHITE);
                }
                px = sx; py = sy;
            }
            /* Modulator satellite orb orbiting along ORANGE ratio circle */
            float oa = t_s * (1.2f + harm * 3.0f);
            g.fill_circle(cx + (int)(cosf(oa) * 56.0f), cy + (int)(sinf(oa) * 56.0f), 4, col::ENC_MINT);

        } else if (mach == MACRO_FM_4OP) {
            /* 4. 4-OP FM: Live 4-Operator Topology Block Graph matching FM4_RATIOS[6]! */
            int alg = (int)(harm * 5.99f);
            if (alg < 0) alg = 0;
            if (alg > 5) alg = 5;
            static const char* ALG_NAMES[6] = {"DX EP", "DX BRASS", "ORGAN", "BELL PAD", "FM CHIME", "FM BASS"};
            g.text_center(120, 62, ALG_NAMES[alg], col::ENC_MINT, 1);

            /* Two Parallel Stereo Mod->Carrier Pairs (Op1->Op2 Left + Op3->Op4 Right) */
            int nx[4] = { 74, 74, 166, 166 };
            int ny[4] = { 108, 194, 108, 194 };
            g.line_thick(nx[0], ny[0], nx[1], ny[1], col::ENC_WHITE);
            g.line_thick(nx[2], ny[2], nx[3], ny[3], col::ENC_WHITE);
            if (alg == 1 || alg == 5) {
                /* Cross-coupled visual link for bold Brass / Bass harmonic richness */
                g.line(nx[0], ny[0], nx[3], ny[3], col::GRID);
            }

            /* Self-feedback loops on Modulators 1 & 3 scaling with MRPH (VIOLET) */
            g.circle(nx[0] - 14, ny[0] - 12, 6 + (int)(mrph * 8.0f), col::ENC_CORAL);
            g.circle(nx[2] + 14, ny[2] - 12, 6 + (int)(mrph * 8.0f), col::ENC_CORAL);

            /* Operator boxes (1..4) with glowing modulation meter ring (TIMB) */
            for (int op = 0; op < 4; op++) {
                bool is_car = (op == 1 || op == 3);
                uint16_t oc = is_car ? col::ENC_BLUE : col::ENC_WHITE;
                int rad = 14 + (int)((is_car ? live : timb) * 5.0f);
                g.fill_rect(nx[op] - 12, ny[op] - 12, 24, 24, col::BG);
                g.stroke_rect(nx[op] - 12, ny[op] - 12, 24, 24, oc);
                if (timb > 0.1f) g.circle(nx[op], ny[op], rad, is_car ? col::GRID : col::ENC_WHITE);
                char ol[2] = {(char)('1' + op), '\0'};
                g.text_center(nx[op], ny[op] - 4, ol, col::TEXT, 1);
            }

        } else if (mach == MACRO_CHORD) {
            /* 5. CHORD: 12-Tone Pitch-Class Constellation Polygon matching CHORD_SEMI[11]! */
            static const int8_t CHORD_IV[11][4] = {
                {0, 12, 0, 12}, {0, 7, 12, 19}, {0, 5, 7, 12}, {0, 3, 7, 12},
                {0, 3, 7, 10},  {0, 3, 7, 14},  {0, 3, 10, 17},{0, 4, 7, 12},
                {0, 4, 7, 11},  {0, 4, 7, 14},  {0, 4, 9, 14}
            };
            int ci = (int)(harm * 10.99f);
            if (ci < 0) ci = 0;
            if (ci > 10) ci = 10;
            g.text_center(120, 62, MacroEngine::chord_name(harm), col::ENC_MINT, 1);

            const float cr = 54.0f + timb * 8.0f;
            g.circle(cx, cy + 6, (int)cr, col::GRID);
            for (int k = 0; k < 12; k++) {
                float a = -dsp::PI * 0.5f + ((float)k / 12.0f) * dsp::TWO_PI;
                g.fill_circle(cx + (int)(cosf(a) * cr), cy + 6 + (int)(sinf(a) * cr), 2, col::DIM);
            }
            int vx[4], vy[4];
            for (int v = 0; v < 4; v++) {
                int pc = CHORD_IV[ci][v] % 12;
                float a = -dsp::PI * 0.5f + ((float)pc / 12.0f) * dsp::TWO_PI;
                float r = cr * (0.78f + 0.22f * ((float)(v & 1) + mrph * 0.3f));
                if (r > cr) r = cr;
                vx[v] = cx + (int)(cosf(a) * r);
                vy[v] = cy + 6 + (int)(sinf(a) * r);
            }
            for (int v = 0; v < 4; v++) {
                int vn = (v + 1) & 3;
                if (retro) g.line_glow(vx[v], vy[v], vx[vn], vy[vn], col::ENC_WHITE, col::ENC_CORAL);
                else       g.line_thick(vx[v], vy[v], vx[vn], vy[vn], col::ENC_WHITE);
            }
            for (int v = 0; v < 4; v++) {
                g.fill_circle(vx[v], vy[v], 4, (v == 0) ? col::ENC_BLUE : col::ENC_MINT);
            }

        } else if (mach == MACRO_SUPER_DRONE) {
            /* 6. SUPER DRONE: 7-Oscillator Solar Orbital Swarm! */
            const int n_orbs = 7;
            for (int o = 0; o < n_orbs; o++) {
                float u = ((float)o / 6.0f) - 0.5f;
                float rx = 26.0f + fabsf(u) * (46.0f + timb * 42.0f);
                float ry = 18.0f + (1.0f - fabsf(u)) * (32.0f + mrph * 26.0f);
                float tilt = u * (0.35f + harm * 1.4f) + t_s * (0.25f + u * 0.4f);
                float ct = cosf(tilt), st = sinf(tilt);
                uint16_t oc = (o == 3) ? col::ENC_BLUE : ((o & 1) ? col::ENC_WHITE : col::ENC_CORAL);
                int px = 0, py = 0;
                for (int s = 0; s <= 28; s++) {
                    float a = ((float)s / 28.0f) * dsp::TWO_PI;
                    float ex = cosf(a) * rx;
                    float ey = sinf(a) * ry;
                    int sx = cx + (int)(ex * ct - ey * st);
                    int sy = cy + (int)(ex * st + ey * ct);
                    if (s > 0) g.line(px, py, sx, sy, oc);
                    px = sx; py = sy;
                }
            }
            g.fill_circle(cx, cy, 5 + (int)(live * 5.0f), col::ENC_MINT);

        } else if (mach == MACRO_GRAINS) {
            /* 7. GRAINS: Micro-Granular Cloud Floating Over Live SampleBuffer! */
            const int wx = 16, wy = 86, ww = 208, wh = 132, mid = wy + wh / 2;
            const SampleBuffer& sb = app.sound.sample_buf();
            g.hline(wx, mid, ww, col::GRID);
            for (int b = 0; b < 104; b++) {
                float pk = sb.peaks[(b * 120) / 104];
                int bh = (int)(pk * 50.0f);
                if (bh < 1) bh = 1;
                g.vline(wx + b * 2, mid - bh, bh * 2, col::DIM);
            }
            /* Play position cursor (PINK = TIMB) */
            int gx = wx + (int)(timb * (float)ww);
            g.vline(gx, wy + 4, wh - 8, col::ENC_WHITE);
            /* Floating Hann-window grain capsules spraying with MRPH (VIOLET) & sizing with HARM (ORANGE) */
            int g_rad = 8 + (int)(harm * 18.0f);
            for (int k = 0; k < 6; k++) {
                float ph = fmodf(t_s * (0.9f + (float)k * 0.23f) + (float)k * 0.17f, 1.0f);
                float sp = sinf((float)k * 2.7f + t_s * 1.4f) * (8.0f + mrph * 64.0f);
                int px = dsp::clampi(gx + (int)sp, wx + 8, wx + ww - 8);
                int py = mid + (int)((ph - 0.5f) * 86.0f);
                int r  = (int)((float)g_rad * sinf(ph * dsp::PI));
                if (r > 2) g.circle(px, py, r, (k & 1) ? col::ENC_CORAL : col::ENC_MINT);
            }

        } else {
            /* 8. MNMD PERC: Machinedrum FM + Metallic Strike Shockwave Radar! */
            const float pulse_r = 16.0f + live * 46.0f;
            for (int ring = 0; ring < 3; ring++) {
                int r = (int)(pulse_r * (0.45f + (float)ring * 0.35f) + timb * 14.0f);
                if (r > 66) r = 66;
                g.circle(cx, cy, r, (ring == 0) ? col::ENC_BLUE : ((ring == 1) ? col::ENC_WHITE : col::GRID));
            }
            /* Metallic FM overtone spikes scaling with MRPH (VIOLET) & HARM (ORANGE) */
            int n_sp = 6 + (int)(harm * 10.0f);
            for (int s = 0; s < n_sp; s++) {
                float a = ((float)s / (float)n_sp) * dsp::TWO_PI + t_s * (0.4f + mrph * 1.5f);
                float r0 = 14.0f;
                float r1 = 22.0f + mrph * 42.0f + ((s & 1) ? timb * 14.0f : 0.0f);
                int x0 = cx + (int)(cosf(a) * r0), y0 = cy + (int)(sinf(a) * r0);
                int x1 = cx + (int)(cosf(a) * r1), y1 = cy + (int)(sinf(a) * r1);
                g.line(x0, y0, x1, y1, (s & 1) ? col::ENC_CORAL : col::ENC_MINT);
            }
            g.fill_circle(cx, cy, 4 + (int)(live * 4.0f), col::TEXT);
        }

        b0[0] = '0'; b0[1] = (char)('0' + m1); b0[2] = '\0';
        if (mach == MACRO_CHORD) {
            const char* cn = MacroEngine::chord_name(harm);
            int ci = 0; while (cn[ci] && ci < 7) { b1[ci] = cn[ci]; ci++; } b1[ci] = '\0';
        } else {
            Canvas::fmt_pct(harm, b1, sizeof(b1));
        }
        Canvas::fmt_pct(timb, b2, sizeof(b2));
        Canvas::fmt_pct(mrph, b3, sizeof(b3));
        g.draw_knob_min(0, "MCHN", b0, col::ENC_BLUE);
        g.draw_knob_min(1, (mach == MACRO_CHORD) ? "CHRD" : "HARM", b1, col::ENC_MINT);
        g.draw_knob_min(2, "TIMB", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "MRPH", b3, col::ENC_CORAL);

    } else if (app.patch.engine == ENGINE_CHORD) {
        /* Dedicated Polyphonic Chord Machine (Nopia / Orchid Inspired)!
         * Strict Color Map: CYAN(A)=KEY/QUAL, ORANGE(B)=EXT (FN:SCAL), PINK(C)=VOIC, VIOLET(D)=STRM */
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const ChordParams& cp = app.patch.chord_p;
        const ChordTelemetry& tm = ChordEngine::telemetry();
        const int cmode = (cp.mode < CHORD_MODE_COUNT) ? (int)cp.mode : 0;
        const int cstrm = (cp.strum_style < CSTRUM_COUNT) ? (int)cp.strum_style : 0;
        const int cvoic = (cp.voicing < CVOIC_COUNT) ? (int)cp.voicing : 0;
        const int csnd  = (cp.sound_model < CSND_COUNT) ? (int)cp.sound_model : 0;
        const float live = app.sound.last_env_value();

        /* Top Mode / Hold / Strum Interactive Strip (y=44) */
        const uint16_t mode_col = (cmode == CHORD_MODE_DIATONIC) ? col::ENC_BLUE
                                : ((cmode == CHORD_MODE_FREE) ? col::ENC_MINT : col::ENC_WHITE);
        char m_tag[10] = {'X', ':', '\0'};
        const char* mn = ChordEngine::mode_name(cmode);
        for (int i = 0; mn[i] && i < 6; i++) { m_tag[2 + i] = mn[i]; m_tag[3 + i] = '\0'; }
        g.text(10, 44, m_tag, mode_col, 1);

        if (app.chord_hold) {
            g.fill_rect(95, 42, 50, 12, col::AMBER);
            g.text_center(120, 44, "HOLD", col::BLACK, 1);
        } else {
            g.text_center(120, 44, "OK:HOLD", col::DIM, 1);
        }

        char y_tag[10] = {'Y', ':', '\0'};
        const char* sn = ChordEngine::strum_name(cstrm);
        for (int i = 0; sn[i] && i < 6; i++) { y_tag[2 + i] = sn[i]; y_tag[3 + i] = '\0'; }
        g.text_right(230, 44, y_tag, col::ENC_CORAL, 1);

        /* Hero 2x Chord Symbol Readout (live played chord or current key/scale/quality preview!) */
        char hero[16];
        bool has_live_chord = (tm.tone_count > 0u && tm.chord_name[0] && tm.chord_name[0] != '-');
        if (has_live_chord) {
            int i = 0; while (tm.chord_name[i] && i < 14) { hero[i] = tm.chord_name[i]; i++; } hero[i] = '\0';
        } else if (cmode == CHORD_MODE_DIATONIC) {
            const char* kn = ChordEngine::key_name((int)cp.root_key);
            const char* sc = ChordEngine::scale_name((int)cp.scale);
            int i = 0;
            for (int j = 0; kn[j] && i < 5; j++) hero[i++] = kn[j];
            hero[i++] = ' ';
            for (int j = 0; sc[j] && i < 14; j++) hero[i++] = sc[j];
            hero[i] = '\0';
        } else {
            const char* qn = ChordEngine::quality_name((int)cp.root_key);
            int i = 0; while (qn[i] && i < 14) { hero[i] = qn[i]; i++; } hero[i] = '\0';
        }
        g.text_center(120, 66, hero, has_live_chord ? col::TEXT : col::MUTED, 2);

        /* Concise Sub-Caption: Scale + Sound Model (or Split Left/Right guide in SPLT mode!) */
        char sub[28];
        if (cmode == CHORD_MODE_SPLIT) {
            const char* sq = tm.split_custom_active ? ChordEngine::quality_name((int)tm.split_qual_override)
                                                    : ChordEngine::quality_name((int)cp.root_key);
            const char* se = tm.split_custom_active ? ChordEngine::extension_name((int)tm.split_ext_override)
                                                    : ChordEngine::extension_name((int)cp.extension);
            int i = 0;
            const char* pfx = "L:";
            while (*pfx) sub[i++] = *pfx++;
            for (int j = 0; sq[j] && i < 12; j++) sub[i++] = sq[j];
            sub[i++] = '+';
            for (int j = 0; se[j] && i < 20; j++) sub[i++] = se[j];
            const char* sfx = " R:KEY";
            while (*sfx && i < 27) sub[i++] = *sfx++;
            sub[i] = '\0';
        } else {
            int i = 0;
            if (cmode == CHORD_MODE_DIATONIC) {
                const char* kn = ChordEngine::key_name((int)cp.root_key);
                const char* sc = ChordEngine::scale_name((int)cp.scale);
                for (int j = 0; kn[j] && i < 4; j++) sub[i++] = kn[j];
                sub[i++] = ' ';
                for (int j = 0; sc[j] && i < 10; j++) sub[i++] = sc[j];
                sub[i++] = ' '; sub[i++] = '/'; sub[i++] = ' ';
            }
            const char* smn = ChordEngine::sound_name(csnd);
            for (int j = 0; smn[j] && i < 27; j++) sub[i++] = smn[j];
            sub[i] = '\0';
        }
        g.text_center(120, 102, sub, col::MUTED, 1);

        /* Luminous Curved Strum Harmonic Arc (y=120..174) */
        const int arc_x0 = 24, arc_w = 192, arc_y_base = 166;
        const float arc_h = 34.0f + cp.strum_amt * 10.0f;
        {
            int px = arc_x0, py = arc_y_base;
            for (int s = 1; s <= 24; s++) {
                float u = (float)s / 24.0f;
                int sx = arc_x0 + (int)(u * (float)arc_w);
                int sy = arc_y_base - (int)(sinf(u * dsp::PI) * arc_h);
                g.line(px, py, sx, sy, col::GRID);
                px = sx; py = sy;
            }
        }

        const int nt = (tm.tone_count > 0u && tm.tone_count <= (uint8_t)CHORD_MAX_TONES)
                     ? (int)tm.tone_count : 4;
        int nx[CHORD_MAX_TONES], ny[CHORD_MAX_TONES];
        for (int i = 0; i < nt; i++) {
            float u = (nt > 1) ? ((float)i / (float)(nt - 1)) : 0.5f;
            nx[i] = arc_x0 + (int)(u * (float)arc_w);
            ny[i] = arc_y_base - (int)(sinf(u * dsp::PI) * arc_h);
        }
        if (has_live_chord) {
            for (int i = 1; i < nt; i++) {
                uint16_t lc = (i <= (int)tm.core_count) ? col::ENC_MINT : col::ENC_WHITE;
                if (retro) g.line_glow(nx[i - 1], ny[i - 1], nx[i], ny[i], lc, col::ENC_CORAL);
                else       g.line_thick(nx[i - 1], ny[i - 1], nx[i], ny[i], lc);
            }
        }
        for (int i = 0; i < nt; i++) {
            uint16_t nc = (i == 0) ? col::ENC_BLUE
                        : ((i <= (int)tm.core_count) ? col::ENC_MINT : col::ENC_WHITE);
            if (!has_live_chord) nc = col::DIM;
            int rad = (i == 0) ? 4 : 3;
            g.fill_circle(nx[i], ny[i], rad, nc);
            if (has_live_chord && live > 0.04f && i == (int)tm.active_strum_idx) {
                g.circle(nx[i], ny[i], rad + 4, col::TEXT);
            }
        }
        /* Subtle Strum Direction Chevron under center of arc (y=160) */
        {
            const int ay = 162;
            uint16_t ac = (cstrm == CSTRUM_BLOCK) ? col::DIM : col::ENC_CORAL;
            if (cstrm == CSTRUM_UP) {
                g.hline(108, ay, 24, ac);
                g.line(108, ay, 113, ay - 3, ac);
                g.line(108, ay, 113, ay + 3, ac);
            } else if (cstrm == CSTRUM_ALT) {
                g.hline(106, ay, 28, ac);
                g.line(106, ay, 111, ay - 3, ac); g.line(106, ay, 111, ay + 3, ac);
                g.line(134, ay, 129, ay - 3, ac); g.line(134, ay, 129, ay + 3, ac);
            } else if (cstrm == CSTRUM_HARP) {
                g.line(106, ay + 3, 120, ay - 4, ac);
                g.line(120, ay - 4, 134, ay + 3, ac);
                g.line(112, ay + 3, 120, ay - 1, ac);
                g.line(120, ay - 1, 128, ay + 3, ac);
            } else if (cstrm == CSTRUM_BLOCK) {
                g.vline(114, ay - 3, 7, ac);
                g.vline(120, ay - 3, 7, ac);
                g.vline(126, ay - 3, 7, ac);
            } else {
                g.hline(108, ay, 24, ac);
                g.line(132, ay, 127, ay - 3, ac);
                g.line(132, ay, 127, ay + 3, ac);
            }
        }

        /* 3-Octave Color-Coded Mini Piano Keyboard (C3=48 .. C6=84: 22 white keys x 10 px = 220 px!) */
        const int kx0 = 10, ky0 = 182, kw = 10, kh = 50, bkh = 30;
        /* Classify each MIDI note in [48..84] -> 0=off, 1=bass(Cyan), 2=core(Orange), 3=ext/harp(Pink) */
        uint8_t key_role[37];
        for (int k = 0; k < 37; k++) key_role[k] = 0u;
        if (has_live_chord) {
            for (int i = 0; i < (int)tm.tone_count && i < CHORD_MAX_TONES; i++) {
                int m = (int)tm.midi_notes[i];
                while (m < 48) m += 12;
                while (m > 84) m -= 12;
                int k = m - 48;
                uint8_t role = (i == 0) ? 1u : ((i <= (int)tm.core_count) ? 2u : 3u);
                if (role > key_role[k]) key_role[k] = role;
            }
        }

        static const int8_t WHITE_SEMI[7] = {0, 2, 4, 5, 7, 9, 11};
        static const int8_t BLACK_SEMI[5] = {1, 3, 6, 8, 10};
        static const int8_t BLACK_SLOT[5] = {0, 1, 3, 4, 5};

        /* In SPLT mode, highlight left-hand C3..B3 modifier octave with a crisp Hot Pink rail! */
        if (cmode == CHORD_MODE_SPLIT) {
            g.fill_rect(kx0, ky0 - 4, 7 * kw, 2, col::ENC_WHITE);
        }

        /* Draw 22 white keys */
        for (int w = 0; w < 22; w++) {
            int oct = w / 7;
            int idx = w % 7;
            int k = oct * 12 + WHITE_SEMI[idx];
            int x = kx0 + w * kw;
            uint8_t r = (k <= 36) ? key_role[k] : 0u;
            uint16_t fill = (r == 1u) ? col::ENC_BLUE
                          : ((r == 2u) ? col::ENC_MINT : ((r == 3u) ? col::ENC_WHITE : col::BG));
            g.fill_rect(x + 1, ky0 + 1, kw - 1, kh - 2, fill);
            g.stroke_rect(x, ky0, kw + 1, kh, (r > 0u) ? col::TEXT : col::GRID);
        }
        /* Draw 15 black keys on top */
        for (int oct = 0; oct < 3; oct++) {
            for (int b = 0; b < 5; b++) {
                int k = oct * 12 + BLACK_SEMI[b];
                int wslot = oct * 7 + BLACK_SLOT[b];
                int x = kx0 + (wslot + 1) * kw - 3;
                uint8_t r = (k <= 36) ? key_role[k] : 0u;
                uint16_t fill = (r == 1u) ? col::ENC_BLUE
                              : ((r == 2u) ? col::ENC_MINT : ((r == 3u) ? col::ENC_WHITE : col::SURFACE2));
                g.fill_rect(x, ky0, 6, bkh, fill);
                g.stroke_rect(x, ky0, 6, bkh, (r > 0u) ? col::TEXT : col::DIM);
            }
        }

        /* Bottom 4 Minimalist Knobs */
        const char* k0_val = (cmode == CHORD_MODE_DIATONIC)
                           ? ChordEngine::key_name((int)cp.root_key)
                           : ChordEngine::quality_name((int)cp.root_key);
        const char* k1_lbl = (app.fn_held && cmode == CHORD_MODE_DIATONIC) ? "SCAL" : "EXT";
        const char* k1_val = (app.fn_held && cmode == CHORD_MODE_DIATONIC)
                           ? ChordEngine::scale_name((int)cp.scale)
                           : ChordEngine::extension_name((int)cp.extension);
        const char* k2_val = ChordEngine::voicing_name(cvoic);
        if (cstrm == CSTRUM_BLOCK) {
            b3[0] = 'B'; b3[1] = 'L'; b3[2] = 'K'; b3[3] = '\0';
        } else {
            Canvas::fmt_pct(cp.strum_amt, b3, sizeof(b3));
        }
        g.draw_knob_min(0, (cmode == CHORD_MODE_DIATONIC) ? "KEY" : "QUAL", k0_val, col::ENC_BLUE);
        g.draw_knob_min(1, k1_lbl, k1_val, col::ENC_MINT);
        g.draw_knob_min(2, "VOIC", k2_val, col::ENC_WHITE);
        g.draw_knob_min(3, "STRM", b3,     col::ENC_CORAL);

    } else {
        /* Melodic Sampler or Drum Slicer — strict color map:
         * SMP: BLUE=STRT, MINT=END, WHITE=TUNE, CORAL=LOOP
         * DRM: BLUE=STRT, MINT=END, WHITE=PTCH, CORAL=GAIN */
        bool is_drum = (app.patch.engine == ENGINE_DRUM_SLICER);
        const int wx = 12, wy = 78, ww = 216, wh = 160, mid = wy + wh / 2;

        /* Live Input Source & Level Meter strip at y=54 (X toggles EXT [USB/MIC/AUX] <-> TAPE resample!) */
        const SampleBuffer& sb = app.sound.sample_buf();
        float in_lvl = dsp::clampf((app.peak_in_l > app.peak_in_r ? app.peak_in_l : app.peak_in_r) * 1.35f, 0.0f, 1.0f);
        bool tape_src = (app.sample_src == 1);
        bool usb_in   = (!tape_src && app.usb_audio_rx_active);
        bool mic_mode = (app.settings.aux_in_gain > 0.45f);
        const char* src_lbl = tape_src ? "X:TAPE" : (usb_in ? "X:USB" : (mic_mode ? "X:MIC" : "X:AUX"));
        uint16_t src_col = sb.is_recording ? col::REC_RED : (tape_src ? col::AMBER : col::ENC_BLUE);
        g.text(12, 54, src_lbl, src_col, 1);
        const int mx = 64, mw = 84, my = 57;
        g.hline(mx, my, mw, col::GRID);
        int mf = (int)(in_lvl * (float)mw);
        if (mf > 0) {
            uint16_t mcol = (in_lvl > 0.90f) ? col::REC_RED : (tape_src ? col::AMBER : ((in_lvl > 0.68f) ? col::AMBER : col::ENC_BLUE));
            g.fill_rect(mx, my - 1, mf, 3, mcol);
        }
        if (sb.is_recording) {
            g.text_right(228, 54, "REC", col::REC_RED, 1);
        } else if (is_drum) {
            char kb[10] = {'K', 'E', 'Y', ' ', '\0'};
            Canvas::fmt_int(app.patch.sampler_p.selected_slice + 1, kb + 4, 6);
            g.text_right(228, 54, kb, col::TEXT, 1);
        } else {
            g.text_right(228, 54, "OK:REC", col::DIM, 1);
        }

        float st01 = is_drum ? app.patch.sampler_p.slice_start[app.patch.sampler_p.selected_slice] : app.patch.sampler_p.start01;
        float en01 = is_drum ? app.patch.sampler_p.slice_end[app.patch.sampler_p.selected_slice]   : app.patch.sampler_p.end01;
        int sx = wx + (int)(st01 * (float)ww);
        int ex = wx + (int)(en01 * (float)ww);

        g.hline(wx, mid, ww, col::GRID);

        float gain_scale = is_drum ? dsp::clampf(app.patch.sampler_p.slice_gain[app.patch.sampler_p.selected_slice], 0.1f, 1.5f) : 1.0f;
        for (int b = 0; b < 108; b++) {
            int bx = wx + b * 2;
            float pk = sb.peaks[(b * 120) / 108];
            bool inside = (bx >= sx && bx <= ex);
            int bh = (int)(pk * 62.0f * (inside ? gain_scale : 1.0f));
            if (bh > 74) bh = 74;
            if (bh < 1) bh = 1;
            uint16_t wc = inside ? col::ENC_WHITE : col::DIM;
            g.vline(bx, mid - bh, bh * 2, wc);
        }

        /* BLUE (A = STRT) & MINT (B = END) boundary markers */
        g.vline(sx, wy + 8, wh - 16, col::ENC_BLUE);
        g.fill_rect(sx, wy + 8, 5, 5, col::ENC_BLUE);
        g.vline(ex, wy + 8, wh - 16, col::ENC_MINT);
        g.fill_rect(ex - 4, wy + wh - 13, 5, 5, col::ENC_MINT);

        if (is_drum) {
            for (int k = 0; k < 16; k++) {
                int kx = wx + (int)(app.patch.sampler_p.slice_start[k] * (float)ww);
                g.vline(kx, wy + wh - 6, 6, col::DIM);
            }
            uint8_t s = app.patch.sampler_p.selected_slice;
            /* CORAL (D = GAIN): Gain ceiling/floor brackets over active slice */
            int gh = (int)(gain_scale * 48.0f);
            if (ex > sx + 4) {
                g.hline(sx + 2, mid - gh, ex - sx - 4, col::ENC_CORAL);
                g.hline(sx + 2, mid + gh, ex - sx - 4, col::ENC_CORAL);
            }
            /* WHITE (C = PTCH): Pitch indicator dot vertically offset inside slice */
            int py = mid - (int)(app.patch.sampler_p.slice_pitch[s] * 2.2f);
            g.fill_circle((sx + ex) / 2, dsp::clampi(py, wy + 12, wy + wh - 12), 3, col::ENC_WHITE);

            Canvas::fmt_pct(app.patch.sampler_p.slice_start[s], b0, sizeof(b0));
            Canvas::fmt_pct(app.patch.sampler_p.slice_end[s],   b1, sizeof(b1));
            Canvas::fmt_signed((int32_t)app.patch.sampler_p.slice_pitch[s], b2, sizeof(b2));
            Canvas::fmt_pct(app.patch.sampler_p.slice_gain[s] / 1.5f, b3, sizeof(b3));
            g.draw_knob_min(0, "STRT", b0, col::ENC_BLUE);
            g.draw_knob_min(1, "END",  b1, col::ENC_MINT);
            g.draw_knob_min(2, "PTCH", b2, col::ENC_WHITE);
            g.draw_knob_min(3, "GAIN", b3, col::ENC_CORAL);
        } else {
            /* WHITE (C = TUNE): Vertical pitch fork marker inside sample region */
            int ty = mid - (int)(app.patch.sampler_p.tune_semi * 2.2f);
            g.hline(sx + 3, dsp::clampi(ty, wy + 14, wy + wh - 14), (ex > sx + 6) ? (ex - sx - 6) : 2, col::ENC_WHITE);

            /* CORAL (D = LOOP): Playful return loop arrow bridging END back to STRT when LOOP ON! */
            if (app.patch.sampler_p.loop && ex > sx + 8) {
                int ly = wy + 4;
                g.hline(sx + 2, ly, ex - sx - 4, col::ENC_CORAL);
                g.vline(sx + 2, ly, 8, col::ENC_CORAL);
                g.vline(ex - 2, ly, 8, col::ENC_CORAL);
                g.line(sx + 2, ly, sx + 7, ly - 3, col::ENC_CORAL);
                g.line(sx + 2, ly, sx + 7, ly + 3, col::ENC_CORAL);
            }
            Canvas::fmt_pct(app.patch.sampler_p.start01, b0, sizeof(b0));
            Canvas::fmt_pct(app.patch.sampler_p.end01,   b1, sizeof(b1));
            Canvas::fmt_signed((int32_t)app.patch.sampler_p.tune_semi, b2, sizeof(b2));
            g.draw_knob_min(0, "STRT", b0, col::ENC_BLUE);
            g.draw_knob_min(1, "END",  b1, col::ENC_MINT);
            g.draw_knob_min(2, "TUNE", b2, col::ENC_WHITE);
            g.draw_knob_min(3, "LOOP", app.patch.sampler_p.loop ? "ON" : "OFF", col::ENC_CORAL);
        }
    }
}

/* ==================== VIEW 2: LAYER / SLICE / STRING PARAMS ==================== */
static void draw_view_layers(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    if (app.patch.engine == ENGINE_DRUM_SLICER) {
        /* Dedicated Zoomed Single-Slice Editor for Drum Slicer */
        draw_minimal_header(g, app, "SLICE", now_ms);
        uint8_t s = app.patch.sampler_p.selected_slice;
        char sk[12] = {'K', 'E', 'Y', ' ', '\0'};
        Canvas::fmt_int(s + 1, sk + 4, 8);
        g.text_center(120, 26, sk, col::ENC_CORAL, 1);

        const int wx = 14, wy = 66, ww = 212, wh = 172, mid = wy + wh / 2;
        g.hline(wx, mid, ww, col::GRID);
        float s0 = app.patch.sampler_p.slice_start[s];
        float s1 = app.patch.sampler_p.slice_end[s];
        float sg = dsp::clampf(app.patch.sampler_p.slice_gain[s], 0.1f, 1.5f);
        if (s1 <= s0 + 0.01f) s1 = s0 + 0.05f;
        const SampleBuffer& sb = app.sound.sample_buf();
        for (int i = 0; i < 106; i++) {
            float pos01 = s0 + ((float)i / 106.0f) * (s1 - s0);
            int bi = dsp::clampi((int)(pos01 * 120.0f), 0, 119);
            int bh = (int)(sb.peaks[bi] * 60.0f * sg);
            if (bh > 78) bh = 78;
            if (bh < 1) bh = 1;
            g.vline(wx + i * 2, mid - bh, bh * 2, col::ENC_WHITE);
        }
        /* BLUE (STRT), MINT (END), CORAL (GAIN ceiling), WHITE (PTCH center line) */
        int gh = (int)(sg * 50.0f);
        g.hline(wx + 2, mid - gh, ww - 4, col::ENC_CORAL);
        g.hline(wx + 2, mid + gh, ww - 4, col::ENC_CORAL);
        int py = dsp::clampi(mid - (int)(app.patch.sampler_p.slice_pitch[s] * 2.4f), wy + 12, wy + wh - 12);
        g.fill_circle(wx + ww / 2, py, 3, col::ENC_WHITE);
        g.vline(wx, wy + 12, wh - 24, col::ENC_BLUE);
        g.vline(wx + ww - 1, wy + 12, wh - 24, col::ENC_MINT);

        char b0[10], b1[10], b2[10], b3[10];
        Canvas::fmt_pct(s0, b0, sizeof(b0));
        Canvas::fmt_pct(s1, b1, sizeof(b1));
        Canvas::fmt_signed((int32_t)app.patch.sampler_p.slice_pitch[s], b2, sizeof(b2));
        Canvas::fmt_pct(app.patch.sampler_p.slice_gain[s] / 1.5f, b3, sizeof(b3));
        g.draw_knob_min(0, "STRT", b0, col::ENC_BLUE);
        g.draw_knob_min(1, "END",  b1, col::ENC_MINT);
        g.draw_knob_min(2, "PTCH", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "GAIN", b3, col::ENC_CORAL);
        return;
    }
    if (app.patch.engine == ENGINE_SAMPLER) {
        /* Dedicated Sample Playback Mode View — Strict Color Map:
         * BLUE=STRT, MINT=END, WHITE=DIR (FWD/REV), CORAL=WARP (Constant-Speed ON vs Classic TAPE Repitch OFF) */
        draw_minimal_header(g, app, "SMP MODE", now_ms);
        const int cx = 120, cy = 136;
        /* CORAL (D = WARP): Outer ring + equal-length time-stretch bars when WARP ON (or classic speed arc when OFF)! */
        bool warp_on = app.patch.sampler_p.warp;
        uint16_t wcol = warp_on ? col::ENC_CORAL : col::DIM;
        g.circle(cx, cy, 48, wcol);
        if (warp_on) {
            g.circle(cx, cy, 47, wcol);
            /* Three equal-length vertical time-grid ticks around ring signifying constant speed! */
            g.vline(cx - 26, cy - 34, 8, col::ENC_CORAL);
            g.vline(cx,      cy - 38, 8, col::ENC_CORAL);
            g.vline(cx + 26, cy - 34, 8, col::ENC_CORAL);
            g.vline(cx - 26, cy + 26, 8, col::ENC_CORAL);
            g.vline(cx,      cy + 30, 8, col::ENC_CORAL);
            g.vline(cx + 26, cy + 26, 8, col::ENC_CORAL);
        }
        /* WHITE (C = DIR): Bold FWD / REV directional arrow */
        if (app.patch.sampler_p.reverse) {
            g.line_thick(cx + 20, cy, cx - 20, cy, col::ENC_WHITE);
            g.line_thick(cx - 20, cy, cx - 7, cy - 12, col::ENC_WHITE);
            g.line_thick(cx - 20, cy, cx - 7, cy + 12, col::ENC_WHITE);
        } else {
            g.line_thick(cx - 20, cy, cx + 20, cy, col::ENC_WHITE);
            g.line_thick(cx + 20, cy, cx + 7, cy - 12, col::ENC_WHITE);
            g.line_thick(cx + 20, cy, cx + 7, cy + 12, col::ENC_WHITE);
        }
        /* Mini sample window bar showing BLUE (STRT) & MINT (END) */
        const int bx = 24, bw = 192, by = 216;
        g.hline(bx, by, bw, col::GRID);
        int sx = bx + (int)(app.patch.sampler_p.start01 * (float)bw);
        int ex = bx + (int)(app.patch.sampler_p.end01   * (float)bw);
        if (ex > sx) g.fill_rect(sx, by - 1, ex - sx, 3, col::DIM);
        g.vline(sx, by - 10, 21, col::ENC_BLUE);
        g.fill_circle(sx, by - 10, 3, col::ENC_BLUE);
        g.vline(ex, by - 10, 21, col::ENC_MINT);
        g.fill_circle(ex, by + 10, 3, col::ENC_MINT);
        char b0[10], b1[10];
        Canvas::fmt_pct(app.patch.sampler_p.start01, b0, sizeof(b0));
        Canvas::fmt_pct(app.patch.sampler_p.end01,   b1, sizeof(b1));
        g.draw_knob_min(0, "STRT", b0, col::ENC_BLUE);
        g.draw_knob_min(1, "END",  b1, col::ENC_MINT);
        g.draw_knob_min(2, "DIR",  app.patch.sampler_p.reverse ? "REV" : "FWD", col::ENC_WHITE);
        g.draw_knob_min(3, app.fn_held ? "LOOP" : "WARP",
                        app.fn_held ? (app.patch.sampler_p.loop ? "ON" : "OFF") : (warp_on ? "ON" : "TAPE"),
                        col::ENC_CORAL);
        return;
    }
    if (app.patch.engine == ENGINE_STRING) {
        /* Playful 3D Acoustic Cello/Guitar Soundbox cross-section
         * Strict Color Map: BLUE=BOW, MINT=DAMP, WHITE=BODY, CORAL=TONE */
        draw_minimal_header(g, app, "STR BODY", now_ms);
        const int cx = 120, cy = 154;
        const float bow_amt  = app.patch.string_p.mode_bow;
        const float damp_amt = app.patch.string_p.damping;
        const float body_amt = app.patch.string_p.body;
        const float tone_amt = app.patch.string_p.brightness;

        /* WHITE (C = BODY): Stylized figure-8 acoustic guitar/cello body scaling with BODY */
        int r_bot = 26 + (int)(body_amt * 28.0f);
        int r_top = 20 + (int)(body_amt * 20.0f);
        g.circle(cx, cy + 20, r_bot, col::ENC_WHITE);
        g.circle(cx, cy - 22, r_top, col::ENC_WHITE);
        g.circle(cx, cy - 4,  10 + (int)(body_amt * 10.0f), col::DIM); /* sound hole */

        /* CORAL (D = TONE): Radiant harmonic rays inside the sound hole scaling with TONE */
        int ray_len = 4 + (int)(tone_amt * 22.0f);
        for (int k = 0; k < 8; k++) {
            float a = (float)k * (dsp::TWO_PI / 8.0f);
            int x1 = cx + (int)(cosf(a) * 6.0f);
            int y1 = (cy - 4) + (int)(sinf(a) * 6.0f);
            int x2 = cx + (int)(cosf(a) * (float)(6 + ray_len));
            int y2 = (cy - 4) + (int)(sinf(a) * (float)(6 + ray_len));
            g.line(x1, y1, x2, y2, col::ENC_CORAL);
        }

        /* Neck & central string */
        g.vline(cx, 54, 176, col::MUTED);

        /* MINT (B = DAMP): Bridge mute block widening with DAMP */
        int dw = 10 + (int)(damp_amt * 44.0f);
        g.fill_rect(cx - dw / 2, cy + 28, dw, 7, col::ENC_MINT);

        /* BLUE (A = BOW): Bow resting across strings, thickness scales with BOW */
        int bw = 1 + (int)(bow_amt * 4.0f + 0.25f);
        g.fill_rect(cx - 58, cy - 28, 116, bw, (bow_amt > 0.02f) ? col::ENC_BLUE : col::DIM);

        char b0[10], b1[10], b2[10], b3[10];
        Canvas::fmt_pct(bow_amt,  b0, sizeof(b0));
        Canvas::fmt_pct(damp_amt, b1, sizeof(b1));
        Canvas::fmt_pct(body_amt, b2, sizeof(b2));
        Canvas::fmt_pct(tone_amt, b3, sizeof(b3));
        g.draw_knob_min(0, "BOW",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, "DAMP", b1, col::ENC_MINT);
        g.draw_knob_min(2, "BODY", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "TONE", b3, col::ENC_CORAL);
        return;
    }
    if (app.patch.engine == ENGINE_WAVETABLE) {
        /* Dedicated Dual-Table Morph & Phase-Warp Scope for Stock Wavetables!
         * Strict Color Map: CYAN(A)=TBL B, ORANGE(B)=POS B, PINK(C)=MIX (A<->B), VIOLET(D)=WARP (FN+D=OCT) */
        draw_minimal_header(g, app, "WT MORPH", now_ms);
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const int wt_n   = WavetableBank::num_tables();
        const int ta_raw = app.patch.wt_p.get_table_a();
        const int tb_raw = app.patch.wt_p.get_table_b();
        const int tbl_a  = (ta_raw >= 0 && ta_raw < wt_n) ? ta_raw : 0;
        const int tbl_b  = (tb_raw >= 0 && tb_raw < wt_n) ? tb_raw : 0;
        const float pos_a = dsp::clampf(app.patch.wt_p.pos_a, 0.0f, 1.0f);
        const float pos_b = dsp::clampf(app.patch.wt_p.pos_b, 0.0f, 1.0f);
        const float mix   = dsp::clampf(app.patch.wt_p.blend, 0.0f, 1.0f);
        const float warp  = dsp::clampf(app.patch.wt_p.warp,  0.0f, 1.0f);
        const float wk    = 0.5f - warp * 0.42f;
        const float inv_wk   = 0.5f / wk;
        const float inv_1mwk = 0.5f / (1.0f - wk);

        /* Top A / B Wavetable Labels */
        g.text(12, 30, WavetableBank::table_name(tbl_a), (mix < 0.85f) ? col::ENC_BLUE : col::DIM, 1);
        g.text_right(228, 30, WavetableBank::table_name(tbl_b), (mix > 0.05f) ? col::ENC_MINT : col::DIM, 1);

        const int ox = 16, ow = 208;
        const int ya = 74, ym = 148, yb = 220;

        /* Top reference wave: Table A (CYAN) */
        g.hline(ox, ya, ow, col::GRID);
        {
            uint16_t ca = (mix < 0.80f) ? col::ENC_BLUE : col::DIM;
            int px = ox, py = ya;
            for (int i = 0; i <= 52; i++) {
                float u = (float)i / 52.0f;
                float w = WavetableBank::sample_bilinear(tbl_a, pos_a, u);
                int sx = ox + (i * ow) / 52;
                int sy = ya - (int)(w * 20.0f);
                if (i > 0) g.line(px, py, sx, sy, ca);
                px = sx; py = sy;
            }
        }

        /* Bottom reference wave: Table B (ORANGE) */
        g.hline(ox, yb, ow, col::GRID);
        {
            uint16_t cb = (mix > 0.05f) ? col::ENC_MINT : col::DIM;
            int px = ox, py = yb;
            for (int i = 0; i <= 52; i++) {
                float u = (float)i / 52.0f;
                float w = WavetableBank::sample_bilinear(tbl_b, pos_b, u);
                int sx = ox + (i * ow) / 52;
                int sy = yb - (int)(w * 20.0f);
                if (i > 0) g.line(px, py, sx, sy, cb);
                px = sx; py = sy;
            }
        }

        /* Center Hero Morphed + Phase-Warped Output Wave (PINK = C:MIX, VIOLET = D:WARP cursor) */
        g.hline(ox, ym, ow, col::GRID);
        /* VIOLET (D = WARP): Vertical phase-bend inflection marker gliding left as WARP rises */
        int wx = ox + (int)(wk * (float)ow);
        g.vline(wx, ym - 40, 81, (warp > 0.02f) ? col::ENC_CORAL : col::GRID);
        g.fill_circle(wx, ym, 3, (warp > 0.02f) ? col::ENC_CORAL : col::DIM);

        /* Left-side vertical MIX bridge bar linking Table A (top) <-> Table B (bottom) */
        int mix_y = ya + (int)(mix * (float)(yb - ya));
        g.vline(8, ya, yb - ya, col::GRID);
        g.fill_circle(8, mix_y, 3, col::ENC_WHITE);

        {
            int px = ox, py = ym;
            for (int i = 0; i <= 68; i++) {
                float u = (float)i / 68.0f;
                float ph = (warp > 0.005f)
                         ? ((u < wk) ? (u * inv_wk) : (0.5f + (u - wk) * inv_1mwk))
                         : u;
                float wa = WavetableBank::sample_bilinear(tbl_a, pos_a, ph);
                float wb = WavetableBank::sample_bilinear(tbl_b, pos_b, ph);
                float wm = wa * (1.0f - mix) + wb * mix;
                int sx = ox + (i * ow) / 68;
                int sy = ym - (int)(wm * 36.0f);
                if (i > 0) {
                    if (retro) g.line_glow(px, py, sx, sy, col::ENC_WHITE, col::ENC_WHITE);
                    else       g.line_thick(px, py, sx, sy, col::ENC_WHITE);
                }
                px = sx; py = sy;
            }
        }

        char b0[10], b1[10], b2[10], b3[10];
        int nb = tbl_b + 1;
        if (nb >= 100) {
            b0[0] = (char)('0' + ((nb / 100) % 10));
            b0[1] = (char)('0' + ((nb / 10) % 10));
            b0[2] = (char)('0' + (nb % 10));
            b0[3] = '\0';
        } else {
            b0[0] = (char)('0' + (nb / 10)); b0[1] = (char)('0' + (nb % 10)); b0[2] = '\0';
        }
        Canvas::fmt_pct(pos_b, b1, sizeof(b1));
        Canvas::fmt_pct(mix,   b2, sizeof(b2));
        if (app.fn_held) Canvas::fmt_signed(app.patch.wt_p.octave, b3, sizeof(b3));
        else             Canvas::fmt_pct(warp, b3, sizeof(b3));
        g.draw_knob_min(0, "TBL B", b0, col::ENC_BLUE);
        g.draw_knob_min(1, "POS B", b1, col::ENC_MINT);
        g.draw_knob_min(2, "MIX",   b2, col::ENC_WHITE);
        g.draw_knob_min(3, app.fn_held ? "OCT" : "WARP", b3, col::ENC_CORAL);
        return;
    }
    if (app.patch.engine == ENGINE_MULTISAMPLE) {
        /* Dedicated Zoomed Active-Zone Waveform & Velocity Crossfade View for Multisampler!
         * Strict Color Map: CYAN(A)=VEL (XFADE/SWCH), ORANGE(B)=STRT, PINK(C)=TUNE (FN:OCT), VIOLET(D)=LOOP */
        draw_minimal_header(g, app, "MLT SHAPE", now_ms);
        const int n_inst = MultisampleBank::num_instruments();
        const int inst   = ((int)app.patch.multi_p.inst_idx < n_inst) ? (int)app.patch.multi_p.inst_idx : 0;
        g.text_center(120, 26,
                      MultisampleBank::is_empty_instrument(inst) ? "EMPTY"
                      : (MultisampleBank::is_draft_instrument(inst) || MultisampleBank::is_live_workspace() ? "LIVE DRAFT"
                      : MultisampleBank::instrument_name(inst)), col::ENC_BLUE, 1);

        const int wx = 14, wy = 64, ww = 212, wh = 166, mid = wy + wh / 2;
        g.hline(wx, mid, ww, col::GRID);

        const int nz = MultisampleBank::active_zone_count();
        const MultiZone* zs = MultisampleBank::active_zones();
        const int16_t* pool = MultisampleBank::pool_data();
        int zi = MultisampleBank::last_zone_idx();
        if (zi < 0 || zi >= nz) zi = 0;

        if (nz > 0 && pool && zs[zi].length > 8u) {
            const MultiZone& z = zs[zi];
            const int16_t* base = pool + z.pool_offset;
            const uint32_t step_s = (z.length > 106u) ? (z.length / 106u) : 1u;
            const int st_x = wx + (int)(app.patch.multi_p.start_offset * (float)ww);

            for (int b = 0; b < 106; b++) {
                uint32_t s0 = (uint32_t)b * step_s;
                uint32_t s1 = s0 + step_s;
                if (s1 > z.length) s1 = z.length;
                int32_t pk = 0;
                uint32_t stride = (step_s > 24u) ? (step_s / 24u) : 1u;
                for (uint32_t k = s0; k < s1; k += stride) {
                    int32_t v = base[k]; if (v < 0) v = -v;
                    if (v > pk) pk = v;
                }
                int bh = (int)(((float)pk / 32768.0f) * 68.0f);
                if (bh < 1) bh = 1;
                int bx = wx + b * 2;
                g.vline(bx, mid - bh, bh * 2, (bx >= st_x) ? col::ENC_WHITE : col::DIM);
            }

            /* ORANGE (B = STRT): Start offset marker */
            g.vline(st_x, wy + 8, wh - 16, col::ENC_MINT);
            g.fill_circle(st_x, wy + 8, 3, col::ENC_MINT);

            /* VIOLET (D = LOOP): Loop bracket & return arrow */
            const uint8_t lm = app.patch.multi_p.loop_mode;
            const bool do_loop = (lm == 1u) || (lm == 0u && z.loop_enabled != 0u && z.loop_end > z.loop_start + 32u);
            if (do_loop && z.length > 0u) {
                uint32_t ls = (z.loop_end > z.loop_start + 32u) ? z.loop_start : (z.length >> 1);
                uint32_t le = (z.loop_end > z.loop_start + 32u) ? z.loop_end   : (z.length - 2u);
                int lx0 = wx + (int)(((float)ls / (float)z.length) * (float)ww);
                int lx1 = wx + (int)(((float)le / (float)z.length) * (float)ww);
                if (lx1 > lx0 + 6) {
                    g.hline(lx0, wy + 4, lx1 - lx0, col::ENC_CORAL);
                    g.vline(lx0, wy + 4, wh - 12, col::ENC_CORAL);
                    g.vline(lx1, wy + 4, wh - 12, col::ENC_CORAL);
                    g.line(lx0, wy + 4, lx0 + 5, wy + 1, col::ENC_CORAL);
                    g.line(lx0, wy + 4, lx0 + 5, wy + 7, col::ENC_CORAL);
                }
            }
        }

        /* CYAN (A = VEL): Velocity Crossfade vs Hard Switch emblem cleanly above waveform (y=46..58) */
        if (app.patch.multi_p.vel_xfade) {
            g.line(wx + 4, 58, wx + 28, 46, col::ENC_BLUE);
            g.line(wx + 4, 46, wx + 28, 58, col::ENC_BLUE);
            g.text(wx + 36, 48, "VEL XFADE", col::ENC_BLUE, 1);
        } else {
            g.hline(wx + 4,  58, 12, col::ENC_BLUE);
            g.vline(wx + 16, 46, 13, col::ENC_BLUE);
            g.hline(wx + 16, 46, 12, col::ENC_BLUE);
            g.text(wx + 36, 48, "VEL SWITCH", col::ENC_BLUE, 1);
        }

        /* PINK (C = TUNE): Pitch centerline dot */
        int ty = dsp::clampi(mid - (int)(app.patch.multi_p.tune_semi * 4.0f), wy + 14, wy + wh - 14);
        g.fill_circle(wx + ww - 8, ty, 3, col::ENC_WHITE);

        static const char* LP_MODES[3] = {"AUTO", "ON", "OFF"};
        char b1[10], b2[10];
        Canvas::fmt_pct(app.patch.multi_p.start_offset, b1, sizeof(b1));
        if (app.fn_held) Canvas::fmt_signed(app.patch.multi_p.octave, b2, sizeof(b2));
        else             Canvas::fmt_signed((int32_t)app.patch.multi_p.tune_semi, b2, sizeof(b2));
        g.draw_knob_min(0, "VEL",  app.patch.multi_p.vel_xfade ? "XFADE" : "SWCH", col::ENC_BLUE);
        g.draw_knob_min(1, "STRT", b1, col::ENC_MINT);
        g.draw_knob_min(2, app.fn_held ? "OCT" : "TUNE", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "LOOP", LP_MODES[app.patch.multi_p.loop_mode % 3u], col::ENC_CORAL);
        return;
    }
    if (app.patch.engine == ENGINE_MACRO) {
        /* Dedicated Stereo Oscilloscope & Sub/Spread/Color Shaping View for Macro Synth!
         * Strict Color Map: CYAN(A)=SUB, ORANGE(B)=OCT (FN:SEMI), PINK(C)=SPRD, VIOLET(D)=COLR */
        draw_minimal_header(g, app, "LAB SHAPE", now_ms);
        const int mach = ((int)app.patch.macro_p.machine < (int)MACRO_MACHINE_COUNT)
                       ? (int)app.patch.macro_p.machine : 0;
        g.text_center(120, 26, MacroEngine::machine_name(mach), col::ENC_BLUE, 1);

        const float sub  = dsp::clampf(app.patch.macro_p.aux_sub, 0.0f, 1.0f);
        const float sprd = dsp::clampf(app.patch.macro_p.spread,  0.0f, 1.0f);
        const float colr = dsp::clampf(app.patch.macro_p.color,   0.0f, 1.0f);
        const int ox = 16, ow = 208, mid = 140;

        /* VIOLET (D = COLR): Harmonic clip / saturation rails tightening with COLOR */
        int rail = 62 - (int)(colr * 24.0f);
        g.hline(ox, mid - rail, ow, (colr > 0.05f) ? col::ENC_CORAL : col::GRID);
        g.hline(ox, mid + rail, ow, (colr > 0.05f) ? col::ENC_CORAL : col::GRID);
        g.hline(ox, mid, ow, col::GRID);

        /* ORANGE (B = OCT/SEMI): Octave density ticks along center */
        float cyc = 2.0f * powf(2.0f, (float)app.patch.macro_p.octave * 0.5f + (float)app.patch.macro_p.semi / 24.0f);
        cyc = dsp::clampf(cyc, 0.75f, 5.0f);
        int nt = (int)(cyc + 0.5f); if (nt < 1) nt = 1;
        for (int t = 0; t <= nt; t++) {
            g.vline(ox + (t * ow) / nt, mid - 5, 11, col::ENC_MINT);
        }

        /* PINK (C = SPRD): Twin stereo spread waves (live oscilloscope if playing!) */
        float scope[96];
        app.sound.copy_scope(scope);
        bool live = false;
        for (int i = 0; i < 96; i++) if (scope[i] > 0.015f || scope[i] < -0.015f) { live = true; break; }

        int dy_sp = 2 + (int)(sprd * 18.0f);
        for (int side = -1; side <= 1; side += 2) {
            int px = ox, py = mid + side * dy_sp;
            for (int i = 0; i <= 64; i++) {
                float u = (float)i / 64.0f;
                float w = live ? dsp::clampf(scope[(i * 95) / 64], -1.0f, 1.0f)
                               : sinf(u * dsp::TWO_PI * cyc + (float)side * sprd * 0.8f);
                int sx = ox + (i * ow) / 64;
                int sy = mid + side * dy_sp - (int)(w * 36.0f);
                if (i > 0) g.line(px, py, sx, sy, (side < 0) ? col::ENC_WHITE : col::TEXT);
                px = sx; py = sy;
            }
        }

        /* CYAN (A = SUB): Sub-oscillator sine ribbon anchored below */
        {
            const int sy0 = 224;
            const float sh = 2.0f + sub * 14.0f;
            int px = ox, py = sy0;
            for (int i = 0; i <= 48; i++) {
                float u = (float)i / 48.0f;
                int sx = ox + (i * ow) / 48;
                int sy = sy0 - (int)(sinf(u * dsp::TWO_PI * 2.0f + (float)now_ms * 0.002f) * sh);
                if (i > 0) g.line_thick(px, py, sx, sy, (sub > 0.02f) ? col::ENC_BLUE : col::GRID);
                px = sx; py = sy;
            }
        }

        char b0[10], b1[10], b2[10], b3[10];
        Canvas::fmt_pct(sub,  b0, sizeof(b0));
        if (app.fn_held) Canvas::fmt_signed(app.patch.macro_p.semi,   b1, sizeof(b1));
        else             Canvas::fmt_signed(app.patch.macro_p.octave, b1, sizeof(b1));
        Canvas::fmt_pct(sprd, b2, sizeof(b2));
        Canvas::fmt_pct(colr, b3, sizeof(b3));
        g.draw_knob_min(0, "SUB",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, app.fn_held ? "SEMI" : "OCT", b1, col::ENC_MINT);
        g.draw_knob_min(2, "SPRD", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "COLR", b3, col::ENC_CORAL);
        return;
    }
    if (app.patch.engine == ENGINE_CHORD) {
        /* Dedicated Sound Model, Bass Foundation, Stereo Fan & Warmth View for Chord Machine!
         * Strict Color Map: CYAN(A)=SND, ORANGE(B)=BASS (FN:OCT), PINK(C)=SPRD, VIOLET(D)=WARM */
        draw_minimal_header(g, app, "CHD VOICE", now_ms);
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const ChordParams& cp = app.patch.chord_p;
        const int snd = (cp.sound_model < CSND_COUNT) ? (int)cp.sound_model : 0;
        const float bass = dsp::clampf(cp.bass_level, 0.0f, 1.0f);
        const float sprd = dsp::clampf(cp.spread,     0.0f, 1.0f);
        const float warm = dsp::clampf(cp.warmth,     0.0f, 1.0f);
        const float t_s  = (float)now_ms * 0.001f;

        char hdr[24];
        hdr[0] = '0'; hdr[1] = (char)('1' + snd); hdr[2] = ' ';
        const char* snm = ChordEngine::sound_name(snd);
        int hi = 3;
        while (snm[hi - 3] && hi < 22) { hdr[hi] = snm[hi - 3]; hi++; }
        hdr[hi] = '\0';
        g.text_center(120, 26, hdr, col::ENC_BLUE, 1);

        /* 6-dot sound model carousel indicator */
        for (int k = 0; k < CSND_COUNT; k++) {
            int dx = 85 + k * 14;
            if (k == snd) g.fill_circle(dx, 46, 3, col::ENC_BLUE);
            else          g.circle(dx, 46, 2, col::DIM);
        }

        /* Stereo Voice Fan & Warmth Bloom Scope (y=62..196) */
        const int ox = 16, ow = 208, mid = 132;
        int rail = 56 - (int)(warm * 20.0f);
        g.hline(ox, mid - rail, ow, (warm > 0.05f) ? col::ENC_CORAL : col::GRID);
        g.hline(ox, mid + rail, ow, (warm > 0.05f) ? col::ENC_CORAL : col::GRID);
        g.hline(ox, mid, ow, col::GRID);

        float scope[96];
        app.sound.copy_scope(scope);
        bool live = false;
        for (int i = 0; i < 96; i++) if (scope[i] > 0.015f || scope[i] < -0.015f) { live = true; break; }

        /* 4-voice fanned chord ribbons spreading symmetrically with SPRD (PINK) */
        const float fan_span = 4.0f + sprd * 34.0f;
        for (int v = 0; v < 4; v++) {
            float u_v = ((float)v / 3.0f) * 2.0f - 1.0f; /* -1 .. +1 */
            int dy = (int)(u_v * fan_span * 0.55f);
            uint16_t vc = (v == 1 || v == 2) ? col::ENC_WHITE : col::ENC_BLUE;
            float harm = (snd == CSND_GLASS_BELL) ? 3.5f
                       : ((snd == CSND_NYLON_HARP) ? 2.8f
                       : ((snd == CSND_NEO_ORGAN) ? 2.2f : 1.6f));
            int px = ox, py = mid + dy;
            for (int i = 0; i <= 56; i++) {
                float u = (float)i / 56.0f;
                float w = live ? dsp::clampf(scope[(i * 95) / 56], -1.0f, 1.0f)
                               : (sinf(u * dsp::TWO_PI * (harm + (float)v * 0.35f) + t_s * (0.9f + (float)v * 0.25f)) *
                                  (0.75f + 0.25f * sinf(u * dsp::PI)));
                int sx = ox + (i * ow) / 56;
                int sy = mid + dy - (int)(w * (20.0f + warm * 10.0f));
                if (i > 0) {
                    if (v == 1 && retro) g.line_glow(px, py, sx, sy, vc, col::ENC_CORAL);
                    else                 g.line(px, py, sx, sy, vc);
                }
                px = sx; py = sy;
            }
        }

        /* Dedicated -1 OCT Bass Root Foundation Bar (ORANGE = B:BASS, y=208..232) */
        g.text(16, 204, "-1 OCT BASS", (bass > 0.04f) ? col::ENC_MINT : col::DIM, 1);
        if (cp.octave != 0) {
            char ob[8] = {'O', 'C', 'T', (cp.octave > 0) ? '+' : '-', (char)('0' + (cp.octave > 0 ? cp.octave : -cp.octave)), '\0'};
            g.text_right(224, 204, ob, col::ENC_MINT, 1);
        }
        g.stroke_rect(16, 218, 208, 12, col::GRID);
        int bw = (int)(bass * 204.0f);
        if (bw > 0) g.fill_rect(18, 220, bw, 8, col::ENC_MINT);

        char b0[10], b1[10], b2[10], b3[10];
        b0[0] = '0'; b0[1] = (char)('1' + snd); b0[2] = '\0';
        if (app.fn_held) Canvas::fmt_signed(cp.octave, b1, sizeof(b1));
        else             Canvas::fmt_pct(bass, b1, sizeof(b1));
        Canvas::fmt_pct(sprd, b2, sizeof(b2));
        Canvas::fmt_pct(warm, b3, sizeof(b3));
        g.draw_knob_min(0, "SND",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, app.fn_held ? "OCT" : "BASS", b1, col::ENC_MINT);
        g.draw_knob_min(2, "SPRD", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "WARM", b3, col::ENC_CORAL);
        return;
    }

    draw_minimal_header(g, app, "LAYER", now_ms);
    static const char* LT[3] = {"A", "B", "C"};
    const uint16_t lc[3] = {col::ENC_BLUE, col::ENC_MINT, col::ENC_WHITE};
    draw_min_tabs(g, LT, 3, app.selected_layer, lc[app.selected_layer]);

    const WaveLayerParams& L = app.patch.layers[app.selected_layer];

    /* Strict Color Map on LAYER: BLUE=WAVE, MINT=OCT/SEMI, WHITE=DET, CORAL=SHP */
    const int ox = 16, ow = 208, mid = 158;
    g.hline(ox, mid, ow, col::GRID);

    /* MINT (B = OCT/SEMI): Visual cycle density responds directly to Octave & Semi! */
    float cycles = 2.0f * powf(2.0f, (float)L.octave * 0.5f + (float)L.semi / 24.0f);
    cycles = dsp::clampf(cycles, 0.75f, 5.0f);
    int num_ticks = (int)(cycles + 0.5f);
    if (num_ticks < 1) num_ticks = 1;
    for (int t = 0; t <= num_ticks; t++) {
        int tx = ox + (t * ow) / num_ticks;
        g.vline(tx, mid - 6, 13, col::ENC_MINT);
    }

    /* WHITE (C = DET) ghost detuned twin wave + BLUE (A = WAVE) main waveform */
    int det_px = (int)(L.detune * 0.35f);
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0 && det_px == 0) continue;
        uint16_t col_w = (pass == 0) ? col::ENC_WHITE : col::ENC_BLUE;
        int xoff = (pass == 0) ? det_px : 0;
        int px = ox, py = mid;
        for (int i = 0; i <= 92; i++) {
            int x = ox + (i * ow) / 92;
            float ph = ((float)i / 92.0f) * cycles;
            float p = ph - (float)((int)ph);
            float w = 0.0f;
            switch (L.shape) {
                case WAVE_SINE:   w = sinf(p * dsp::TWO_PI); break;
                case WAVE_TRI:    w = (p < 0.5f) ? (4 * p - 1) : (3 - 4 * p); break;
                case WAVE_SAW:    w = 2 * p - 1; break;
                case WAVE_SQUARE: w = (p < L.pw_morph) ? 1.0f : -1.0f; break;
                case WAVE_SUB:    w = sinf(ph * dsp::PI); break;
                case WAVE_NOISE:  w = sinf((float)i * 21.3f) * cosf((float)i * 6.7f); break;
                default: break;
            }
            int y = mid - (int)(w * 60.0f);
            if (i > 0) {
                if (pass == 1) g.line_thick(px + xoff, py, x + xoff, y, col_w);
                else           g.line(px + xoff, py, x + xoff, y, col_w);
            }
            px = x; py = y;
        }
    }

    /* CORAL (D = SHP): Duty-cycle / morph split needle inside first cycle */
    int shp_x = ox + (int)((L.pw_morph / cycles) * (float)ow);
    if (shp_x > ox + 2 && shp_x < ox + ow - 2) {
        g.vline(shp_x, mid - 66, 132, col::ENC_CORAL);
        g.fill_circle(shp_x, mid, 3, col::ENC_CORAL);
    }

    char oct_s[8], semi_s[8], det_s[8], pw_s[8];
    Canvas::fmt_signed(L.octave, oct_s, sizeof(oct_s));
    Canvas::fmt_signed(L.semi,   semi_s, sizeof(semi_s));
    Canvas::fmt_signed((int32_t)L.detune, det_s, sizeof(det_s));
    Canvas::fmt_pct(L.pw_morph, pw_s, sizeof(pw_s));

    g.draw_knob_min(0, "WAVE", WAVE_NAMES[L.shape], col::ENC_BLUE);
    g.draw_knob_min(1, app.fn_held ? "SEMI" : "OCT", app.fn_held ? semi_s : oct_s, col::ENC_MINT);
    g.draw_knob_min(2, "DET",  det_s, col::ENC_WHITE);
    g.draw_knob_min(3, "SHP",  pw_s,  col::ENC_CORAL);
}

/* ==================== VIEW 3: OVER TIME (OP-1 COLORED ADSR + LFO) ==================== */
static void draw_view_mod(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "MOTION", now_ms);
    static const char* MT[3] = {"AMP", "MOD", "LFO"};
    draw_min_tabs(g, MT, 3, app.mod_tab, col::AMBER);

    char b0[10], b1[10], b2[10], b3[10];

    if (app.mod_tab == 0 || app.mod_tab == 1) {
        const AdsrParams& E = (app.mod_tab == 0) ? app.patch.amp_env : app.patch.mod_env;
        const bool is_mod = (app.mod_tab == 1);
        if (is_mod) {
            g.text_center(120, 50, MOD_NAMES[app.patch.mod_env_target], col::ENC_CORAL, 1);
        }

        uint8_t estage = 0;
        float eval = 0.0f;
        app.sound.get_latest_env_state(is_mod, estage, eval);
        bool note_live = (estage != 0u && eval > 0.005f);

        if (!is_mod) {
            /* MOTION > AMP: Pure Minimalist OP-1 Skatepark Funbox / Quarter-Pipe Ramp + Skateboarder!
             * Strict Color Map: A(CYAN)=ATK (concave launch quarter-pipe), B(ORANGE)=DEC (drop-in down-ramp),
             *                   C(PINK)=SUS (flat grind deck/rail), D(VIOLET)=REL (concave roll-out exit ramp) */
            const float a_n = sqrtf(dsp::clampf(E.attack  / 2.5f, 0.01f, 1.0f));
            const float d_n = sqrtf(dsp::clampf(E.decay   / 3.0f, 0.01f, 1.0f));
            const float r_n = sqrtf(dsp::clampf(E.release / 4.0f, 0.01f, 1.0f));

            const int y_bot = 228;
            const int y_top = 104;
            const int ys    = 210 - (int)(E.sustain * 82.0f); /* 128..210 */
            const int x0 = 18;
            const int xa = x0 + 24 + (int)(a_n * 34.0f);      /* quarter-pipe coping lip (ATK) */
            const int xd = xa + 22 + (int)(d_n * 28.0f);      /* grind deck start (DEC) */
            const int xs = xd + 46;                           /* grind deck end (SUS) */
            const int xr = dsp::clampi(xs + 24 + (int)(r_n * 32.0f), xs + 22, 224); /* exit roll-out (REL) */

            /* Concave control points make TRUE skatepark quarter-pipe curves! */
            const float atk_cx = (float)x0 + (float)(xa - x0) * 0.78f;
            const float atk_cy = (float)y_bot - 4.0f;
            const float dec_cx = (float)(xa + xd) * 0.5f;
            const float dec_cy = (float)(y_top + ys) * 0.5f + 10.0f;
            const float rel_cx = (float)xs + (float)(xr - xs) * 0.24f;
            const float rel_cy = (float)y_bot - 4.0f;

            auto eval_quad = [](float t, float x_0, float y_0, float cx, float cy, float x_1, float y_1,
                                float& ox, float& oy, float& tx, float& ty) {
                float mt = 1.0f - t;
                ox = mt * mt * x_0 + 2.0f * mt * t * cx + t * t * x_1;
                oy = mt * mt * y_0 + 2.0f * mt * t * cy + t * t * y_1;
                float dx = 2.0f * mt * (cx - x_0) + 2.0f * t * (x_1 - cx);
                float dy = 2.0f * mt * (cy - y_0) + 2.0f * t * (y_1 - cy);
                float len = hypotf(dx, dy);
                if (len < 0.001f) { tx = 1.0f; ty = 0.0f; }
                else              { tx = dx / len; ty = dy / len; }
            };

            /* Concrete skatepark ground + architectural steel ramp supports underneath */
            g.hline(10, y_bot, 220, col::GRID);
            g.vline(xa, y_top + 2, y_bot - y_top - 2, col::GRID);
            g.vline(xd, ys + 2,    y_bot - ys - 2,    col::GRID);
            g.vline(xs, ys + 2,    y_bot - ys - 2,    col::GRID);
            /* Subtle X-bracing strut inside the funbox deck so it unmistakably reads as a skate ramp! */
            if (y_bot - ys > 18) {
                g.line(xd, ys + 4, xs, y_bot - 2, rgb565(38, 42, 54));
                g.line(xs, ys + 4, xd, y_bot - 2, rgb565(38, 42, 54));
            }
            if (y_bot - y_top > 30 && xd > xa + 8) {
                g.line(xa, y_top + 14, xd, y_bot - 2, rgb565(38, 42, 54));
            }

            /* Color-coded Skatepark Ramp Surface directly forming the ADSR curve! */
            g.quad_bezier(x0, y_bot, (int)atk_cx, (int)atk_cy, xa, y_top, col::ENC_BLUE,  true);
            g.fill_circle(xa, y_top, 2, col::ENC_BLUE); /* coping pipe lip */
            g.quad_bezier(xa, y_top, (int)dec_cx, (int)dec_cy, xd, ys,    col::ENC_MINT,  true);
            /* Flat Pink Grind Rail / Deck */
            g.hline(xd, ys,     xs - xd, col::ENC_WHITE);
            g.hline(xd, ys + 1, xs - xd, col::ENC_WHITE);
            g.hline(xd, ys + 4, xs - xd, col::DIM); /* underside rail edge */
            /* Concave Violet Exit Ramp */
            g.quad_bezier(xs, ys,    (int)rel_cx, (int)rel_cy, xr, y_bot, col::ENC_CORAL, true);

            /* Compute Skateboarder Position, Slope Tangent & Grind/Air State! */
            float sx = (float)(x0 + 6), sy = (float)y_bot;
            float tx = 1.0f, ty = 0.0f;
            float air_lift = 0.0f;
            bool grinding = false;

            if (note_live) {
                if (estage == 1u) {
                    float t = dsp::clampf(eval, 0.0f, 1.0f);
                    eval_quad(t, (float)x0, (float)y_bot, atk_cx, atk_cy, (float)xa, (float)y_top, sx, sy, tx, ty);
                    /* Tiny dynamic ollie pop right as skater clears the coping lip! */
                    if (t > 0.80f) air_lift = (t - 0.80f) * 30.0f;
                } else if (estage == 2u) {
                    float span = 1.0f - E.sustain;
                    float t = (span > 0.001f) ? dsp::clampf((1.0f - eval) / span, 0.0f, 1.0f) : 1.0f;
                    eval_quad(t, (float)xa, (float)y_top, dec_cx, dec_cy, (float)xd, (float)ys, sx, sy, tx, ty);
                    if (t < 0.25f) air_lift = (0.25f - t) * 24.0f;
                } else if (estage == 3u) {
                    float t = 0.5f + 0.38f * sinf((float)now_ms * 0.0055f);
                    sx = (float)xd + t * (float)(xs - xd);
                    sy = (float)ys;
                    tx = 1.0f; ty = 0.0f;
                    grinding = true;
                } else {
                    float ref = (E.sustain > 0.02f) ? E.sustain : 1.0f;
                    float t = dsp::clampf(1.0f - (eval / ref), 0.0f, 1.0f);
                    eval_quad(t, (float)xs, (float)ys, rel_cx, rel_cy, (float)xr, (float)y_bot, sx, sy, tx, ty);
                }
            }

            /* Clamp slope tilt gently so skater silhouette always looks natural & athletic */
            if (tx < 0.35f) {
                float sgn = (ty < 0.0f) ? -1.0f : 1.0f;
                tx = 0.45f; ty = sgn * 0.89f;
            }
            /* Upward normal perpendicular to ramp surface */
            float nx = ty;
            float ny = -tx;
            /* Offset skater cleanly onto board surface (+ subtle ollie air lift) */
            float bx = sx + nx * (4.0f + air_lift);
            float by = sy + ny * (4.0f + air_lift);

            auto pt = [&](float along, float up, int& ox, int& oy) {
                ox = (int)(bx + tx * along + nx * up + 0.5f);
                oy = (int)(by + ty * along + ny * up + 0.5f);
            };

            /* 1. Crisp Minimalist Skateboard (curved kicktail + nose + 2 wheels!) */
            int d_l, d_ly, d_r, d_ry, tail_x, tail_y, nose_x, nose_y;
            pt(-9.0f, 0.0f, d_l, d_ly);
            pt( 9.0f, 0.0f, d_r, d_ry);
            pt(-13.0f, 2.5f, tail_x, tail_y);
            pt( 13.0f, 2.5f, nose_x, nose_y);
            g.line_thick(d_l, d_ly, d_r, d_ry, col::TEXT);
            g.line_thick(tail_x, tail_y, d_l, d_ly, col::TEXT);
            g.line_thick(d_r, d_ry, nose_x, nose_y, col::TEXT);
            int w1x, w1y, w2x, w2y;
            pt(-6.0f, -2.5f, w1x, w1y);
            pt( 6.0f, -2.5f, w2x, w2y);
            g.circle(w1x, w1y, 2, col::MUTED);
            g.circle(w2x, w2y, 2, col::MUTED);

            /* Subtle amber grind sparks flickering under the trucks while grinding the SUS rail! */
            if (grinding) {
                int sp_off = (int)((now_ms / 45u) % 5u);
                g.pixel(w1x - 4 - sp_off, w1y + 1, col::AMBER);
                g.pixel(w1x - 7 - sp_off, w1y - 2, col::ORANGE);
                g.pixel(w2x - 3 - sp_off, w2y + 2, col::AMBER);
            }

            /* 2. Crisp Minimalist Crouching Skater Silhouette (bent knees, forward lean, balance arms, backwards cap!) */
            int f1x, f1y, f2x, f2y, k1x, k1y, k2x, k2y;
            int hipx, hipy, shx, shy, hdx, hdy;
            int a1x, a1y, a2x, a2y;
            pt(-5.5f,  1.0f, f1x,  f1y);   /* back foot */
            pt( 5.5f,  1.0f, f2x,  f2y);   /* front foot */
            pt(-3.5f,  8.5f, k1x,  k1y);   /* bent back knee */
            pt( 7.5f,  8.5f, k2x,  k2y);   /* bent front knee */
            pt(-1.0f, 14.5f, hipx, hipy);  /* hips */
            pt( 3.0f, 24.5f, shx,  shy);   /* leaning shoulders */
            pt( 4.5f, 30.0f, hdx,  hdy);   /* head */
            pt(-8.0f, 22.0f, a1x,  a1y);   /* trailing balance arm */
            pt(13.0f, 26.5f, a2x,  a2y);   /* leading balance arm */

            /* Legs */
            g.line_thick(f1x, f1y, k1x, k1y, col::TEXT);
            g.line_thick(k1x, k1y, hipx, hipy, col::TEXT);
            g.line_thick(f2x, f2y, k2x, k2y, col::TEXT);
            g.line_thick(k2x, k2y, hipx, hipy, col::TEXT);
            /* Torso & Outstretched Balance Arms */
            g.line_thick(hipx, hipy, shx, shy, col::TEXT);
            g.line(shx, shy, a1x, a1y, col::TEXT);
            g.line(shx, shy, a2x, a2y, col::TEXT);
            /* Head + Cute Backwards Cap Brim! */
            g.circle(hdx, hdy, 4, col::TEXT);
            int cap1x, cap1y, cap2x, cap2y;
            pt(1.0f, 32.5f, cap1x, cap1y);
            pt(-3.5f, 33.5f, cap2x, cap2y);
            g.line(cap1x, cap1y, cap2x, cap2y, col::ENC_BLUE);
        } else {
            /* MOTION > MOD: Clean Minimalist Line-Art Stretching Cat Silhouette (exact big-stretch reference!)
             * Strict Color Map:
             *   A (CYAN)   = ATK : plump feline hind leg & hock curve rising from floor (lean shifts with ATK)
             *   D (VIOLET) = AMT : high rounded rump arch + graceful curled upright tail (height scales with AMT)
             *   B (ORANGE) = DEC : lush sweeping stretching back & deep curved tummy (span scales with DEC)
             *   C (PINK)   = SUS : sleek outstretched front legs & paws reaching forward (reach scales with SUS)
             *   WHITE      = Round cat head (two clean pointy ears, cheek, nose, 3 whiskers) + walking hand */
            const int flr_y = 224;
            const float amt = app.patch.mod_env_depth;
            const float a_n = sqrtf(dsp::clampf(E.attack / 2.5f, 0.01f, 1.0f));
            const float d_n = sqrtf(dsp::clampf(E.decay  / 3.0f, 0.01f, 1.0f));
            const float s_n = dsp::clampf(E.sustain, 0.0f, 1.0f);

            /* Well-proportioned feline stretch anchors matching reference silhouette! */
            const int x_foot_l = 44;                                              /* front hind paw on floor */
            const int x_rump   = 56 + (int)(a_n * 22.0f);                         /* 56..78 rump crest */
            const int y_rump   = dsp::clampi(162 - (int)(amt * 48.0f), 112, 188); /* AMT controls stretch height */
            const int x_sh     = dsp::clampi(x_rump + 54 + (int)(d_n * 22.0f), x_rump + 48, 146); /* shoulder/neck base */
            const int y_belly  = dsp::clampi(215 - (int)(s_n * 10.0f), 202, 216); /* low chest hugging the floor */
            const int y_sh     = y_belly - 24;                                    /* top of shoulder cleanly above leg */
            const int x_paw_r  = dsp::clampi(x_sh + 48 + (int)(s_n * 24.0f), x_sh + 42, 218);

            /* Clean floor hairline */
            g.hline(12, flr_y, 216, col::GRID);

            /* Helper: exact quadratic Bezier point & unit tangent */
            auto quad_pt_tan = [](float t, float x0, float y0, float cx, float cy, float x1, float y1,
                                  float& ox, float& oy, float& tx, float& ty) {
                float mt = 1.0f - t;
                ox = mt * mt * x0 + 2.0f * mt * t * cx + t * t * x1;
                oy = mt * mt * y0 + 2.0f * mt * t * cy + t * t * y1;
                float dx = 2.0f * mt * (cx - x0) + 2.0f * t * (x1 - cx);
                float dy = 2.0f * mt * (cy - y0) + 2.0f * t * (y1 - cy);
                float len = hypotf(dx, dy);
                if (len < 0.001f) { tx = 1.0f; ty = 0.0f; }
                else              { tx = dx / len; ty = dy / len; }
            };

            /* Back-leg Z-order: draw far hind leg & far front leg FIRST in subtle gray behind foreground! */
            int x_bk_paw = x_foot_l + 22;
            int y_bk_hk  = y_rump + ((flr_y - y_rump) * 62) / 100;
            g.quad_bezier(x_rump + 16, y_rump + 32, x_bk_paw - 12, y_bk_hk, x_bk_paw - 4, flr_y - 6, col::DIM, false);
            g.quad_bezier(x_bk_paw - 4, flr_y - 6, x_bk_paw + 5, flr_y - 4, x_bk_paw + 9, flr_y - 7, col::DIM, false);
            g.quad_bezier(x_bk_paw + 9, flr_y - 7, x_bk_paw + 2, flr_y - 14, x_rump + 24, y_rump + 42, col::DIM, false);
            /* Far outstretched front paw peeking slightly behind foreground paw */
            g.line(x_sh + 24, y_belly - 5, x_paw_r + 4, flr_y - 9, col::DIM);
            g.quad_bezier(x_paw_r + 4, flr_y - 9, x_paw_r + 10, flr_y - 5, x_paw_r + 4, flr_y - 2, col::DIM, false);

            /* D (VIOLET = AMT): Iconic Curled Upright Cat Tail + Plump Rounded Rump Crest! */
            float tail_swish = note_live ? (sinf((float)now_ms * 0.011f) * 4.5f) : 0.0f;
            int tx_root = x_rump - 10;
            int ty_root = y_rump + 7;
            int tx_mid  = tx_root - 20 + (int)(tail_swish * 0.4f);
            int ty_mid  = y_rump - 18 - (int)(fabsf(amt) * 8.0f);
            int tx_top  = tx_root - 4 + (int)tail_swish;
            int ty_top  = y_rump - 40 - (int)(fabsf(amt) * 10.0f);
            if (ty_top < 54) ty_top = 54;
            int tx_tip  = tx_top + 13 + (int)(tail_swish * 0.5f);
            int ty_tip  = ty_top + 6;
            /* Clean smooth curled cat tail (hooked forward like reference!) */
            g.quad_bezier(tx_root, ty_root, tx_mid,     ty_mid,     tx_top, ty_top, col::ENC_CORAL, true);
            g.quad_bezier(tx_top,  ty_top,  tx_top + 9, ty_top - 4, tx_tip, ty_tip, col::ENC_CORAL, true);
            /* Plump rounded feline rump / hip arch */
            g.quad_bezier(x_rump - 14, y_rump + 16, x_rump - 2, y_rump - 5, x_rump + 20, y_rump + 5, col::ENC_CORAL, true);

            /* A (CYAN = ATK): Plump Feline Hind Leg (curved thigh -> backward hock -> petite rounded paw!) */
            int x_hock = x_foot_l - 6;
            int y_hock = y_rump + ((flr_y - y_rump) * 60) / 100;
            /* Outer rear thigh curving gracefully down to hock then forward to floor paw */
            g.quad_bezier(x_rump - 14, y_rump + 16, x_rump - 20, y_rump + 36, x_hock, y_hock, col::ENC_BLUE, true);
            g.quad_bezier(x_hock, y_hock, x_hock - 3, flr_y - 12, x_foot_l + 2, flr_y - 2, col::ENC_BLUE, true);
            /* Petite rounded paw & curved inner leg rising cleanly up into rear flank */
            g.line_thick(x_foot_l + 2, flr_y - 2, x_foot_l + 14, flr_y - 2, col::ENC_BLUE);
            g.quad_bezier(x_foot_l + 14, flr_y - 2, x_foot_l + 15, flr_y - 7, x_foot_l + 8, flr_y - 9, col::ENC_BLUE, false);
            g.quad_bezier(x_foot_l + 8, flr_y - 9, x_hock + 14, y_hock - 4, x_rump + 16, y_rump + 32, col::ENC_BLUE, false);

            /* B (ORANGE = DEC): Lush Concave Stretching Back & Deep Curved Cat Belly! */
            int x_back_c = (x_rump + 20 + x_sh) / 2 + 4;
            int y_back_c = y_sh + 3;
            g.quad_bezier(x_rump + 20, y_rump + 5, x_back_c, y_back_c, x_sh - 2, y_sh, col::ENC_MINT, true);
            /* Full curved belly sweeping down from flank toward low stretched chest */
            g.quad_bezier(x_rump + 16, y_rump + 32, (x_rump + x_sh) / 2 - 4, y_belly + 6, x_sh + 12, y_belly, col::ENC_MINT, true);

            /* C (PINK = SUS): Sleek Tapered Outstretched Front Leg & Curved Feline Paw along floor! */
            int x_arm_top = x_sh + 16;
            int y_arm_top = y_belly - 6; /* Connects cleanly to lower chest with clear gap below cat chin! */
            /* Lower forearm sweeping gently along the floor to paw */
            g.quad_bezier(x_sh + 12, y_belly, (x_sh + 12 + x_paw_r) / 2, flr_y - 1, x_paw_r - 12, flr_y - 2, col::ENC_WHITE, true);
            /* Upper forearm stretching smoothly forward to curved paw toes */
            g.quad_bezier(x_arm_top, y_arm_top, (x_arm_top + x_paw_r) / 2 + 2, (y_arm_top + flr_y) / 2 - 2, x_paw_r - 2, flr_y - 7, col::ENC_WHITE, true);
            /* Cute curved cat paw toes */
            g.quad_bezier(x_paw_r - 2, flr_y - 7, x_paw_r + 6, flr_y - 4, x_paw_r - 2, flr_y - 1, col::ENC_WHITE, true);
            g.line_thick(x_paw_r - 12, flr_y - 2, x_paw_r - 2, flr_y - 1, col::ENC_WHITE);

            /* WHITE: Adorable Rounded Cat Head (two clean balanced pointy ears, smooth cheek & 3 whiskers!) */
            int hx = x_sh + 8;
            int hy = y_sh + 1;
            /* Left (foreground) pointy ear */
            g.line_thick(hx - 10, hy - 1, hx - 3, hy - 18, col::TEXT);
            g.line_thick(hx - 3,  hy - 18, hx + 4, hy - 8, col::TEXT);
            /* Right (far) pointy ear peeking ahead */
            g.line(hx + 4, hy - 8, hx + 11, hy - 15, col::TEXT);
            g.line(hx + 11, hy - 15, hx + 13, hy - 4, col::TEXT);
            /* Smooth forehead -> rounded muzzle -> clean chin sitting nicely ABOVE front leg! */
            g.quad_bezier(hx + 13, hy - 4, hx + 22, hy + 1, hx + 22, hy + 9, col::TEXT, true);
            g.quad_bezier(hx + 22, hy + 9, hx + 17, hy + 15, hx + 9, hy + 13, col::TEXT, false);
            /* Happy relaxed curved stretch eye */
            g.quad_bezier(hx + 7, hy + 3, hx + 11, hy + 1, hx + 14, hy + 4, col::DIM, false);
            /* 3 Crisp Cat Whiskers fanning cleanly out from cheek */
            g.line(hx + 22, hy + 6,  hx + 32, hy + 4,  col::TEXT);
            g.line(hx + 22, hy + 8,  hx + 32, hy + 9,  col::TEXT);
            g.line(hx + 20, hy + 11, hx + 29, hy + 14, col::TEXT);

            /* Clean 1px Line-Art 2-Finger Walking Hand stepping smoothly along the cat's arched back (well clear of ears!) */
            if (note_live) {
                float wx = (float)x_rump, wy = (float)y_rump;
                float tx = 1.0f, ty = 0.0f;
                if (estage == 1u) {
                    /* ATK: rising up the plump rump crest */
                    float t = dsp::clampf(eval, 0.0f, 1.0f);
                    quad_pt_tan(t, (float)(x_rump - 10), (float)(y_rump + 10), (float)(x_rump - 2), (float)(y_rump - 5),
                                (float)(x_rump + 20), (float)(y_rump + 5), wx, wy, tx, ty);
                } else if (estage == 2u) {
                    /* DEC: swooping smoothly down the middle of the cat's arched back (stops cleanly behind ears!) */
                    float span = 1.0f - E.sustain;
                    float t = (span > 0.001f) ? dsp::clampf((1.0f - eval) / span, 0.0f, 1.0f) * 0.46f : 0.46f;
                    quad_pt_tan(t, (float)(x_rump + 20), (float)(y_rump + 5), (float)x_back_c, (float)y_back_c,
                                (float)(x_sh - 2), (float)y_sh, wx, wy, tx, ty);
                } else if (estage == 3u) {
                    /* SUS: gently strolling along the middle of the sleek stretching back (never touching ears!) */
                    float t = 0.28f + 0.16f * sinf((float)now_ms * 0.007f);
                    quad_pt_tan(t, (float)(x_rump + 20), (float)(y_rump + 5), (float)x_back_c, (float)y_back_c,
                                (float)(x_sh - 2), (float)y_sh, wx, wy, tx, ty);
                } else {
                    float ref = (E.sustain > 0.02f) ? E.sustain : 1.0f;
                    float t = dsp::clampf(1.0f - (eval / ref), 0.0f, 1.0f);
                    quad_pt_tan(0.42f * (1.0f - t * 0.6f), (float)(x_rump + 20), (float)(y_rump + 5), (float)x_back_c, (float)y_back_c,
                                (float)(x_sh - 2), (float)y_sh, wx, wy, tx, ty);
                }

                float nx = ty;
                float ny = -tx;
                float bx = wx + nx * 2.5f;
                float by = wy + ny * 2.5f;
                auto hpt = [&](float along, float up, int& ox, int& oy) {
                    ox = (int)(bx + tx * (along * 0.80f) + nx * (up * 0.80f) + 0.5f);
                    oy = (int)(by + ty * (along * 0.80f) + ny * (up * 0.80f) + 0.5f);
                };
                auto hline_p = [&](float a0, float u0, float a1, float u1) {
                    int x0, y0, x1, y1;
                    hpt(a0, u0, x0, y0); hpt(a1, u1, x1, y1);
                    g.line(x0, y0, x1, y1, col::TEXT);
                };
                auto hbez_p = [&](float a0, float u0, float ac, float uc, float a1, float u1) {
                    int x0, y0, xc, yc, x1, y1;
                    hpt(a0, u0, x0, y0); hpt(ac, uc, xc, yc); hpt(a1, u1, x1, y1);
                    g.quad_bezier(x0, y0, xc, yc, x1, y1, col::TEXT, false);
                };

                float st = sinf((float)now_ms * 0.024f) * 3.0f;
                float sl = st;
                float sr = -st;
                hbez_p( 6.0f, 33.0f, -6.0f, 29.0f, -9.5f, 17.5f);
                hline_p(-9.5f, 17.5f, -12.0f + sl, 2.5f);
                hbez_p(-12.0f + sl, 2.5f, -9.5f + sl, -1.0f, -6.5f + sl, 2.5f);
                hline_p(-6.5f + sl, 2.5f, -3.0f + sl * 0.5f, 12.0f);
                hline_p(-3.0f + sl * 0.5f, 12.0f, 1.0f, 16.5f);
                hline_p( 9.5f, 24.5f, 5.5f, 22.5f);
                hbez_p( 4.5f, 24.5f, 7.5f, 17.5f, 3.5f, 12.0f);
                hbez_p( 3.5f, 12.0f, 1.0f, 10.5f, -1.0f, 13.5f);
                hline_p(-1.0f, 13.5f, -1.0f, 20.5f);
                hbez_p( 4.5f, 14.5f, 10.5f, 13.5f, 5.5f, 10.5f);
                hbez_p( 5.5f, 10.5f, 9.5f,  7.0f,  1.0f,  8.0f);
                hline_p(-3.5f + sl * 0.5f, 11.0f, 1.0f + sr, 2.5f);
                hbez_p( 1.0f + sr, 2.5f, 4.5f + sr, -1.0f, 6.5f + sr, 2.5f);
                hline_p( 6.5f + sr, 2.5f, 1.0f, 11.0f);
            }
        }

        Canvas::fmt_int((int32_t)(E.attack * 1000.0f), b0, sizeof(b0));
        Canvas::fmt_int((int32_t)(E.decay  * 1000.0f), b1, sizeof(b1));
        Canvas::fmt_pct(E.sustain, b2, sizeof(b2));
        if (!is_mod) {
            Canvas::fmt_int((int32_t)(E.release * 1000.0f), b3, sizeof(b3));
            g.draw_knob_min(0, "ATK", b0, col::ENC_BLUE);
            g.draw_knob_min(1, "DEC", b1, col::ENC_MINT);
            g.draw_knob_min(2, "SUS", b2, col::ENC_WHITE);
            g.draw_knob_min(3, "REL", b3, col::ENC_CORAL);
        } else {
            Canvas::fmt_signed((int32_t)(app.patch.mod_env_depth * 100.0f), b3, sizeof(b3));
            g.draw_knob_min(0, "ATK", b0, col::ENC_BLUE);
            g.draw_knob_min(1, "DEC", b1, col::ENC_MINT);
            g.draw_knob_min(2, "SUS", b2, col::ENC_WHITE);
            g.draw_knob_min(3, "AMT", b3, col::ENC_CORAL);
        }
    } else {
        /* MOTION > LFO: Pure Minimalist Line-Art Sitting Frog + Smooth Pink Tongue Pendulum!
         * Zero shaded blob, zero bug, zero busy blue lines — razor-sharp OP-1 vector clarity!
         * Strict Color Map: A(CYAN)=RATE (clean concentric speed ring at tongue tip), B(ORANGE)=AMT (swing arc),
         *                   C(PINK)=WAVE (smooth swinging frog tongue), D(VIOLET)=TGT (target readout) */
        const int fx = 120, fy = 78;
        const float amt  = app.patch.lfo.depth;
        const float rate = app.patch.lfo.rate;

        uint8_t note = 60u;
        float nenv = 0.0f;
        app.sound.get_latest_note_info(note, nenv);
        const bool note_active = (nenv > 0.015f);

        auto eval_lfo_vis = [&](float ph) -> float {
            float p = ph - (float)((int)ph);
            if (p < 0.0f) p += 1.0f;
            switch (app.patch.lfo.shape) {
                case LFO_SINE:   return dsp::fast_sin01(p);
                case LFO_TRI:    return (p < 0.5f) ? (4.0f * p - 1.0f) : (3.0f - 4.0f * p);
                case LFO_SAW:    return 2.0f * p - 1.0f;
                case LFO_SQUARE: return (p < 0.5f) ? 1.0f : -1.0f;
                default: return 0.0f;
            }
        };

        const bool fast_rate = (rate > 3.5f);
        float vis_ph = fast_rate
            ? ((float)now_ms * 0.001f * (3.5f + (rate - 3.5f) * 0.14f))
            : app.sound.lfo_phase();
        vis_ph -= (float)((int)vis_ph);

        const float max_ang = 0.14f + fabsf(amt) * 0.72f;
        const float lfo_now = eval_lfo_vis(vis_ph) * ((amt < 0.0f) ? -1.0f : 1.0f);
        const float energy  = note_active ? (0.48f + 0.52f * nenv) : 0.22f;
        const float cur_ang = lfo_now * max_ang * energy;

        /* Pure Minimalist Vector Line-Art Sitting Frog perched on a clean horizontal line! */
        g.hline(68, fy + 24, 104, col::GRID);
        /* Two cute bulging frog eyes on top of head with live tracking pupil dots */
        g.circle(fx - 13, fy - 12, 7, col::LEAF);
        g.circle(fx + 13, fy - 12, 7, col::LEAF);
        g.fill_circle(fx - 13 + (int)(lfo_now * 2.5f), fy - 11, 2, col::TEXT);
        g.fill_circle(fx + 13 + (int)(lfo_now * 2.5f), fy - 11, 2, col::TEXT);
        /* Clean frog head bridge, cheeks, plump body & tucked hind legs */
        g.line(fx - 6, fy - 12, fx + 6, fy - 12, col::LEAF);
        g.quad_bezier(fx - 20, fy - 8, fx - 26, fy + 2, fx - 16, fy + 8, col::LEAF, true);
        g.quad_bezier(fx + 20, fy - 8, fx + 26, fy + 2, fx + 16, fy + 8, col::LEAF, true);
        /* Wide friendly frog smile */
        int mouth_y = fy + 4;
        g.quad_bezier(fx - 15, mouth_y, fx, mouth_y + 4, fx + 15, mouth_y, col::LEAF, false);
        /* Sitting body & symmetrical bent hind legs resting cleanly on the lilypad line */
        g.quad_bezier(fx - 16, fy + 8, fx - 22, fy + 16, fx - 14, fy + 24, col::LEAF, true);
        g.quad_bezier(fx + 16, fy + 8, fx + 22, fy + 16, fx + 14, fy + 24, col::LEAF, true);
        g.quad_bezier(fx - 18, fy + 10, fx - 34, fy + 12, fx - 28, fy + 24, col::LEAF, false);
        g.quad_bezier(fx + 18, fy + 10, fx + 34, fy + 12, fx + 28, fy + 24, col::LEAF, false);
        g.hline(fx - 31, fy + 24, 14, col::LEAF); /* left foot */
        g.hline(fx + 17, fy + 24, 14, col::LEAF); /* right foot */

        const float t_len_f = 54.0f + fabsf(amt) * 68.0f;

        /* ORANGE (B = AMT): Clean minimalist dotted pendulum arc & crisp endpoints */
        for (int i = -10; i <= 10; i++) {
            float a = ((float)i / 10.0f) * max_ang;
            int ax = fx + (int)(sinf(a) * t_len_f);
            int ay = mouth_y + (int)(cosf(a) * t_len_f);
            if (i == -10 || i == 10) g.fill_circle(ax, ay, 3, col::ENC_MINT);
            else if ((i & 1) == 0)   g.pixel(ax, ay, col::ENC_MINT);
        }

        /* PINK (C = WAVE): Crisp smooth curved frog tongue pendulum */
        int tip_x = fx + (int)(sinf(cur_ang) * t_len_f);
        int tip_y = mouth_y + (int)(cosf(cur_ang) * t_len_f);
        int ctrl_x = fx + (int)(sinf(cur_ang * 0.55f) * t_len_f * 0.55f);
        int ctrl_y = mouth_y + (int)(cosf(cur_ang * 0.55f) * t_len_f * 0.55f);
        g.quad_bezier(fx, mouth_y + 2, ctrl_x, ctrl_y, tip_x, tip_y, col::ENC_WHITE, true);
        g.fill_circle(tip_x, tip_y, 3, col::ENC_WHITE);

        /* CYAN (A = RATE): Single crisp minimalist speed ring around the tongue tip (zero busy lines!) */
        int rr = 6 + (int)(dsp::clampf(rate / 18.0f, 0.0f, 1.0f) * 8.0f);
        g.circle(tip_x, tip_y, rr, col::ENC_BLUE);

        /* VIOLET (D = TGT): Clean minimal modulation target label */
        g.text_center(120, 240, MOD_NAMES[app.patch.lfo.target], note_active ? col::ENC_CORAL : col::DIM, 1);

        Canvas::fmt_int((int32_t)(rate * 10.0f), b0, sizeof(b0));
        Canvas::fmt_signed((int32_t)(amt * 100.0f), b1, sizeof(b1));
        g.draw_knob_min(0, "RATE", b0, col::ENC_BLUE);
        g.draw_knob_min(1, "AMT",  b1, col::ENC_MINT);
        g.draw_knob_min(2, "WAVE", LFO_NAMES[app.patch.lfo.shape], col::ENC_WHITE);
        g.draw_knob_min(3, "TGT",  MOD_NAMES[app.patch.lfo.target], col::ENC_CORAL);
    }
}

/* ==================== VIEW 4: FILTER (4 ORGANIC RETROFUTURE VISUALS — NO KEYBOARD BAR!) ==================== */
static void draw_view_filter(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "FILTER", now_ms);
    static const char* FT[4] = {"LP", "HP", "BP", "NOTCH"};
    draw_min_tabs(g, FT, 4, (int)app.patch.filter.mode, col::ENC_CORAL);

    const bool retro = (app.settings.ui_style == STYLE_RETRO);
    const float fc  = app.patch.filter.cutoff;
    const float res = app.patch.filter.res;
    const float drv = app.patch.filter.drive;
    const float kt  = app.patch.filter.keytrack;

    uint8_t note = 60u;
    float env = 0.0f;
    app.sound.get_latest_note_info(note, env);
    const bool playing_note = (env > 0.015f);
    const float note_norm = dsp::clampf(((float)note - 48.0f) / 36.0f, 0.0f, 1.0f);
    const float fc_eff = dsp::clampf(fc + (playing_note ? ((float)note - 60.0f) * kt * 0.012f : 0.0f), 0.04f, 0.96f);
    const float pulse  = playing_note ? env : 0.0f;

    if (app.patch.filter.mode == FILT_LP) {
        /* 1. LOW-PASS: Lush Shaded Translucent Blooming Lotus (5 layered airbrush petals!)
         *    A(CYAN)=CUT bloom, B(ORANGE)=RES glowing stamens, C(PINK)=DRV pollen glow, D(VIOLET)=KEY stem & leaves */
        const int stem_h = 26 + (int)(kt * 44.0f) + (playing_note ? (int)((note_norm - 0.5f) * kt * 26.0f) : 0);
        const int bx = 120;
        const int by = 246 - stem_h;
        const float bloom = dsp::clampf(fc_eff + pulse * 0.14f, 0.04f, 1.0f);

        /* VIOLET (D = KEY): Growing organic stem & pair of curving leaves scaling with KEY & pitch */
        g.quad_bezier(bx, by, bx - 5, by + stem_h / 2, bx, 250, col::ENC_CORAL, true);
        int leaf_s = 12 + (int)(kt * 26.0f);
        int ly = by + stem_h / 2;
        g.quad_bezier(bx - 1, ly, bx - leaf_s, ly - 10, bx - leaf_s - 8, ly + 2, col::ENC_CORAL, true);
        g.quad_bezier(bx - 1, ly, bx - leaf_s / 2, ly + 10, bx - leaf_s - 8, ly + 2, col::ENC_CORAL, false);
        g.quad_bezier(bx + 1, ly, bx + leaf_s, ly - 10, bx + leaf_s + 8, ly + 2, col::ENC_CORAL, true);
        g.quad_bezier(bx + 1, ly, bx + leaf_s / 2, ly + 10, bx + leaf_s + 8, ly + 2, col::ENC_CORAL, false);

        /* CYAN (A = CUT): 5 Lush Shaded Translucent Lotus Petals blooming smoothly open! */
        static const float PETAL_SPREAD[5] = { -1.0f, 1.0f, -0.50f, 0.50f, 0.0f };
        for (int p = 0; p < 5; p++) {
            float ang = PETAL_SPREAD[p] * (0.14f + bloom * 1.15f);
            float sc  = (p == 4) ? (0.96f + bloom * 0.24f) : (0.86f + bloom * 0.26f);
            g.draw_sprite_rot(art::SPR_LOTUS_PETAL, bx, by, 18.0f, 70.0f, ang, sc);
        }

        /* ORANGE (B = RES): Singing curling stamen filaments rising from flower heart */
        if (res > 0.03f) {
            int n_st = 3 + (int)(res * 2.5f);
            float sh = 24.0f + res * 48.0f + pulse * 14.0f;
            for (int s = 0; s < n_st; s++) {
                float u = ((float)s / (float)(n_st - 1)) - 0.5f;
                float sway = sinf((float)now_ms * 0.012f + (float)s * 1.4f) * (playing_note ? (5.0f * res) : 1.0f);
                int sx = bx + (int)(u * (18.0f + bloom * 46.0f) + sway);
                int sy = by - (int)(sh * (1.0f - fabsf(u) * 0.35f));
                int cx_s = bx + (int)(u * 12.0f);
                int cy_s = by - (int)(sh * 0.55f);
                g.quad_bezier(bx, by - 4, cx_s, cy_s, sx, sy, col::ENC_MINT, false);
                g.fill_circle(sx, sy, 2 + (int)(res * 1.5f), col::ENC_MINT);
            }
        }

        /* PINK (C = DRV): Floating glowing pollen motes */
        if (drv > 0.03f) {
            int n_motes = 2 + (int)(drv * 7.0f);
            for (int m = 0; m < n_motes; m++) {
                float a = (float)m * 1.37f + (float)now_ms * (playing_note ? 0.004f : 0.001f);
                float rr = 14.0f + drv * 36.0f + pulse * 14.0f + (float)(m % 3) * 10.0f;
                int mx = bx + (int)(cosf(a) * rr * 0.9f);
                int my = (by - 48) - (int)(fabsf(sinf(a)) * rr * 0.8f);
                if (retro) g.circle_glow(mx, my, 1 + (int)(drv * 2.5f), col::ENC_WHITE, col::ENC_WHITE);
                else       g.circle(mx, my, 1 + (int)(drv * 2.5f), col::ENC_WHITE);
            }
        }

    } else if (app.patch.filter.mode == FILT_HP) {
        /* 2. HIGH-PASS: Ultra-Jellyfishy Shaded Bioluminescent Jellyfish (ZERO weird dots!)
         *    A(CYAN)=CUT swimming height, B(ORANGE)=RES bell dome inflation/puffiness,
         *    C(PINK)=DRV rising glowing bubbles, D(VIOLET)=KEY controls trailing tentacles/legs! */
        int jx = 120 + (int)(sinf((float)now_ms * 0.002f) * 6.0f);
        int jy = 176 - (int)(fc_eff * 76.0f) - (int)(pulse * 10.0f);

        /* Bell puff scale driven smoothly by B (RES) + gentle live swimming pulse! */
        float sx = 0.78f + res * 0.44f - pulse * 0.08f;
        float sy = 0.78f + res * 0.42f + pulse * 0.10f;
        int rim_y = jy + (int)(20.0f * sy);
        int span_w = (int)(36.0f * sx);

        /* VIOLET (D = KEY): Long graceful flowing bioluminescent jellyfish legs/tentacles!
         * KEY directly controls leg count (3..8), length (26..92 px), and pitch-reactive wave sway! */
        int n_tent = 3 + (int)(kt * 5.0f);
        int t_len  = 28 + (int)(kt * 64.0f) + (playing_note ? (int)((note_norm - 0.5f) * kt * 22.0f) : 0);
        if (t_len < 20) t_len = 20;
        for (int t = 0; t < n_tent; t++) {
            float u_x = (n_tent > 1) ? (((float)t / (float)(n_tent - 1)) - 0.5f) : 0.0f;
            int tx0 = jx + (int)(u_x * (float)(2 * span_w));
            int px = tx0, py = rim_y;
            float wig = 3.0f + kt * (playing_note ? 13.0f : 7.0f);
            uint16_t tcol = (t & 1) ? col::ENC_CORAL : col::ROSE;
            for (int s = 1; s <= 14; s++) {
                float u = (float)s / 14.0f;
                int y = rim_y + (int)(u * (float)t_len);
                if (y > 248) break;
                int x = tx0 + (int)(sinf(u * 6.2f - (float)now_ms * (playing_note ? 0.014f : 0.005f) + (float)t * 1.15f) * wig * u);
                if (retro) g.line_glow(px, py, x, y, tcol, tcol);
                else       g.line(px, py, x, y, tcol);
                px = x; py = y;
            }
        }

        /* Draw lush shaded translucent jellyfish bell over top of tentacle roots! */
        g.draw_sprite_scaled(art::SPR_JELLY, jx, jy, sx, sy);

        /* PINK (C = DRV): Effervescent glowing bubbles drifting upward */
        if (drv > 0.03f) {
            int n_bub = 2 + (int)(drv * 8.0f);
            for (int b = 0; b < n_bub; b++) {
                float phase = fmodf((float)now_ms * (playing_note ? 0.0014f : 0.0005f) + (float)b * 0.27f, 1.0f);
                int by_b = (jy + 28) - (int)(phase * 126.0f);
                int bx_b = jx + (int)(sinf((float)b * 2.4f + phase * 6.0f) * (20.0f + drv * 34.0f));
                if (by_b > 50 && by_b < 246) {
                    int r_b = 2 + (int)((1.0f - phase) * (drv * 4.5f + pulse * 2.5f));
                    if (retro) g.circle_glow(bx_b, by_b, r_b, col::ENC_WHITE, col::ENC_BLUE);
                    else       g.circle(bx_b, by_b, r_b, col::ENC_WHITE);
                }
            }
        }

    } else if (app.patch.filter.mode == FILT_BP) {
        /* 3. BAND-PASS: Anatomically Lush Airbrushed Glossy Pink Lips with CORNERS SEAMLESSLY LOCKED TOGETHER!
         *    A(CYAN)=CUT lip vowel shape/opening, B(ORANGE)=RES nostril flare,
         *    C(PINK)=DRV lip plushness, D(VIOLET)=KEY subtle face pitch lift */
        const int pitch_shift_y = playing_note ? (int)((0.5f - note_norm) * kt * 20.0f) : 0;
        const int cx = 120;
        const int cy = 184 + pitch_shift_y;

        /* Realistic Airbrush-Shaded Sculpted Nose — B (RES) gently flares the nostrils wider! */
        float nose_sx = 0.88f + res * 0.42f + pulse * 0.06f;
        float nose_sy = 0.94f + res * 0.10f;
        g.draw_sprite_scaled(art::SPR_NOSE, cx, cy - 58, nose_sx, nose_sy);

        /* Corner-Locked Arching Mouth Opening (corners stay 100% joined while center curves organically open!) */
        float lip_sx = 0.76f + fc_eff * 0.44f;
        float lip_sy = 0.90f + drv * 0.30f;
        float open_px = 1.0f + sinf(fc_eff * dsp::PI) * 8.5f + pulse * 10.5f;
        int corner_hw = (int)(46.0f * lip_sx);
        if (open_px > 1.5f) {
            /* Smooth almond mouth cavity strictly bounded by the EXACT same cos^1.5 arch as the warped lips! */
            for (int dx = -corner_hw; dx <= corner_hw; dx++) {
                float u = (float)dx / (float)(corner_hw > 1 ? corner_hw : 1);
                float c = cosf(u * 1.5707963f);
                if (c <= 0.0f) continue;
                int gh = (int)(c * sqrtf(c) * open_px);
                if (gh > 0) g.vline(cx + dx, cy - gh, gh * 2 + 1, rgb565(22, 6, 24));
            }
        }

        /* Shaded Upper & Lower Glossy Pink Lips warped along cos^1.5 arch with corners 100% joined at cy! */
        g.draw_sprite_arch(art::SPR_LIP_UP, cx, cy, lip_sx, lip_sy, open_px, true);
        g.draw_sprite_arch(art::SPR_LIP_LO, cx, cy, lip_sx, lip_sy, open_px, false);

    } else {
        /* 4. NOTCH: Authentic E.T. Reference Alien Finger & 5-Finger Human Hand + Cosmic Star-Halo!
         *    A(CYAN)=CUT fingertip separation (far apart -> touching!),
         *    B(ORANGE)=RES blazing cosmic violet halo ring + 4-point star-cross flare,
         *    C(PINK)=DRV hand reach/scale, D(VIOLET)=KEY diagonal cosmic shift with pitch! */
        const int pitch_off = playing_note ? (int)((note_norm - 0.5f) * kt * 24.0f) : 0;
        const int cx = 120 + pitch_off / 2;
        const int cy = 150 - pitch_off / 2;

        /* CUT (A) draws the actual segmented E.T. fingertips cleanly together along their exact axis until they kiss at (cx, cy)! */
        float sep = (1.0f - fc_eff) * 32.0f - pulse * 8.0f;
        if (sep < 0.0f) sep = 0.0f;
        float hscale = 0.90f + drv * 0.20f;
        int sep_x = (int)(sep * 0.76f + 0.5f);
        int sep_y = (int)(sep * 0.65f + 0.5f);

        /* Exact fingertip offsets from sprite centers (verified against reference photo touchpoint (0.496, 0.452)):
         * SPR_ET_ALIEN (116x106): touchpoint at (+44.7, +39.1) from center;
         * SPR_ET_HUMAN (126x126): touchpoint at (-46.5, -48.4) from center! */
        int ax = cx - sep_x - (int)(44.7f * hscale + 0.5f);
        int ay = cy - sep_y - (int)(39.1f * hscale + 0.5f);
        int hx = cx + sep_x + (int)(46.5f * hscale + 0.5f);
        int hy = cy + sep_y + (int)(48.4f * hscale + 0.5f);
        g.draw_sprite_scaled(art::SPR_ET_ALIEN, ax, ay, hscale, hscale);
        g.draw_sprite_scaled(art::SPR_ET_HUMAN, hx, hy, hscale, hscale);

        /* Blazing Violet Cosmic Halo Ring + 4-Point Star-Cross Flare right between the fingertips! */
        int flare_r = 16 + (int)(res * 44.0f) + (int)(pulse * 18.0f);
        g.star_flare(cx, cy, flare_r, col::TEXT, col::VIOLET);
    }

    char hzb[10], b1[10], b2[10], b3[10];
    Canvas::fmt_hz(SoundEngine::norm_to_cutoff_hz(fc), hzb, sizeof(hzb));
    Canvas::fmt_pct(res, b1, sizeof(b1));
    Canvas::fmt_pct(drv, b2, sizeof(b2));
    Canvas::fmt_pct(kt,  b3, sizeof(b3));
    g.draw_knob_min(0, "CUT", hzb, col::ENC_BLUE);
    g.draw_knob_min(1, "RES", b1,  col::ENC_MINT);
    g.draw_knob_min(2, "DRV", b2,  col::ENC_WHITE);
    g.draw_knob_min(3, "KEY", b3,  col::ENC_CORAL);
}

/* ==================== VIEW 7: EQ & FX (CHOIR SILHOUETTES, SOLID BIRD DELAY, 3D REVERB ROOM, MOD BUS) ==================== */
static void draw_view_eq_fx(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "TONE", now_ms);
    static const char* ET[4] = {"EQ", "DLY", "RVB", "MOD"};
    draw_min_tabs(g, ET, 4, app.eq_tab, col::ENC_MINT);

    char b0[10], b1[10], b2[10], b3[10];
    if (app.eq_tab == 0) {
        /* Playful Minimalist 3-Person Choir Silhouette (Bass / Alto / Soprano)!
         * Strict Color Map: BLUE=LOW (Bass singer), MINT=MID (Alto singer with top bun),
         *                   WHITE=HIGH (Soprano singer), CORAL=FREQ (Stage track sliding Alto left/right!) */
        const int stage_y = 228;
        g.hline(14, stage_y, 212, col::GRID);

        bool singing = (app.sound.last_env_value() > 0.02f || app.peak_out_l > 0.02f || app.peak_out_r > 0.02f);
        float live_amp = singing ? dsp::clampf(app.sound.last_env_value() + 0.5f * (app.peak_out_l + app.peak_out_r), 0.1f, 1.0f) : 0.0f;

        /* CORAL (D = FREQ): Sliding stage rail positioning the middle Alto singer between Bass & Soprano! */
        const int rail_x0 = 74, rail_x1 = 166, rail_y = stage_y + 10;
        g.hline(rail_x0, rail_y, rail_x1 - rail_x0, col::ENC_CORAL);
        g.vline(rail_x0, rail_y - 3, 7, col::ENC_CORAL);
        g.vline(rail_x1, rail_y - 3, 7, col::ENC_CORAL);
        float mid_norm = dsp::clampf((app.eq_fx.eq_mid_hz - 250.0f) / 4250.0f, 0.0f, 1.0f);
        int mid_cx = rail_x0 + 18 + (int)(mid_norm * (float)(rail_x1 - rail_x0 - 36));
        g.fill_circle(mid_cx, rail_y, 3, col::ENC_CORAL);
        g.vline(mid_cx, stage_y, rail_y - stage_y, col::ENC_CORAL);

        /* Helper: Clean pure minimalist line-art choir singer silhouette (trapezoid robe + stole + head + bun, no arms!) */
        auto draw_singer = [&](int cx, float db, int base_h, int top_w, int bot_w, int head_r,
                               uint16_t col_s, bool has_bun) {
            float norm = dsp::clampf((db + 12.0f) / 24.0f, 0.0f, 1.0f);
            int robe_h = base_h + (int)(norm * 66.0f);
            int y_sh   = stage_y - robe_h;
            int hy     = y_sh - head_r - 5;

            /* Crisp minimalist trapezoid choir robe outline */
            int xl_t = cx - top_w / 2, xr_t = cx + top_w / 2;
            int xl_b = cx - bot_w / 2, xr_b = cx + bot_w / 2;
            g.hline(xl_t, y_sh, top_w, col_s);
            g.hline(xl_b, stage_y - 1, bot_w, col_s);
            g.line_thick(xl_t, y_sh, xl_b, stage_y - 1, col_s);
            g.line_thick(xr_t, y_sh, xr_b, stage_y - 1, col_s);

            /* Iconic vertical choir stole stripe down center of robe */
            int st_w = (top_w > 22) ? 8 : 6;
            g.vline(cx - st_w / 2, y_sh + 1, robe_h - 2, col_s);
            g.vline(cx + st_w / 2, y_sh + 1, robe_h - 2, col_s);

            /* Clean round head outline floating above shoulders */
            g.circle(cx, hy, head_r, col_s);
            g.circle(cx, hy, head_r - 1, col_s);
            if (has_bun) {
                int bun_r = 5;
                g.circle(cx, hy - head_r - bun_r + 1, bun_r, col_s);
                g.circle(cx, hy - head_r - bun_r + 1, bun_r - 1, col_s);
            }

            /* Expressive open 'O' singing mouth when notes play */
            if (singing) {
                int mr = 1 + (int)((0.35f + 0.65f * norm) * live_amp * 4.0f);
                g.circle(cx, hy + 3, mr, col_s);
                if (norm > 0.55f) {
                    int wy = hy - head_r - (has_bun ? 14 : 6);
                    g.line(cx - 5, wy, cx, wy - 3, col_s);
                    g.line(cx, wy - 3, cx + 5, wy, col_s);
                }
            }
        };

        /* BLUE (A = LOW): Deep Bass singer on left */
        draw_singer(42,     app.eq_fx.eq_low_db,  54, 26, 44, 13, col::ENC_BLUE,  false);
        /* MINT (B = MID): Alto singer with hair bun sliding along Coral FREQ track */
        draw_singer(mid_cx, app.eq_fx.eq_mid_db,  48, 22, 38, 12, col::ENC_MINT,  true);
        /* WHITE (C = HIGH): Soprano singer on right */
        draw_singer(198,    app.eq_fx.eq_high_db, 44, 20, 34, 11, col::ENC_WHITE, false);

        Canvas::fmt_signed((int32_t)app.eq_fx.eq_low_db,  b0, sizeof(b0));
        Canvas::fmt_signed((int32_t)app.eq_fx.eq_mid_db,  b1, sizeof(b1));
        Canvas::fmt_signed((int32_t)app.eq_fx.eq_high_db, b2, sizeof(b2));
        Canvas::fmt_hz(app.eq_fx.eq_mid_hz, b3, sizeof(b3));
        g.draw_knob_min(0, "LOW",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, "MID",  b1, col::ENC_MINT);
        g.draw_knob_min(2, "HIGH", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "FREQ", b3, col::ENC_CORAL);
    } else if (app.eq_tab == 1) {
        /* Delay: Minimalist Airline Flight-Route World Map <-> 3D Sphere Projection + Smaller Solid White Bird!
         * Strict Color Map: A(CYAN)=MIX (great-circle flight route arc + blue letter in beak),
         *                   B(ORANGE)=MS (city distance across world),
         *                   C(PINK)=FDBK (destination radar echo rings),
         *                   D(VIOLET)=SAT (map-to-sphere roundness: 0% flat projection -> 100% 3D globe!) */
        const float mix = app.eq_fx.delay_mix;
        const float ms  = app.eq_fx.delay_time;
        const float fb  = app.eq_fx.delay_fb;
        const float sat = dsp::clampf(app.eq_fx.tape_sat, 0.0f, 1.0f);

        const float gcx = 120.0f, gcy = 148.0f;
        const float flat_hw = 108.0f, flat_hh = 72.0f;
        const float sph_r   = 74.0f;

        /* Unified Map <-> 3D Sphere projector: u in [-1..+1] (lon), v in [-1..+1] (lat, +1=North)!
         * At sat=0: crisp flat rectangular airline map.
         * At sat=1: exact 3D tilted wireframe globe with circular limb & curved parallels/meridians! */
        auto proj_uv = [&](float u, float v, int& ox, int& oy) {
            float fx = gcx + u * flat_hw;
            float fy = gcy - v * flat_hh;
            float phi = v * (dsp::PI * 0.495f);
            float lam = u * (dsp::PI * 0.498f);
            float cphi = cosf(phi), sphi = sinf(phi);
            float clam = cosf(lam), slam = sinf(lam);
            float sx = gcx + sph_r * cphi * slam;
            /* Gentle downward equatorial curvature (zero at limb lam=+-pi/2 so outer edge stays a perfect circle!) */
            float sy = gcy - sph_r * sphi + 11.0f * cphi * clam;
            ox = (int)(fx + sat * (sx - fx) + 0.5f);
            oy = (int)(fy + sat * (sy - fy) + 0.5f);
        };

        /* Convert legacy map coords (0..220 x 0..152) cleanly into normalized (u, v) */
        auto proj_xy = [&](float mx, float my, int& ox, int& oy) {
            float u = (mx / 110.0f) - 1.0f;
            float v = 1.0f - (my / 76.0f);
            proj_uv(u, v, ox, oy);
        };

        /* 1. Latitude & Longitude flight-chart grid lines curving smoothly onto the sphere with SAT! */
        const uint16_t grid_faint = rgb565(30, 34, 48);
        for (int gi = -2; gi <= 2; gi++) {
            float v = (float)gi * 0.35f;
            int px = 0, py = 0;
            for (int s = 0; s <= 20; s++) {
                int sx, sy;
                proj_uv(-1.0f + 2.0f * ((float)s / 20.0f), v, sx, sy);
                if (s > 0) g.line(px, py, sx, sy, grid_faint);
                px = sx; py = sy;
            }
        }
        for (int gi = -2; gi <= 2; gi++) {
            float u = (float)gi * 0.38f;
            int px = 0, py = 0;
            for (int s = 0; s <= 18; s++) {
                int sx, sy;
                proj_uv(u, -1.0f + 2.0f * ((float)s / 18.0f), sx, sy);
                if (s > 0) g.line(px, py, sx, sy, grid_faint);
                px = sx; py = sy;
            }
        }

        /* VIOLET (D = SAT): Outer frame morphing smoothly from flat map rectangle -> 3D globe horizon ring! */
        uint16_t rim_col = (sat > 0.05f) ? col::ENC_CORAL : col::GRID;
        for (int side = 0; side < 2; side++) {
            float u = (side == 0) ? -1.0f : 1.0f;
            int px = 0, py = 0;
            for (int s = 0; s <= 24; s++) {
                int sx, sy;
                proj_uv(u, -1.0f + 2.0f * ((float)s / 24.0f), sx, sy);
                if (s > 0) g.line(px, py, sx, sy, rim_col);
                px = sx; py = sy;
            }
        }
        if (sat < 0.96f) {
            /* Top & bottom flat map edges shrink smoothly into the North & South poles as SAT -> 100%! */
            for (int side = 0; side < 2; side++) {
                float v = (side == 0) ? 1.0f : -1.0f;
                int px = 0, py = 0;
                for (int s = 0; s <= 16; s++) {
                    int sx, sy;
                    proj_uv(-1.0f + 2.0f * ((float)s / 16.0f), v, sx, sy);
                    if (s > 0) g.line(px, py, sx, sy, rim_col);
                    px = sx; py = sy;
                }
            }
        }

        /* 2. Minimalist Vector Continents projected onto the flat map / curved globe! */
        auto draw_poly = [&](const uint8_t* pts, int n, uint16_t c) {
            for (int i = 0; i < n; i++) {
                int j = (i + 1) % n;
                int x1, y1, x2, y2;
                proj_xy((float)pts[i * 2], (float)pts[i * 2 + 1], x1, y1);
                proj_xy((float)pts[j * 2], (float)pts[j * 2 + 1], x2, y2);
                g.line(x1, y1, x2, y2, c);
            }
        };
        static const uint8_t NA[] = {
            10,24, 34,18, 56,22, 66,34, 58,48, 52,58, 44,68, 48,74, 36,70, 26,56, 22,42, 12,34
        };
        static const uint8_t GL[] = { 70,12, 86,10, 84,26, 74,24 };
        static const uint8_t SA[] = {
            50,78, 66,82, 76,96, 68,118, 58,136, 54,132, 54,110, 46,94
        };
        static const uint8_t EU[] = {
            98,28, 114,18, 130,22, 134,36, 124,48, 108,50, 96,46, 98,36
        };
        static const uint8_t AF[] = {
            98,56, 118,56, 132,68, 136,84, 126,106, 116,120, 108,112, 104,90, 94,76
        };
        static const uint8_t AS[] = {
            134,20, 174,18, 202,28, 196,46, 184,64, 174,78, 162,70, 154,80, 146,66, 134,62, 132,42
        };
        static const uint8_t AU[] = {
            178,104, 200,104, 206,122, 194,132, 178,124
        };
        draw_poly(NA, 12, col::DIM);
        draw_poly(GL, 4,  col::GRID);
        draw_poly(SA, 8,  col::DIM);
        draw_poly(EU, 8,  col::DIM);
        draw_poly(AF, 9,  col::DIM);
        draw_poly(AS, 11, col::DIM);
        draw_poly(AU, 5,  col::DIM);

        /* ORANGE (B = MS): Two flight cities separate across the world as delay time (MS) grows! */
        float dist01 = dsp::clampf((ms - 0.04f) / 0.60f, 0.0f, 1.0f);
        float l_mx = 60.0f - dist01 * 34.0f;
        float l_my = 48.0f + dist01 * 8.0f;
        float r_mx = 112.0f + dist01 * 80.0f;
        float r_my = 42.0f + dist01 * 28.0f;
        int lx, ly, rx, ry;
        proj_xy(l_mx, l_my, lx, ly);
        proj_xy(r_mx, r_my, rx, ry);

        /* PINK (C = FDBK): Concentric destination radar/echo rings scaling with feedback */
        int n_rings = 1 + (int)(fb * 3.8f);
        for (int r = 1; r <= n_rings; r++) {
            g.circle(rx, ry, 5 + r * 5, (r == 1) ? col::ENC_WHITE : col::GRID);
        }

        /* City pin markers (Orange = MS) */
        g.fill_circle(lx, ly, 3, col::ENC_MINT);
        g.circle(lx, ly, 6, col::ENC_MINT);
        g.fill_circle(rx, ry, 3, col::ENC_MINT);

        /* CYAN (A = MIX): Great-circle curved dotted flight route arching between the two cities! */
        int arc_h = 16 + (int)(mix * 34.0f);
        int mid_x = (lx + rx) / 2;
        int mid_y = ((ly + ry) / 2) - arc_h;
        if (mid_y < 76) mid_y = 76;
        auto route_pt = [&](float u, int& ox, int& oy) {
            float mu = 1.0f - u;
            ox = (int)(mu * mu * (float)lx + 2.0f * mu * u * (float)mid_x + u * u * (float)rx);
            oy = (int)(mu * mu * (float)ly + 2.0f * mu * u * (float)mid_y + u * u * (float)ry);
        };
        if (mix > 0.02f) {
            for (int i = 1; i < 24; i += 2) {
                int ax, ay;
                route_pt((float)i / 24.0f, ax, ay);
                g.fill_circle(ax, ay, 1, col::ENC_BLUE);
            }
        }

        /* Bird perches completely STILL at Origin City when silent; soars along flight route on note play! */
        bool active_audio = (app.sound.last_env_value() > 0.02f || app.peak_out_l > 0.02f || app.peak_out_r > 0.02f);
        int bx = lx, by = ly - 8;
        int dir = 1;
        if (active_audio && mix > 0.01f) {
            float period_ms = dsp::clampf(ms * 1000.0f, 80.0f, 700.0f);
            float cycle = (float)now_ms / period_ms;
            int leg = (int)cycle;
            float t = cycle - (float)leg;
            bool going_right = ((leg & 1) == 0);
            float u = going_right ? t : (1.0f - t);
            dir = going_right ? 1 : -1;
            route_pt(u, bx, by);
            by -= 7;
        }

        /* Smaller, crisp SOLID WHITE filled bird silhouette (NO blurple contrails!) carrying BLUE letter in beak! */
        /* Plump songbird body + round chest + round head */
        g.fill_circle(bx,           by + 1, 3, col::TEXT);
        g.fill_circle(bx + dir * 2, by,     3, col::TEXT);
        g.fill_circle(bx + dir * 4, by - 3, 2, col::TEXT);
        /* Solid flared tail tapering down-back */
        g.line_thick(bx - dir * 1, by + 1, bx - dir * 7, by + 4, col::TEXT);
        g.line_thick(bx - dir * 1, by + 2, bx - dir * 6, by + 5, col::TEXT);
        g.line(bx - dir * 3, by + 2, bx - dir * 7, by + 3, col::TEXT);
        /* Sharp pointed beak & crisp dark eye dot */
        g.line(bx + dir * 5, by - 3, bx + dir * 8, by - 3, col::TEXT);
        g.pixel(bx + dir * 6, by - 2, col::TEXT);
        g.pixel(bx + dir * 4, by - 3, col::BG);

        if (mix > 0.02f) {
            int ex = (dir > 0) ? (bx + 8) : (bx - 15);
            int ey = by - 5;
            g.stroke_rect(ex, ey, 7, 5, col::ENC_BLUE);
            g.line(ex, ey, ex + 3, ey + 2, col::ENC_BLUE);
            g.line(ex + 6, ey, ex + 3, ey + 2, col::ENC_BLUE);
        }

        Canvas::fmt_pct(mix, b0, sizeof(b0));
        Canvas::fmt_int((int32_t)(ms * 1000.0f), b1, sizeof(b1));
        Canvas::fmt_pct(fb,  b2, sizeof(b2));
        Canvas::fmt_pct(sat, b3, sizeof(b3));
        g.draw_knob_min(0, "MIX",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, "MS",   b1, col::ENC_MINT);
        g.draw_knob_min(2, "FDBK", b2, col::ENC_WHITE);
        g.draw_knob_min(3, "SAT",  b3, col::ENC_CORAL);
    } else if (app.eq_tab == 2) {
        /* Cleaned-Up Iconic 3D Perspective Reverb Room with Furniture!
         * Strict Color Map: BLUE=RVB (clean acoustic arcs), MINT=SIZE (3D room depth),
         *                   WHITE=SAT (vintage speaker + sofa + warmth), CORAL=OUT (glowing ceiling bulb) */
        const float rvb  = app.eq_fx.reverb_mix;
        const float size = app.eq_fx.reverb_size;
        const float sat  = app.eq_fx.tape_sat;
        const float outg = app.patch.master_gain;

        /* Pure Minimalist 3D Perspective Reverb Room with TRUE Depth Scaling for Furniture!
         * As SIZE increases, the back wall recedes AND the speaker, sofa, and picture shrink proportionally! */
        const int ox0 = 18, oy0 = 60, ox1 = 222, oy1 = 242;
        int bw = 148 - (int)(size * 84.0f);  /* 148 (close) .. 64 (far!) */
        int bh = 120 - (int)(size * 64.0f);  /* 120 (close) .. 56 (far!) */
        int bx0 = 120 - bw / 2;
        int by0 = 152 - bh / 2;
        int bx1 = bx0 + bw;
        int by1 = by0 + bh;
        float ps = (float)bw / 148.0f;       /* True 1-point perspective scale: 1.00 -> 0.43! */

        /* ORANGE (B = SIZE): Crisp 3D room perspective wireframe */
        g.stroke_rect(ox0, oy0, ox1 - ox0, oy1 - oy0, col::ENC_MINT);
        g.stroke_rect(bx0, by0, bw, bh, col::ENC_MINT);
        g.line(ox0, oy0, bx0, by0, col::ENC_MINT);
        g.line(ox1, oy0, bx1, by0, col::ENC_MINT);
        g.line(ox0, oy1, bx0, by1, col::ENC_MINT);
        g.line(ox1, oy1, bx1, by1, col::ENC_MINT);

        /* Perspective-scaled back-wall framed picture */
        int fw = (int)(34.0f * ps + 0.5f);
        int fh = (int)(18.0f * ps + 0.5f);
        if (fw >= 10 && fh >= 6) {
            g.stroke_rect(120 - fw / 2, by0 + (int)(10.0f * ps) + 2, fw, fh, col::GRID);
        }

        /* PINK (C = SAT): Perspective-scaled Vintage Hi-Fi Speaker (left) & Cozy Sofa (right)! */
        int sp_w = (int)(22.0f * ps + 0.5f); if (sp_w < 9)  sp_w = 9;
        int sp_h = (int)(36.0f * ps + 0.5f); if (sp_h < 14) sp_h = 14;
        int spx = bx0 + (int)(10.0f * ps) + 2;
        int spy = by1 - sp_h;
        g.stroke_rect(spx, spy, sp_w, sp_h, col::ENC_WHITE);
        int woofer_r = (int)((5.0f + sat * 2.4f) * ps + 0.5f);
        if (woofer_r < 2) woofer_r = 2;
        if (woofer_r > (sp_w / 2) - 1) woofer_r = (sp_w / 2) - 1;
        g.circle(spx + sp_w / 2, spy + (sp_h * 64) / 100, woofer_r, col::ENC_WHITE);
        g.fill_circle(spx + sp_w / 2, spy + (sp_h * 24) / 100, (ps > 0.7f) ? 2 : 1, col::ENC_WHITE);
        if (sat > 0.08f) {
            int sw = (int)((3.0f + sat * 12.0f) * ps + 0.5f);
            if (sw < 2) sw = 2;
            g.line(spx + sp_w + 2, spy + sp_h / 4,       spx + sp_w + 2 + sw, spy + sp_h / 4 - 2,       col::ENC_WHITE);
            g.line(spx + sp_w + 2, spy + sp_h / 2,       spx + sp_w + 2 + sw, spy + sp_h / 2,           col::ENC_WHITE);
            g.line(spx + sp_w + 2, spy + (sp_h * 3) / 4, spx + sp_w + 2 + sw, spy + (sp_h * 3) / 4 + 2, col::ENC_WHITE);
        }

        int sf_w  = (int)(40.0f * ps + 0.5f); if (sf_w < 16) sf_w = 16;
        int sf_bh = (int)(10.0f * ps + 0.5f); if (sf_bh < 4) sf_bh = 4;
        int sf_sh = (int)(10.0f * ps + 0.5f); if (sf_sh < 4) sf_sh = 4;
        int sf_lg = (int)(5.0f * ps + 0.5f);  if (sf_lg < 2) sf_lg = 2;
        int sfx = bx1 - sf_w - (int)(10.0f * ps) - 2;
        int sfy = by1 - sf_sh - sf_lg;
        if (sfx > spx + sp_w + 4) {
            g.stroke_rect(sfx + 2, sfy - sf_bh + 1, sf_w - 4, sf_bh, col::ENC_WHITE);
            g.stroke_rect(sfx,     sfy,             sf_w,     sf_sh, col::ENC_WHITE);
            g.vline(sfx + 2,        sfy + sf_sh, sf_lg, col::ENC_WHITE);
            g.vline(sfx + sf_w - 3, sfy + sf_sh, sf_lg, col::ENC_WHITE);
        }

        /* CYAN (A = RVB): Clean directional acoustic wave arcs radiating from speaker */
        int n_waves = (int)(rvb * 5.2f);
        const int orig_x = spx + sp_w;
        const int orig_y = spy + sp_h / 2;
        for (int w = 1; w <= n_waves; w++) {
            float rad = (8.0f + (float)w * (8.0f + size * 8.0f)) * (0.55f + 0.45f * ps);
            int px_a = 0, py_a = 0;
            bool first = true;
            for (int deg = -55; deg <= 45; deg += 10) {
                float a = (float)deg * (dsp::PI / 180.0f);
                int ax = orig_x + (int)(cosf(a) * rad);
                int ay = orig_y + (int)(sinf(a) * rad);
                if (ax < ox1 - 4 && ay > oy0 + 4 && ay < oy1 - 4) {
                    if (!first) g.line(px_a, py_a, ax, ay, col::ENC_BLUE);
                    px_a = ax; py_a = ay; first = false;
                } else {
                    first = true;
                }
            }
        }

        /* VIOLET (D = OUT): Clean crisp ceiling light bulb scaling smoothly with perspective! */
        int lx = 120;
        int cord_len = 14 + (int)(size * 12.0f);
        int ly = oy0 + cord_len;
        int bulb_r = (int)((3.0f + outg * 3.0f) * (0.65f + 0.35f * ps) + 0.5f);
        if (bulb_r < 2) bulb_r = 2;
        g.vline(lx, oy0, cord_len, col::DIM);
        g.fill_circle(lx, ly + bulb_r, bulb_r, col::ENC_CORAL);
        int ray_len = 4 + (int)(outg * 12.0f) + (int)((app.peak_out_l + app.peak_out_r) * 6.0f);
        for (int k = 0; k < 6; k++) {
            float a = (float)k * (dsp::PI / 5.0f);
            int rx1 = lx + (int)(cosf(a) * (float)(bulb_r + 3));
            int ry1 = (ly + bulb_r) + (int)(sinf(a) * (float)(bulb_r + 3));
            int rx2 = lx + (int)(cosf(a) * (float)(bulb_r + 3 + ray_len));
            int ry2 = (ly + bulb_r) + (int)(sinf(a) * (float)(bulb_r + 3 + ray_len));
            g.line(rx1, ry1, rx2, ry2, col::ENC_CORAL);
        }

        Canvas::fmt_pct(rvb,  b0, sizeof(b0));
        Canvas::fmt_pct(size, b1, sizeof(b1));
        Canvas::fmt_pct(sat,  b2, sizeof(b2));
        Canvas::fmt_pct(outg, b3, sizeof(b3));
        g.draw_knob_min(0, "RVB",  b0, col::ENC_BLUE);
        g.draw_knob_min(1, "SIZE", b1, col::ENC_MINT);
        g.draw_knob_min(2, "SAT",  b2, col::ENC_WHITE);
        g.draw_knob_min(3, "OUT",  b3, col::ENC_CORAL);
    } else {
        /* TONE > MOD: Playful, Note-Reactive Surreal Visuals for all 6 Stereo FX!
         *   CHOR = Infinity-Mirror Side-Profile Heads   PHAS = UFO Abducting a Cow
         *   FLNG = Salon Hairdryer vs Sitting Dog       TREM = Spin-Cycle Washing Machine
         *   CRSH = Pixelating 16-Bit Princess Zelda     DRIV = Angled Toaster in a Bathtub
         * Strict Color Map: CYAN(A)=FX, ORANGE(B)=RATE/SR/TONE, PINK(C)=DPTH/BITS/GAIN, VIOLET(D)=MIX
         * All 6 scenes use calm dt-integrated visual phase accumulators (~0.15-0.80 Hz) so high
         * knob settings NEVER outrun the ~25-30 Hz TFT refresh! */
        const bool retro = (app.settings.ui_style == STYLE_RETRO);
        const ModFxParams& mp = app.mod_fx;
        const int ft = ((int)mp.type < (int)MODFX_COUNT) ? (int)mp.type : 0;
        const float rate  = dsp::clampf(mp.rate,  0.0f, 1.0f);
        const float depth = dsp::clampf(mp.depth, 0.0f, 1.0f);
        const float mix   = dsp::clampf(mp.mix,   0.0f, 1.0f);

        /* Smooth clamped delta-time & dedicated calm visual phases (immune to fast audio LFO aliasing!) */
        static uint32_t s_mod_last_ms   = 0u;
        static float    s_chorus_ph     = 0.0f;
        static float    s_ufo_ph        = 0.0f;
        static float    s_beam_ph       = 0.0f;
        static float    s_cow_kick_ph   = 0.0f;
        static float    s_wind_ph       = 0.0f;
        static float    s_wash_water_ph = 0.0f;
        static float    s_wash_drum_ph  = 0.0f;
        static float    s_wash_spin_bl  = 0.0f;
        static float    s_tub_ph        = 0.0f;
        static float    s_zap_ph        = 0.0f;
        static bool     s_zelda_inited  = false;
        static uint32_t s_zelda_seq     = 0u;
        static int      s_zelda_hearts  = 3;
        static uint32_t s_zelda_hit_ms  = 0u;

        float dt = 0.033f;
        if (s_mod_last_ms != 0u && now_ms >= s_mod_last_ms) {
            uint32_t dms = now_ms - s_mod_last_ms;
            if (dms > 100u) dms = 100u;
            dt = (float)dms * 0.001f;
        }
        s_mod_last_ms = now_ms;

        /* Live Note & Audio Reactivity: responds directly to played keys, MIDI, sequencer & audio peak! */
        uint8_t hit_note = 60u;
        float   hit_env  = 0.0f;
        app.sound.get_latest_note_info(hit_note, hit_env);
        const float audio_lvl = dsp::clampf((app.peak_out_l > app.peak_out_r ? app.peak_out_l : app.peak_out_r) * 1.55f, 0.0f, 1.0f);
        const float react     = (hit_env > audio_lvl) ? hit_env : audio_lvl;
        const float pitch01   = dsp::clampf(((float)hit_note - 48.0f) / 36.0f, 0.0f, 1.0f);

        auto wrap01 = [](float v) -> float {
            v = fmodf(v, 1.0f);
            return (v < 0.0f) ? (v + 1.0f) : v;
        };
        if (ft != MODFX_CRUSH) s_zelda_inited = false;

        static const char* FX_FULL[MODFX_COUNT]  = {"JUNO CHORUS", "OPTICAL PHASER", "TAPE FLANGER", "STEREO TREMOLO", "LO-FI CRUSH", "PEDAL DRIVE"};
        static const char* FX_SHORT[MODFX_COUNT] = {"CHOR", "PHAS", "FLNG", "TREM", "CRSH", "DRIV"};
        g.text_center(120, 44, FX_FULL[ft], (mix > 0.01f) ? col::ENC_BLUE : col::DIM, 1);

        const int cx = 120;

        if (ft == MODFX_CHORUS) {
            /* 1. JUNO CHORUS: Infinity-Mirror Side-Profile Heads!
             *    VIOLET(D)=MIX number of receding smaller heads behind & to the right,
             *    PINK(C)=DPTH how far back each receding head sits (infinity depth!),
             *    ORANGE(B)=RATE how wide open each head's hinged mouth is,
             *    NOTES=smoothly opens mouths wider & ripples down the infinity mirror! */
            s_chorus_ph = wrap01(s_chorus_ph + dt * (0.14f + rate * 0.22f));

            static const int8_t HEAD_UP_X[22] = {
                 10,  18,  22,  20,  20,  27,  28,  22,  20,  22,  19,
                 11,   0, -13, -24, -30, -30, -25, -18, -19,   4,   4
            };
            static const int8_t HEAD_UP_Y[22] = {
                 11,  11,   9,   6,   3,   2,  -1, -10, -15, -22, -30,
                -37, -40, -39, -32, -20,  -5,   9,  21,  36,  36,  26
            };
            static const int8_t HEAD_JAW_X[7] = { 10, 17, 22, 20, 22, 18, 10 };
            static const int8_t HEAD_JAW_Y[7] = { 23, 24, 21, 17, 14, 12, 11 };

            auto draw_profile_head = [&](float hx, float hy, float sc, float mouth01,
                                         uint16_t fill_c, uint16_t out_c, bool draw_eye) {
                int16_t px[29], py[29];
                for (int i = 0; i < 22; i++) {
                    px[i] = (int16_t)(hx + (float)HEAD_UP_X[i] * sc + 0.5f);
                    py[i] = (int16_t)(hy + (float)HEAD_UP_Y[i] * sc + 0.5f);
                }
                /* Rotate hinged lower jaw smoothly downward around TMJ pivot (2, 8) */
                const float piv_x = 2.0f, piv_y = 8.0f;
                const float ang = dsp::clampf(mouth01, 0.0f, 1.0f) * 0.44f;
                const float ca = cosf(ang), sa = sinf(ang);
                for (int i = 0; i < 7; i++) {
                    float rx = (float)HEAD_JAW_X[i] - piv_x;
                    float ry = (float)HEAD_JAW_Y[i] - piv_y;
                    float nx = piv_x + rx * ca - ry * sa;
                    float ny = piv_y + rx * sa + ry * ca;
                    px[22 + i] = (int16_t)(hx + nx * sc + 0.5f);
                    py[22 + i] = (int16_t)(hy + ny * sc + 0.5f);
                }
                g.fill_poly(px, py, 29, fill_c);
                g.stroke_poly(px, py, 29, out_c, (sc > 0.90f));

                if (draw_eye) {
                    int bx0 = (int)(hx + 10.0f * sc);
                    int by0 = (int)(hy - 13.0f * sc);
                    int bx1 = (int)(hx + 17.0f * sc);
                    int by1 = (int)(hy - 14.0f * sc);
                    g.line(bx0, by0, bx1, by1, out_c);
                    g.fill_circle((int)(hx + 14.0f * sc), (int)(hy - 9.0f * sc), (sc > 0.92f) ? 2 : 1, out_c);
                    /* Subtle ear contour */
                    int ex = (int)(hx - 7.0f * sc);
                    int ey = (int)(hy - 2.0f * sc);
                    int eh = (int)(7.0f * sc);
                    if (eh >= 3) {
                        g.line(ex, ey - eh, ex - 3, ey - eh / 2, out_c);
                        g.line(ex - 3, ey - eh / 2, ex - 3, ey + eh / 2, out_c);
                        g.line(ex - 3, ey + eh / 2, ex + 1, ey + eh, out_c);
                    }
                }
            };

            /* Number of receding heads controlled by VIOLET (MIX): 1 at 0% -> 6 at 100% */
            const int n_heads = (mix > 0.02f) ? (1 + (int)(mix * 5.0f + 0.5f)) : 1;
            /* Depth spacing & perspective shrink controlled by PINK (DPTH) */
            const float step_x = 9.0f + depth * 17.0f;          /* 9..26 px back & right */
            const float step_y = -(1.5f + depth * 4.5f);        /* subtle upward vanishing line */
            const float sc_mul = 0.92f - depth * 0.06f;         /* each head behind is smaller */
            const float base_sc = 1.18f;

            /* Auto-center the infinity chain horizontally inside 240 px canvas */
            const float span_x = (float)(n_heads - 1) * step_x;
            float x0 = 114.0f - span_x * 0.48f;
            if (x0 < 52.0f) x0 = 52.0f;
            const float y0 = 166.0f + (float)(n_heads - 1) * (1.0f + depth * 1.8f);

            static const uint16_t HEAD_FILL[6] = {
                rgb565(8, 24, 34), rgb565(30, 8, 22), rgb565(26, 8, 30),
                rgb565(20, 8, 34), rgb565(14, 8, 28), rgb565(10, 6, 20)
            };
            static const uint16_t HEAD_OUT[6] = {
                col::ENC_BLUE, col::ENC_WHITE, rgb565(228, 86, 212),
                col::ENC_CORAL, rgb565(138, 76, 214), rgb565(96, 52, 162)
            };

            /* Draw back-to-front so each front head cleanly overlaps the smaller ones behind & right */
            for (int i = n_heads - 1; i >= 0; i--) {
                float sc = base_sc;
                for (int k = 0; k < i; k++) sc *= sc_mul;
                float hx = x0 + (float)i * step_x;
                float hy = y0 + (float)i * step_y;
                /* ORANGE (RATE) controls mouth opening + calm breathing + note-reactive wide open ripple! */
                float breath = sinf(s_chorus_ph * dsp::TWO_PI - (float)i * 0.55f) * 0.05f * (0.25f + rate);
                float note_open = react * (0.36f * (1.0f - (float)i * 0.09f));
                float mouth = dsp::clampf(rate * 0.80f + note_open + breath, 0.0f, 1.0f);
                draw_profile_head(hx, hy, sc, mouth, HEAD_FILL[i], HEAD_OUT[i], (i <= 2));
            }

        } else if (ft == MODFX_PHASER) {
            /* 2. OPTICAL PHASER: UFO Abducting a Cow (Calm Screen-Friendly Timing)!
             *    ORANGE(B)=RATE gentle saucer sway & rim light chase,
             *    PINK(C)=DPTH speed/rate of the moving horizontal tractor-beam lines,
             *    VIOLET(D)=MIX beam cone width & abduction altitude,
             *    NOTES=tractor beam brightens & cow bounces/kicks legs cleanly (NO tail sparkle)! */
            s_ufo_ph  = wrap01(s_ufo_ph  + dt * (0.12f + rate  * 0.30f));  /* 0.12..0.42 Hz calm wobble */
            s_beam_ph = wrap01(s_beam_ph + dt * (0.16f + depth * 0.58f));  /* 0.16..0.74 Hz DPTH beam lines! */
            if (react > 0.06f) {
                s_cow_kick_ph = wrap01(s_cow_kick_ph + dt * 1.45f);        /* calm readable leg kick */
            }

            const float sway = sinf(s_ufo_ph * dsp::TWO_PI) * (7.0f + rate * 9.0f);
            const int   ux   = cx + (int)sway;
            const int   uy   = 84;

            /* Rolling pasture horizon + grass tufts */
            for (int x = 16; x <= 224; x += 2) {
                int hy = 224 + (int)(sinf((float)x * 0.032f) * 5.0f);
                g.pixel(x, hy, col::DIM);
                g.pixel(x + 1, hy, col::DIM);
            }
            for (int t = 0; t < 5; t++) {
                int gx = 32 + t * 44;
                g.line(gx, 224, gx - 3, 218, col::GRID);
                g.line(gx, 224, gx + 3, 219, col::GRID);
            }

            /* VIOLET (MIX) Tractor Beam Cone + 4 Horizontal Moving Beam Lines (speed = PINK DPTH!) */
            if (mix > 0.03f) {
                int bot_w = 24 + (int)(mix * 58.0f);
                uint16_t bc = (react > 0.12f) ? col::ENC_BLUE : col::ENC_CORAL;
                g.line(ux - 16, uy + 10, ux - bot_w, 224, bc);
                g.line(ux + 16, uy + 10, ux + bot_w, 224, bc);
                if (react > 0.12f) {
                    g.line(ux - 12, uy + 10, ux - bot_w + 8, 224, col::ENC_CORAL);
                    g.line(ux + 12, uy + 10, ux + bot_w - 8, 224, col::ENC_CORAL);
                }
                for (int r = 0; r < 4; r++) {
                    float u = wrap01(1.0f - s_beam_ph + (float)r * 0.25f);
                    int ry = (uy + 16) + (int)(u * 124.0f);
                    int rw = 16 + (int)(u * (float)(bot_w - 14));
                    uint16_t rc = (r & 1) ? col::ENC_WHITE : col::ENC_CORAL;
                    g.hline(ux - rw + 4, ry, (rw - 4) * 2, rc);
                    g.fill_circle(ux - rw + 3, ry, 1, col::ENC_MINT);
                    g.fill_circle(ux + rw - 3, ry, 1, col::ENC_MINT);
                }
            }

            /* Bewildered Little Cow floating upward with MIX + clean leg kick on notes (NO sparkle!) */
            {
                float lift = mix * (0.45f + 0.55f * depth) * 76.0f + react * (14.0f + pitch01 * 12.0f);
                int cow_x  = ux + (int)(sinf(s_ufo_ph * dsp::TWO_PI) * (mix * 6.0f));
                int cow_y  = 208 - (int)lift;
                if (cow_y < 122) cow_y = 122;
                bool flip  = (mix > 0.74f && depth > 0.55f);
                int  kick  = (react > 0.08f) ? (int)(sinf(s_cow_kick_ph * dsp::TWO_PI) * 5.0f) : 0;
                int  dir   = flip ? -1 : 1;

                /* Plump white cow body + iconic dark spots */
                g.fill_rrect(cow_x - 16, cow_y - 9, 32, 18, 5, col::TEXT);
                g.fill_rect(cow_x - 8, cow_y - 5, 7, 6, col::BG);
                g.fill_rect(cow_x + 4, cow_y - 1, 6, 6, col::BG);
                /* Cow head & pink snout */
                int hx = cow_x - 20;
                int hy = cow_y - 4 * dir;
                g.fill_rrect(hx - 6, hy - 6, 13, 12, 3, col::TEXT);
                g.fill_rrect(hx - 9, hy - 1, 7, 6, 2, col::ENC_WHITE);
                g.pixel(hx - 3, hy - 3 * dir, col::BG);
                /* Tiny horns */
                g.line(hx - 2, hy - 6 * dir, hx - 5, hy - 11 * dir, col::ENC_MINT);
                g.line(hx + 3, hy - 6 * dir, hx + 5, hy - 11 * dir, col::ENC_MINT);
                /* 4 dangling kicking legs */
                g.line_thick(cow_x - 11, cow_y + 8 * dir, cow_x - 13 + kick, cow_y + 18 * dir, col::TEXT);
                g.line_thick(cow_x - 5,  cow_y + 8 * dir, cow_x - 4  - kick, cow_y + 18 * dir, col::TEXT);
                g.line_thick(cow_x + 6,  cow_y + 8 * dir, cow_x + 7  + kick, cow_y + 18 * dir, col::TEXT);
                g.line_thick(cow_x + 12, cow_y + 8 * dir, cow_x + 14 - kick, cow_y + 18 * dir, col::TEXT);
                /* Swishing tail */
                g.line(cow_x + 16, cow_y - 2 * dir, cow_x + 23, cow_y + (4 + kick) * dir, col::TEXT);
            }

            /* Retro Flying Saucer (UFO) at top */
            {
                g.circle(ux, uy - 5, 16, col::ENC_BLUE);
                g.fill_rect(ux - 18, uy - 4, 37, 16, col::BG);
                g.fill_rrect(ux - 34, uy - 4, 68, 13, 6, rgb565(24, 36, 48));
                g.stroke_rrect(ux - 34, uy - 4, 68, 13, 6, col::TEXT);
                int chase = (int)(s_ufo_ph * 5.0f) % 5;
                for (int l = 0; l < 5; l++) {
                    int lx = ux - 24 + l * 12;
                    bool lit = (l == chase) || (react > 0.25f && ((l + chase) & 1) == 0);
                    g.fill_circle(lx, uy + 2, lit ? 3 : 2, lit ? col::ENC_MINT : col::DIM);
                }
            }

        } else if (ft == MODFX_FLANGER) {
            /* 3. TAPE FLANGER: Sleek Salon Hairdryer Blasting a Sitting Dog!
             *    ORANGE(B)=RATE calm airflow ribbon speed & heater coil glow,
             *    PINK(C)=DPTH dog's floppy ear & tail whipped back into the wind,
             *    VIOLET(D)=MIX air-blast output cone spread radius (NO floating circles!),
             *    NOTES=boosts airflow ribbons & whips ear/tail back cleanly! */
            s_wind_ph = wrap01(s_wind_ph + dt * (0.20f + rate * 0.45f)); /* 0.20..0.65 Hz calm flow! */
            const float blow = (0.15f + 0.85f * mix) * (0.25f + 0.75f * depth) + react * 0.40f;

            /* Floor rail */
            g.hline(14, 218, 212, col::GRID);

            /* Helper to draw scaled vector polygons cleanly */
            auto draw_vec_poly = [&](const int8_t* vx, const int8_t* vy, int n,
                                     float ox, float oy, float sc, uint16_t fill_c, uint16_t out_c, bool thick) {
                int16_t px[32], py[32];
                for (int i = 0; i < n; i++) {
                    px[i] = (int16_t)(ox + (float)vx[i] * sc + 0.5f);
                    py[i] = (int16_t)(oy + (float)vy[i] * sc + 0.5f);
                }
                g.fill_poly(px, py, n, fill_c);
                g.stroke_poly(px, py, n, out_c, thick);
            };

            /* 1) VIOLET (MIX) Output Air-Blast Cone fanning outward from Hairdryer Nozzle! */
            const float hd_ox = 48.0f, hd_oy = 152.0f, hd_sc = 1.00f;
            {
                const int noz_x  = (int)(hd_ox + 35.0f * hd_sc); /* ~83 */
                const int noz_y  = (int)hd_oy;
                const int cone_l = 48 + (int)(mix * 88.0f + react * 14.0f); /* reaches up to x=220 */
                int x1 = noz_x + cone_l;
                if (x1 > 220) x1 = 220;
                const float r_start = 10.0f;
                const float r_end   = 11.0f + mix * 56.0f + react * 8.0f; /* MIX directly drives cone radius! */
                int y_top1 = noz_y - (int)r_end;
                int y_bot1 = noz_y + (int)r_end;
                if (y_top1 < 64)  y_top1 = 64;
                if (y_bot1 > 217) y_bot1 = 217;

                /* Subtle translucent dark violet cone interior tint + crisp diverging cone rays */
                if (mix > 0.02f || react > 0.06f) {
                    int16_t cxp[4] = { (int16_t)noz_x, (int16_t)x1, (int16_t)x1, (int16_t)noz_x };
                    int16_t cyp[4] = { (int16_t)(noz_y - (int)r_start), (int16_t)y_top1, (int16_t)y_bot1, (int16_t)(noz_y + (int)r_start) };
                    g.fill_poly(cxp, cyp, 4, rgb565(18, 8, 30));
                    uint16_t ray_c = (react > 0.14f) ? col::ENC_BLUE : col::ENC_CORAL;
                    g.line(noz_x, noz_y - (int)r_start, x1, y_top1, ray_c);
                    g.line(noz_x, noz_y + (int)r_start, x1, y_bot1, ray_c);
                }

                /* 4 Calm Wavy Airflow Ribbons streaming smoothly inside the cone */
                for (int l = 0; l < 4; l++) {
                    float frac = ((float)l - 1.5f) / 1.85f; /* -0.81 .. +0.81 inside cone */
                    uint16_t wc = (mix <= 0.02f && react <= 0.05f) ? col::GRID
                                : ((l == 1 || l == 2) ? col::ENC_WHITE : col::ENC_CORAL);
                    int px = noz_x + 2;
                    int py = noz_y + (int)(frac * r_start);
                    for (int s = 1; s <= 14; s++) {
                        float u = (float)s / 14.0f;
                        int sx = noz_x + 2 + (int)(u * (float)(x1 - noz_x - 4));
                        float half_h = r_start + (r_end - r_start) * u;
                        float wave = sinf(u * 7.0f - s_wind_ph * dsp::TWO_PI * 2.0f + (float)l * 1.1f) * (2.0f + depth * 4.5f) * u;
                        int sy = dsp::clampi(noz_y + (int)(frac * half_h + wave), 65, 216);
                        g.line(px, py, sx, sy, wc);
                        px = sx; py = sy;
                    }
                }
            }

            /* 2) Clean SVG-Style Salon Hairdryer Silhouette on Left (CYAN + ORANGE coils) */
            {
                static const int8_t HD_BX[15] = { -34,-31,-22, -6, 12, 24, 24, 12, -4, -6,-13,-24,-18,-28,-34 };
                static const int8_t HD_BY[15] = {  -8,-15,-19,-19,-15,-12, 12, 15, 18, 18, 44, 44, 17, 14,  8 };
                static const int8_t HD_NX[4]  = {  24, 34, 34, 24 };
                static const int8_t HD_NY[4]  = { -13,-11, 11, 13 };
                /* Power cord curving down from pistol handle */
                g.quad_bezier((int)hd_ox - 19, (int)hd_oy + 44, (int)hd_ox - 26, (int)hd_oy + 60, (int)hd_ox - 40, 217, col::DIM, false);
                draw_vec_poly(HD_BX, HD_BY, 15, hd_ox, hd_oy, hd_sc, rgb565(12, 28, 38), col::ENC_BLUE, true);
                draw_vec_poly(HD_NX, HD_NY,  4, hd_ox, hd_oy, hd_sc, rgb565(20, 38, 50), col::TEXT,     false);
                /* Glowing ORANGE (RATE) Heater Coils inside nozzle */
                uint16_t coil_c = (mix > 0.04f || react > 0.08f)
                                ? ((rate > 0.55f) ? col::ENC_MINT : col::AMBER) : col::DIM;
                g.hline((int)hd_ox + 26, (int)hd_oy - 6, 6, coil_c);
                g.hline((int)hd_ox + 26, (int)hd_oy,     6, coil_c);
                g.hline((int)hd_ox + 26, (int)hd_oy + 6, 6, coil_c);
                /* Rear intake vents + pink grip trigger */
                for (int v = 0; v < 4; v++) g.hline((int)hd_ox - 30, (int)hd_oy - 7 + v * 5, 7, col::DIM);
                g.fill_rect((int)hd_ox - 10, (int)hd_oy + 22, 5, 7, col::ENC_WHITE);
            }

            /* 3) Clean SVG-Style Sitting Dog Side Profile on Right! */
            {
                static const int8_t DOG_X[27] = {
                    -28,-27,-17,-13, -6,  3,  8, 12, 22, 29, 30, 24, 14,  2,  2,  8,
                     -1, -4,-16,-17,-11,-10,-14,-14,-16,-25,-28
                };
                static const int8_t DOG_Y[27] = {
                    -21,-25,-27,-33,-37,-36,-29,-18, -2, 12, 22, 30, 33, 33, 29, 26,
                     27, 33, 33, 29, 27,  9, -4,-14,-17,-18,-19
                };
                const float dog_sc = 1.16f;
                const float dog_ox = 158.0f + blow * 3.0f;
                const float dog_oy = 217.0f - 33.0f * dog_sc; /* paws flush on y=217 floor! */

                draw_vec_poly(DOG_X, DOG_Y, 27, dog_ox, dog_oy, dog_sc, rgb565(28, 26, 36), col::TEXT, false);
                /* Inner thigh curve + front leg seam so sitting anatomy reads unmistakably! */
                g.quad_bezier((int)(dog_ox + 4.0f * dog_sc),  (int)(dog_oy + 22.0f * dog_sc),
                              (int)(dog_ox + 15.0f * dog_sc), (int)(dog_oy + 6.0f * dog_sc),
                              (int)(dog_ox + 26.0f * dog_sc), (int)(dog_oy + 20.0f * dog_sc), col::DIM, false);
                g.vline((int)(dog_ox - 4.0f * dog_sc), (int)(dog_oy + 8.0f * dog_sc), (int)(19.0f * dog_sc), col::DIM);
                /* Cyan wet nose, wind-squint eye, orange collar */
                g.fill_circle((int)(dog_ox - 27.0f * dog_sc), (int)(dog_oy - 23.0f * dog_sc), 2, col::ENC_BLUE);
                g.line((int)(dog_ox - 13.0f * dog_sc), (int)(dog_oy - 29.0f * dog_sc),
                       (int)(dog_ox - 8.0f * dog_sc),  (int)(dog_oy - 27.0f * dog_sc), col::TEXT);
                g.line_thick((int)(dog_ox - 13.0f * dog_sc), (int)(dog_oy - 15.0f * dog_sc),
                             (int)(dog_ox + 9.0f * dog_sc),  (int)(dog_oy - 21.0f * dog_sc), col::ENC_MINT);

                /* Long Floppy Hot-Pink Ear whipped back smoothly by PINK (DPTH) + NOTES! */
                const float whip = depth * 0.85f + react * 0.35f;
                const float flt  = sinf(s_wind_ph * dsp::TWO_PI * 2.0f) * (1.8f + depth * 3.0f);
                const float ear_ext = 10.0f + whip * 28.0f;
                const float ear_lift = -26.0f - whip * 10.0f + flt;
                int16_t ex[7], ey[7];
                const float eax[7] = { -4.0f,  2.0f,  2.0f + ear_ext * 0.55f,  2.0f + ear_ext,  ear_ext * 0.88f,  ear_ext * 0.40f, -2.0f };
                const float eay[7] = { -31.0f,-35.0f, ear_lift - 4.0f,         ear_lift,        ear_lift + 7.0f, -23.0f + flt*0.3f, -24.0f };
                for (int i = 0; i < 7; i++) {
                    ex[i] = (int16_t)dsp::clampi((int)(dog_ox + eax[i] * dog_sc + 0.5f), 8, 224);
                    ey[i] = (int16_t)dsp::clampi((int)(dog_oy + eay[i] * dog_sc + 0.5f), 60, 220);
                }
                g.fill_poly(ex, ey, 7, rgb565(64, 16, 48));
                g.stroke_poly(ex, ey, 7, col::ENC_WHITE, false);

                /* Curved Hot-Pink Tail streaming back from rump! */
                const float t_ext = 10.0f + whip * 14.0f;
                int16_t tx[6], ty[6];
                const float tax[6] = { 26.0f, 26.0f + t_ext * 0.55f, 26.0f + t_ext, 26.0f + t_ext + 2.0f, 26.0f + t_ext * 0.65f, 27.0f };
                const float tay[6] = { 13.0f,  8.0f - whip * 5.0f,    2.0f - whip * 9.0f + flt, 7.0f - whip * 7.0f + flt, 14.0f - whip * 3.0f, 20.0f };
                for (int i = 0; i < 6; i++) {
                    tx[i] = (int16_t)dsp::clampi((int)(dog_ox + tax[i] * dog_sc + 0.5f), 8, 224);
                    ty[i] = (int16_t)dsp::clampi((int)(dog_oy + tay[i] * dog_sc + 0.5f), 60, 220);
                }
                g.fill_poly(tx, ty, 6, rgb565(64, 16, 48));
                g.stroke_poly(tx, ty, 6, col::ENC_WHITE, false);
            }

        } else if (ft == MODFX_TREMOLO) {
            /* 4. STEREO TREMOLO: Washing Machine (Note-Triggered Spin Cycle)!
             *    ORANGE(B)=RATE directly mirrors the top-right dial angle (80% = 80% rotated!),
             *    PINK(C)=DPTH soap bubbles strictly INSIDE the circular drum porthole,
             *    VIOLET(D)=MIX water fill level inside drum,
             *    NOTES=ONLY spins the drum when notes are played; otherwise white red-striped sock
             *          & rubber duck gently bob on top of the calmly sloshing water! */
            s_wash_water_ph = wrap01(s_wash_water_ph + dt * 0.34f); /* calm slow water wave */
            const bool wash_note_active = (app.sound.active_voice_count() > 0 || hit_env > 0.08f || audio_lvl > 0.18f);
            if (wash_note_active) {
                s_wash_spin_bl += dt * 5.5f;
                if (s_wash_spin_bl > 1.0f) s_wash_spin_bl = 1.0f;
            } else {
                s_wash_spin_bl -= dt * 2.6f;
                if (s_wash_spin_bl < 0.0f) s_wash_spin_bl = 0.0f;
            }
            if (s_wash_spin_bl > 0.01f) {
                s_wash_drum_ph = wrap01(s_wash_drum_ph + dt * (0.42f + rate * 0.68f) * s_wash_spin_bl);
            }

            const float slosh = sinf(s_wash_water_ph * dsp::TWO_PI);
            const int hop_y   = (int)(react * 6.0f);
            const int mx = 62;
            const int my = 80 - hop_y;
            const int mw = 116, mh = 148;

            /* Floor rail */
            g.hline(32, 232, 176, col::GRID);

            /* Washer Cabinet (CYAN) + Top Control Strip */
            g.fill_rrect(mx, my, mw, mh, 8, rgb565(10, 16, 22));
            g.stroke_rrect(mx, my, mw, mh, 8, col::ENC_BLUE);
            g.hline(mx + 2, my + 28, mw - 4, col::GRID);
            /* Detergent drawer on top-left */
            g.stroke_rect(mx + 8, my + 7, 34, 14, col::DIM);
            g.hline(mx + 14, my + 14, 22, col::TEXT);

            /* Top-right ORANGE (RATE) Program Dial — angle DIRECTLY mirrors RATE (0% = 12:00, 80% = 80% CW!) */
            const int dcx = mx + mw - 20, dcy = my + 14;
            g.circle(dcx, dcy, 8, col::ENC_MINT);
            g.pixel(dcx, dcy - 9, col::DIM); /* 0% top reference tick */
            const float dial_a = -1.5707963f + rate * dsp::TWO_PI;
            g.line_thick(dcx, dcy, dcx + (int)(cosf(dial_a) * 6.5f), dcy + (int)(sinf(dial_a) * 6.5f), col::TEXT);
            /* Status LEDs */
            g.fill_circle(mx + 56, my + 14, 2, (mix > 0.02f) ? col::ENC_MINT : col::DIM);
            g.fill_circle(mx + 68, my + 14, 2, (s_wash_spin_bl > 0.10f) ? col::ENC_WHITE : col::GRID);

            /* Giant Circular Porthole Door */
            const int pcx = mx + mw / 2;
            const int pcy = my + 86;
            const int pr  = 41;
            g.fill_circle(pcx, pcy, pr, col::BG);

            /* Water level baseline (used by both water fill and bobbing objects) */
            const float w_fill = (mix > 0.02f) ? mix : 0.25f;
            const int w_base = pcy + pr - 6 - (int)(w_fill * (float)(pr * 2 - 18));
            const float w_tilt = slosh * (4.0f + depth * 8.0f + s_wash_spin_bl * 7.0f);
            auto water_surf_y = [&](int dx) -> int {
                float u = (float)dx / (float)pr;
                return w_base + (int)(u * w_tilt + sinf(u * 4.5f + s_wash_water_ph * dsp::TWO_PI) * (2.0f + depth * 2.5f));
            };

            /* Sloshing VIOLET (MIX) Water inside circular drum */
            if (mix > 0.02f) {
                for (int dy = -pr + 2; dy <= pr - 2; dy++) {
                    int wy = pcy + dy;
                    int half_w = (int)sqrtf((float)(pr * pr - dy * dy)) - 2;
                    if (half_w <= 1) continue;
                    for (int dx = -half_w; dx <= half_w; dx += 2) {
                        int surf = water_surf_y(dx);
                        if (wy >= surf) {
                            uint16_t wc = (wy <= surf + 3) ? col::ENC_CORAL : rgb565(34, 14, 58);
                            g.pixel(pcx + dx, wy, wc);
                            g.pixel(pcx + dx + 1, wy, wc);
                        }
                    }
                }
            }

            /* Rotating inner drum lifter paddles when spinning on notes */
            if (s_wash_spin_bl > 0.05f) {
                for (int p = 0; p < 3; p++) {
                    float pa = s_wash_drum_ph * dsp::TWO_PI + (float)p * (dsp::TWO_PI / 3.0f);
                    int x0 = pcx + (int)(cosf(pa) * (float)(pr - 10));
                    int y0 = pcy + (int)(sinf(pa) * (float)(pr - 10));
                    int x1 = pcx + (int)(cosf(pa) * (float)(pr - 3));
                    int y1 = pcy + (int)(sinf(pa) * (float)(pr - 3));
                    g.line_thick(x0, y0, x1, y1, col::DIM);
                }
            }

            /* White Red-Striped Athletic Sock & Golden Rubber Duck:
             * Gently bob with the water when idle -> spin around the drum when notes are played! */
            {
                /* Idle floating positions right on the gentle water surface */
                const float idle_sx = (float)(pcx - 16);
                const float idle_sy = (float)dsp::clampi(water_surf_y(-16) - 3, pcy - 22, pcy + 20);
                const float idle_ux = (float)(pcx + 14);
                const float idle_uy = (float)dsp::clampi(water_surf_y(14)  - 2, pcy - 22, pcy + 20);

                /* Note-active spin orbit positions */
                const float orb_r = 16.0f + depth * 7.0f;
                const float a1 = s_wash_drum_ph * dsp::TWO_PI;
                const float spin_sx = (float)pcx + cosf(a1) * orb_r;
                const float spin_sy = (float)pcy + sinf(a1) * orb_r;
                const float spin_ux = (float)pcx + cosf(a1 + dsp::PI) * orb_r;
                const float spin_uy = (float)pcy + sinf(a1 + dsp::PI) * orb_r;

                const float sb = s_wash_spin_bl;
                const int sx = (int)(idle_sx + (spin_sx - idle_sx) * sb + 0.5f);
                const int sy = (int)(idle_sy + (spin_sy - idle_sy) * sb + 0.5f);
                const int ux = (int)(idle_ux + (spin_ux - idle_ux) * sb + 0.5f);
                const int uy = (int)(idle_uy + (spin_uy - idle_uy) * sb + 0.5f);

                /* Crisp WHITE Athletic Sock with Twin RED Cuff Stripes! */
                static const int8_t SOCK_X[10] = { -5,  4,  4, 11, 13, 10,  3, -5, -7, -5 };
                static const int8_t SOCK_Y[10] = { -10,-10,  3,  6, 10, 13, 13, 10,  5,  2 };
                int16_t spx[10], spy[10];
                for (int i = 0; i < 10; i++) {
                    spx[i] = (int16_t)(sx + SOCK_X[i]);
                    spy[i] = (int16_t)(sy + SOCK_Y[i]);
                }
                g.fill_poly(spx, spy, 10, col::TEXT);
                g.stroke_poly(spx, spy, 10, col::MUTED, false);
                /* Twin vivid RED athletic stripes near top cuff! */
                g.fill_rect(sx - 4, sy - 8, 8, 2, col::REC_RED);
                g.fill_rect(sx - 4, sy - 4, 8, 2, col::REC_RED);

                /* Cute Golden Rubber Duck */
                g.fill_rrect(ux - 7, uy - 2, 14, 9, 4, col::AMBER);
                g.fill_circle(ux + 4, uy - 5, 5, col::AMBER);
                g.fill_rect(ux + 8, uy - 6, 4, 3, col::ENC_MINT);
                g.pixel(ux + 5, uy - 6, col::BG);
            }

            /* PINK (DPTH) Soap Bubbles STRICTLY INSIDE the circular porthole drum! */
            if (depth > 0.04f) {
                const int nb = 2 + (int)(depth * 8.0f);
                for (int b = 0; b < nb; b++) {
                    float br = wrap01(s_wash_water_ph * (0.85f + (float)(b & 3) * 0.18f) + (float)b * 0.19f);
                    int lane_x = -24 + ((b * 19) % 49);
                    int bx = pcx + lane_x + (int)(sinf(br * dsp::TWO_PI + (float)b) * 4.0f);
                    int by = pcy + 28 - (int)(br * 56.0f);
                    int brad = 2 + (b % 3);
                    int ddx = bx - pcx, ddy = by - pcy;
                    int max_r = pr - brad - 3;
                    if (ddx * ddx + ddy * ddy <= max_r * max_r) {
                        g.circle(bx, by, brad, (b & 1) ? col::ENC_BLUE : col::ENC_WHITE);
                        g.pixel(bx - 1, by - 1, col::TEXT);
                    }
                }
            }

            /* Chrome Porthole Rim + Hinge */
            g.circle(pcx, pcy, pr,     col::TEXT);
            g.circle(pcx, pcy, pr + 2, col::ENC_BLUE);
            g.circle(pcx, pcy, pr - 3, col::DIM);
            g.fill_rect(pcx + pr - 1, pcy - 7, 5, 14, col::TEXT);

        } else if (ft == MODFX_CRUSH) {
            /* 5. LO-FI CRUSH: Accurate 28x28 Pixel Art Princess Zelda!
             *    ORANGE(B)=SR pixel block size (1x -> 7x chunky mosaic!),
             *    PINK(C)=BITS color reduction (16-bit -> 8-bit -> 4-shade Game Boy -> 1-bit neon pink!),
             *    VIOLET(D)=MIX wipe curtain (pristine <-> crushed),
             *    NOTES=drops 3 hearts 1-by-1 per note click with crisp hit-glitch jolt (NO sparkles!). */
            static const char* const ZELDA28[28] = {
                "............KKKK............",
                "...........KYYYYK...........",
                ".........KKYBBBBYKK.........",
                "........KYYKBBBBKYYK........",
                ".......KYYYYKKKKYYYYK.......",
                "......KHHHHHHHHHHHHHHK......",
                ".....KHHHhHHHHHHHHhHHHK.....",
                "....KHHHhHHhHHHHhHHhHHHK....",
                "....KHHHhSSHHHHHHSShHHHK....",
                "...KSSHHSSSSSSSSSSSSHHSSK...",
                "..KSSSHHSSKKSSSSKKSSHHSSSK..",
                "...KSSHHSSWBSSSSBWSSHHSSK...",
                "....KHHhSSBBSSSSBBSShHHK....",
                "....KHHhSpSSSSSSSSpShHHK....",
                "....KHHhSSSSSppSSSSShHHK....",
                "...KHHWhhSSSSSSSSSShhWHHK...",
                "...KHHWKKYSSSSSSSSYKKWHHK...",
                "...KHHhKWWKYYYYYYKWWKhHHK...",
                "...KHHhKPPPKWWWWKPPPKhHHK...",
                "...KHHhKPPPKVYYVKPPPKhHHK...",
                "....KhKKWWKVVVVVVKWWKKhK....",
                ".....KWWWWKVVYYVVKWWWWK.....",
                "....KWWWWWKVVYYVVKWWWWWK....",
                "....KWWWWWKYYVVYYKWWWWWK....",
                "...KWWWWWWKYYVVYYKWWWWWWK...",
                "...KWWWWWKKVVVVVVKKWWWWWK...",
                "...KYYYYYKKVVVVVVKKYYYYYK...",
                "...KKKKKKKKKKKKKKKKKKKKKK..."
            };

            auto zelda_rgb = [](char ch, uint8_t& r, uint8_t& gr, uint8_t& b) -> bool {
                /* Strict EP1 OS Palette Harmony: Cyan, Orange/Amber, Hot Pink, Cosmic Violet, Crisp White */
                switch (ch) {
                    case 'K': r = 14;  gr = 14;  b = 26;  return true; /* deep midnight outline */
                    case 'Y': r = 255; gr = 204; b = 54;  return true; /* EP1 AMBER gold (tiara, Triforce, trim) */
                    case 'B': r = 56;  gr = 216; b = 255; return true; /* EP1 CYAN (sapphire gem & eyes) */
                    case 'H': r = 255; gr = 206; b = 96;  return true; /* luminous warm gold hair */
                    case 'h': r = 255; gr = 134; b = 56;  return true; /* EP1 ORANGE hair shading */
                    case 'S': r = 255; gr = 224; b = 198; return true; /* clean warm ivory-peach skin */
                    case 'p': r = 255; gr = 138; b = 196; return true; /* EP1 ROSE cheek blush & smile */
                    case 'W': r = 255; gr = 255; b = 255; return true; /* crisp EP1 WHITE royal gown */
                    case 'P': r = 255; gr = 76;  b = 168; return true; /* EP1 HOT PINK shoulder mantle */
                    case 'V': r = 182; gr = 124; b = 255; return true; /* EP1 COSMIC VIOLET Hyrule tabard */
                    default:  return false;
                }
            };

            /* Drop hearts strictly 1-by-1 on each Note-On click (3 -> 2 -> 1 -> 0 -> 3)! */
            const uint32_t cur_seq = app.sound.note_on_count();
            if (!s_zelda_inited) {
                s_zelda_inited = true;
                s_zelda_seq    = cur_seq;
                s_zelda_hearts = 3;
                s_zelda_hit_ms = 0u;
            } else if (cur_seq != s_zelda_seq) {
                s_zelda_seq    = cur_seq;
                s_zelda_hearts = (s_zelda_hearts > 0) ? (s_zelda_hearts - 1) : 3;
                s_zelda_hit_ms = now_ms;
            } else if (s_zelda_hearts == 0 && s_zelda_hit_ms != 0u && now_ms >= s_zelda_hit_ms + 3200u) {
                s_zelda_hearts = 3;
            }

            const bool hit_active = (s_zelda_hit_ms != 0u && now_ms >= s_zelda_hit_ms && (now_ms - s_zelda_hit_ms) < 220u);
            const float hit_k = hit_active ? (1.0f - (float)(now_ms - s_zelda_hit_ms) / 220.0f) : 0.0f;

            /* 3 Retro Heart Containers positioned comfortably below header (y = 78, EP1 Hot Pink!) */
            {
                const int hy = 78;
                for (int h = 0; h < 3; h++) {
                    int hx = 94 + h * 26;
                    bool full = (h < s_zelda_hearts);
                    bool just_lost = (hit_active && h == s_zelda_hearts);
                    if (full) {
                        uint16_t hc = col::ENC_WHITE; /* EP1 signature Hot Pink hearts */
                        g.fill_circle(hx - 3, hy, 3, hc);
                        g.fill_circle(hx + 3, hy, 3, hc);
                        g.fill_rect(hx - 6, hy + 1, 13, 3, hc);
                        g.fill_rect(hx - 4, hy + 4, 9,  2, hc);
                        g.fill_rect(hx - 2, hy + 6, 5,  2, hc);
                        g.pixel(hx, hy + 8, hc);
                        g.pixel(hx - 4, hy - 1, col::TEXT); /* crisp heart shine */
                    } else {
                        /* Crisp authentic hollow Zelda empty heart container (clean outer rim, pure black core!) */
                        uint16_t ec = just_lost ? col::TEXT : col::DIM;
                        g.fill_circle(hx - 3, hy, 3, ec);
                        g.fill_circle(hx + 3, hy, 3, ec);
                        g.fill_rect(hx - 6, hy + 1, 13, 3, ec);
                        g.fill_rect(hx - 4, hy + 4, 9,  2, ec);
                        g.fill_rect(hx - 2, hy + 6, 5,  2, ec);
                        g.pixel(hx, hy + 8, ec);
                        /* Carve pure black interior leaving crisp 1px heart perimeter */
                        g.fill_circle(hx - 3, hy, 2, col::BG);
                        g.fill_circle(hx + 3, hy, 2, col::BG);
                        g.fill_rect(hx - 5, hy + 1, 11, 2, col::BG);
                        g.fill_rect(hx - 3, hy + 3, 7,  2, col::BG);
                        g.fill_rect(hx - 1, hy + 5, 3,  2, col::BG);
                        g.pixel(hx, hy - 1, ec); /* top center cleft */
                    }
                }
            }

            /* 28x28 Princess Zelda at px_sz=4 (112x112) moved comfortably lower (fy0 = 104..216)! */
            const int px_sz = 4;
            const int fw = 28 * px_sz;
            const int fx0 = 120 - fw / 2;   /* 64 */
            const int jolt_x = hit_active ? ((((now_ms / 45u) & 1u) ? 3 : -3)) : 0;
            const int jolt_y = hit_active ? -(int)(hit_k * 4.0f) : 0;
            const int fy0 = 104 + jolt_y;

            /* Spatial pixelation block size from ORANGE (SR): 1, 2, 3, 4, 6, 7 */
            static const int BLK_STEPS[6] = {1, 2, 3, 4, 6, 7};
            int bi = (int)(rate * 5.99f);
            if (bi < 0) bi = 0;
            if (bi > 5) bi = 5;
            const int blk = BLK_STEPS[bi];

            /* VIOLET (MIX) split curtain across Zelda: left = crushed, right = pristine! */
            const int split_col = (int)(mix * 28.0f + 0.5f);

            /* Outer CRT cartridge frame + ORANGE (SR) corner brackets */
            g.stroke_rect(fx0 - 5, fy0 - 5, fw + 10, fw + 10, hit_active ? col::ENC_WHITE : col::GRID);
            g.hline(fx0 - 5, fy0 - 5, 10, col::ENC_MINT);
            g.vline(fx0 - 5, fy0 - 5, 10, col::ENC_MINT);
            g.hline(fx0 + fw - 5, fy0 + fw + 4, 10, col::ENC_MINT);
            g.vline(fx0 + fw + 4, fy0 + fw - 5, 10, col::ENC_MINT);

            /* Render 28x28 Princess Zelda with live spatial pixelation, bit-depth reduction & hit-glitch! */
            for (int ry = 0; ry < 28; ry++) {
                int glitch_dx = jolt_x;
                if (hit_active && ((ry + (int)(now_ms / 60u)) % 6 == 0)) {
                    glitch_dx += ((ry & 1) ? 4 : -4);
                }
                for (int rx = 0; rx < 28; rx++) {
                    const bool crushed = (rx < split_col);
                    int sx = rx, sy = ry;
                    if (crushed && blk > 1) {
                        sx = (rx / blk) * blk + blk / 2;
                        sy = (ry / blk) * blk + blk / 2;
                        if (sx >= 28) sx = 27;
                        if (sy >= 28) sy = 27;
                    }
                    uint8_t r = 0, gr = 0, b = 0;
                    if (!zelda_rgb(ZELDA28[sy][sx], r, gr, b)) continue;

                    /* Brief hot-pink hit flash on damage frame */
                    if (hit_active && hit_k > 0.55f) {
                        int rr = (int)r + 65;
                        int bb = (int)b + 45;
                        r = (rr > 255) ? 255u : (uint8_t)rr;
                        b = (bb > 255) ? 255u : (uint8_t)bb;
                    }

                    uint16_t pc;
                    if (crushed) {
                        /* PINK (BITS): Full EP1 -> 4-Color EP1 Retro -> 4-Shade Cyan/Violet LCD -> 1-Bit Hot Pink! */
                        int lum = ((int)r * 3 + (int)gr * 6 + (int)b) / 10;
                        if (depth >= 0.80f) {
                            /* 1-Bit Dithered EP1 Hot Pink */
                            int thr = ((rx & 1) ^ (ry & 1)) ? 135 : 95;
                            pc = (lum >= thr) ? col::ENC_WHITE : rgb565(34, 10, 44);
                        } else if (depth >= 0.50f) {
                            /* 4-Shade Retro Handheld LCD in EP1 Cyan / Cosmic Violet tones! */
                            if      (lum > 200) pc = col::ENC_BLUE;          /* bright cyan highlight */
                            else if (lum > 145) pc = col::ENC_CORAL;         /* cosmic violet mid */
                            else if (lum > 80)  pc = rgb565(82, 48, 138);    /* deep retro purple */
                            else                pc = rgb565(18, 12, 34);     /* dark indigo shadow */
                        } else if (depth >= 0.22f) {
                            /* Quantized 4-Encoder EP1 Synth Palette (Cyan / Orange / Pink / Violet) */
                            if      (lum < 55)          pc = rgb565(18, 14, 32);
                            else if (b > r + 15)        pc = col::ENC_BLUE;
                            else if (r > gr + 55)       pc = col::ENC_WHITE;
                            else if (r > b + 45)        pc = col::ENC_MINT;
                            else if (lum > 220)         pc = col::TEXT;
                            else                        pc = col::ENC_CORAL;
                        } else {
                            pc = rgb565(r, gr, b);
                        }
                    } else {
                        pc = rgb565(r, gr, b);
                    }
                    g.fill_rect(fx0 + rx * px_sz + glitch_dx, fy0 + ry * px_sz, px_sz, px_sz, pc);
                }
            }

            /* VIOLET (MIX) Vertical Wipe Curtain */
            if (mix > 0.01f && mix < 0.99f) {
                int wx = fx0 + split_col * px_sz;
                g.vline(wx, fy0 - 6, fw + 12, col::ENC_CORAL);
                g.fill_circle(wx, fy0 - 6, 2, col::ENC_CORAL);
                g.fill_circle(wx, fy0 + fw + 6, 2, col::ENC_CORAL);
            }

        } else {
            /* 6. PEDAL DRIVE: Angled Toaster Descending Into a Clawfoot Bathtub!
             *    ORANGE(B)=TONE bread silhouette (Slice / Sourdough Boule / Baguette / Croissant),
             *    PINK(C)=GAIN pink lever slides down & bread drops/toasts warmly,
             *    VIOLET(D)=MIX lowers toaster & tilts it progressively more angled into the water,
             *    NOTES=ONLY makes the bread jump cleanly out and back into the angled toaster slot!
             *    (Zero rising orange sticks, zero splash dots, crisp jagged polygon lightning bolts!) */
            s_tub_ph = wrap01(s_tub_ph + dt * 0.38f); /* calm bathtub water ripple */
            s_zap_ph = wrap01(s_zap_ph + dt * 2.20f); /* readable crisp lightning alternation */

            const int water_y = 192;
            const int tub_x0 = 36, tub_x1 = 204, tub_y0 = 186, tub_y1 = 230;

            /* Toaster center & progressive nose-dive angle as MIX descends into the water! */
            const float tcx  = 118.0f;
            const float tcy  = 116.0f + mix * 74.0f;     /* 116 (high & dry) -> 190 (deep in water!) */
            const float tilt = mix * 0.48f;              /* 0 deg level -> ~27.5 deg angled dive! */
            const float ca = cosf(tilt), sa = sinf(tilt);

            auto xf_pt = [&](float lx, float ly, int& ox, int& oy) {
                ox = (int)(tcx + lx * ca - ly * sa + 0.5f);
                oy = (int)(tcy + lx * sa + ly * ca + 0.5f);
            };
            auto draw_rot_poly = [&](const int8_t* lx, const int8_t* ly, int n,
                                     float dy_off, float sc, uint16_t fill_c, uint16_t out_c, bool thick) {
                int16_t px[24], py[24];
                for (int i = 0; i < n; i++) {
                    float rx = (float)lx[i] * sc;
                    float ry = (float)ly[i] * sc + dy_off;
                    px[i] = (int16_t)(tcx + rx * ca - ry * sa + 0.5f);
                    py[i] = (int16_t)(tcy + rx * sa + ry * ca + 0.5f);
                }
                g.fill_poly(px, py, n, fill_c);
                if (out_c != fill_c) g.stroke_poly(px, py, n, out_c, thick);
            };

            /* Squiggly Power Cord from wall outlet to the angled toaster's right base */
            {
                int plug_x = 216, plug_y = 66;
                int cord_x, cord_y;
                xf_pt(40.0f, 15.0f, cord_x, cord_y);
                g.stroke_rect(plug_x - 5, plug_y - 6, 10, 12, col::DIM);
                g.pixel(plug_x - 2, plug_y - 2, col::TEXT);
                g.pixel(plug_x + 2, plug_y - 2, col::TEXT);
                g.quad_bezier(plug_x - 5, plug_y + 2, 206, cord_y + 10, cord_x, cord_y, col::DIM, false);
            }

            /* Back rim of recessed top bread slot drawn behind bread so bread sits INSIDE the slot! */
            {
                static const int8_t SBK_X[6] = {-25,-21, 21, 25, 21,-21};
                static const int8_t SBK_Y[6] = {-24,-27,-27,-24,-21,-21};
                draw_rot_poly(SBK_X, SBK_Y, 6, 0.0f, 1.0f, col::BG, col::ENC_BLUE, false);
            }

            /* 1) EP1-Palette Neon-Orange Bread Silhouettes sticking out of the domed toaster slot!
             *    Dark roasted interior + glowing Sunset-Orange (TONE) crust + Amber inner detail
             *    matches the exact dark-interior neon-contour style of Chorus, Flanger & Tremolo!
             *    NOTE REACTIVITY = ONLY bread jumping cleanly out & back in along the slot axis! */
            {
                const int b_shape = (int)(rate * 3.99f);
                const float jump  = (1.0f - depth * 0.70f) * 14.0f + react * 22.0f;
                const float dy_b  = -18.0f - jump; /* seated cleanly inside the domed -26 top slot; leaps out on notes! */

                /* EP1 dark warm-orange interior brightening gently as GAIN toasts + glowing Sunset-Orange crust */
                uint16_t b_fill  = rgb565((uint8_t)(46 + (int)(depth * 32.0f)),
                                          (uint8_t)(20 + (int)(depth * 14.0f)),
                                          (uint8_t)(8  + (int)(depth * 4.0f)));
                uint16_t b_inner = rgb565((uint8_t)(28 + (int)(depth * 24.0f)),
                                          (uint8_t)(12 + (int)(depth * 10.0f)), 6u);
                uint16_t crust_c = col::ENC_MINT; /* exact EP1 Sunset Orange (Knob B = TONE) */
                uint16_t line_c  = (depth > 0.60f) ? col::ENC_MINT : col::AMBER;

                if (b_shape == 0) {
                    /* Classic Sandwich Bread Slice (arched mushroom crown!) */
                    static const int8_t SL_OX[14] = {-20,-20,-24,-25,-22,-14, -4,  4, 14, 22, 25, 24, 20, 20};
                    static const int8_t SL_OY[14] = { 16, -4, -8,-14,-20,-24,-26,-26,-24,-20,-14, -8, -4, 16};
                    static const int8_t SL_IX[13] = {-15,-15,-19,-20,-17,-11,  0, 11, 17, 20, 19, 15, 15};
                    static const int8_t SL_IY[13] = { 14, -5, -9,-14,-18,-21,-22,-21,-18,-14, -9, -5, 14};
                    draw_rot_poly(SL_OX, SL_OY, 14, dy_b, 0.94f, b_fill,  crust_c, true);
                    draw_rot_poly(SL_IX, SL_IY, 13, dy_b, 0.94f, b_inner, line_c,  false);
                } else if (b_shape == 1) {
                    /* Artisanal Sourdough Boule with glowing score slashes */
                    static const int8_t BO_OX[11] = {-28,-29,-26,-19,-10,  0, 10, 19, 26, 29, 28};
                    static const int8_t BO_OY[11] = { 14,  4, -6,-15,-21,-23,-21,-15, -6,  4, 14};
                    draw_rot_poly(BO_OX, BO_OY, 11, dy_b + 3.0f, 0.94f, b_fill, crust_c, true);
                    for (int s = -1; s <= 1; s++) {
                        int x0, y0, x1, y1;
                        xf_pt((float)(s * 11 - 5) * 0.94f, dy_b + 3.0f - 10.0f * 0.94f, x0, y0);
                        xf_pt((float)(s * 11 + 4) * 0.94f, dy_b + 3.0f +  1.0f * 0.94f, x1, y1);
                        g.line_thick(x0, y0, x1, y1, line_c);
                    }
                } else if (b_shape == 2) {
                    /* Tall Tapered French Baguette with 4 diagonal score slashes */
                    static const int8_t BG_OX[11] = {-11,-12,-11, -8, -3,  0,  3,  8, 11, 12, 11};
                    static const int8_t BG_OY[11] = { 20,  4,-14,-28,-36,-38,-36,-28,-14,  4, 20};
                    draw_rot_poly(BG_OX, BG_OY, 11, dy_b + 5.0f, 0.96f, b_fill, crust_c, true);
                    for (int s = 0; s < 4; s++) {
                        int x0, y0, x1, y1;
                        float sy = dy_b + 5.0f - 21.0f + (float)s * 9.5f;
                        xf_pt(-6.0f, sy + 3.0f, x0, y0);
                        xf_pt( 6.0f, sy - 4.0f, x1, y1);
                        g.line_thick(x0, y0, x1, y1, line_c);
                    }
                } else {
                    /* Layered Golden-Orange French Croissant with scalloped ribs */
                    static const int8_t CR_OX[20] = {-28,-25,-19,-11, -5,  0,  5, 11, 19, 25, 28, 22, 17, 11,  5,  0, -5,-11,-17,-22};
                    static const int8_t CR_OY[20] = { 12,  1, -8,-15,-18,-19,-18,-15, -8,  1, 12, 14,  7,  2,  0, -1,  0,  2,  7, 14};
                    draw_rot_poly(CR_OX, CR_OY, 20, dy_b + 4.0f, 0.98f, b_fill, crust_c, true);
                    static const int8_t C_TOP[4] = {-14, -6,  6, 14};
                    static const int8_t C_BOT[4] = { -9, -4,  4,  9};
                    for (int s = 0; s < 4; s++) {
                        int x0, y0, x1, y1;
                        xf_pt((float)C_TOP[s] * 0.98f, dy_b + 4.0f - 11.0f * 0.98f, x0, y0);
                        xf_pt((float)C_BOT[s] * 0.98f, dy_b + 4.0f +  1.0f * 0.98f, x1, y1);
                        g.line_thick(x0, y0, x1, y1, line_c);
                    }
                }
            }

            /* 2) Classic Retro Domed SVG Toaster Silhouette (CYAN) + Front Dial + Plinth + PINK Lever */
            {
                /* Tapered 1950s curved domed retro chrome shell */
                static const int8_t TH_X[12] = {-40,-42,-41,-37,-29,-18, 18, 29, 37, 41, 42, 40};
                static const int8_t TH_Y[12] = { 18,  6, -8,-18,-24,-26,-26,-24,-18, -8,  6, 18};
                draw_rot_poly(TH_X, TH_Y, 12, 0.0f, 1.0f, rgb565(10, 22, 32), col::ENC_BLUE, true);

                /* Front lip of recessed top bread slot + glowing ORANGE coil bar */
                static const int8_t SL_X[4] = {-25, 25, 22,-22};
                static const int8_t SL_Y[4] = {-23,-23,-20,-20};
                draw_rot_poly(SL_X, SL_Y, 4, 0.0f, 1.0f, col::BG, col::DIM, false);
                if (depth > 0.12f) {
                    int x0, y0, x1, y1;
                    xf_pt(-20.0f, -21.5f, x0, y0);
                    xf_pt( 20.0f, -21.5f, x1, y1);
                    g.line_thick(x0, y0, x1, y1, col::ENC_MINT);
                }

                /* Curved chrome specular glint on upper-left domed shoulder */
                int s0x, s0y, s1x, s1y, s2x, s2y;
                xf_pt(-34.0f, -8.0f,  s0x, s0y);
                xf_pt(-31.0f, -15.0f, s1x, s1y);
                xf_pt(-24.0f, -19.0f, s2x, s2y);
                g.line_thick(s0x, s0y, s1x, s1y, col::TEXT);
                g.line_thick(s1x, s1y, s2x, s2y, col::TEXT);

                /* Two sleek horizontal deco chrome trim lines on left-center body */
                for (int r = 0; r < 2; r++) {
                    int rx0, ry0, rx1, ry1;
                    float ry = 4.0f + (float)r * 5.0f;
                    xf_pt(-33.0f, ry, rx0, ry0);
                    xf_pt(  7.0f, ry, rx1, ry1);
                    g.line(rx0, ry0, rx1, ry1, rgb565(42, 92, 118));
                }

                /* Iconic round browning-control dial on lower-right front face! */
                int dcx, dcy, dpx, dpy;
                xf_pt(24.0f, 6.0f, dcx, dcy);
                g.fill_circle(dcx, dcy, 6, rgb565(6, 14, 22));
                g.circle(dcx, dcy, 6, col::ENC_BLUE);
                float d_ang = -2.0f + depth * 3.8f;
                xf_pt(24.0f + cosf(d_ang) * 4.5f, 6.0f + sinf(d_ang) * 4.5f, dpx, dpy);
                g.line_thick(dcx, dcy, dpx, dpy, col::TEXT);

                /* Flared retro chrome base plinth + 2 stubby rounded feet */
                static const int8_t BS_X[4] = {-44, 44, 43,-43};
                static const int8_t BS_Y[4] = { 18, 18, 23, 23};
                static const int8_t FL_X[4] = {-33,-21,-22,-32};
                static const int8_t FL_Y[4] = { 23, 23, 27, 27};
                static const int8_t FR_X[4] = { 21, 33, 32, 22};
                static const int8_t FR_Y[4] = { 23, 23, 27, 27};
                draw_rot_poly(BS_X, BS_Y, 4, 0.0f, 1.0f, rgb565(18, 36, 48), col::ENC_BLUE, false);
                draw_rot_poly(FL_X, FL_Y, 4, 0.0f, 1.0f, col::DIM, col::ENC_BLUE, false);
                draw_rot_poly(FR_X, FR_Y, 4, 0.0f, 1.0f, col::DIM, col::ENC_BLUE, false);

                /* Prominent vertical lever track + iconic PINK (GAIN) T-bar plunger handle on right! */
                int gx0, gy0, gx1, gy1;
                xf_pt(43.0f, -12.0f, gx0, gy0); xf_pt(43.0f, 12.0f, gx1, gy1);
                g.line_thick(gx0, gy0, gx1, gy1, col::DIM);
                const float ly_lev = -10.0f + depth * 20.0f;
                static const int8_t LS_X[4] = { 41, 49, 49, 41 };
                static const int8_t LS_Y[4] = { -2, -2,  2,  2 };
                static const int8_t LK_X[4] = { 48, 54, 54, 48 };
                static const int8_t LK_Y[4] = { -5, -5,  5,  5 };
                draw_rot_poly(LS_X, LS_Y, 4, ly_lev, 1.0f, col::ENC_WHITE, col::ENC_WHITE, false);
                draw_rot_poly(LK_X, LK_Y, 4, ly_lev, 1.0f, col::ENC_WHITE, col::TEXT,      false);
            }

            /* 3) Clawfoot Bathtub + Calm Shimmering Water drawn IN FRONT so toaster submerges! */
            {
                const float w_amp = 1.4f + mix * 2.4f;
                for (int wx = tub_x0 + 3; wx <= tub_x1 - 3; wx += 2) {
                    int wy = water_y + (int)(sinf((float)wx * 0.10f + s_tub_ph * dsp::TWO_PI) * w_amp);
                    int bot_y = tub_y1 - 1;
                    if (wx < tub_x0 + 22) {
                        float u = (float)(tub_x0 + 22 - wx) / 22.0f;
                        bot_y = tub_y1 - 1 - (int)(u * u * 34.0f);
                    } else if (wx > tub_x1 - 22) {
                        float u = (float)(wx - (tub_x1 - 22)) / 22.0f;
                        bot_y = tub_y1 - 1 - (int)(u * u * 34.0f);
                    }
                    if (wy < bot_y) {
                        g.vline(wx, wy, bot_y - wy, rgb565(30, 14, 52));
                        g.vline(wx + 1, wy, bot_y - wy, rgb565(30, 14, 52));
                        g.pixel(wx, wy, col::ENC_CORAL);
                        g.pixel(wx + 1, wy, col::ENC_CORAL);
                    }
                }
                /* Clawfoot Bathtub Shell */
                g.hline(tub_x0 - 4, tub_y0,     (tub_x1 - tub_x0) + 8, col::TEXT);
                g.hline(tub_x0 - 4, tub_y0 + 1, (tub_x1 - tub_x0) + 8, col::TEXT);
                g.quad_bezier(tub_x0, tub_y0 + 2, tub_x0 + 4, tub_y1, tub_x0 + 22, tub_y1, col::TEXT, true);
                g.quad_bezier(tub_x1, tub_y0 + 2, tub_x1 - 4, tub_y1, tub_x1 - 22, tub_y1, col::TEXT, true);
                g.hline(tub_x0 + 22, tub_y1,     (tub_x1 - tub_x0) - 44, col::TEXT);
                g.hline(tub_x0 + 22, tub_y1 - 1, (tub_x1 - tub_x0) - 44, col::ENC_CORAL);
                /* Clawfeet */
                g.line_thick(tub_x0 + 24, tub_y1, tub_x0 + 19, tub_y1 + 8, col::TEXT);
                g.fill_circle(tub_x0 + 18, tub_y1 + 8, 2, col::ENC_MINT);
                g.line_thick(tub_x1 - 24, tub_y1, tub_x1 - 19, tub_y1 + 8, col::TEXT);
                g.fill_circle(tub_x1 - 18, tub_y1 + 8, 2, col::ENC_MINT);

                /* 4) CRISP JAGGED POLYGON LIGHTNING BOLTS when angled toaster enters the water!
                 *    (Zero splash dots, zero straight white sticks — real iconic jagged thunderbolts!) */
                int low_x, low_y;
                xf_pt(34.0f, 22.0f, low_x, low_y); /* lowest right corner of tilted toaster */
                if (low_y >= water_y - 4) {
                    /* Tapered multi-segment lightning bolt helper (angle_rad = direction from origin!) */
                    auto draw_bolt = [&](int ox, int oy, float ang_rad, float sc, uint16_t fill_c, uint16_t rim_c) {
                        static const int8_t BX[10] = {  0, 18, 12, 32, 24, 44, 20, 26,  8, 14 };
                        static const int8_t BY[10] = {  0, -5,  2, -4,  3,  0,  8,  3,  7,  1 };
                        float cb = cosf(ang_rad), sb = sinf(ang_rad);
                        int16_t px[10], py[10];
                        for (int i = 0; i < 10; i++) {
                            float rx = (float)BX[i] * sc;
                            float ry = (float)BY[i] * sc;
                            px[i] = (int16_t)(ox + rx * cb - ry * sb + 0.5f);
                            py[i] = (int16_t)(oy + rx * sb + ry * cb + 0.5f);
                        }
                        g.fill_poly(px, py, 10, fill_c);
                        g.stroke_poly(px, py, 10, rim_c, false);
                    };

                    const int phase_step = (s_zap_ph < 0.5f) ? 0 : 1;
                    const float bsc = 0.72f + mix * 0.42f;
                    /* Primary right-side jagged EP1 Sunset-Orange/Gold thunderbolt shooting up-right */
                    draw_bolt(low_x - 2, water_y - 2, phase_step ? -0.68f : -0.92f, bsc, col::ENC_MINT, col::TEXT);
                    /* Secondary left-side electric EP1 Cyan jagged bolt shooting up-left from water */
                    draw_bolt((int)tcx - 30, water_y - 4, phase_step ? -2.42f : -2.18f, bsc * 0.90f, col::ENC_BLUE, col::TEXT);
                    /* Third crisp EP1 Hot-Pink spark bolt arcing up from right waterline when deep (MIX > 75%) */
                    if (mix > 0.75f) {
                        draw_bolt(low_x + 10, water_y - 1, phase_step ? -0.28f : -0.45f, bsc * 0.74f, col::ENC_WHITE, col::TEXT);
                    }
                    (void)retro;
                }
            }
        }

        const char* lb1 = (ft == MODFX_CRUSH) ? "SR"   : ((ft == MODFX_DRIVE) ? "TONE" : "RATE");
        const char* lb2 = (ft == MODFX_CRUSH) ? "BITS" : ((ft == MODFX_DRIVE) ? "GAIN" : "DPTH");
        Canvas::fmt_pct(rate,  b1, sizeof(b1));
        Canvas::fmt_pct(depth, b2, sizeof(b2));
        Canvas::fmt_pct(mix,   b3, sizeof(b3));
        g.draw_knob_min(0, "FX",  FX_SHORT[ft], col::ENC_BLUE);
        g.draw_knob_min(1, lb1,   b1,           col::ENC_MINT);
        g.draw_knob_min(2, lb2,   b2,           col::ENC_WHITE);
        g.draw_knob_min(3, "MIX", b3,           col::ENC_CORAL);
    }
}

/* ==================== LOOP VIEW: RETROFUTURE CASSETTE + 4-TRACK FX LANE ==================== */
static void draw_op1_spool(Canvas& g, int cx, int cy, int outer_r, int tape_r, float angle,
                           uint16_t rim_col, uint16_t hub_col, bool glow) {
    if (glow) {
        g.circle_glow(cx, cy, outer_r, rim_col, rim_col);
        g.circle_glow(cx, cy, 11, hub_col, hub_col);
    } else {
        g.circle(cx, cy, outer_r, rim_col);
        g.circle(cx, cy, 11, hub_col);
    }
    g.circle(cx, cy, tape_r, col::GRID);
    for (int k = 0; k < 3; k++) {
        float a = angle + (float)k * (dsp::TWO_PI / 3.0f);
        int x1 = cx + (int)(cosf(a) * 11.0f);
        int y1 = cy + (int)(sinf(a) * 11.0f);
        int x2 = cx + (int)(cosf(a) * (float)(outer_r - 2));
        int y2 = cy + (int)(sinf(a) * (float)(outer_r - 2));
        g.line(x1, y1, x2, y2, hub_col);
    }
    g.fill_circle(cx, cy, 2, col::TEXT);
}

static void draw_view_tape(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    const TapeEngine& T = app.tape;
    const bool retro = (app.settings.ui_style == STYLE_RETRO);
    draw_minimal_header(g, app, "TAPE", now_ms);

    /* 1. Cassette Reels: VIVID RED when recording or counting in! */
    const int cy = 74;
    const int r_max = 31;
    const bool rec_red = (T.recording || T.countin_active);
    float prog = dsp::clampf(T.playhead_seconds() / (float)TAPE_MAX_SECONDS, 0.0f, 1.0f);
    int left_pack  = 15 + (int)((1.0f - prog) * 14.0f);
    int right_pack = 15 + (int)(prog * 14.0f);
    uint16_t rim_col = rec_red ? col::REC_RED : (retro ? col::ORANGE : col::DIM);
    uint16_t hub_col = rec_red ? col::REC_RED : (T.playing ? col::TEXT : col::MUTED);

    draw_op1_spool(g, 62,  cy, r_max, left_pack,  T.reel_angle_rad(), rim_col, hub_col, retro || rec_red);
    draw_op1_spool(g, 178, cy, r_max, right_pack, T.reel_angle_rad() * 1.12f,
                   rec_red ? col::REC_RED : (retro ? col::CYAN : col::DIM), hub_col, retro || rec_red);

    g.hline(62, cy + r_max + 2, 116, rec_red ? col::REC_RED : col::DIM);

    char tstr[12];
    Canvas::fmt_time(T.playhead_seconds(), tstr, sizeof(tstr));
    if (T.countin_active) {
        char cb[4] = {(char)('0' + T.countin_rem_beats), '\0'};
        g.text_center(120, cy - 8, cb, col::REC_RED, 2);
    } else {
        g.text_center(120, cy - 3, tstr, rec_red ? col::REC_RED : col::TEXT, 1);
    }

    /* 2. Four Horizontal Tape Tracks + Lifted Clipboard Bar + Loop Region + FX Clips */
    const int lx = 24, lw = 208;
    const int lane_h = 28, lane_gap = 4;
    const int32_t  ph = (int32_t)T.playhead_frame();
    const int ph_x = lx + lw / 2;
    const TapeLoopMode eff_loop = (T.loop_mode == LOOP_OFF && T.loop_enabled) ? LOOP_ALL : T.loop_mode;
    const bool singles_play = (eff_loop == LOOP_SINGLES && T.playing && !T.recording);

    uint32_t view_window_frames = 48000u * 6u;
    int32_t  t_left = ph - (int32_t)(view_window_frames / 2u);
    if (singles_play) {
        /* Keep all 4 tracks stationary & aligned on ONE shared timeline framed cleanly to the arrangement,
         * while each track's independent trackhead needle glides across its own [start..end] loop! */
        uint32_t arr_min = 0xFFFFFFFFu, arr_max = 0u;
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            uint32_t ts = 0u, te = 0u;
            if (T.get_track_bounds((uint8_t)t, ts, te)) {
                if (ts < arr_min) arr_min = ts;
                if (te > arr_max) arr_max = te;
            }
        }
        for (int ci = 0; ci < TAPE_MAX_CLIPS; ci++) {
            const TapeClip& c = T.clips[ci];
            if (!c.active || c.len_frames == 0u) continue;
            if (c.start_frame < arr_min) arr_min = c.start_frame;
            uint32_t ce = c.start_frame + c.len_frames;
            if (ce > arr_max) arr_max = ce;
        }
        if (arr_min != 0xFFFFFFFFu && arr_max > arr_min + 1024u) {
            uint32_t arr_span = arr_max - arr_min;
            if (arr_span <= 48000u * 28u) {
                uint32_t pad = arr_span / 12u;
                if (pad < 12000u) pad = 12000u;
                uint32_t fit = arr_span + pad * 2u;
                if (fit < 48000u * 4u) fit = 48000u * 4u;
                view_window_frames = fit;
                t_left = (int32_t)arr_min - (int32_t)((view_window_frames - arr_span) / 2u);
            }
        }
    }
    uint32_t frames_per_px = view_window_frames / (uint32_t)lw;
    if (frames_per_px < 1u) frames_per_px = 1u;

    if (T.snap_enabled) {
        float spb = (60.0f / dsp::clampf(T.bpm, 40.0f, 240.0f)) * (float)SAMPLE_RATE;
        int32_t b0 = (t_left > 0) ? (int32_t)((float)t_left / spb) : 0;
        int n_beats = (int)((float)view_window_frames / spb) + 3;
        if (n_beats > 64) n_beats = 64;
        for (int b = b0; b < b0 + n_beats; b++) {
            int32_t bf = (int32_t)((float)b * spb);
            int px = lx + (bf - t_left) / (int32_t)frames_per_px;
            if (px > lx && px < lx + lw) {
                g.vline(px, 123, (b % 4 == 0) ? 4 : 2, (b % 4 == 0) ? col::MUTED : col::GRID);
            }
        }
    }

    /* Loop Region Bracket Bar at y = 123 for ALL and Track 1..4 loop modes! */
    if (eff_loop == LOOP_ALL || (eff_loop >= LOOP_TRK_1 && eff_loop <= LOOP_TRK_4)) {
        uint32_t ls = 0u, le = 0u;
        bool has_lr = false;
        uint16_t lcol = col::ENC_CORAL;
        if (eff_loop == LOOP_ALL) {
            ls = 0u;
            le = T.recorded_end_frame();
            has_lr = (le > 1024u);
        } else {
            uint8_t rt = (uint8_t)(eff_loop - LOOP_TRK_1);
            has_lr = T.get_track_bounds(rt, ls, le) && (le > ls + 1024u);
            lcol = col::TRACK[rt];
        }
        if (has_lr) {
            int x0 = lx + ((int32_t)ls - t_left) / (int32_t)frames_per_px;
            int x1 = lx + ((int32_t)le - t_left) / (int32_t)frames_per_px;
            int cx0 = (x0 < lx) ? lx : x0;
            int cx1 = (x1 > lx + lw) ? (lx + lw) : x1;
            if (cx1 > cx0) {
                g.hline(cx0, 124, cx1 - cx0, lcol);
                if (x0 >= lx && x0 <= lx + lw) g.vline(x0, 122, 6, lcol);
                if (x1 >= lx && x1 <= lx + lw) g.vline(x1, 122, 6, lcol);
            }
        }
    }

    static const uint16_t FX_COLS[TFX_COUNT] = {
        col::CYAN, col::ORANGE, col::AMBER, col::PINK, col::REC_RED, col::VIOLET
    };

    for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
        int ty = 130 + t * (lane_h + lane_gap);
        int mid = ty + lane_h / 2;
        bool sel  = ((T.track_sel_mask  >> t) & 1u) != 0u;
        bool mute = ((T.track_mute_mask >> t) & 1u) != 0u;
        uint16_t tcol = mute ? col::DIM : col::TRACK[t];

        uint32_t ts = 0u, te = 0u;
        bool t_has_b = T.get_track_bounds((uint8_t)t, ts, te) && (te > ts + 1024u);

        char tn[2] = {(char)('1' + t), '\0'};
        g.text(10, mid - 3, tn, sel ? (rec_red ? col::REC_RED : tcol) : col::DIM, 1);
        if (sel) g.vline(20, ty + 4, lane_h - 8, rec_red ? col::REC_RED : tcol);
        g.hline(lx, mid, lw, sel ? col::GRID : rgb565(28, 28, 36));

        /* Highlighted FN+Scrub selection range on selected track(s) */
        if (sel && (T.selecting || T.has_selection)) {
            int32_t s0 = (int32_t)((T.sel_start <= T.sel_end) ? T.sel_start : T.sel_end);
            int32_t s1 = (int32_t)((T.sel_start <= T.sel_end) ? T.sel_end : T.sel_start);
            int sx0 = lx + (s0 - t_left) / (int32_t)frames_per_px;
            int sx1 = lx + (s1 - t_left) / (int32_t)frames_per_px;
            if (sx0 < lx) sx0 = lx;
            if (sx1 > lx + lw) sx1 = lx + lw;
            if (sx1 > sx0) {
                g.stroke_rect(sx0, ty + 1, sx1 - sx0, lane_h - 2, col::TEXT);
                g.hline(sx0, ty + 2, sx1 - sx0, col::CYAN);
            }
        }

        /* Audio clips rendered cleanly on the ONE shared timeline (zero ghost copies!) */
        for (int ci = 0; ci < TAPE_MAX_CLIPS; ci++) {
            const TapeClip& c = T.clips[ci];
            if (!c.active || c.track != t || c.len_frames == 0) continue;
            int32_t c0 = (int32_t)c.start_frame;
            int32_t c1 = c0 + (int32_t)c.len_frames;
            if (c1 < t_left || c0 > t_left + (int32_t)view_window_frames) continue;

            int x0 = lx + (c0 - t_left) / (int32_t)frames_per_px;
            int x1 = lx + (c1 - t_left) / (int32_t)frames_per_px;
            if (x0 < lx) x0 = lx;
            if (x1 > lx + lw) x1 = lx + lw;
            if (x1 <= x0) continue;

            g.hline(x0, ty + 3, x1 - x0, tcol);
            g.hline(x0, ty + lane_h - 4, x1 - x0, tcol);
            g.vline(x0, ty + 3, lane_h - 6, tcol);
            g.vline(x1 - 1, ty + 3, lane_h - 6, tcol);

            for (int px = x0 + 2; px < x1 - 1; px += 2) {
                int32_t tf = t_left + (px - lx) * (int32_t)frames_per_px;
                if (tf < 0) continue;
                float pk = T.peak_at(c, (uint32_t)tf, frames_per_px * 2u);
                int h = (int)(pk * (float)(lane_h / 2 - 5));
                if (h < 1) h = 1;
                g.vline(px, mid - h, h * 2, tcol);
            }
        }

        /* Luminous Non-Destructive FX Overlay Clips sitting cleanly over the track! */
        for (int fi = 0; fi < TAPE_MAX_FX_CLIPS; fi++) {
            const TapeFxClip& fx = T.fx_clips[fi];
            if (!fx.active || fx.track != t) continue;
            int32_t f0 = (int32_t)fx.start_frame;
            int32_t f1 = (int32_t)fx.end_frame;
            if (f1 < t_left || f0 > t_left + (int32_t)view_window_frames) continue;
            int x0 = lx + (f0 - t_left) / (int32_t)frames_per_px;
            int x1 = lx + (f1 - t_left) / (int32_t)frames_per_px;
            if (x0 < lx) x0 = lx;
            if (x1 > lx + lw) x1 = lx + lw;
            if (x1 <= x0 + 2) continue;
            uint16_t fcol = FX_COLS[fx.type % TFX_COUNT];
            g.stroke_rrect(x0, ty + 1, x1 - x0, lane_h - 2, 3, fcol);
            g.fill_rect(x0 + 2, ty + 2, 4, 3, fcol);
        }

        /* Live FX placement preview bracket while Hamburger Menu placement is active! */
        if (sel && T.fx_placing) {
            int32_t f0 = (int32_t)((T.fx_place_start <= (uint32_t)ph) ? T.fx_place_start : (uint32_t)ph);
            int32_t f1 = (int32_t)((T.fx_place_start <= (uint32_t)ph) ? (uint32_t)ph : T.fx_place_start);
            int x0 = lx + (f0 - t_left) / (int32_t)frames_per_px;
            int x1 = lx + (f1 - t_left) / (int32_t)frames_per_px;
            if (x0 < lx) x0 = lx;
            if (x1 > lx + lw) x1 = lx + lw;
            if (x1 <= x0 + 2) x1 = x0 + 6;
            uint16_t fcol = FX_COLS[T.last_fx_type % TFX_COUNT];
            g.stroke_rect(x0, ty, x1 - x0, lane_h, fcol);
        }

        /* Independent Per-Track Playhead Needle in SINGLES mode! */
        if (eff_loop == LOOP_SINGLES && T.playing) {
            if (T.recording && sel) {
                g.vline(ph_x, ty, lane_h, col::REC_RED);
                g.fill_rect(ph_x - 2, ty, 5, 2, col::REC_RED);
            } else if (t_has_b) {
                /* Subtle loop-bound ticks at [ts..te] + bright independent trackhead needle! */
                int bx0 = lx + ((int32_t)ts - t_left) / (int32_t)frames_per_px;
                int bx1 = lx + ((int32_t)te - t_left) / (int32_t)frames_per_px;
                if (bx0 >= lx && bx0 <= lx + lw) {
                    g.hline(bx0, ty + 1, 3, col::MUTED);
                    g.hline(bx0, ty + lane_h - 2, 3, col::MUTED);
                }
                if (bx1 >= lx && bx1 <= lx + lw) {
                    g.hline(bx1 - 2, ty + 1, 3, col::MUTED);
                    g.hline(bx1 - 2, ty + lane_h - 2, 3, col::MUTED);
                }
                int32_t tph = (int32_t)T.track_playhead_frame((uint8_t)t);
                int tx = lx + (tph - t_left) / (int32_t)frames_per_px;
                if (tx >= lx && tx <= lx + lw) {
                    g.vline(tx, ty + 1, lane_h - 2, col::TEXT);
                    g.fill_rect(tx - 2, ty, 5, 2, tcol);
                    g.fill_rect(tx - 2, ty + lane_h - 2, 5, 2, tcol);
                }
            }
        }
    }

    /* OP-1 Style "Lifted" Thin Horizontal Clipboard Bar floating cleanly above the tracks (y = 112..121)!
     * Start of bar is locked to the center trackhead (ph_x) so pressing Y drops it straight into place! */
    if (T.clipboard_has && T.clipboard_clip.len_frames > 0u && !singles_play) {
        const int by = 112;
        const int bh = 9;
        const int bmid = by + bh / 2;
        int bw = (int)(T.clipboard_clip.len_frames / frames_per_px);
        if (bw < 8) bw = 8;
        bool clipped_r = (ph_x + bw > lx + lw);
        int bx1 = clipped_r ? (lx + lw) : (ph_x + bw);
        int draw_w = bx1 - ph_x;
        uint16_t lcol = col::TRACK[T.clipboard_clip.track % NUM_TAPE_TRACKS];

        /* Subtle dotted vertical drop-alignment guides down to the selected target track(s)! */
        int target_bot = 130;
        for (int t = 0; t < NUM_TAPE_TRACKS; t++) {
            if ((T.track_sel_mask >> t) & 1u) target_bot = 130 + t * (lane_h + lane_gap) + 3;
        }
        for (int dy = by + bh + 1; dy < target_bot; dy += 3) {
            if (!clipped_r && bx1 < lx + lw) g.pixel(bx1 - 1, dy, lcol);
        }

        if (T.clipboard_is_cut) {
            /* CUT (lifted cleanly off track): solid tinted bar + crisp white top rim + bright waveform! */
            g.fill_rect(ph_x, by, draw_w, bh, rgb565(24, 24, 34));
            g.stroke_rect(ph_x, by, draw_w, bh, lcol);
            g.hline(ph_x, by, draw_w, col::TEXT);
        } else {
            /* COPY (twin lifted above intact original): hollow outlined bar + subtle double-copy ghost line! */
            g.stroke_rect(ph_x, by, draw_w, bh, lcol);
            if (draw_w > 4) g.hline(ph_x + 2, by - 2, draw_w - 2, col::DIM);
        }

        /* Miniature waveform inside the lifted bar so you recognize the exact audio clip! */
        for (int px = ph_x + 2; px < bx1 - 1; px += 2) {
            uint32_t rel = (uint32_t)(px - ph_x) * frames_per_px;
            float pk = T.peak_at_rel(T.clipboard_clip, rel, frames_per_px * 2u);
            int h = (int)(pk * 3.2f);
            if (h < 1) h = 1;
            if (h > 3) h = 3;
            g.vline(px, bmid - h, h * 2, T.clipboard_is_cut ? col::TEXT : lcol);
        }

        /* Overflow arrow cap if lifted segment extends past the right edge of viewport */
        if (clipped_r) {
            g.line(bx1 - 4, by + 2, bx1 - 1, bmid, col::TEXT);
            g.line(bx1 - 4, by + bh - 3, bx1 - 1, bmid, col::TEXT);
        }
    }

    /* Shared Center Playhead Needle (omitted during SINGLES playback where each track has its own needle!) */
    if (!(eff_loop == LOOP_SINGLES && T.playing)) {
        uint16_t ph_col = rec_red ? col::REC_RED : col::TEXT;
        if (T.clipboard_has && T.clipboard_clip.len_frames > 0u) {
            g.vline(ph_x, 120, 136, ph_col);
        } else {
            g.vline(ph_x, 126, 130, ph_col);
            g.fill_rect(ph_x - 2, 124, 5, 2, ph_col);
        }
    }

    /* Crisp Status Badges */
    static const char* SN_BADGE[SNAP_COUNT] = {"SNAP:OFF", "SNAP:BEAT", "SNAP:BAR", "SNAP:CLIP"};
    static const char* LP_KNOB[LOOP_COUNT]  = {"OFF", "ALL", "SNGL", "1", "2", "3", "4"};
    static const char* LP_BADGE[LOOP_COUNT] = {"", "LP:ALL", "LP:SNGL", "LP:1", "LP:2", "LP:3", "LP:4"};
    g.text(10, 266, SN_BADGE[T.snap_mode % SNAP_COUNT], T.snap_enabled ? col::AMBER : col::DIM, 1);
    if (T.fx_placing)          g.text_center(120, 266, "PLACING FX", col::PINK, 1);
    else if (T.has_selection)  g.text_center(120, 266, "X:COPY Y:CUT", col::CYAN, 1);
    else if (T.clipboard_has)  g.text_center(120, 266, T.clipboard_is_cut ? "CUT  Y:DROP" : "COPY  Y:DROP", col::TRACK[T.clipboard_clip.track % NUM_TAPE_TRACKS], 1);

    if (fabsf(T.tape_speed - 1.0f) > 0.005f) {
        char spb[10];
        Canvas::fmt_int((int32_t)(T.tape_speed * 100.0f + (T.tape_speed >= 0.0f ? 0.5f : -0.5f)), spb, 6);
        int l = 0; while (spb[l]) l++;
        if (l < 8) { spb[l++] = '%'; spb[l] = '\0'; }
        g.text_right(230, 266, spb, col::AMBER, 1);
    } else if (eff_loop != LOOP_OFF) {
        uint16_t lbc = (eff_loop >= LOOP_TRK_1 && eff_loop <= LOOP_TRK_4)
                     ? col::TRACK[(int)(eff_loop - LOOP_TRK_1)] : col::ENC_CORAL;
        g.text_right(230, 266, LP_BADGE[eff_loop % LOOP_COUNT], lbc, 1);
    }

    /* 3. Smart Context 4-Knob Footer: Hovered FX Clip -> Hovered Audio Clip -> Global Tape */
    const TapeFxClip* afx = T.active_fx_clip();
    const TapeClip*   ac  = T.active_clip();
    char b0[10], b1[10], b2[10], b3[10];

    if (afx && !T.recording) {
        static const char* FX_TITLES[TFX_COUNT] = {"FX:SPEED", "FX:VOL", "FX:GRAIN", "FX:FILT", "FX:CRUSH", "FX:SPACE"};
        static const char* FX_L[TFX_COUNT][4] = {
            {"SPD", "WOW", "DIR", "MIX"},
            {"VOL", "PAN", "TRM", "SPD"},
            {"AGE", "WRM", "FLT", "TON"},
            {"CUT", "RES", "MOD", "MIX"},
            {"BIT", "SR",  "DRV", "MIX"},
            {"MIX", "TIM", "FB",  "TON"}
        };
        if (!T.fx_placing && !T.has_selection && !T.clipboard_has) g.text_center(120, 266, FX_TITLES[afx->type % TFX_COUNT], FX_COLS[afx->type % TFX_COUNT], 1);
        /* Show real musical units for SPEED / VOL / FILT / SPACE! */
        Canvas::fmt_pct(afx->p[0], b0, sizeof(b0));
        Canvas::fmt_pct(afx->p[1], b1, sizeof(b1));
        Canvas::fmt_pct(afx->p[2], b2, sizeof(b2));
        Canvas::fmt_pct(afx->p[3], b3, sizeof(b3));
        if (afx->type == TFX_SPEED) {
            int spx10 = (int)(TapeEngine::fx_speed_from_norm(afx->p[0]) * 10.0f + 0.5f);
            Canvas::fmt_int(spx10 / 10, b0, 6);
            int l = 0; while (b0[l]) l++;
            b0[l++] = '.'; b0[l++] = (char)('0' + (spx10 % 10)); b0[l++] = 'X'; b0[l] = '\0';
            b2[0] = (afx->p[2] > 0.5f) ? 'R' : 'F';
            b2[1] = (afx->p[2] > 0.5f) ? 'E' : 'W';
            b2[2] = (afx->p[2] > 0.5f) ? 'V' : 'D';
            b2[3] = '\0';
        } else if (afx->type == TFX_VOLUME) {
            int vpct = (int)(afx->p[0] * 200.0f + 0.5f);
            Canvas::fmt_int(vpct, b0, 6);
            int l = 0; while (b0[l]) l++;
            b0[l++] = '%'; b0[l] = '\0';
            int pv = (int)((afx->p[1] - 0.5f) * 200.0f);
            if (pv > -5 && pv < 5) { b1[0] = 'C'; b1[1] = '\0'; }
            else { b1[0] = (pv < 0) ? 'L' : 'R'; Canvas::fmt_int(pv < 0 ? -pv : pv, b1 + 1, 7); }
            int hz = (int)(1.0f + afx->p[3] * 13.0f + 0.5f);
            Canvas::fmt_int(hz, b3, 6);
            int l3 = 0; while (b3[l3]) l3++;
            b3[l3++] = 'H'; b3[l3++] = 'Z'; b3[l3] = '\0';
        } else if (afx->type == TFX_FILTER) {
            Canvas::fmt_hz(SoundEngine::norm_to_cutoff_hz(afx->p[0]), b0, sizeof(b0));
            const char* fm = (afx->p[2] < 0.33f) ? "LP" : ((afx->p[2] < 0.66f) ? "HP" : "BP");
            b2[0] = fm[0]; b2[1] = fm[1]; b2[2] = '\0';
        } else if (afx->type == TFX_SPACE) {
            int ms = (int)(20.0f + afx->p[1] * 640.0f + 0.5f);
            Canvas::fmt_int(ms, b1, 6);
            int l = 0; while (b1[l]) l++;
            b1[l++] = 'M'; b1[l++] = 'S'; b1[l] = '\0';
        }
        g.draw_knob_min(0, FX_L[afx->type][0], b0, col::ENC_BLUE);
        g.draw_knob_min(1, FX_L[afx->type][1], b1, col::ENC_MINT);
        g.draw_knob_min(2, FX_L[afx->type][2], b2, col::ENC_WHITE);
        g.draw_knob_min(3, FX_L[afx->type][3], b3, col::ENC_CORAL);
    } else if (ac && !T.recording) {
        if (!T.fx_placing && !T.has_selection && !T.clipboard_has) g.text_center(120, 266, ac->reverse ? "CLIP REV" : "CLIP", col::AMBER, 1);
        Canvas::fmt_int((int32_t)(ac->speed * 100.0f + 0.5f), b0, sizeof(b0));
        int l0 = 0; while (b0[l0]) l0++; if (l0 < 8) { b0[l0++] = '%'; b0[l0] = '\0'; }
        Canvas::fmt_int((int32_t)(ac->gain * 100.0f + 0.5f), b1, sizeof(b1));
        int l1 = 0; while (b1[l1]) l1++; if (l1 < 8) { b1[l1++] = '%'; b1[l1] = '\0'; }
        Canvas::fmt_signed((int32_t)(ac->pan * 100.0f), b2, sizeof(b2));
        Canvas::fmt_int((int32_t)ac->fade_ms, b3, sizeof(b3));
        g.draw_knob_min(0, "SPD",  b0, col::ENC_BLUE,  T.selected_clip_param == 0);
        g.draw_knob_min(1, "VOL",  b1, col::ENC_MINT,  T.selected_clip_param == 1);
        g.draw_knob_min(2, "PAN",  b2, col::ENC_WHITE, T.selected_clip_param == 2);
        g.draw_knob_min(3, app.fn_held ? "REV" : "FADE", app.fn_held ? (ac->reverse ? "ON" : "OFF") : b3,
                        col::ENC_CORAL, T.selected_clip_param >= 3);
    } else {
        Canvas::fmt_int((int32_t)(T.tape_speed * 100.0f + (T.tape_speed >= 0.0f ? 0.5f : -0.5f)), b0, sizeof(b0));
        int l0 = 0; while (b0[l0]) l0++; if (l0 < 8) { b0[l0++] = '%'; b0[l0] = '\0'; }
        int p_trk = 0;
        for (int t = 0; t < 4; t++) if ((T.track_sel_mask >> t) & 1u) { p_trk = t; break; }
        Canvas::fmt_int((int32_t)(T.track_vol[p_trk] * 100.0f + 0.5f), b1, sizeof(b1));
        int l1 = 0; while (b1[l1]) l1++; if (l1 < 8) { b1[l1++] = '%'; b1[l1] = '\0'; }
        g.draw_knob_min(0, "SPD",  b0,   col::ENC_BLUE);
        g.draw_knob_min(1, "VOL",  b1,   col::ENC_MINT);
        g.draw_knob_min(2, "POS",  tstr, col::ENC_WHITE);
        g.draw_knob_min(3, "LOOP", LP_KNOB[eff_loop % LOOP_COUNT], col::ENC_CORAL);
    }
}

/* ==================== PTN VIEW: PURE OP-1 ENDLESS SEQUENCER ==================== */
static void draw_view_seq(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    const EndlessSequencer& S = app.seq;
    draw_minimal_header(g, app, "ENDLESS", now_ms);

    /* Authentic OP-1 Endless screen: giant step number in the SAME clean geometric font,
       centered on pure #000000 black, incrementing with every step forward! */
    int shown_num = S.playing ? (S.play_step + 1) : S.length;
    if (shown_num < 0) shown_num = 0;
    if (shown_num > 99) shown_num = 99;

    char nbuf[8];
    Canvas::fmt_int(shown_num, nbuf, sizeof(nbuf));
    uint16_t num_col = S.playing ? col::TEXT : (S.step_rec ? col::ENC_CORAL : col::ENC_BLUE);
    /* Giant smooth anti-aliased Bubbler One numeral (exact same typeface used across entire UI!) */
    g.text_center(120, 86, nbuf, num_col, 3);

    /* Subtle polyphonic chord indicator dots underneath the number (or TIE badge when extending note!) */
    int active_idx = S.playing ? (S.play_step % (S.length > 0 ? S.length : 1)) : (S.length - 1);
    int chord_n = (active_idx >= 0 && active_idx < S.length) ? S.steps[active_idx].count : 0;
    bool is_tie = (active_idx >= 0 && active_idx < S.length) ? S.steps[active_idx].tie : false;
    if (is_tie) {
        g.text_center(120, 196, "TIE", col::ENC_BLUE, 1);
    } else if (chord_n > 0) {
        int span = (chord_n - 1) * 12;
        for (int i = 0; i < chord_n; i++) {
            g.fill_circle(120 - span / 2 + i * 12, 200, 3, (i == 0) ? col::ENC_BLUE : col::ENC_MINT);
        }
    } else if (S.length > 0) {
        g.circle(120, 200, 3, col::DIM);
    }

    /* Step Articulation Strip: clearly distinguishes separate A A (gapped pills) vs continuous A-- (joined tie bar)! */
    if (S.length > 0) {
        const int bw = 192, by = 222;
        int vis_n = (S.length <= 16) ? S.length : 16;
        int start_i = 0;
        if (S.length > 16 && active_idx >= 12) {
            start_i = active_idx - 11;
            if (start_i > S.length - 16) start_i = S.length - 16;
        }
        int sw = bw / vis_n;
        if (sw < 6) sw = 6;
        int total_w = sw * vis_n;
        int ox = 120 - total_w / 2;

        for (int k = 0; k < vis_n; k++) {
            int si = start_i + k;
            int sx0 = ox + k * sw;
            int sx1 = sx0 + sw;
            bool cur = (si == active_idx);
            const auto& st = S.steps[si];
            bool next_ties = ((si + 1) < S.length) && S.steps[si + 1].tie;
            int pad = (sw >= 10) ? 3 : 2;

            if (st.tie) {
                /* Tied / extended note: UNBROKEN solid horizontal bar bridging seamlessly from previous step! */
                uint16_t tc = cur ? col::TEXT : col::ENC_BLUE;
                int x_l = (k > 0) ? (sx0 - pad) : sx0;
                int x_r = next_ties ? sx1 : (sx1 - pad);
                if (x_r > x_l) g.fill_rect(x_l, by + 1, x_r - x_l, 4, tc);
            } else if (st.count == 0) {
                /* Rest step: tiny faint center dot */
                g.fill_circle((sx0 + sx1) / 2, by + 2, 1, cur ? col::TEXT : col::GRID);
            } else {
                /* Fresh articulated note trigger: distinct gapped pill (bridges smoothly right ONLY if next step ties!) */
                uint16_t nc = cur ? col::TEXT : (next_ties ? col::ENC_BLUE : (S.step_rec && !S.playing ? col::ENC_CORAL : col::ENC_MINT));
                int x_l = sx0 + pad;
                int x_r = next_ties ? sx1 : (sx1 - pad);
                int pw = x_r - x_l;
                if (pw < 3) pw = 3;
                g.fill_rect(x_l, by, pw, 5, nc);
            }
            if (cur) {
                g.fill_rect((sx0 + sx1) / 2 - 1, by + 8, 3, 2, col::TEXT);
            }
        }
    }

    if (S.has_pending_tr) {
        char tb[12] = {'N', 'E', 'X', 'T', ' ', '\0'};
        Canvas::fmt_signed(S.pending_transpose, tb + 5, 7);
        g.text_center(120, 240, tb, col::ENC_MINT, 1);
    } else if (S.transpose != 0) {
        char tb[8];
        Canvas::fmt_signed(S.transpose, tb, sizeof(tb));
        g.text_center(120, 240, tb, col::AMBER, 1);
    } else if (!S.playing && S.step_rec) {
        g.text_center(120, 240, "STEP REC", col::ENC_CORAL, 1);
    }

    static const char* DIVS[4] = {"1/4", "1/8", "1/16", "1/32"};
    char b1[10], b2[10], b3[10];
    Canvas::fmt_pct(S.swing / 0.45f, b1, sizeof(b1));
    Canvas::fmt_pct(S.gate, b2, sizeof(b2));
    Canvas::fmt_int((int32_t)(app.tape.bpm + 0.5f), b3, sizeof(b3));
    g.draw_knob_min(0, "RATE", DIVS[S.step_div & 3u], col::ENC_BLUE);
    g.draw_knob_min(1, "SWNG", b1, col::ENC_MINT);
    g.draw_knob_min(2, "GATE", b2, col::ENC_WHITE);
    g.draw_knob_min(3, "BPM",  b3, col::ENC_CORAL);
}

/* ==================== MEM / PROJECT / SETTINGS (REDESIGNED MINIMAL VIEWS ON PURE BLACK) ==================== */
static void draw_view_mem(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "MEM", now_ms);
    static const char* MT[3] = {"PATCH", "SMP", "RAM"};
    draw_min_tabs(g, MT, 3, app.mem_tab, col::TEXT);

    if (app.mem_tab == 0) {
        /* PATCH Library: 14 slots, scrollable 8-row list with active marker, dirty *, OK:LOAD X:DEL Y:REN */
        int sel = (int)(app.mem_sel % GrooveboxApp::MAX_PATCHES);
        int scroll = (sel >= 8) ? (sel - 7) : 0;
        if (scroll > GrooveboxApp::MAX_PATCHES - 9) scroll = GrooveboxApp::MAX_PATCHES - 9;
        if (scroll < 0) scroll = 0;

        for (int r = 0; r < 9; r++) {
            int i = scroll + r;
            int y = 50 + r * 25;
            bool is_sel = (sel == i);
            bool is_act = (app.active_patch_idx == i);
            const PatchSlotMeta& pm = app.patches[i];

            if (is_sel) g.fill_circle(12, y + 4, 2, col::ENC_BLUE);
            if (is_act) g.fill_circle(20, y + 4, 2, app.patch_dirty ? col::AMBER : col::ENC_MINT);

            uint16_t nc = is_sel ? col::TEXT : (pm.occupied ? col::MUTED : col::GRID);
            g.text(30, y, pm.occupied ? pm.name : "[EMPTY]", nc, 1);
            if (pm.occupied) {
                const char* et = (pm.engine < ENGINE_COUNT) ? ENG_SHORT[pm.engine] : "SYNTH";
                g.text_right(228, y, et, is_sel ? col::ENC_BLUE : col::DIM, 1);
            }
        }
        if (app.mem_status_str[0]) {
            g.text_center(120, 294, app.mem_status_str, col::REC_RED, 1);
        } else if (!app.patches[sel].occupied) {
            g.text_center(120, 294, "OK:SAVE NEW PATCH", col::ENC_BLUE, 1);
        } else {
            g.text_center(120, 294, "OK:LOAD   X:DEL   Y:REN", col::DIM, 1);
        }
    } else if (app.mem_tab == 1) {
        /* SAMPLE Library: 8 slots (Slot 0 = Factory Kit, Slots 1..7 = SD-saved Samples!) */
        int sel = (int)(app.mem_sel % GrooveboxApp::MAX_SAMPLES);
        for (int i = 0; i < GrooveboxApp::MAX_SAMPLES; i++) {
            int y = 52 + i * 27;
            bool is_sel = (sel == i);
            bool is_act = (app.active_sample_idx == i);
            const SampleSlotMeta& sm = app.samples[i];

            if (is_sel) g.fill_circle(12, y + 4, 2, col::ENC_MINT);
            if (is_act) g.fill_circle(20, y + 4, 2, app.sample_dirty ? col::AMBER : col::ENC_BLUE);

            uint16_t nc = is_sel ? col::TEXT : (sm.occupied ? col::MUTED : col::GRID);
            g.text(30, y, sm.occupied ? sm.name : "[EMPTY]", nc, 1);
            if (sm.occupied) {
                if (i == 0) {
                    g.text_right(228, y, "KIT", is_sel ? col::ENC_MINT : col::DIM, 1);
                } else {
                    char sb[10];
                    int tenths = (int)((sm.length_frames * 10u) / SAMPLE_RATE);
                    Canvas::fmt_int(tenths / 10, sb, 6);
                    int l = 0; while (sb[l]) l++;
                    if (l < 7) { sb[l++] = '.'; sb[l++] = (char)('0' + (tenths % 10)); sb[l++] = 'S'; sb[l] = '\0'; }
                    g.text_right(228, y, sb, is_sel ? col::ENC_MINT : col::DIM, 1);
                }
            }
        }
        if (app.mem_status_str[0]) {
            g.text_center(120, 294, app.mem_status_str, col::REC_RED, 1);
        } else if (sel > 0 && !app.samples[sel].occupied) {
            g.text_center(120, 294, "OK:SAVE NEW SAMPLE", col::ENC_MINT, 1);
        } else {
            g.text_center(120, 294, "OK:LOAD   X:DEL   Y:REN", col::DIM, 1);
        }
    } else {
        /* RAM & Storage Telemetry Tab */
        float tu = app.tape.pool_usage01();
        float su = (app.sound.sample_buf().capacity > 0)
                 ? ((float)app.sound.sample_buf().length / (float)app.sound.sample_buf().capacity) : 0.0f;
        float mu = (float)MultisampleBank::pool_used_pct() * 0.01f;
        char tp[8], sp[8], mp[8];
        Canvas::fmt_pct(tu, tp, sizeof(tp));
        Canvas::fmt_pct(su, sp, sizeof(sp));
        Canvas::fmt_pct(mu, mp, sizeof(mp));

        g.text(16, 56, "TAPE POOL", col::MUTED, 1);
        g.text_right(224, 56, tp, col::ENC_BLUE, 1);
        g.hline(16, 72, 208, col::GRID);
        g.fill_rect(16, 71, (int)(tu * 208.0f), 3, col::ENC_BLUE);

        g.text(16, 98, "SAMPLE POOL", col::MUTED, 1);
        g.text_right(224, 98, sp, col::ENC_MINT, 1);
        g.hline(16, 114, 208, col::GRID);
        g.fill_rect(16, 113, (int)(su * 208.0f), 3, col::ENC_MINT);

        g.text(16, 140, "MULTI POOL", col::MUTED, 1);
        g.text_right(224, 140, mp, col::ENC_WHITE, 1);
        g.hline(16, 156, 208, col::GRID);
        g.fill_rect(16, 155, (int)(mu * 208.0f), 3, col::ENC_WHITE);

        g.text(16, 184, "SD CARD", col::MUTED, 1);
        g.text_right(224, 184, app.sd_ready ? "READY" : "NO SD", app.sd_ready ? col::ENC_MINT : col::REC_RED, 1);

        g.text(16, 214, "AUTO SAVE", col::MUTED, 1);
        g.text_right(224, 214, app.settings.auto_recovery ? "ON" : "OFF", col::AMBER, 1);

        g.text(16, 244, "POWER", col::MUTED, 1);
        if (app.power_plugged_in) {
            g.text_right(224, 244, "PLUGGED IN", col::ENC_BLUE, 1);
        } else {
            static const char* B_PCT[5] = {"LOW", "25%", "50%", "75%", "100%"};
            uint8_t bl = (app.battery_level <= 4u) ? app.battery_level : 4u;
            uint16_t bc = (bl >= 3u) ? col::ENC_MINT : ((bl == 2u) ? col::AMBER : col::REC_RED);
            g.text_right(224, 244, B_PCT[bl], bc, 1);
        }

        g.text(16, 274, "PATCH STATE", col::MUTED, 1);
        g.text_right(224, 274, app.patch_dirty ? "UNSAVED*" : "CLEAN", app.patch_dirty ? col::AMBER : col::DIM, 1);
    }
}

static void draw_view_songs(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "PROJECT", now_ms);

    if (app.proj_mode == 0 && app.active_song_idx >= 0 && app.active_song_idx < GrooveboxApp::MAX_SONGS &&
        app.songs[app.active_song_idx].occupied) {
        /* Redesigned PROJECT Hub: Active Project Title + Metadata + 5 Clear Actions */
        const SongSlotMeta& cur = app.songs[app.active_song_idx];
        char title[20];
        int tl = 0;
        while (cur.name[tl] && tl < 15) { title[tl] = cur.name[tl]; tl++; }
        if (app.project_dirty && tl < 17) title[tl++] = '*';
        title[tl] = '\0';

        g.text_center(120, 34, title, col::TEXT, 2);

        /* Compact metadata bar: BPM + 4 Track indicators + SD status */
        char mb[14];
        Canvas::fmt_int((int32_t)(app.tape.bpm + 0.5f), mb, 8);
        int ml = 0; while (mb[ml]) ml++;
        mb[ml++] = ' '; mb[ml++] = 'B'; mb[ml++] = 'P'; mb[ml++] = 'M'; mb[ml] = '\0';
        g.text(16, 66, mb, col::DIM, 1);
        for (int t = 0; t < 4; t++) {
            bool used = false;
            for (int c = 0; c < TAPE_MAX_CLIPS; c++) {
                if (app.tape.clips[c].active && app.tape.clips[c].track == t && app.tape.clips[c].len_frames > 0) {
                    used = true; break;
                }
            }
            g.fill_circle(105 + t * 10, 70, 3, used ? col::TRACK[t] : col::GRID);
        }
        g.text_right(224, 66, app.sd_ready ? "SD OK" : "NO SD", app.sd_ready ? col::ENC_MINT : col::REC_RED, 1);
        g.hline(14, 84, 212, col::GRID);

        static const char* ACTIONS[5] = {
            "SAVE PROJECT",
            "RETITLE PROJECT",
            "SWITCH PROJECT",
            "EXPORT WAV",
            "DELETE PROJECT"
        };
        for (int i = 0; i < 5; i++) {
            int y = 104 + i * 31;
            bool sel = (app.proj_action_sel == i);
            bool is_del = (i == 4);
            uint16_t dot_c = is_del ? col::REC_RED : col::VIOLET;
            uint16_t txt_c = sel ? (is_del ? col::REC_RED : col::TEXT) : col::MUTED;
            if (sel) g.fill_circle(24, y + 4, 3, dot_c);
            g.text(38, y, ACTIONS[i], txt_c, 1);
            if (i == 2) g.text_right(220, y, ">", sel ? col::VIOLET : col::GRID, 1);
        }

        if (app.proj_status_str[0]) {
            bool is_err = (app.proj_status_str[0] == 'N' && app.proj_status_str[1] == 'O') ||
                          (app.proj_status_str[0] == 'W' && app.proj_status_str[1] == 'R') ||
                          (app.proj_status_str[0] == 'E' && app.proj_status_str[1] == 'X') ||
                          (app.proj_status_str[0] == 'S' && app.proj_status_str[1] == 'L');
            g.text_center(120, 294, app.proj_status_str, is_err ? col::REC_RED : col::ENC_MINT, 1);
        } else {
            g.text_center(120, 294, "UP/DN:MOVE   OK:SELECT", col::DIM, 1);
        }
    } else {
        /* Switch Project Browser: + NEW PROJECT + 8 Project Slots! */
        g.text_center(120, 26, "SWITCH PROJECT", col::VIOLET, 1);

        bool new_sel = (app.proj_list_sel == 0);
        if (new_sel) g.fill_circle(14, 52, 2, col::ENC_MINT);
        g.text(26, 48, "+ NEW PROJECT", new_sel ? col::ENC_MINT : col::ENC_BLUE, 1);
        g.hline(14, 65, 212, col::GRID);

        for (int s = 0; s < GrooveboxApp::MAX_SONGS; s++) {
            int y = 74 + s * 25;
            bool sel = (app.proj_list_sel == (uint8_t)(s + 1));
            const SongSlotMeta& sm = app.songs[s];
            bool act = (app.active_song_idx == s && sm.occupied);
            if (sel) g.fill_circle(14, y + 4, 2, col::VIOLET);
            if (act) g.fill_circle(22, y + 4, 2, col::ENC_MINT);
            uint16_t nc = sel ? col::TEXT : (sm.occupied ? col::MUTED : col::GRID);
            g.text(32, y, sm.occupied ? sm.name : "[EMPTY]", nc, 1);
            if (sm.occupied) {
                for (int t = 0; t < 4; t++) {
                    bool u = ((sm.tracks_used_mask >> t) & 1u) != 0u;
                    g.fill_circle(190 + t * 9, y + 4, 2, u ? col::TRACK[t] : col::GRID);
                }
            }
        }
        if (app.proj_status_str[0]) {
            g.text_center(120, 294, app.proj_status_str, col::REC_RED, 1);
        } else {
            g.text_center(120, 294, "OK:OPEN  X:DEL  Y:REN", col::DIM, 1);
        }
    }
}

static void draw_view_settings(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    draw_minimal_header(g, app, "SETUP", now_ms);
    const char* knobs[5]  = {"T", "A", "B", "C", "D"};
    const uint16_t kcol[5]= {col::MUTED, col::ENC_BLUE, col::ENC_MINT, col::ENC_WHITE, col::ENC_CORAL};
    const char* labels[5] = {"TEMPO", "AUX / MIC", "MIDI CH", app.fn_held ? "UI STYLE" : "VELOCITY", "AUTO SAVE"};
    char vals[5][14];
    Canvas::fmt_int((int32_t)(app.tape.bpm + 0.5f), vals[0], 14);
    if (app.sync_in_locked) {
        int l0 = 0; while (vals[0][l0]) l0++;
        if (l0 < 9) { vals[0][l0++]=' '; vals[0][l0++]='S'; vals[0][l0++]='Y'; vals[0][l0++]='N'; vals[0][l0++]='C'; vals[0][l0]='\0'; }
    }
    if (app.fn_held) {
        const char* ms = app.settings.aux_monitor ? "MON ON" : "MON OFF";
        int mi = 0; while (ms[mi]) { vals[1][mi] = ms[mi]; mi++; } vals[1][mi] = '\0';
    } else {
        int db = (int)(app.settings.aux_in_gain * 54.0f + 0.5f);
        vals[1][0] = '+';
        Canvas::fmt_int(db, vals[1] + 1, 8);
        int l = 0; while (vals[1][l]) l++;
        vals[1][l++] = 'D'; vals[1][l++] = 'B';
        if (app.settings.aux_in_gain >= 0.45f) {
            vals[1][l++] = ' '; vals[1][l++] = 'M'; vals[1][l++] = 'I'; vals[1][l++] = 'C';
        } else {
            vals[1][l++] = ' '; vals[1][l++] = 'L'; vals[1][l++] = 'I'; vals[1][l++] = 'N';
        }
        vals[1][l] = '\0';
    }
    Canvas::fmt_int(app.settings.midi_channel, vals[2], 14);
    if (app.fn_held) {
        const char* st_s = (app.settings.ui_style == STYLE_RETRO) ? "RETRO" : "MIN";
        int si = 0; while (st_s[si]) { vals[3][si] = st_s[si]; si++; } vals[3][si] = '\0';
    } else {
        static const char* VC_NAMES[VEL_COUNT] = {"OFF", "SOFT", "LINEAR", "HARD", "WIDE"};
        int vci = ((int)app.settings.vel_curve < (int)VEL_COUNT) ? (int)app.settings.vel_curve : (int)VEL_LINEAR;
        const char* vs = VC_NAMES[vci];
        int vi = 0; while (vs[vi]) { vals[3][vi] = vs[vi]; vi++; } vals[3][vi] = '\0';
    }
    vals[4][0] = 'O'; vals[4][1] = app.settings.auto_recovery ? 'N' : 'F';
    vals[4][2] = app.settings.auto_recovery ? '\0' : 'F'; vals[4][3] = '\0';

    for (int i = 0; i < 5; i++) {
        int y = 44 + i * 28;
        g.text(14, y, knobs[i], kcol[i], 1);
        g.text(32, y, labels[i], col::TEXT, 1);
        g.text_right(224, y, vals[i], kcol[i], 1);
    }

    /* Crisp Live Velocity-to-Volume Curve Preview (responds to Knob C & live keypresses!) */
    {
        const int gx = 14, gy = 186, gw = 76, gh = 34;
        g.vline(gx, gy, gh, col::GRID);
        g.hline(gx, gy + gh, gw, col::GRID);
        int px = gx, py = gy + gh;
        for (int i = 0; i <= 19; i++) {
            uint8_t v = (uint8_t)((i * 127) / 19);
            float g01 = SoundEngine::eval_vel_gain(v, app.settings.vel_curve);
            int sx = gx + (i * gw) / 19;
            int sy = gy + gh - (int)(g01 * (float)(gh - 2)) - 1;
            if (i > 0) g.line(px, py, sx, sy, col::ENC_WHITE);
            px = sx; py = sy;
        }
        /* Live dot on curve showing last played key velocity! */
        uint8_t lv = (app.settings.vel_curve == VEL_OFF) ? 100u : app.last_key_vel;
        float lg = SoundEngine::eval_vel_gain(lv, app.settings.vel_curve);
        int dx = gx + ((int)lv * gw) / 127;
        int dy = gy + gh - (int)(lg * (float)(gh - 2)) - 1;
        g.fill_circle(dx, dy, 2, col::TEXT);

        /* Right of curve: compact status readouts (FN+A MON, USB, SD) */
        bool mon_on = (app.settings.aux_monitor || (app.usb_audio_rx_active && app.usb_monitor));
        g.text(104, 188, mon_on ? "FN+A MON:ON" : "FN+A MON:OFF", mon_on ? col::ENC_MINT : col::DIM, 1);
        g.text(104, 206, app.usb_audio_rx_active ? "USB:IN" : (app.usb_connected ? "USB:OK" : "USB:--"),
               app.usb_audio_rx_active ? col::ENC_BLUE : (app.usb_connected ? col::ENC_MINT : col::DIM), 1);
        g.text_right(224, 206, app.sd_ready ? "SD:OK" : "SD:NO",
                     app.sd_ready ? col::ENC_MINT : col::REC_RED, 1);
    }

    if (app.hw_diag_line1[0]) g.text(14, 240, app.hw_diag_line1, col::ENC_BLUE, 1);
    if (app.hw_diag_line2[0]) g.text(14, 260, app.hw_diag_line2, col::AMBER, 1);
    g.text_center(120, 294, "OK:CREDITS", col::DIM, 1);
}

/* ==================== MINIMAL POPUPS ON PURE BLACK ==================== */
static void draw_popups(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    if (app.active_popup == POPUP_METRONOME) {
        g.fill_rect(14, 58, 212, 174, col::BG);
        g.stroke_rect(14, 58, 212, 174, col::AMBER);
        g.text_center(120, 68, "METRONOME", col::AMBER, 1);

        char b_bpm[8], b_ci[8], b_vol[8];
        Canvas::fmt_int((int32_t)(app.tape.bpm + 0.5f), b_bpm, sizeof(b_bpm));
        Canvas::fmt_int(app.metro.countin_beats, b_ci, sizeof(b_ci));
        Canvas::fmt_pct(app.metro.volume, b_vol, sizeof(b_vol));

        /* Direct TYPE, A, B, C, D mapping (no duplicate footer needed!) */
        g.text(24, 96,  "T  CLICK", col::MUTED, 1);     g.text_right(214, 96,  app.metro.enabled ? "ON" : "OFF", app.metro.enabled ? col::ENC_MINT : col::DIM, 1);
        g.text(24, 120, "A  BPM",   col::ENC_BLUE, 1);  g.text_right(214, 120, b_bpm, col::TEXT, 1);
        g.text(24, 144, "B  COUNT", col::ENC_MINT, 1);  g.text_right(214, 144, b_ci,  col::AMBER, 1);
        g.text(24, 168, "C  SNAP",  col::ENC_WHITE, 1); g.text_right(214, 168, app.tape.snap_enabled ? "ON" : "FREE", app.tape.snap_enabled ? col::ENC_BLUE : col::DIM, 1);
        g.text(24, 192, "D  VOL",   col::ENC_CORAL, 1); g.text_right(214, 192, b_vol, col::TEXT, 1);
    } else if (app.active_popup == POPUP_SAVE_AS) {
        g.fill_rect(22, 92, 196, 118, col::BG);
        g.stroke_rect(22, 92, 196, 118, col::ENC_MINT);
        g.text_center(120, 104, "SAVE / EXPORT", col::ENC_MINT, 1);
        static const char* OPTS[3] = {"SAVE PROJECT", "SAVE PATCH", "EXPORT WAV"};
        for (int i = 0; i < 3; i++) {
            int y = 130 + i * 24;
            bool s = (app.save_modal_sel == i);
            g.text_center(120, y, OPTS[i], s ? col::TEXT : col::DIM, 1);
            if (s) g.fill_circle(38, y + 3, 2, col::ENC_MINT);
        }
    } else if (app.active_popup == POPUP_UNSAVED_PROMPT) {
        g.fill_rect(18, 94, 204, 118, col::BG);
        g.stroke_rect(18, 94, 204, 118, col::AMBER);
        g.text_center(120, 106, app.unsaved_is_sample ? "UNSAVED SAMPLE" : "UNSAVED PATCH", col::AMBER, 1);
        g.text_center(120, 126, "SAVE BEFORE LOADING?", col::MUTED, 1);
        g.text(38, 156, "OK", col::ENC_MINT, 1);
        g.text(78, 156, "SAVE & NAME", col::TEXT, 1);
        g.text(38, 180, "CLR", col::REC_RED, 1);
        g.text(78, 180, "DISCARD", col::MUTED, 1);
    } else if (app.active_popup == POPUP_NAME_EDITOR) {
        g.fill_rect(12, 82, 216, 146, col::BG);
        g.stroke_rect(12, 82, 216, 146, col::ENC_BLUE);
        const char* title = "RENAME";
        switch (app.name_kind) {
            case NAME_PROJECT_RETITLE:  title = "RETITLE PROJECT";  break;
            case NAME_PATCH_RENAME:     title = "RENAME PATCH";     break;
            case NAME_PATCH_SAVE_NEW:   title = "SAVE PATCH AS";    break;
            case NAME_SAMPLE_RENAME:    title = "RENAME SAMPLE";    break;
            case NAME_SAMPLE_SAVE_NEW:  title = "SAVE SAMPLE AS";   break;
            case NAME_MULTISAMPLE_SAVE: title = "SAVE MULTISAMPLE"; break;
            default: break;
        }
        g.text_center(120, 94, title, col::ENC_BLUE, 1);

        int len = 0;
        while (app.name_buf[len] && len < 12) len++;
        if (len < 1) len = 1;
        const int cell_w = 15;
        int start_x = 120 - (len * cell_w) / 2;
        int cy = 132;

        for (int i = 0; i < len; i++) {
            int cx = start_x + i * cell_w + cell_w / 2;
            bool cur = (i == (int)app.name_cursor);
            char cs[2] = {app.name_buf[i] ? app.name_buf[i] : '_', '\0'};
            if (cur) {
                g.stroke_rect(cx - 7, cy - 5, 14, 27, col::ENC_BLUE);
                /* Tiny up/down arrows indicating character dial */
                g.line(cx - 3, cy - 9, cx, cy - 12, col::ENC_BLUE);
                g.line(cx + 3, cy - 9, cx, cy - 12, col::ENC_BLUE);
                g.line(cx - 3, cy + 25, cx, cy + 28, col::ENC_BLUE);
                g.line(cx + 3, cy + 25, cx, cy + 28, col::ENC_BLUE);
            }
            g.text_center(cx, cy, cs, cur ? col::TEXT : col::MUTED, 2);
        }

        g.text_center(120, 184, "A/UP/DN:CHAR   +/-:POS", col::DIM, 1);
        g.text_center(120, 204, "OK:SAVE    CLR:DEL/ESC", col::ENC_MINT, 1);
    } else if (app.active_popup == POPUP_CONFIRM_DELETE) {
        g.fill_rect(18, 94, 204, 118, col::BG);
        g.stroke_rect(18, 94, 204, 118, col::REC_RED);
        const char* title = "DELETE?";
        const char* item  = "";
        if (app.del_kind == DEL_PROJECT) {
            title = "DELETE PROJECT?";
            item = app.songs[app.del_target_idx % GrooveboxApp::MAX_SONGS].name;
        } else if (app.del_kind == DEL_PATCH) {
            title = "DELETE PATCH?";
            item = app.patches[app.del_target_idx % GrooveboxApp::MAX_PATCHES].name;
        } else if (app.del_kind == DEL_SAMPLE) {
            title = "DELETE SAMPLE?";
            item = app.samples[app.del_target_idx % GrooveboxApp::MAX_SAMPLES].name;
        }
        g.text_center(120, 106, title, col::REC_RED, 1);
        g.text_center(120, 128, item, col::TEXT, 1);
        g.text(38, 160, "OK",  col::REC_RED, 1); g.text(78, 160, "CONFIRM", col::TEXT, 1);
        g.text(38, 182, "CLR", col::MUTED, 1);   g.text(78, 182, "CANCEL",  col::MUTED, 1);
    } else if (app.active_popup == POPUP_CREDITS) {
        /* Full-Screen Minimalist Credits Card (accessible via OK on SETUP!) */
        g.fill_rect(8, 8, 224, 304, col::BG);
        g.stroke_rect(8, 8, 224, 304, col::ENC_BLUE);

        g.text_center(120, 18, "EP1 OS", col::TEXT, 2);
        g.text_center(120, 44, "V9.1.24  CREDITS", col::ENC_BLUE, 1);
        g.hline(20, 58, 200, col::GRID);

        g.text_center(120, 68,  "CREATED BY", col::DIM, 1);
        g.text_center(120, 82,  "WILLIAM CHOI-KIM", col::TEXT, 1);

        g.text_center(120, 102, "HARDWARE PLATFORM", col::DIM, 1);
        g.text_center(120, 116, "SONICWARE ELZ_1 PLAY", col::ENC_MINT, 1);

        g.text_center(120, 136, "SPECIAL THANKS", col::DIM, 1);
        g.text_center(120, 150, "STEFANO VINCI", col::ENC_WHITE, 1);
        g.text_center(120, 164, "FEEDBACK & SOUND IDEAS", col::MUTED, 1);

        g.hline(20, 180, 200, col::GRID);
        g.text_center(120, 188, "OPEN SOURCE & TOOLS", col::ENC_CORAL, 1);
        g.text_center(120, 204, "TI C6000  /  MINGW GCC", col::MUTED, 1);
        g.text_center(120, 218, "OPEN-XY  /  BRAIDS", col::MUTED, 1);
        g.text_center(120, 232, "SFZ  /  SERUM  /  SURGE", col::MUTED, 1);
        g.text_center(120, 246, "PYTHON  /  PILLOW  /  WIN32", col::MUTED, 1);
        g.text_center(120, 260, "BUBBLER ONE TYPEFACE", col::MUTED, 1);

        g.hline(20, 278, 200, col::GRID);
        g.text_center(120, 288, "OK / CLR : CLOSE", col::DIM, 1);
    }

    /* Toast popups intentionally omitted for a clean, distraction-free UI! */
    (void)now_ms;
}

void render_app(Canvas& g, const GrooveboxApp& app, uint32_t now_ms) {
    /* Pure #000000 pitch-black canvas: minimalist vector backbone + luminous shaded airbrush accents! */
    g.clear(col::BG);

    switch (app.active_view) {
        case VIEW_ENGINE:   draw_view_engine(g, app, now_ms);   break;
        case VIEW_LAYERS:   draw_view_layers(g, app, now_ms);   break;
        case VIEW_MOD:      draw_view_mod(g, app, now_ms);      break;
        case VIEW_FILTER:   draw_view_filter(g, app, now_ms);   break;
        case VIEW_SETTINGS: draw_view_settings(g, app, now_ms); break;
        case VIEW_SONGS:    draw_view_songs(g, app, now_ms);    break;
        case VIEW_EQ_FX:    draw_view_eq_fx(g, app, now_ms);    break;
        case VIEW_TAPE:     draw_view_tape(g, app, now_ms);     break;
        case VIEW_SEQ:      draw_view_seq(g, app, now_ms);      break;
        case VIEW_MEM:      draw_view_mem(g, app, now_ms);      break;
        default: break;
    }

    draw_popups(g, app, now_ms);
}

void render_boot_splash(Canvas& g, const char* stage, const char* detail, int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    g.clear(col::BG);

    /* Minimalist dual-reel tape emblem centered above wordmark (matches exact EP1 vector language) */
    const int cx = 120, cy = 98;
    g.stroke_rect(cx - 28, cy - 15, 56, 30, col::GRID);
    g.circle(cx - 12, cy, 8, col::ENC_BLUE);
    g.circle(cx + 12, cy, 8, col::ENC_BLUE);
    g.fill_circle(cx - 12, cy, 2, col::TEXT);
    g.fill_circle(cx + 12, cy, 2, col::TEXT);
    g.hline(cx - 12, cy - 8, 24, col::ENC_BLUE);
    g.hline(cx - 12, cy + 8, 24, col::DIM);

    /* Bold EP1 OS Wordmark + Version */
    g.text_center(120, 130, "EP1 OS", col::TEXT, 2);
    g.text_center(120, 158, "V9.1.24", col::ENC_BLUE, 1);

    /* Sleek Progress Bar */
    const int bx = 46, by = 182, bw = 148, bh = 5;
    g.stroke_rect(bx, by, bw, bh, col::GRID);
    int fw = ((bw - 2) * pct) / 100;
    if (fw > 0) g.fill_rect(bx + 1, by + 1, fw, bh - 2, col::ENC_BLUE);

    if (stage && stage[0]) {
        g.text_center(120, 198, stage, col::MUTED, 1);
    }
    if (detail && detail[0]) {
        g.text_center(120, 214, detail, col::DIM, 1);
    }
}

} // namespace ui
} // namespace elz
