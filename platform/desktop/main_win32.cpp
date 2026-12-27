/*
 * ELZ_1 play Custom Groovebox — Windows Desktop Simulator (Zero-dependency Win32 + winmm)
 *
 * Renders the exact 240x320 RGB565 firmware framebuffer at 2x (480x640) alongside
 * an interactive virtual ELZ_1 play faceplate (glowing RGB LEDs, 5 rotary encoders,
 * 37-key keyboard + QWERTY play, and real-time 48 kHz stereo audio).
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <stdio.h>

#include "../../core/hal/hal_types.h"
#include "../../core/app/groovebox_app.h"
#include "../../ui/gfx.h"
#include "../../ui/ui_views.h"

using namespace elz;

/* Window geometry */
static constexpr int LCD_SCALE = 2;
static constexpr int LCD_X     = 148;
static constexpr int LCD_Y     = 18;
static constexpr int LCD_DW    = LCD_W * LCD_SCALE; /* 480 */
static constexpr int LCD_DH    = LCD_H * LCD_SCALE; /* 640 */
static constexpr int WIN_W     = 900;
static constexpr int WIN_H     = 840;

/* Audio pools (matches ELZ_1 play DDR2 layout) */
static constexpr uint32_t TAPE_POOL_SAMPLES   = 48000u * 120u; /* ~11.5 MiB */
static constexpr uint32_t SAMPLE_POOL_SAMPLES = 48000u * 12u;  /* ~1.15 MiB */
static int16_t* g_tape_pool = nullptr;
static int16_t* g_sample_pool = nullptr;

static GrooveboxApp g_app;
static uint16_t     g_fb565[LCD_W * LCD_H];
static uint32_t     g_fb32[LCD_W * LCD_H];

/* Virtual Faceplate Button Rects */
struct UiButton {
    ButtonId id;
    RECT     rc;
    const char* label;
    const char* sub;
};

static UiButton g_buttons[BTN_COUNT];
static int      g_num_buttons = 0;

struct UiEncoder {
    int cx, cy, r;
    const char* label;
    COLORREF accent;
    float visual_angle;
};
static UiEncoder g_encs[NUM_ENCODERS];

/* Input tracking */
static uint32_t g_mouse_btn_mask = 0;
static uint32_t g_latched_btn_mask = 0; /* Right-click latches FN or Track buttons for chording! */
static uint32_t g_kb_btn_mask = 0;
static uint32_t g_prev_btn_mask = 0;
static int      g_enc_pending[NUM_ENCODERS] = {0, 0, 0, 0, 0};
static int      g_drag_enc = -1;
static int      g_drag_last_y = 0;
static int      g_mouse_key = -1;
static bool     g_mouse_key_down = false;

/* Real-time winmm 48 kHz Stereo Output */
static constexpr int AUDIO_BUFS = 4;
static constexpr int AUDIO_FRAMES_PER_BUF = 256; /* 5.3 ms low-latency blocks */
static HWAVEOUT  g_hwo = nullptr;
static WAVEHDR   g_whdr[AUDIO_BUFS];
static int16_t   g_abuf[AUDIO_BUFS][AUDIO_FRAMES_PER_BUF * 2];
static volatile bool g_audio_running = false;
static HANDLE    g_audio_event = nullptr;
static HANDLE    g_audio_thread = nullptr;

