/*
 * Export all 32 authentic 240x320 UI views directly from the real ELZ_1 play
 * C++ firmware renderer (ui::render_app) as raw 24-bit PPM frames for conversion
 * into crisp 2x lossless PNGs for site/screens/.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../core/hal/hal_types.h"
#include "../core/hal/storage_hal.h"
#include "../core/app/groovebox_app.h"
#include "../ui/gfx.h"
#include "../ui/ui_views.h"

using namespace elz;

static void write_ppm_fb(const char* out_dir, const char* slug, const uint16_t* fb565) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", out_dir, slug);
    FILE* f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "ERROR: cannot write %s\n", path);
        exit(1);
    }
    fprintf(f, "P6\n%d %d\n255\n", LCD_W, LCD_H);
    static uint8_t rgb[LCD_W * LCD_H * 3];
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        uint16_t p = fb565[i];
        rgb[i * 3 + 0] = (uint8_t)(((p >> 11) & 0x1Fu) * 255u / 31u);
        rgb[i * 3 + 1] = (uint8_t)(((p >>  5) & 0x3Fu) * 255u / 63u);
        rgb[i * 3 + 2] = (uint8_t)(( p        & 0x1Fu) * 255u / 31u);
    }
    fwrite(rgb, 1, sizeof(rgb), f);
    fclose(f);
}

static void run_audio_ms(GrooveboxApp& app, int ms, float mic_amp = 0.0f) {
    float zin[AUDIO_BLOCK_FRAMES];
    float ol[AUDIO_BLOCK_FRAMES], orr[AUDIO_BLOCK_FRAMES];
    int blocks = (ms * 48) / AUDIO_BLOCK_FRAMES;
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < AUDIO_BLOCK_FRAMES; i++) {
            float t = (float)(b * AUDIO_BLOCK_FRAMES + i);
            zin[i] = mic_amp * (0.65f * sinf(t * 0.048f) + 0.35f * sinf(t * 0.123f));
        }
        app.audio_process(zin, zin, ol, orr, AUDIO_BLOCK_FRAMES);
    }
}

static void fill_musical_clip(int16_t* pool, uint32_t offset, uint32_t len, float base_freq, float mod_hz) {
    for (uint32_t i = 0; i < len; i++) {
        float sec = (float)i / 48000.0f;
        float beat = fmodf(sec * mod_hz, 1.0f);
        float env = expf(-beat * 3.8f) * (0.55f + 0.45f * sinf(sec * 2.7f));
        float wave = 0.65f * sinf(sec * base_freq * 6.283185f) + 0.35f * sinf(sec * base_freq * 12.56637f);
        float fade = 1.0f;
        if (i < 480u) fade = (float)i / 480.0f;
        else if (i + 480u > len) fade = (float)(len - i) / 480.0f;
        pool[offset + i] = (int16_t)(wave * env * fade * 26000.0f);
    }
}

int main(int argc, char** argv) {
    const char* out_dir = (argc > 1) ? argv[1] : ".";

    static int16_t tape_pool[48000 * 24];
    static int16_t samp_pool[48000 * 4];
    memset(tape_pool, 0, sizeof(tape_pool));
    memset(samp_pool, 0, sizeof(samp_pool));

    static GrooveboxApp app;
    app.init(tape_pool, 48000 * 24, samp_pool, 48000 * 4);
    ui::Canvas::init_retro_backdrop();

    /* Shared crisp musical state */
    app.sd_ready = true;
    app.usb_connected = true;
    app.usb_audio_rx_active = true;
    app.power_plugged_in = true;
    app.battery_level = 4;
    app.tape.bpm = 118.0f;
    app.metro.enabled = false;
    app.metro.countin_beats = 4;
    app.metro.volume = 0.72f;
    app.settings.ui_style = STYLE_RETRO;
    app.settings.vel_curve = VEL_HARD;
    app.settings.aux_in_gain = 0.0f;
    app.settings.aux_monitor = true;
    app.settings.auto_recovery = true;
    app.settings.midi_channel = 1;
    app.last_key_vel = 96;
    strcpy(app.hw_diag_line1, "DSP:14% USB:OK M:24/18");
    strcpy(app.hw_diag_line2, "XS:0058 RST:1 A:750 L:1200 AC:204");

    /* Populate rich 4-track tape audio + non-destructive FX clips */
    fill_musical_clip(tape_pool, 0,        48000 * 4, 220.0f, 2.0f);
    fill_musical_clip(tape_pool, 48000*4,  48000 * 3, 330.0f, 3.0f);
    fill_musical_clip(tape_pool, 48000*7,  48000 * 4, 165.0f, 1.5f);
    fill_musical_clip(tape_pool, 48000*11, 48000 * 3, 440.0f, 4.0f);
    app.tape.set_pool_used(48000u * 14u);

    auto set_clip = [&](int idx, uint8_t trk, uint32_t start, uint32_t len, uint32_t poff, float gain) {
        TapeClip& c = app.tape.clips[idx];
        c = TapeClip{};
        c.active = true;
        c.track = trk;
        c.start_frame = start;
        c.len_frames = len;
        c.pool_offset = poff;
        c.pool_len = len;
        c.speed = 1.0f;
        c.gain = gain;
        c.pan = 0.0f;
        c.fade_ms = 8;
    };
    set_clip(0, 0, 48000u * 1u,          48000u * 4u, 0u,          1.00f);
    set_clip(1, 1, 48000u * 2u,          48000u * 3u, 48000u * 4u, 0.92f);
    set_clip(2, 2, 48000u * 1u + 24000u, 48000u * 4u, 48000u * 7u, 1.05f);
    set_clip(3, 3, 48000u * 2u + 36000u, 48000u * 3u, 48000u * 11u,0.88f);

    /* Add two expressive Tape FX overlay clips */
    app.tape.fx_clips[0] = TapeFxClip{};
    app.tape.fx_clips[0].active = true;
    app.tape.fx_clips[0].track = 0;
    app.tape.fx_clips[0].type = TFX_SPACE;
    app.tape.fx_clips[0].start_frame = 48000u * 2u + 16000u;
    app.tape.fx_clips[0].end_frame   = 48000u * 4u + 12000u;
    app.tape.fx_clips[0].p[0] = 0.62f;
    app.tape.fx_clips[0].p[1] = 0.44f;
    app.tape.fx_clips[0].p[2] = 0.56f;
    app.tape.fx_clips[0].p[3] = 0.72f;

    app.tape.fx_clips[1] = TapeFxClip{};
    app.tape.fx_clips[1].active = true;
    app.tape.fx_clips[1].track = 2;
    app.tape.fx_clips[1].type = TFX_GRAIN;
    app.tape.fx_clips[1].start_frame = 48000u * 2u;
    app.tape.fx_clips[1].end_frame   = 48000u * 3u + 32000u;
    app.tape.fx_clips[1].p[0] = 0.55f;
    app.tape.fx_clips[1].p[1] = 0.60f;
    app.tape.fx_clips[1].p[2] = 0.40f;
    app.tape.fx_clips[1].p[3] = 0.75f;

    /* Populate projects & samples for rich library screens */
    strcpy(app.songs[0].name, "NIGHT_TAPE");  app.songs[0].occupied = true; app.songs[0].bpm = 118.0f; app.songs[0].tracks_used_mask = 0x0Fu;
    strcpy(app.songs[1].name, "ORBIT_LOOP");  app.songs[1].occupied = true; app.songs[1].bpm = 96.0f;  app.songs[1].tracks_used_mask = 0x07u;
    strcpy(app.songs[2].name, "VELVET_JAM");  app.songs[2].occupied = true; app.songs[2].bpm = 124.0f; app.songs[2].tracks_used_mask = 0x0Du;
    strcpy(app.songs[3].name, "SUNDAY_LOFI"); app.songs[3].occupied = true; app.songs[3].bpm = 84.0f;  app.songs[3].tracks_used_mask = 0x03u;
    app.active_song_idx = 0;

    strcpy(app.samples[1].name, "RHODES_CHORD"); app.samples[1].occupied = true; app.samples[1].length_frames = 48000u * 3u + 19200u;
    strcpy(app.samples[2].name, "VINYL_BREAK");  app.samples[2].occupied = true; app.samples[2].length_frames = 48000u * 2u + 9600u;
    strcpy(app.samples[3].name, "VOCAL_CHOP");   app.samples[3].occupied = true; app.samples[3].length_frames = 48000u * 1u + 24000u;
    strcpy(app.samples[4].name, "TAPE_KALIMBA"); app.samples[4].occupied = true; app.samples[4].length_frames = 48000u * 2u + 38400u;

    static uint16_t fb[LCD_W * LCD_H];
    auto capture = [&](const char* slug, uint32_t now_ms) {
        ui::Canvas c(fb);
        ui::render_app(c, app, now_ms);
        write_ppm_fb(out_dir, slug, fb);
        printf("Rendered %s\n", slug);
    };

    /* ================= 1-5. ENGINE VIEWS + 6-10. SHAPE / LAYER VIEWS ================= */
    /* 01: ENGINE / SYNTH (3D Torus + live chord!) */
    app.active_popup = POPUP_NONE;
    app.active_view = VIEW_ENGINE;
    app.switch_engine(ENGINE_SYNTH);
    app.patch.layers[0].shape = WAVE_SAW;  app.patch.layers[0].level = 0.85f; app.patch.layers[0].octave = 0;
    app.patch.layers[1].shape = WAVE_TRI;  app.patch.layers[1].level = 0.68f; app.patch.layers[1].octave = 1;
    app.patch.layers[2].shape = WAVE_SINE; app.patch.layers[2].level = 0.52f; app.patch.layers[2].octave = -1;
    app.patch.drift = 0.62f;
    app.key_event(12, true, 110);
    app.key_event(16, true, 102);
    app.key_event(19, true, 106);
    run_audio_ms(app, 65);
    capture("01-engine-synth", 1850);
    app.key_event(12, false, 0);
    app.key_event(16, false, 0);
    app.key_event(19, false, 0);
    run_audio_ms(app, 180);

    /* 02: ENGINE / STR (Vibrating physical strings + vertical bow!) */
    app.switch_engine(ENGINE_STRING);
    app.patch.string_p.mode_bow   = 0.72f;
    app.patch.string_p.damping    = 0.28f;
    app.patch.string_p.body       = 0.80f;
    app.patch.string_p.brightness = 0.70f;
    app.key_event(10, true, 115);
    app.key_event(17, true, 108);
    run_audio_ms(app, 85);
    capture("02-engine-string", 1420);

    /* 11: SHAPE / STR BODY (Acoustic figure-8 soundbox) */
    app.active_view = VIEW_LAYERS;
    capture("11-layer-str-body", 1480);
    app.key_event(10, false, 0);
    app.key_event(17, false, 0);
    run_audio_ms(app, 140);

    /* 03: ENGINE / SMP (Melodic Sampler + Loop arrow + USB live meter) */
    app.active_view = VIEW_ENGINE;
    app.switch_engine(ENGINE_SAMPLER);
    app.patch.sampler_p.start01   = 0.08f;
    app.patch.sampler_p.end01     = 0.86f;
    app.patch.sampler_p.tune_semi = 5;
    app.patch.sampler_p.loop      = true;
    app.patch.sampler_p.warp      = true;
    app.patch.sampler_p.reverse   = false;
    app.sample_src = 0;
    app.peak_in_l = 0.62f;
    app.peak_in_r = 0.58f;
    capture("03-engine-sampler", 1600);

    /* 12: SHAPE / SMP MODE (WARP constant-speed ring) */
    app.active_view = VIEW_LAYERS;
    capture("12-layer-smp-mode", 1640);

    /* 04: ENGINE / DRM (37-Key Drum Slicer) */
    app.active_view = VIEW_ENGINE;
    app.switch_engine(ENGINE_DRUM_SLICER);
    app.patch.sampler_p.selected_slice = 3;
    app.patch.sampler_p.slice_gain[3]  = 1.15f;
    app.patch.sampler_p.slice_pitch[3] = 4;
    app.peak_in_l = 0.42f;
    app.peak_in_r = 0.39f;
    capture("04-engine-drum", 1700);

    /* 13: SHAPE / SLICE (Zoomed single slice editor) */
    app.active_view = VIEW_LAYERS;
    capture("13-layer-slice", 1740);

    /* 05: ENGINE / WAVE (3D Isometric Wavetable Waterfall + stereo detune + sub!) */
    app.active_view = VIEW_ENGINE;
    app.switch_engine(ENGINE_WAVETABLE);
    app.patch.wt_p.table_a   = 6u;   /* 07 VOWEL FORM (clean-room fallback) */
    app.patch.wt_p.table_b   = 4u;   /* 05 WAVEFOLD */
    app.patch.wt_p.pos_a     = 0.42f;
    app.patch.wt_p.pos_b     = 0.56f;
    app.patch.wt_p.blend     = 0.48f;
    app.patch.wt_p.detune    = 0.52f;
    app.patch.wt_p.sub_level = 0.36f;
    app.patch.wt_p.warp      = 0.0f;
    app.patch.lfo.depth      = 0.0f;
    app.patch.mod_env_depth  = 0.0f;
    app.key_event(12, true, 112);
    run_audio_ms(app, 60);
    capture("05-engine-wavetable", 1760);

    /* 14: SHAPE / WT MORPH (Dual-table A <-> B morph + phase warp cursor!) */
    app.active_view = VIEW_LAYERS;
    app.patch.wt_p.warp = 0.36f;
    capture("14-layer-wt-morph", 1780);
    app.key_event(12, false, 0);
    run_audio_ms(app, 140);

    /* 06: ENGINE / MULTI (Velocity-Layered Vintage EP Strata + live velocity hit!) */
    app.load_patch_slot(14); /* TAME PHASER EP */
    app.active_view = VIEW_ENGINE;
    app.key_event(12, true, 110);
    run_audio_ms(app, 55);
    capture("06-engine-multi", 1790);

    /* 15: SHAPE / MLT SHAPE (Zoomed decaying velocity-layer waveform + VEL XFADE!) */
    app.active_view = VIEW_LAYERS;
    capture("15-layer-mlt-shape", 1795);
    app.key_event(12, false, 0);
    run_audio_ms(app, 120);

    /* 07: ENGINE / MACRO BRAIDS FLD (West-Coast Buchla Wavefolder!) */
    app.load_patch_slot(16); /* BRAIDS WESTCOAST */
    app.active_view = VIEW_ENGINE;
    app.key_event(12, true, 108);
    run_audio_ms(app, 55);
    capture("07-engine-macro-fld", 1800);

    /* 08: ENGINE / MACRO 4-OP FM (DX Brass 4-Operator Topology!) */
    app.load_patch_slot(17); /* DX4 POLY BRASS */
    app.active_view = VIEW_ENGINE;
    capture("08-engine-macro-fm4", 1805);

    /* 09: ENGINE / MACRO CHORD (12-Tone MIN7 Constellation!) */
    app.patch.macro_p.machine   = MACRO_CHORD;
    app.patch.macro_p.harmonics = 0.42f;
    app.patch.macro_p.timbre    = 0.55f;
    app.patch.macro_p.morph     = 0.45f;
    capture("09-engine-macro-chd", 1810);

    /* 16: SHAPE / MCR SHAPE (Live Stereo Oscilloscope + Sub Wave!) */
    app.active_view = VIEW_LAYERS;
    run_audio_ms(app, 45);
    capture("16-layer-mcr-shape", 1815);
    app.key_event(12, false, 0);
    run_audio_ms(app, 120);

    /* 10: SHAPE / LAYER A (Wave oscillator editor) */
    app.switch_engine(ENGINE_SYNTH);
    app.active_view = VIEW_LAYERS;
    app.selected_layer = 0;
    app.patch.layers[0].shape    = WAVE_SAW;
    app.patch.layers[0].octave   = 0;
    app.patch.layers[0].detune   = 22.0f;
    app.patch.layers[0].pw_morph = 0.62f;
    capture("10-layer-wave", 1820);

    /* ================= 17-19. MOTION VIEWS ================= */
    /* Hold a note for lively skater, walking hand, and swinging frog tongue! */
    app.patch.amp_env = {0.06f, 0.22f, 0.62f, 0.55f};
    app.patch.mod_env = {0.05f, 0.25f, 0.50f, 0.35f};
    app.patch.mod_env_depth = 0.80f;
    app.patch.mod_env_target = MOD_CUTOFF;
    app.patch.lfo.rate = 2.2f;
    app.patch.lfo.depth = 0.78f;
    app.patch.lfo.shape = LFO_SINE;
    app.patch.lfo.target = MOD_CUTOFF;
    app.sound.all_notes_off();
    run_audio_ms(app, 200);
    app.key_event(14, true, 114);
    run_audio_ms(app, 320); /* settled right into SUSTAIN so skater grinds the pink rail! */

    /* 17: MOTION / AMP (Skatepark quarter-pipe + skater grinding!) */
    app.active_view = VIEW_MOD;
    app.mod_tab = 0;
    capture("17-motion-amp", 1920);

    /* 18: MOTION / MOD (Stretching Cat + 2-finger walking hand!) */
    app.mod_tab = 1;
    capture("18-motion-mod", 1980);

    /* 19: MOTION / LFO (Minimalist Sitting Frog + Swinging Pink Tongue!) */
    app.mod_tab = 2;
    /* Advance until LFO pendulum is clearly deflected to an expressive angle */
    run_audio_ms(app, 70);
    capture("19-motion-lfo", 2050);

    /* ================= 20-23. FILTER VIEWS (RETROFUTURE SHADED ART!) ================= */
    app.active_view = VIEW_FILTER;

    /* 20: FILTER / LP (Blooming Shaded Lotus) */
    app.patch.filter.mode     = FILT_LP;
    app.patch.filter.cutoff   = 0.70f;
    app.patch.filter.res      = 0.74f;
    app.patch.filter.drive    = 0.58f;
    app.patch.filter.keytrack = 0.64f;
    capture("20-filter-lp", 2150);

    /* 21: FILTER / HP (Bioluminescent Jellyfish) */
    app.patch.filter.mode     = FILT_HP;
    app.patch.filter.cutoff   = 0.54f;
    app.patch.filter.res      = 0.72f;
    app.patch.filter.drive    = 0.66f;
    app.patch.filter.keytrack = 0.78f;
    capture("21-filter-hp", 2250);

    /* 22: FILTER / BP (Sculpted Nose & Corner-Locked Glossy Pink Lips) */
    app.patch.filter.mode     = FILT_BP;
    app.patch.filter.cutoff   = 0.52f;
    app.patch.filter.res      = 0.62f;
    app.patch.filter.drive    = 0.58f;
    app.patch.filter.keytrack = 0.50f;
    capture("22-filter-bp", 2350);

    /* 23: FILTER / NOTCH (E.T. Alien Finger & 5-Finger Human Hand + Cosmic Halo!) */
    app.patch.filter.mode     = FILT_NOTCH;
    app.patch.filter.cutoff   = 0.88f;
    app.patch.filter.res      = 0.84f;
    app.patch.filter.drive    = 0.55f;
    app.patch.filter.keytrack = 0.50f;
    capture("23-filter-notch", 2450);

    /* ================= 24-28. TONE / FX VIEWS ================= */
    app.active_view = VIEW_EQ_FX;

    /* 24: TONE / EQ (3-Person Singing Choir) */
    app.eq_tab = 0;
    app.eq_fx.eq_low_db  = 6.5f;
    app.eq_fx.eq_mid_db  = 3.0f;
    app.eq_fx.eq_high_db = 8.0f;
    app.eq_fx.eq_mid_hz  = 1850.0f;
    app.peak_out_l = 0.68f;
    app.peak_out_r = 0.65f;
    capture("24-tone-eq", 2550);

    /* 25: TONE / DLY (Flat Airline World Map + Bird Mid-Flight!) */
    app.eq_tab = 1;
    app.eq_fx.delay_mix  = 0.68f;
    app.eq_fx.delay_time = 0.38f;
    app.eq_fx.delay_fb   = 0.58f;
    app.eq_fx.tape_sat   = 0.0f;
    capture("25-tone-delay-map", 2460);

    /* 26: TONE / DLY (3D Spherical Globe Projection SAT=100% + Battery 3-Bar!) */
    app.power_plugged_in = false;
    app.battery_level = 3;
    app.eq_fx.delay_time = 0.46f;
    app.eq_fx.delay_fb   = 0.74f;
    app.eq_fx.tape_sat   = 1.0f;
    capture("26-tone-delay-globe", 2950);

    /* 27: TONE / RVB (3D Perspective Acoustic Room with Speaker, Sofa & Ceiling Bulb) */
    app.power_plugged_in = true;
    app.battery_level = 4;
    app.eq_tab = 2;
    app.eq_fx.reverb_mix  = 0.78f;
    app.eq_fx.reverb_size = 0.56f;
    app.eq_fx.tape_sat    = 0.62f;
    app.patch.master_gain = 0.84f;
    capture("27-tone-reverb", 3050);

    /* 28: TONE / MOD FX (Juno Stereo BBD Chorus!) */
    app.eq_tab = 3;
    app.mod_fx.type  = MODFX_CHORUS;
    app.mod_fx.rate  = 0.36f;
    app.mod_fx.depth = 0.66f;
    app.mod_fx.mix   = 0.64f;
    capture("28-tone-mod", 3100);

    app.key_event(14, false, 0);
    run_audio_ms(app, 180);

    /* 28b: TONE / CHD (Additive Global Chord & Arpeggiator: UPDN 2O HOLD on FMAJ9!) */
    app.eq_tab = 4;
    app.chord_arp.enabled   = 1u;
    app.chord_arp.type      = CATYPE_DIA9;
    app.chord_arp.root_key  = 0u; /* C */
    app.chord_arp.scale     = CASCALE_MAJ;
    app.chord_arp.play_mode = CAPLAY_ARP_UPDOWN;
    app.chord_arp.voicing   = CAVOIC_AUTO;
    app.chord_arp.rate_div  = CARATE_1_16;
    app.chord_arp.octaves   = 2u;
    app.chord_arp.hold      = 1u;
    app.chord_arp.gate      = 0.72f;
    app.key_event(17, true, 108); /* F4 -> FMAJ9 */
    run_audio_ms(app, 150);
    app.key_event(17, false, 0);
    run_audio_ms(app, 260);
    capture("28b-tone-chd", 3150);
    app.chord_arp.hold    = 0u;
    app.chord_arp.enabled = 0u;
    run_audio_ms(app, 140);

    /* ================= 29-31. TAPE & ENDLESS SEQUENCER ================= */
    /* 29: TAPE / PLAY (4 Colored Tracks + FX:SPACE overlay hovered!) */
    app.active_view = VIEW_TAPE;
    app.tape.track_sel_mask = 0x01u;
    app.tape.track_mute_mask = 0x00u;
    app.tape.snap_mode = SNAP_BEAT;
    app.tape.snap_enabled = true;
    app.tape.loop_enabled = true;
    app.tape.playing = true;
    app.tape.recording = false;
    app.tape.set_playhead_frame(48000u * 3u + 8000u);
    capture("29-tape-play", 3200);

    /* 30: TAPE / REC (Vivid Red Cassette Reels + Recording Track 2!) */
    app.tape.track_sel_mask = 0x02u;
    app.tape.playing = true;
    app.tape.recording = true;
    app.metro.enabled = true;
    app.tape.set_playhead_frame(48000u * 3u + 32000u);
    capture("30-tape-rec", 3300);
    app.tape.recording = false;
    app.tape.playing = false;

    /* 31: ENDLESS SEQUENCER (Giant Bubbler One Numeral + Chord Dots + Articulation/Tie Strip!) */
    app.active_view = VIEW_SEQ;
    app.metro.enabled = false;
    app.seq.clear_sequence();
    app.seq.step_div = 2; /* 1/16 */
    app.seq.swing = 0.14f;
    app.seq.gate = 0.72f;
    app.seq.push_note_step(60, 110, false); /* 1: C */
    app.seq.push_note_step(64, 105, true);  /*    +E */
    app.seq.push_note_step(67, 100, true);  /*    +G */
    app.seq.push_note_step(69, 108, false); /* 2: A */
    app.seq.push_note_step(69, 108, false); /* 3: A (articulated!) */
    app.seq.push_tie();                     /* 4: -- (tied!) */
    app.seq.push_tie();                     /* 5: -- */
    app.seq.push_rest();                    /* 6: rest */
    app.seq.push_note_step(65, 112, false); /* 7: F */
    app.seq.push_note_step(72, 115, false); /* 8: C5 + E5 */
    app.seq.push_note_step(76, 105, true);
    app.seq.playing = true;
    app.seq.play_step = 7; /* displays giant "8" with 2 chord dots! */
    app.seq.transpose = 5;
    capture("31-seq-endless", 3450);
    app.seq.playing = false;
    app.seq.transpose = 0;

    /* ================= 32-40. LIBRARY, PROJECTS, SYSTEM & OVERLAYS ================= */
    /* 32: MEM / PATCH */
    app.active_view = VIEW_MEM;
    app.mem_tab = 0;
    app.mem_sel = 14; /* highlight TAME PHASER EP! */
    app.active_patch_idx = 14;
    app.patch_dirty = false;
    capture("32-mem-patch", 3550);

    /* 33: MEM / SMP */
    app.mem_tab = 1;
    app.mem_sel = 1;
    app.active_sample_idx = 1;
    app.sample_dirty = false;
    capture("33-mem-sample", 3600);

    /* 34: MEM / RAM */
    app.mem_tab = 2;
    capture("34-mem-ram", 3650);

    /* 35: PROJECT HUB */
    app.active_view = VIEW_SONGS;
    app.proj_mode = 0;
    app.proj_action_sel = 2;
    app.project_dirty = false;
    capture("35-project-hub", 3700);

    /* 36: PROJECT SWITCH */
    app.proj_mode = 1;
    app.proj_list_sel = 1;
    capture("36-project-switch", 3750);

    /* 37: SETUP */
    app.active_view = VIEW_SETTINGS;
    app.sync_in_locked = false;
    capture("37-setup", 3800);

    /* 38: METRONOME OVERLAY (over Tape!) */
    app.active_view = VIEW_TAPE;
    app.tape.track_sel_mask = 0x01u;
    app.metro.enabled = true;
    app.active_popup = POPUP_METRONOME;
    capture("38-popup-metronome", 3850);
    app.active_popup = POPUP_NONE;

    /* 39: CREDITS OVERLAY */
    app.active_view = VIEW_SETTINGS;
    app.active_popup = POPUP_CREDITS;
    capture("39-popup-credits", 3880);
    app.active_popup = POPUP_NONE;

    /* 40: SHUTTING DOWN (exact minimalist screen from main_elz.cpp!) */
    {
        ui::Canvas sc(fb);
        sc.clear(col::BG);
        const int cx = 120, cy = 132;
        sc.circle(cx, cy, 15, col::ENC_BLUE);
        sc.circle(cx, cy, 14, col::ENC_BLUE);
        sc.fill_rect(cx - 5, cy - 17, 11, 10, col::BG);
        sc.fill_rect(cx - 1, cy - 18, 2, 13, col::TEXT);
        sc.text_center(120, 166, "SHUTTING DOWN", col::TEXT, 1);
        sc.text_center(120, 184, "SAVING STATE", col::DIM, 1);
        write_ppm_fb(out_dir, "40-shutdown", fb);
        printf("Rendered 40-shutdown\n");
    }

    printf("ALL 40 SCREENS EXPORTED SUCCESSFULLY!\n");
    return 0;
}