static DWORD WINAPI audio_thread_proc(LPVOID) {
    float z_in[AUDIO_BLOCK_FRAMES] = {0};
    float out_l[AUDIO_BLOCK_FRAMES];
    float out_r[AUDIO_BLOCK_FRAMES];

    while (g_audio_running) {
        WaitForSingleObject(g_audio_event, 20);
        for (int b = 0; b < AUDIO_BUFS; b++) {
            if (!g_audio_running) break;
            if (g_whdr[b].dwFlags & WHDR_DONE) {
                int16_t* dst = g_abuf[b];
                for (int off = 0; off < AUDIO_FRAMES_PER_BUF; off += AUDIO_BLOCK_FRAMES) {
                    g_app.audio_process(z_in, z_in, out_l, out_r, AUDIO_BLOCK_FRAMES);
                    for (int i = 0; i < AUDIO_BLOCK_FRAMES; i++) {
                        float fl = dsp::clampf(out_l[i], -0.99f, 0.99f);
                        float fr = dsp::clampf(out_r[i], -0.99f, 0.99f);
                        dst[(off + i) * 2]     = (int16_t)(fl * 32760.0f);
                        dst[(off + i) * 2 + 1] = (int16_t)(fr * 32760.0f);
                    }
                }
                waveOutWrite(g_hwo, &g_whdr[b], sizeof(WAVEHDR));
            }
        }
    }
    return 0;
}

static void start_audio() {
    WAVEFORMATEX wf = {};
    wf.wFormatTag      = WAVE_FORMAT_PCM;
    wf.nChannels       = 2;
    wf.nSamplesPerSec  = SAMPLE_RATE;
    wf.wBitsPerSample  = 16;
    wf.nBlockAlign     = 4;
    wf.nAvgBytesPerSec = SAMPLE_RATE * 4;

    g_audio_event = CreateEventA(nullptr, FALSE, TRUE, nullptr);
    if (waveOutOpen(&g_hwo, WAVE_MAPPER, &wf, (DWORD_PTR)g_audio_event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
        return;
    }
    g_audio_running = true;
    for (int b = 0; b < AUDIO_BUFS; b++) {
        memset(&g_whdr[b], 0, sizeof(WAVEHDR));
        memset(g_abuf[b], 0, sizeof(g_abuf[b]));
        g_whdr[b].lpData = (LPSTR)g_abuf[b];
        g_whdr[b].dwBufferLength = sizeof(g_abuf[b]);
        waveOutPrepareHeader(g_hwo, &g_whdr[b], sizeof(WAVEHDR));
        g_whdr[b].dwFlags |= WHDR_DONE;
    }
    g_audio_thread = CreateThread(nullptr, 0, audio_thread_proc, nullptr, 0, nullptr);
    SetThreadPriority(g_audio_thread, THREAD_PRIORITY_TIME_CRITICAL);
}

static void stop_audio() {
    g_audio_running = false;
    if (g_audio_event) SetEvent(g_audio_event);
    if (g_audio_thread) {
        WaitForSingleObject(g_audio_thread, 500);
        CloseHandle(g_audio_thread);
    }
    if (g_hwo) {
        waveOutReset(g_hwo);
        for (int b = 0; b < AUDIO_BUFS; b++) waveOutUnprepareHeader(g_hwo, &g_whdr[b], sizeof(WAVEHDR));
        waveOutClose(g_hwo);
    }
    if (g_audio_event) CloseHandle(g_audio_event);
}

static void add_btn(ButtonId id, int x, int y, int w, int h, const char* lbl, const char* sub = "") {
    UiButton& b = g_buttons[g_num_buttons++];
    b.id = id;
    b.rc = {x, y, x + w, y + h};
    b.label = lbl;
    b.sub = sub;
}

static void layout_faceplate() {
    g_num_buttons = 0;
    /* Left column: 7 View Buttons */
    const char* vnames[7] = {"1 ENGINE", "2 LAYERS", "3 MOTION", "4 FILTER", "5 SETUP", "6 SONGS", "7 EQ+FX"};
    const char* vsubs[7]  = {"SYNTH/SMP", "OSC/SLICE", "ADSR/LFO", "LP/HP/BP", "SETTINGS", "SD SONGS", "EQ & FX"};
    for (int i = 0; i < 7; i++) {
        add_btn((ButtonId)(BTN_VIEW_1 + i), 18, 22 + i * 74, 112, 62, vnames[i], vsubs[i]);
    }
    /* Bottom-left: OCT - / + */
    add_btn(BTN_OCT_DOWN, 18, 548, 52, 46, "OCT -", "");
    add_btn(BTN_OCT_UP,   78, 548, 52, 46, "OCT +", "");
    add_btn(BTN_FN,       18, 604, 112, 50, "FN (SHIFT)", "R-CLK HOLD");

    /* Right column: Workflow Views */
    int rx = LCD_X + LCD_DW + 18; /* 646 */
    add_btn(BTN_LOOP,      rx,       22, 112, 54, "LOOP", "4T TAPE");
    add_btn(BTN_PTN,       rx + 122, 22, 112, 54, "PTN",  "ENDLESS");
    add_btn(BTN_MEM,       rx,       86, 112, 50, "MEM",  "LIB/RAM");
    add_btn(BTN_SAVE,      rx + 122, 86, 112, 50, "SAVE", "FN=EXPORT");
    add_btn(BTN_METRONOME, rx,      146, 234, 44, "METRONOME", "BPM / COUNT-IN / SNAP");

    /* Tape Tracks 1 / 2 / 3 / 4 / ALL (right-click to chord!) */
    add_btn(BTN_TRK_1,   rx,       208, 43, 54, "1", "TRK");
    add_btn(BTN_TRK_2,   rx + 48,  208, 43, 54, "2", "TRK");
    add_btn(BTN_TRK_3,   rx + 96,  208, 43, 54, "3", "TRK");
    add_btn(BTN_TRK_4,   rx + 144, 208, 43, 54, "4", "TRK");
    add_btn(BTN_TRK_ALL, rx + 192, 208, 42, 54, "ALL", "1-4");

    /* Transport: PLAY + Unified REC/OVERDUB */
    add_btn(BTN_PLAY, rx,       276, 112, 58, "PLAY / STOP", "SPACE");
    add_btn(BTN_REC,  rx + 122, 276, 112, 58, "REC / ODUB",  "HOLD / 2X");

    /* Tape Clip Editing: X / Y / - / + */
    add_btn(BTN_X,     rx,       348, 112, 52, "X  SPLIT",  "FN=DEL");
    add_btn(BTN_Y,     rx + 122, 348, 112, 52, "Y  LIFT",   "FN=COPY");
    add_btn(BTN_MINUS, rx,       412, 112, 46, "-  VALUE",  "CLIP FX -");
    add_btn(BTN_PLUS,  rx + 122, 412, 112, 46, "+  VALUE",  "CLIP FX +");

    /* 5 Rotary Encoders on right-bottom under buttons */
    static const char* ELBL[5] = {"E1 BLUE", "E2 MINT", "E3 WHT", "E4 CORL", "E5 SEL"};
    static const COLORREF ECOL[5] = {
        RGB(77, 166, 255), RGB(63, 224, 168), RGB(242, 239, 233), RGB(255, 107, 74), RGB(168, 130, 255)
    };
    for (int i = 0; i < 4; i++) {
        g_encs[i] = {rx + 28 + i * 58, 520, 22, ELBL[i], ECOL[i], -1.2f};
    }
    g_encs[4] = {rx + 117, 608, 28, ELBL[4], ECOL[4], 0.0f};
}

/* Convert RGB565 framebuffer -> 32-bit BGRA for Win32 StretchDIBits */
static void blit_fb565_to_32() {
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        uint16_t p = g_fb565[i];
        uint32_t r = ((p >> 11) & 0x1Fu) << 3;
        uint32_t g = ((p >>  5) & 0x3Fu) << 2;
        uint32_t b = ( p        & 0x1Fu) << 3;
        g_fb32[i] = (r << 16) | (g << 8) | b;
    }
}

/* 37-Key Visual Piano Layout at bottom (y = 674..794) */
static bool is_black_key(int semi) {
    int m = semi % 12;
    return (m == 1 || m == 3 || m == 6 || m == 8 || m == 10);
}

static RECT key_rect(int k) {
    /* 22 white keys across 37 keys (C3..C6) */
    int white_idx = 0;
    for (int i = 0; i < k; i++) if (!is_black_key(i)) white_idx++;
    const int kx0 = 24, ky0 = 678, ww = 38, wh = 114;
    if (!is_black_key(k)) {
        return {kx0 + white_idx * ww, ky0, kx0 + (white_idx + 1) * ww - 2, ky0 + wh};
    } else {
        int bx = kx0 + white_idx * ww - 13;
        return {bx, ky0, bx + 24, ky0 + 70};
    }
}

static int hit_test_key(int x, int y) {
    /* Check black keys first (they overlap white keys) */
    for (int k = 0; k < NUM_KEYS; k++) {
        if (!is_black_key(k)) continue;
        RECT r = key_rect(k);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return k;
    }
    for (int k = 0; k < NUM_KEYS; k++) {
        if (is_black_key(k)) continue;
        RECT r = key_rect(k);
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom) return k;
    }
    return -1;
}

static void draw_faceplate(HDC hdc) {
    RECT client = {0, 0, WIN_W, WIN_H};
    HBRUSH bg = CreateSolidBrush(RGB(22, 24, 29));
    FillRect(hdc, &client, bg);
    DeleteObject(bg);

    /* LCD Bezel */
    RECT bezel = {LCD_X - 6, LCD_Y - 6, LCD_X + LCD_DW + 6, LCD_Y + LCD_DH + 6};
    HBRUSH bz = CreateSolidBrush(RGB(8, 9, 11));
    FillRect(hdc, &bezel, bz);
    DeleteObject(bz);

    /* Blit exact 240x320 RGB565 firmware screen at 2x */
    blit_fb565_to_32();
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = LCD_W;
    bmi.bmiHeader.biHeight      = -LCD_H; /* top-down */
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    StretchDIBits(hdc, LCD_X, LCD_Y, LCD_DW, LCD_DH, 0, 0, LCD_W, LCD_H,
                  g_fb32, &bmi, DIB_RGB_COLORS, SRCCOPY);

    /* Compute live RGB LEDs from shared firmware! */
    LedState leds;
    g_app.compute_leds(leds, GetTickCount());

    SetBkMode(hdc, TRANSPARENT);
    HFONT f_lbl = CreateFontA(13, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");
    HFONT f_sub = CreateFontA(10, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, "Segoe UI");

    /* Draw Buttons with glowing RGB LED bars */
    uint32_t held = g_mouse_btn_mask | g_latched_btn_mask | g_kb_btn_mask;
    for (int i = 0; i < g_num_buttons; i++) {
        const UiButton& b = g_buttons[i];
        bool is_down = ((held >> b.id) & 1u) != 0u;
        LedRgb lc = leds.btn[b.id];
        bool led_on = (lc.r > 0 || lc.g > 0 || lc.b > 0);
        COLORREF led_col = RGB(lc.r * 17, lc.g * 17, lc.b * 17);

        HBRUSH br = CreateSolidBrush(is_down ? RGB(54, 58, 70) : RGB(34, 37, 46));
        HPEN pen = CreatePen(PS_SOLID, led_on ? 2 : 1, led_on ? led_col : RGB(58, 62, 74));
        SelectObject(hdc, br);
        SelectObject(hdc, pen);
        RoundRect(hdc, b.rc.left, b.rc.top, b.rc.right, b.rc.bottom, 8, 8);
        DeleteObject(br);
        DeleteObject(pen);

        /* Top glowing RGB LED dot */
        HBRUSH lbr = CreateSolidBrush(led_on ? led_col : RGB(20, 22, 26));
        RECT lrc = {b.rc.left + 8, b.rc.top + 5, b.rc.left + 22, b.rc.top + 10};
        FillRect(hdc, &lrc, lbr);
        DeleteObject(lbr);

        SelectObject(hdc, f_lbl);
        SetTextColor(hdc, led_on ? RGB(255, 255, 255) : RGB(205, 210, 220));
        RECT tr = {b.rc.left + 4, b.rc.top + 14, b.rc.right - 4, b.rc.bottom - 14};
        DrawTextA(hdc, b.label, -1, &tr, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

        if (b.sub && b.sub[0]) {
            SelectObject(hdc, f_sub);
            SetTextColor(hdc, RGB(125, 132, 148));
            RECT sr = {b.rc.left + 4, b.rc.bottom - 16, b.rc.right - 4, b.rc.bottom - 3};
            DrawTextA(hdc, b.sub, -1, &sr, DT_CENTER | DT_SINGLELINE);
        }
    }

    /* Draw 5 Color-Coded Rotary Encoders */
    for (int i = 0; i < NUM_ENCODERS; i++) {
        const UiEncoder& e = g_encs[i];
        HBRUSH kb = CreateSolidBrush(RGB(30, 33, 41));
        HPEN kp = CreatePen(PS_SOLID, 3, e.accent);
        SelectObject(hdc, kb);
        SelectObject(hdc, kp);
        Ellipse(hdc, e.cx - e.r, e.cy - e.r, e.cx + e.r, e.cy + e.r);
        DeleteObject(kb);
        DeleteObject(kp);

        /* Pointer tick */
        HPEN tp = CreatePen(PS_SOLID, 2, RGB(245, 245, 248));
        SelectObject(hdc, tp);
        MoveToEx(hdc, e.cx, e.cy, nullptr);
        LineTo(hdc, e.cx + (int)(cosf(e.visual_angle) * (e.r - 4)),
                    e.cy + (int)(sinf(e.visual_angle) * (e.r - 4)));
        DeleteObject(tp);

        SelectObject(hdc, f_sub);
        SetTextColor(hdc, e.accent);
        RECT lr = {e.cx - 32, e.cy + e.r + 3, e.cx + 32, e.cy + e.r + 17};
        DrawTextA(hdc, e.label, -1, &lr, DT_CENTER | DT_SINGLELINE);
    }

    /* Draw 37-Key Piano Keyboard */
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < NUM_KEYS; k++) {
            bool bk = is_black_key(k);
            if ((pass == 0 && bk) || (pass == 1 && !bk)) continue;
            RECT r = key_rect(k);
            bool down = (g_mouse_key_down && g_mouse_key == k);
            HBRUSH kbr = CreateSolidBrush(down ? RGB(77, 166, 255) : (bk ? RGB(18, 20, 24) : RGB(236, 238, 242)));
            HPEN kpn = CreatePen(PS_SOLID, 1, RGB(60, 64, 74));
            SelectObject(hdc, kbr);
            SelectObject(hdc, kpn);
            RoundRect(hdc, r.left, r.top, r.right, r.bottom, 4, 4);
            DeleteObject(kbr);
            DeleteObject(kpn);
        }
    }

    /* Footer hint */
    SelectObject(hdc, f_sub);
    SetTextColor(hdc, RGB(120, 126, 140));
    RECT fr = {20, 796, WIN_W - 20, 816};
    DrawTextA(hdc, "PLAY KEYS: Z-M / Q-U (or Click Piano)  |  ENCODERS: Drag or Scroll Wheel  |  CHORD TRACKS/FN: Right-Click to Hold  |  SPACE=Play  1-7=Views",
              -1, &fr, DT_CENTER | DT_SINGLELINE);

    DeleteObject(f_lbl);
    DeleteObject(f_sub);
}

/* Map QWERTY piano keys -> 0..36 */
static int vk_to_piano_key(WPARAM vk) {
    switch (vk) {
        case 'Z': return 0;  case 'S': return 1;  case 'X': return 2;  case 'D': return 3;
        case 'C': return 4;  case 'V': return 5;  case 'G': return 6;  case 'B': return 7;
        case 'H': return 8;  case 'N': return 9;  case 'J': return 10; case 'M': return 11;
        case 'Q': return 12; case 'W': return 14; case 'E': return 16; case 'R': return 17;
        case 'T': return 19; case 'Y': return 21; case 'U': return 23; case 'I': return 24;
        case 'O': return 26; case 'P': return 28;
        default: return -1;
    }
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER: {
            uint32_t now = GetTickCount();
            uint32_t held = g_mouse_btn_mask | g_latched_btn_mask | g_kb_btn_mask;
            InputFrame in = {};
            in.btn_held_mask     = held;
            in.btn_pressed_mask  = held & ~g_prev_btn_mask;
            in.btn_released_mask = ~held & g_prev_btn_mask;
            g_prev_btn_mask = held;
            for (int e = 0; e < NUM_ENCODERS; e++) {
                in.enc_delta[e] = (int8_t)dsp::clampi(g_enc_pending[e], -120, 120);
                g_enc_pending[e] = 0;
            }
            in.now_ms = now;
            in.dt_ms  = 16;

            g_app.tick(in);

            ui::Canvas canvas(g_fb565);
            ui::render_app(canvas, g_app, now);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, WIN_W, WIN_H);
            HBITMAP old = (HBITMAP)SelectObject(mem, bmp);
            draw_faceplate(mem);
            BitBlt(hdc, 0, 0, WIN_W, WIN_H, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            SetCapture(hwnd);
            for (int i = 0; i < g_num_buttons; i++) {
                if (PtInRect(&g_buttons[i].rc, {x, y})) {
                    g_mouse_btn_mask |= (1u << g_buttons[i].id);
                    return 0;
                }
            }
            for (int e = 0; e < NUM_ENCODERS; e++) {
                int dx = x - g_encs[e].cx, dy = y - g_encs[e].cy;
                if (dx * dx + dy * dy <= (g_encs[e].r + 6) * (g_encs[e].r + 6)) {
                    g_drag_enc = e;
                    g_drag_last_y = y;
                    return 0;
                }
            }
            int k = hit_test_key(x, y);
            if (k >= 0) {
                g_mouse_key = k;
                g_mouse_key_down = true;
                g_app.key_event(k, true, 108);
            }
            return 0;
        }

        case WM_RBUTTONDOWN: {
            /* Right-click toggles latch on any button (super handy for FN+button or chorded 1+3 tracks!) */
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            for (int i = 0; i < g_num_buttons; i++) {
                if (PtInRect(&g_buttons[i].rc, {x, y})) {
                    g_latched_btn_mask ^= (1u << g_buttons[i].id);
                    return 0;
                }
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (g_drag_enc >= 0) {
                int y = GET_Y_LPARAM(lp);
                int dy = g_drag_last_y - y;
                if (dy >= 5 || dy <= -5) {
                    int steps = dy / 5;
                    g_enc_pending[g_drag_enc] += steps;
                    g_encs[g_drag_enc].visual_angle += (float)steps * 0.22f;
                    g_drag_last_y = y;
                }
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            ReleaseCapture();
            g_mouse_btn_mask = 0;
            g_drag_enc = -1;
            if (g_mouse_key_down && g_mouse_key >= 0) {
                g_app.key_event(g_mouse_key, false, 0);
                g_mouse_key_down = false;
                g_mouse_key = -1;
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            int delta = GET_WHEEL_DELTA_WPARAM(wp) > 0 ? +1 : -1;
            for (int e = 0; e < NUM_ENCODERS; e++) {
                int dx = pt.x - g_encs[e].cx, dy = pt.y - g_encs[e].cy;
                if (dx * dx + dy * dy <= (g_encs[e].r + 14) * (g_encs[e].r + 14)) {
                    g_enc_pending[e] += delta;
                    g_encs[e].visual_angle += (float)delta * 0.22f;
                    return 0;
                }
            }
            /* Default wheel scrolls E5 (Selector / Tape Scrub) */
            g_enc_pending[4] += delta;
            g_encs[4].visual_angle += (float)delta * 0.22f;
            return 0;
        }

        case WM_KEYDOWN: {
            if (lp & (1 << 30)) return 0; /* ignore key repeat */
            if (wp >= '1' && wp <= '7') g_kb_btn_mask |= (1u << (BTN_VIEW_1 + (wp - '1')));
            else if (wp == VK_SPACE)    g_kb_btn_mask |= (1u << BTN_PLAY);
            else if (wp == VK_TAB)      g_kb_btn_mask |= (1u << BTN_METRONOME);
            else if (wp == VK_SHIFT)    g_kb_btn_mask |= (1u << BTN_FN);
            else if (wp == VK_OEM_PLUS) g_kb_btn_mask |= (1u << BTN_PLUS);
            else if (wp == VK_OEM_MINUS)g_kb_btn_mask |= (1u << BTN_MINUS);
            else if (wp == VK_UP)       g_kb_btn_mask |= (1u << BTN_UP);
            else if (wp == VK_DOWN)     g_kb_btn_mask |= (1u << BTN_DOWN);
            else if (wp == VK_BACK || wp == VK_DELETE) g_kb_btn_mask |= (1u << BTN_CLR);
            else if (wp == VK_F1)       g_kb_btn_mask |= (1u << BTN_MENU);
            else if (wp == VK_RETURN)   g_kb_btn_mask |= (1u << BTN_REC);
            else {
                int k = vk_to_piano_key(wp);
                if (k >= 0) g_app.key_event(k, true, 105);
            }
            return 0;
        }

        case WM_KEYUP: {
            if (wp >= '1' && wp <= '7') g_kb_btn_mask &= ~(1u << (BTN_VIEW_1 + (wp - '1')));
            else if (wp == VK_SPACE)    g_kb_btn_mask &= ~(1u << BTN_PLAY);
            else if (wp == VK_TAB)      g_kb_btn_mask &= ~(1u << BTN_METRONOME);
            else if (wp == VK_SHIFT)    g_kb_btn_mask &= ~(1u << BTN_FN);
            else if (wp == VK_OEM_PLUS) g_kb_btn_mask &= ~(1u << BTN_PLUS);
            else if (wp == VK_OEM_MINUS)g_kb_btn_mask &= ~(1u << BTN_MINUS);
            else if (wp == VK_UP)       g_kb_btn_mask &= ~(1u << BTN_UP);
            else if (wp == VK_DOWN)     g_kb_btn_mask &= ~(1u << BTN_DOWN);
            else if (wp == VK_BACK || wp == VK_DELETE) g_kb_btn_mask &= ~(1u << BTN_CLR);
            else if (wp == VK_F1)       g_kb_btn_mask &= ~(1u << BTN_MENU);
            else if (wp == VK_RETURN)   g_kb_btn_mask &= ~(1u << BTN_REC);
            else {
                int k = vk_to_piano_key(wp);
                if (k >= 0) g_app.key_event(k, false, 0);
            }
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    g_tape_pool   = new int16_t[TAPE_POOL_SAMPLES]();
    g_sample_pool = new int16_t[SAMPLE_POOL_SAMPLES]();
    g_app.init(g_tape_pool, TAPE_POOL_SAMPLES, g_sample_pool, SAMPLE_POOL_SAMPLES);
    (void)g_app.mount_and_load_sd();
    layout_faceplate();
    start_audio();

    WNDCLASSA wc = {};
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = "ELZ1PlaySimClass";
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassA(&wc);

    RECT wr = {0, 0, WIN_W, WIN_H};
    AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);

    HWND hwnd = CreateWindowA(
        "ELZ1PlaySimClass",
        "ELZ_1 play Custom Groovebox Simulator (240x320 OP-1 Matte Dark | 48kHz Stereo)",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT,
        wr.right - wr.left, wr.bottom - wr.top,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(hwnd, nCmdShow);
    SetTimer(hwnd, 1, 16, nullptr); /* ~60 fps UI refresh */

    MSG msg;
    while (GetMessageA(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    stop_audio();
    if (g_app.settings.auto_recovery) (void)g_app.save_session_for_shutdown();
    delete[] g_tape_pool;
    delete[] g_sample_pool;
    return 0;
}
