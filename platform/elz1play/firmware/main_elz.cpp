/*
 * ELZ_1 play Custom Groovebox Firmware (/ELZBOOT.BIN @ 0xC0100000)
 *
 * Links the exact shared C++14 core/ + ui/ engine directly onto verified ELZ_1 play hardware:
 *   - 240x320 RGB565 upright LCDC DMA (0xC2400000)
 *   - 48 kHz Stereo Audio via TLV320AIC3106 (I2C0) + McASP0 (AXR0/1) + EDMA3 CC0 INT5 ISR
 *   - 60 MiB DDR2 Non-Destructive 4-Track Tape Pool (0xC4000000, >10 minutes uncompressed!)
 *   - 4 MiB DDR2 Sampler & Drum Slicer Buffer (0xC7C00000, >40 seconds uncompressed!)
 *   - Verified Faceplate Button Matrix + 29 Full-Color RGB LEDs (125 Hz in ISR)
 *   - 5 Quadrature Encoders (TYPE, A, B, C, D — exact 4 edges = 1 click)
 *   - 37-Key Debounced 2-Contact Velocity Keyboard (C3..C6, lock-free SPSC event queue)
 *   - Clean Hardware Mute + Power Button Shutdown
 */

#include <stdint.h>
#include <string.h>
#include <new>
#include <c6x.h>

extern "C" {
#include "../chainloader/elz_hw_ui.h"
#include "../apps/gate3_audio/audio_hal.h"
#include "usb_audio.h"
#include "midi_din.h"
#include "sync_io.h"
}
/* Avoid C macro collisions with C++ constexpr constants in namespace elz */
#undef LCD_W
#undef LCD_H
#undef AUDIO_BLOCK_FRAMES

#include "../../../core/hal/hal_types.h"
#include "../../../core/app/groovebox_app.h"
#include "../../../ui/gfx.h"
#include "../../../ui/ui_views.h"
#include "elz_keymap.h"

using namespace elz;

/* Dedicated upper-64 MiB DDR2 Audio Banks (zero heap fragmentation!) */
static int16_t* const DDR2_MULTI_POOL     = (int16_t*)0xC3000000u;
static constexpr uint32_t DDR2_MULTI_CAP  = 8000000u;  /* 16 MiB = ~166 sec @ 48 kHz (MAR195 cached!) */
static int16_t* const DDR2_TAPE_POOL      = (int16_t*)0xC4000000u;
static constexpr uint32_t DDR2_TAPE_CAP   = 30000000u; /* 60 MiB = ~10.4 min @ 48 kHz */
static int16_t* const DDR2_SAMPLE_POOL    = (int16_t*)0xC7C00000u;
static constexpr uint32_t DDR2_SAMPLE_CAP = 2000000u;  /* 4 MiB  = ~41.6 sec @ 48 kHz */

/* Hardware RGB LED Matrix Register (GP5[0..15] upper half of GPIO_OUT_DATA45) */
#define GPIO_OUT_GP5 (*(volatile uint16_t *)0x01E26066u)

/* TIMER64P0 (0x01C20000, 24 MHz AUXCLK, Event 4 -> CPU INT6) for 6 kHz (1 kHz/row) zero-flicker LEDs */
#define TMR0_TIM12   (*(volatile uint32_t *)0x01C20010u)
#define TMR0_TIM34   (*(volatile uint32_t *)0x01C20014u)
#define TMR0_PRD12   (*(volatile uint32_t *)0x01C20018u)
#define TMR0_TCR     (*(volatile uint32_t *)0x01C20020u)
#define TMR0_TGCR    (*(volatile uint32_t *)0x01C20024u)
#define TMR0_REL12   (*(volatile uint32_t *)0x01C20034u)
#define TMR0_INTCTL  (*(volatile uint32_t *)0x01C20044u)
#define INTC_EVTCLR0 (*(volatile uint32_t *)0x01800040u)
#define INTC_INTMUX1 (*(volatile uint32_t *)0x01800104u)

/* C674x Cache Control & Memory Attribute Registers (MAR192..199 = 128 MiB DDR2) */
#define L1DWBINV_REG (*(volatile uint32_t *)0x01845044u)
#define MAR_REG(n)   (*(volatile uint32_t *)(0x01848000u + 4u * (n)))

static void init_ddr2_cache_safely() {
    /* Must be called BEFORE enabling interrupts (INT5/INT6)!
     * 1. Writeback-invalidate all L1D so zero stale bootloader/chainloader lines remain.
     * 2. Invalidate all L1P instruction cache.
     * 3. Cache code/data/tape/samples (MAR192..193, MAR195..199 = 1),
     *    but leave MAR194 = 0 (0xC2000000..0xC2FFFFFF = LCD framebuffer g_fb @ 0xC2400000)
     *    UNCACHED so UI writes NEVER thrash audio DSP out of the 32 KB L1D cache
     *    and lcd_flush NEVER stalls interrupts with L1DWBINV! */
    L1DWBINV_REG = 1u;
    for (volatile uint32_t g = 0; g < 1000000u && (L1DWBINV_REG & 1u); g++) {}
    cache_inv_l1p();
    for (uint32_t m = 192u; m <= 199u; m++) {
        MAR_REG(m) = (m == 194u) ? 0x00000000u : 0x00000001u;
    }
    cache_inv_l1p();
}

/* Zero-stall LCDC DMA flush for uncached g_fb (MAR194 = 0 -> no L1DWBINV stall!) */
static void lcd_flush_fast() {
    uint32_t fb_addr = (uint32_t)(uintptr_t)g_fb;
    uint32_t g;
    /* Drain CPU write buffer to DDR2 by reading back last word of framebuffer */
    (void)(*(volatile uint32_t *)(fb_addr + FB_BYTES - 4u));
    LCD_STAT           = 0x00000101u;
    LIDD_CS0_ADDR      = 0x002Cu;
    LCDDMA_FB0_BASE    = fb_addr;
    LCDDMA_FB0_CEILING = fb_addr + (FB_BYTES - 2u);
    LIDD_CTRL |= (1u << 8);
    for (g = 0; g < 2000000u && (LCD_STAT & (1u << 8)) == 0u; g++) {}
    LIDD_CTRL &= ~(1u << 8);
    LCD_STAT = (1u << 8);
    for (g = 0; g < 2000000u && (LCD_STAT & 1u) == 0u; g++) {}
    LCD_STAT = 1u;
}

/* Global Groovebox App instance in clean DDR2 (avoids overwriting bmtd L2 SRAM/cache!) */
alignas(8) static uint8_t g_app_storage[sizeof(GrooveboxApp)];
static GrooveboxApp* volatile g_app = nullptr;

/* Phase-Locked 2-Phase Software-PWM RGB LED Matrix (1,500 Hz = 250 Hz/row = 125 Hz RGB PWM, ZERO beat jitter!) */
static volatile uint16_t g_led_masks[2][6];
static volatile uint32_t g_led_row = 0u;
static volatile uint32_t g_led_ph  = 0u;
static volatile uint32_t g_isr_tick_ms_acc = 0;
static volatile uint32_t g_now_ms = 0;
static volatile uint32_t g_dsp_cycles_max = 0;
static volatile uint32_t g_led_isr_count  = 0;

/* Audio conversion scratch buffers (64 stereo frames) */
static float g_rx_l[AUDIO_BLOCK_FRAMES];
static float g_rx_r[AUDIO_BLOCK_FRAMES];
static float g_usb_l[AUDIO_BLOCK_FRAMES];
static float g_usb_r[AUDIO_BLOCK_FRAMES];
static float g_tx_l[AUDIO_BLOCK_FRAMES];
static float g_tx_r[AUDIO_BLOCK_FRAMES];

/* PSC1 (0x01E27000) & SPI1 (0x01F0E000) for verified ELZ_1 play Battery Voltage ADC */
#define PSC1_PTCMD     (*(volatile uint32_t *)0x01E27120u)
#define PSC1_PTSTAT    (*(volatile uint32_t *)0x01E27128u)
#define PSC1_MDSTAT10  (*(volatile uint32_t *)0x01E27828u)
#define PSC1_MDCTL10   (*(volatile uint32_t *)0x01E27A28u)
#define SPI1_GCR0      (*(volatile uint32_t *)0x01F0E000u)
#define SPI1_GCR1      (*(volatile uint32_t *)0x01F0E004u)
#define SPI1_INT0      (*(volatile uint32_t *)0x01F0E008u)
#define SPI1_PC0       (*(volatile uint32_t *)0x01F0E014u)
#define SPI1_DAT1      (*(volatile uint32_t *)0x01F0E03Cu)
#define SPI1_BUF       (*(volatile uint32_t *)0x01F0E040u)
#define SPI1_DEF       (*(volatile uint32_t *)0x01F0E04Cu)
#define SPI1_FMT0      (*(volatile uint32_t *)0x01F0E050u)

static void power_adc_hw_init() {
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;
    /* GP4[14] (StarterWare pin 79, PINMUX9[7:4]=8): 1 = AC/USB Plugged In, 0 = Battery */
    PINMUX(9) = (PINMUX(9) & ~0x000000F0u) | 0x00000080u;
    gpio_set_dir_in(4u, 14u);

    /* Enable PSC1 Module 10 (SPI1) & exact stock ELZ_1 play PINMUX4/5 for Battery ADC */
    if ((PSC1_MDSTAT10 & 0x3Fu) != 3u) {
        PSC1_MDCTL10 = (PSC1_MDCTL10 & ~0x1Fu) | 3u;
        PSC1_PTCMD = 1u;
        for (volatile uint32_t g = 0; g < 1000000u && (PSC1_PTSTAT & 1u); g++) {}
        for (volatile uint32_t g = 0; g < 1000000u && ((PSC1_MDSTAT10 & 0x3Fu) != 3u); g++) {}
    }
    PINMUX(4) = (PINMUX(4) & 0xFFFFF0FFu) | 0x00000100u; /* SPI1_SCS[0] */
    PINMUX(5) = (PINMUX(5) & 0xFFF0F0FFu) | 0x00010100u; /* SPI1_SOMI & SPI1_CLK (preserves encoders & backlight!) */

    SPI1_GCR0 = 0u;
    delay_us(50u);
    SPI1_GCR0 = 1u;
    SPI1_GCR1 = 0x00000003u; /* CLKMOD=1 | MASTER=1 */
    SPI1_INT0 = 0u;
    SPI1_PC0  = 0x00000E01u; /* SOMI | SIMO | CLK | SCS0 */
    SPI1_DEF  = 0x000000FFu; /* Idle-high CS */
    /* Exact stock format from 0xC2807740: POLARITY=1 (bit 17), PHASE=0 (bit 16), ~1 MHz prescale (185), 8-bit */
    SPI1_FMT0 = 0x00020000u | (185u << 8) | 8u;
    SPI1_GCR1 = 0x01000003u; /* ENABLE | CLKMOD | MASTER */
}

static uint8_t power_adc_read_u8() {
    (void)SPI1_BUF;
    /* Exact 2-byte SPI1 read from stock 0xC28A24E8: CS0 low, single-read SPI1_BUF on RXEMPTY==0! */
    SPI1_DAT1 = 0x10FE0000u; /* CSHOLD=1, CSNR=0xFE (SCS0 active low), tx=0x00 */
    uint32_t v0 = 0x80000000u;
    for (uint32_t g = 0; g < 50000u; g++) {
        v0 = SPI1_BUF;
        if ((v0 & 0x80000000u) == 0u) break;
    }
    uint32_t b0 = v0 & 0xFFu;

    SPI1_DAT1 = 0x00FE0000u; /* CSHOLD=0 (releases SCS0 after byte 2), CSNR=0xFE, tx=0x00 */
    uint32_t v1 = 0x80000000u;
    for (uint32_t g = 0; g < 50000u; g++) {
        v1 = SPI1_BUF;
        if ((v1 & 0x80000000u) == 0u) break;
    }
    uint32_t b1 = v1 & 0xFFu;
    return (uint8_t)(((b0 & 0x1Fu) << 3) | (b1 >> 5));
}

static void power_telemetry_update(GrooveboxApp& app, bool reset_filter) {
    static uint32_t avg_q4 = 0u;
    app.power_plugged_in = (gpio_read_pin(4u, 14u) != 0u);
    uint8_t raw = power_adc_read_u8();
    if (reset_filter || avg_q4 == 0u) {
        avg_q4 = (uint32_t)raw << 2;
    } else if (raw > 20u) {
        /* 4-sample rolling IIR filter matching stock smooth battery readout */
        avg_q4 = avg_q4 - (avg_q4 >> 2) + (uint32_t)raw;
    }
    uint8_t sm = (uint8_t)(avg_q4 >> 2);
    app.battery_raw_adc = sm;
    /* Exact ELZ_1 play stock Alkaline threshold table @ 0xC295C338: (141, 148, 157, 174) */
    if      (sm >= 174u) app.battery_level = 4u;
    else if (sm >= 157u) app.battery_level = 3u;
    else if (sm >= 148u) app.battery_level = 2u;
    else if (sm >= 141u) app.battery_level = 1u;
    else                 app.battery_level = 0u;
}

static void led_matrix_hw_init() {
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;
    PINMUX(9)  = (PINMUX(9)  & 0x000000FFu) | 0x88888800u; /* GP4[8..13] rows */
    PINMUX(11) = (PINMUX(11) & 0x0000000Fu) | 0x88888880u; /* GP5[8..14] cols */
    PINMUX(12) = 0x88888888u;                              /* GP5[0..7] cols */
    GPIO_SET(2)  = 0x00003F00u; /* all rows OFF (active-low) */
    GPIO_OUT_GP5 = 0x0000u;
    GPIO_DIR(2) &= ~0x7FFF3F00u;
    for (int p = 0; p < 2; p++) {
        for (int r = 0; r < 6; r++) g_led_masks[p][r] = 0u;
    }
}

static inline void led_matrix_hw_off() {
    GPIO_SET(2)  = 0x00003F00u;
    GPIO_OUT_GP5 = 0x0000u;
}

static void push_leds_to_matrix(const LedState& leds, bool mute_active) {
    uint16_t m[2][6];
    for (int p = 0; p < 2; p++) {
        for (int r = 0; r < 6; r++) m[p][r] = 0u;
    }

    static const uint8_t PWM_THR[2] = {3u, 10u};
    auto set_idx = [&](uint8_t idx, LedRgb c) {
        if (idx >= 30u) return;
        int row = idx / 5;
        int col = (idx % 5) * 3;
        /* Hardware-verified color order: CH0=BLUE, CH1=RED, CH2=GREEN (2-phase PWM: 0%, 50%, 100%) */
        for (int p = 0; p < 2; p++) {
            uint8_t thr = PWM_THR[p];
            if (c.b >= thr) m[p][row] |= (uint16_t)(1u << (col + 0));
            if (c.r >= thr) m[p][row] |= (uint16_t)(1u << (col + 1));
            if (c.g >= thr) m[p][row] |= (uint16_t)(1u << (col + 2));
        }
    };

    for (size_t i = 0; i < sizeof(hw::BTN_MAP) / sizeof(hw::BTN_MAP[0]); i++) {
        set_idx(hw::BTN_MAP[i].led_idx, leds.btn[hw::BTN_MAP[i].logical]);
    }
    if (mute_active) set_idx(hw::RAW_MUTE_LED, LedRgb{15, 5, 0});

    for (int p = 0; p < 2; p++) {
        for (int r = 0; r < 6; r++) g_led_masks[p][r] = m[p][r];
    }
}

/* Single atomic LED row/phase step (~0.25 us). Called phase-locked 2:1 to INT5 (t=0 us & t=666.7 us)! */
static inline void led_matrix_step_row() {
    uint32_t row = g_led_row;
    uint32_t ph  = g_led_ph;
    uint32_t nr  = row + 1u;
    if (nr >= 6u) {
        nr = 0u;
        g_led_ph = ph ^ 1u;
    }
    g_led_row = nr;
    g_led_isr_count++;

    uint16_t cmask = g_led_masks[ph][row] & 0x7FFFu;
    GPIO_SET(2)  = 0x00003F00u; /* disable all 6 rows (active-low) */
    GPIO_OUT_GP5 = cmask;
    if (cmask) GPIO_CLR(2) = (1u << (8u + row));
}

/* Phase-Locked Mid-Block Hardware Timer ISR (INT6, Event 4 @ t = 666.7 us after INT5, ZERO audio collision!) */
extern "C" interrupt void led_timer_isr(void) {
    TMR0_INTCTL  = 0x00000003u; /* clear PRDINTSTAT12 (bit 1), keep PRDINTEN12 (bit 0) */
    INTC_EVTCLR0 = (1u << 4);
    led_matrix_step_row();
}

static void led_timer_start_6khz() {
    /* Configure TIMER64P0 (24 MHz AUXCLK) for one-shot mid-block LED scanning phase-locked 2:1 to INT5 (750 Hz)!
     * Tick A fires at t=0 us (start of elz_audio_callback, BEFORE DSP);
     * Tick B fires via TMR0 one-shot at t=666.7 us (well AFTER worst-case 450 us DSP) ->
     * Exact 1,500.000 Hz scan = 250 Hz/row = 125 Hz 2-phase RGB PWM with ZERO beat jitter & ZERO flicker! */
    TMR0_TCR    = 0u;
    TMR0_TGCR   = 0u;          /* hold in reset first to clear any bmtd state */
    TMR0_TIM12  = 0u;
    TMR0_TIM34  = 0u;
    TMR0_PRD12  = 16000u;      /* 16,000 / 24 MHz = exact 666.67 us = half of 1,333.33 us audio block! */
    TMR0_REL12  = 16000u;
    TMR0_TGCR   = 0x00000005u; /* TIMMODE=1 (dual 32-bit unchained), TIM12RS=1 */
    TMR0_INTCTL = 0x00000003u; /* clear pending & enable PRDINTEN12 */

    INTC_INTMUX1 = (INTC_INTMUX1 & 0xFF00FFFFu) | (4u << 16); /* Event 4 -> INT6 */
    INTC_EVTCLR0 = (1u << 4);
    ICR = (1u << 6);
    IER |= (1u << 6);
}

/* 48 kHz Stereo Audio Callback (runs inside EDMA3 CC0 INT5 ISR @ 750 Hz = 1.333 ms/block) */
extern "C" void elz_audio_callback(const int32_t* rx, int32_t* tx, uint32_t nframes) {
    uint32_t t0 = TSCL;

    /* 0. Phase-Locked LED Matrix Step (Tick A @ exact t = 0 us) + One-Shot Mid-Block Arm (Tick B @ t = 666.7 us)! */
    led_matrix_step_row();
    TMR0_TCR     = 0u;
    TMR0_TIM12   = 0u;
    TMR0_PRD12   = 16000u;
    TMR0_INTCTL  = 0x00000003u;
    INTC_EVTCLR0 = (1u << 4);
    TMR0_TCR     = (1u << 6); /* ENAMODE12 = 1 (one-shot -> fires INT6 at t = 666.7 us during idle main loop!) */

    /* 1. Fast branchless ms counter (4/3 ms per block -> exact ms clock, zero division!) */
    uint32_t acc = g_isr_tick_ms_acc + 4u;
    if (acc >= 3u) { g_now_ms += 1u; acc -= 3u; }
    if (acc >= 3u) { g_now_ms += 1u; acc -= 3u; }
    g_isr_tick_ms_acc = acc;

    /* 2. Convert 32-bit I2S Aux In -> float, process Groovebox DSP, convert float -> 32-bit I2S Out */
    const float inv_i32   = 1.0f / 2147483648.0f;
    const float scale_out = 2147483520.0f;

    if (nframes > AUDIO_BLOCK_FRAMES) nframes = AUDIO_BLOCK_FRAMES;
    int usb_rx = usb_audio_rx_pop(g_usb_l, g_usb_r, nframes);
    if (usb_rx) {
        /* Pristine digital 48 kHz USB-C Phone/PC audio replaces analog Aux In noise floor while streaming! */
        for (uint32_t i = 0; i < nframes; i++) {
            g_rx_l[i] = g_usb_l[i];
            g_rx_r[i] = g_usb_r[i];
        }
    } else {
        for (uint32_t i = 0; i < nframes; i++) {
            g_rx_l[i] = (float)rx[2u * i]      * inv_i32;
            g_rx_r[i] = (float)rx[2u * i + 1u] * inv_i32;
        }
    }

    GrooveboxApp* app = g_app;
    if (app) {
        app->usb_audio_rx_active = (usb_rx != 0);
        app->audio_process(g_rx_l, g_rx_r, g_tx_l, g_tx_r, nframes);
    } else {
        for (uint32_t i = 0; i < nframes; i++) { g_tx_l[i] = 0.0f; g_tx_r[i] = 0.0f; }
    }

    /* Stream ELZ_1 play stereo master output back to Phone/PC over USB-C! */
    usb_audio_tx_push(g_tx_l, g_tx_r, nframes);

    for (uint32_t i = 0; i < nframes; i++) {
        float fl = dsp::clampf(g_tx_l[i], -0.98f, 0.98f);
        float fr = dsp::clampf(g_tx_r[i], -0.98f, 0.98f);
        tx[2u * i]      = (int32_t)(fl * scale_out);
        tx[2u * i + 1u] = (int32_t)(fr * scale_out);
    }

    uint32_t dt = TSCL - t0;
    if (dt > g_dsp_cycles_max) g_dsp_cycles_max = dt;
}

/* Cycle-accurate 25 us matrix scans (works identically cached or uncached!) */
static inline void wait_us_tscl(uint32_t us) {
    uint32_t start = TSCL;
    uint32_t wait  = us * 456u;
    while ((uint32_t)(TSCL - start) < wait) {}
}

static uint16_t scan_panel_row_exact(uint32_t row_idx_0_or_1) {
    GPIO_CLR(0) = 0x7Fu;
    GPIO_SET(0) = (1u << (5u + row_idx_0_or_1));
    wait_us_tscl(25u);
    uint32_t g6 = gpio_read_bank(6u);
    uint32_t g8 = gpio_read_bank(8u);
    GPIO_CLR(0) = 0x7Fu;
    return (uint16_t)((g6 & 0xFFFEu) | ((g8 >> 10) & 1u));
}

static uint16_t scan_key_row_exact(uint32_t row_0_to_4) {
    GPIO_CLR(0) = 0x7Fu;
    GPIO_SET(0) = (1u << row_0_to_4);
    wait_us_tscl(25u);
    uint32_t g3 = gpio_read_bank(3u);
    GPIO_CLR(0) = 0x7Fu;
    return (uint16_t)(g3 & 0xFFFFu);
}

/* High-Precision 1 kHz Debounced 37-Key 2-Contact Velocity Scanner (TSCL sub-ms timing!) */
struct KeyVelocityScanner {
    uint8_t  state[NUM_KEYS];
    uint32_t first_tscl[NUM_KEYS];
    uint8_t  off_cnt[NUM_KEYS];

    void init() {
        memset(state, 0, sizeof(state));
        memset(first_tscl, 0, sizeof(first_tscl));
        memset(off_cnt, 0, sizeof(off_cnt));
    }

    static uint8_t dt_ms_to_vel(uint32_t dt_ms) {
        /* Natural 2-contact timing curve: <=3 ms = 127 (fff), 12 ms ~ 95 (mf), 35 ms ~ 52 (p), 80 ms = 16 (ppp) */
        if (dt_ms <= 3u)  return 127u;
        if (dt_ms >= 80u) return 16u;
        if (dt_ms <= 20u) {
            return (uint8_t)(127u - ((dt_ms - 3u) * 51u) / 17u); /* 3..20 ms -> 127..76 */
        }
        return (uint8_t)(76u - ((dt_ms - 20u) * 60u) / 60u);     /* 20..80 ms -> 76..16 */
    }

    void scan(GrooveboxApp& app, uint32_t /*now_ms*/) {
        const uint32_t now_tscl = TSCL;
        const bool vel_off = (app.settings.vel_curve == VEL_OFF);

        for (uint32_t r = 0; r < 5u; r++) {
            uint16_t kr = scan_key_row_exact(r);
            for (int pair = 0; pair < 8; pair++) {
                int k = (int)(r * 8u + (uint32_t)pair);
                if (k >= NUM_KEYS) break;
                uint32_t c = (kr >> (pair * 2)) & 3u;
                bool any_c  = (c != 0u);
                bool both_c = (c == 3u);

                if (state[k] == 0u) {
                    if (both_c) {
                        uint8_t vel = vel_off ? 100u : 127u;
                        state[k] = 2u; off_cnt[k] = 0u;
                        app.key_event(k, true, vel);
                        int mn = dsp::clampi(48 + k + (int)app.octave * 12, 0, 127);
                        uint8_t mch = (uint8_t)(app.settings.midi_channel - 1u);
                        usb_midi_send_note(mch, (uint8_t)mn, vel, 1);
                        midi_din_send_note(mch, (uint8_t)mn, vel, 1);
                    } else if (any_c) {
                        state[k] = 1u; first_tscl[k] = now_tscl; off_cnt[k] = 0u;
                    }
                } else if (state[k] == 1u) {
                    uint32_t dt_ms = (uint32_t)(now_tscl - first_tscl[k]) / 456000u; /* exact 456 MHz CPU ms */
                    if (both_c) {
                        uint8_t vel = vel_off ? 100u : dt_ms_to_vel(dt_ms);
                        state[k] = 2u; off_cnt[k] = 0u;
                        app.key_event(k, true, vel);
                        int mn = dsp::clampi(48 + k + (int)app.octave * 12, 0, 127);
                        uint8_t mch = (uint8_t)(app.settings.midi_channel - 1u);
                        usb_midi_send_note(mch, (uint8_t)mn, vel, 1);
                        midi_din_send_note(mch, (uint8_t)mn, vel, 1);
                    } else if (!any_c) {
                        state[k] = 0u;
                    } else if (dt_ms >= 82u) {
                        uint8_t vel = vel_off ? 100u : 20u;
                        state[k] = 2u; off_cnt[k] = 0u;
                        app.key_event(k, true, vel);
                        int mn = dsp::clampi(48 + k + (int)app.octave * 12, 0, 127);
                        uint8_t mch = (uint8_t)(app.settings.midi_channel - 1u);
                        usb_midi_send_note(mch, (uint8_t)mn, vel, 1);
                        midi_din_send_note(mch, (uint8_t)mn, vel, 1);
                    }
                } else {
                    if (!any_c) {
                        if (++off_cnt[k] >= 6u) {
                            state[k] = 0u; off_cnt[k] = 0u;
                            app.key_event(k, false, 0u);
                            int mn = dsp::clampi(48 + k + (int)app.octave * 12, 0, 127);
                            uint8_t mch = (uint8_t)(app.settings.midi_channel - 1u);
                            usb_midi_send_note(mch, (uint8_t)mn, 0u, 0);
                            midi_din_send_note(mch, (uint8_t)mn, 0u, 0);
                        }
                    } else {
                        off_cnt[k] = 0u;
                    }
                }
            }
        }
    }
};

static void append_str(char* dst, int cap, const char* src) {
    int l = 0;
    while (l < cap - 1 && dst[l]) l++;
    int i = 0;
    while (src && src[i] && l < cap - 1) dst[l++] = src[i++];
    dst[l] = '\0';
}

static void boot_splash(const char* stage, const char* detail, int pct) {
    ui::Canvas sc(g_fb);
    ui::render_boot_splash(sc, stage, detail, pct);
    lcd_flush_fast();
}

static void boot_stage_progress(const char* stage, int pct) {
    boot_splash(stage, nullptr, pct);
}

static void boot_wt_progress(int done, int total) {
    if (total <= 0) total = 24;
    if (done < 0) done = 0;
    if (done > total) done = total;

    char sub[24];
    char n1[8], n2[8];
    ui::Canvas::fmt_int(done, n1, sizeof(n1));
    ui::Canvas::fmt_int(total, n2, sizeof(n2));
    sub[0] = '\0';
    append_str(sub, sizeof(sub), "INDEX ");
    append_str(sub, sizeof(sub), n1);
    append_str(sub, sizeof(sub), "/");
    append_str(sub, sizeof(sub), n2);
    int pct = 44 + (done * 28) / total;
    boot_splash("WAVETABLES", sub, pct);
}

int main(void) {
    /* 0. Start 456 MHz cycle counter & cleanly invalidate L1D/L1P + enable DDR2 cache BEFORE interrupts! */
    TSCL = 0u;
    init_ddr2_cache_safely();

    /* Immediately display EP1 OS boot splash (<20 ms from flash handoff — zero dead black screen!) */
    boot_splash("STARTING", nullptr, 10);

    /* 1. Hardware Input, RGB LED Matrix & Battery/Power Sensor Init */
    inputs_init_all();
    led_matrix_hw_init();
    power_adc_hw_init();

    /* 2. Construct & Initialize GrooveboxApp + Load saved state from SD BEFORE starting audio! */
    ui::Canvas::init_retro_backdrop();
    boot_splash("AUDIO ENGINE", nullptr, 22);
    memset(g_app_storage, 0, sizeof(g_app_storage));
    GrooveboxApp* app = new (g_app_storage) GrooveboxApp();
    app->init(DDR2_TAPE_POOL, DDR2_TAPE_CAP, DDR2_SAMPLE_POOL, DDR2_SAMPLE_CAP, DDR2_MULTI_POOL, DDR2_MULTI_CAP);
    power_telemetry_update(*app, true);
    boot_splash("SD CARD", nullptr, 35);
    (void)app->mount_and_load_sd(boot_wt_progress, boot_stage_progress);
    g_app = app;

    /* Show initial pitch-black OP-1 screen immediately */
    {
        ui::Canvas canvas(g_fb);
        ui::render_app(canvas, *app, 0u);
        lcd_flush_fast();
    }

    /* 3. Start 48 kHz Stereo Audio (INT5) + Saved Aux Gain + LED Timer (INT6) + USB-C Audio/MIDI (INT7) + 5-Pin DIN MIDI + Analog SYNC IN/OUT */
    audio_hal_init(elz_audio_callback);
    elz_hw_set_aux_gain(app->settings.aux_in_gain);
    led_timer_start_6khz();
    usb_audio_init();
    midi_din_init();
    sync_io_init();

    static const int8_t QDEC[16] = {
         0, -1, +1,  0,
        +1,  0,  0, -1,
        -1,  0,  0, +1,
         0, +1, -1,  0
    };
    uint8_t enc_prev[NUM_ENCODERS];
    int32_t enc_acc[NUM_ENCODERS] = {0, 0, 0, 0, 0};
    uint32_t g2_init = gpio_read_bank(2u);
    for (int i = 0; i < NUM_ENCODERS; i++) {
        enc_prev[i] = (uint8_t)((g2_init >> (2 * i)) & 3u);
    }

    KeyVelocityScanner key_scanner;
    key_scanner.init();

    uint32_t prev_btn_mask = 0u;
    uint32_t prev_ms = g_now_ms;

    uint32_t pwr_idle = gpio_read_pin(1u, 3u);
    uint32_t pwr_hold = 0u;
    uint32_t sync_us = 0u, sync_prev_tscl = TSCL, sync_rem = 0u;

    for (;;) {
        /* 1. Poll encoders & analog SYNC IN/OUT at 4 kHz (250 us) + 37 keys & DIN/USB MIDI at 1 kHz! */
        for (int s = 0; s < 48; s++) {
            uint32_t tc = TSCL;
            uint32_t dcyc = (tc - sync_prev_tscl) + sync_rem;
            sync_prev_tscl = tc;
            sync_us += dcyc / 456u;
            sync_rem = dcyc % 456u;

            int clock_run = (app->tape.playing || app->tape.recording || app->seq.playing || app->metro.enabled) ? 1 : 0;
            float ext_bpm = app->tape.bpm;
            int slock = sync_io_poll_4khz(sync_us, clock_run, app->tape.bpm, &ext_bpm);
            app->sync_in_locked = (slock != 0);
            if (slock) app->tape.bpm = ext_bpm;

            uint32_t g2 = gpio_read_bank(2u);
            for (int i = 0; i < NUM_ENCODERS; i++) {
                uint8_t cur = (uint8_t)((g2 >> (2 * i)) & 3u);
                if (cur != enc_prev[i]) {
                    enc_acc[i] += QDEC[(enc_prev[i] << 2) | cur];
                    enc_prev[i] = cur;
                }
            }
            if ((s & 3) == 0) {
                key_scanner.scan(*app, g_now_ms);
                /* 1 kHz Bidirectional MIDI (5-Pin DIN UART0 + USB-C MIDI): <=1 ms latency! */
                midi_din_poll();
                uint8_t mmsg[3];
                while (midi_din_pop(mmsg)) app->midi_rx_message(mmsg[0], mmsg[1], mmsg[2]);
                while (usb_midi_pop(mmsg)) app->midi_rx_message(mmsg[0], mmsg[1], mmsg[2]);
                NoteEvent sev;
                uint8_t mch = (uint8_t)(app->settings.midi_channel - 1u);
                while (app->pop_seq_midi_out(sev)) {
                    int is_on = (sev.is_on == CMD_NOTE_ON) ? 1 : 0;
                    uint8_t vel = is_on ? sev.velocity : 0u;
                    usb_midi_send_note(mch, sev.note, vel, is_on);
                    midi_din_send_note(mch, sev.note, vel, is_on);
                }
            }
            uint32_t w0 = TSCL;
            while ((uint32_t)(TSCL - w0) < (250u * 456u)) {}
        }

        /* 2. Read panel button matrix (R5 = row 0, R6 = row 1) */
        uint16_t raw_p[2];
        raw_p[0] = scan_panel_row_exact(0u);
        raw_p[1] = scan_panel_row_exact(1u);

        uint32_t held_mask = 0u;
        for (size_t i = 0; i < sizeof(hw::BTN_MAP) / sizeof(hw::BTN_MAP[0]); i++) {
            const hw::BtnMapEntry& m = hw::BTN_MAP[i];
            if ((raw_p[m.row] >> m.bit) & 1u) {
                held_mask |= (1u << m.logical);
            }
        }

        uint32_t now = g_now_ms;
        InputFrame in;
        in.btn_held_mask     = held_mask;
        in.btn_pressed_mask  = held_mask & ~prev_btn_mask;
        in.btn_released_mask = ~held_mask & prev_btn_mask;
        prev_btn_mask = held_mask;

        /* Verified ELZ_1 play physical encoder order on GP2[0..9]:
         *   hw 0 = TYPE (-> 4), hw 1 = A (-> 0), hw 2 = B (-> 1), hw 3 = C (-> 2), hw 4 = D (-> 3) */
        static const int HW_TO_LOGICAL_ENC[NUM_ENCODERS] = {4, 0, 1, 2, 3};
        for (int i = 0; i < NUM_ENCODERS; i++) in.enc_delta[i] = 0;
        for (int hw_i = 0; hw_i < NUM_ENCODERS; hw_i++) {
            int32_t clicks = enc_acc[hw_i] / 4;
            enc_acc[hw_i] %= 4;
            in.enc_delta[HW_TO_LOGICAL_ENC[hw_i]] = (int8_t)dsp::clampi((int)clicks, -60, 60);
        }
        in.now_ms = now;
        in.dt_ms  = now - prev_ms;
        prev_ms = now;

        /* 3. Update USB-C connection status & tick Groovebox State Machine */
        app->usb_connected = (usb_audio_is_configured() != 0);
        app->tick(in);

        /* Poll Headphone Detect (GP1[2] every 100 ms) + AC/Battery ADC (every 500 ms) */
        static uint32_t s_hp_poll_ms  = 0u;
        if ((now - s_hp_poll_ms) >= 100u) {
            (void)audio_hal_poll_hp_detect();
            s_hp_poll_ms = now;
        }
        static uint32_t s_pwr_poll_ms = 0u;
        if ((now - s_pwr_poll_ms) >= 500u) {
            power_telemetry_update(*app, false);
            s_pwr_poll_ms = now;
        }

        /* Update SETUP (Btn 5) hardware diagnostic readout (includes live USB-C Audio RX/TX packets!) */
        if (app->active_view == VIEW_SETTINGS) {
            char nb[12], rb[5];
            uint32_t urx = 0u, utx = 0u, urst = 0u;
            uint32_t drx = 0u, dtx = 0u, umrx = 0u, umtx = 0u;
            usb_audio_get_diag(&urx, &utx, &urst);
            midi_din_get_diag(&drx, &dtx);
            usb_midi_get_diag(&umrx, &umtx);

            app->hw_diag_line1[0] = '\0';
            append_str(app->hw_diag_line1, 40, "DSP:");
            int pct = (int)((g_dsp_cycles_max * 100u) / 608000u);
            g_dsp_cycles_max = 0u;
            ui::Canvas::fmt_int(pct, nb, 12);
            append_str(app->hw_diag_line1, 40, nb);
            append_str(app->hw_diag_line1, 40, "% USB:");
            append_str(app->hw_diag_line1, 40, app->usb_connected ? "OK M:" : "-- M:");
            ui::Canvas::fmt_int((int32_t)((drx + umrx) & 0xFFFFu), nb, 12);
            append_str(app->hw_diag_line1, 40, nb);
            append_str(app->hw_diag_line1, 40, "/");
            ui::Canvas::fmt_int((int32_t)((dtx + umtx) & 0xFFFFu), nb, 12);
            append_str(app->hw_diag_line1, 40, nb);

            int32_t sd_err = 0;
            uint32_t sd_stg = 0u, sd_st0 = 0u;
            elz_sd_get_diag(&sd_err, &sd_stg, &sd_st0);
            if (sd_err != 0) {
                app->hw_diag_line2[0] = '\0';
                append_str(app->hw_diag_line2, 40, "SDE:");
                ui::Canvas::fmt_int((int32_t)sd_stg, nb, 12);
                append_str(app->hw_diag_line2, 40, nb);
                append_str(app->hw_diag_line2, 40, "/");
                ui::Canvas::fmt_int(sd_err, nb, 12);
                append_str(app->hw_diag_line2, 40, nb);
                append_str(app->hw_diag_line2, 40, " ST:");
                hex16((uint16_t)(sd_st0 & 0xFFFFu), rb);
                append_str(app->hw_diag_line2, 40, rb);
            } else {
                app->hw_diag_line2[0] = '\0';
                append_str(app->hw_diag_line2, 40, "XS:");
                hex16(g_audio_status.last_xstat, rb);
                append_str(app->hw_diag_line2, 40, rb);
                append_str(app->hw_diag_line2, 40, " RST:");
                ui::Canvas::fmt_int((int32_t)(urst & 0xFFu), nb, 12);
                append_str(app->hw_diag_line2, 40, nb);
                append_str(app->hw_diag_line2, 40, " A:");
                static uint32_t s_prev_t = 0, s_prev_led_c = 0, s_prev_aud_c = 0;
                static uint32_t s_led_hz = 0, s_aud_hz = 0;
                if ((now - s_prev_t) >= 500u) {
                    uint32_t dt = now - s_prev_t;
                    uint32_t dl = g_led_isr_count - s_prev_led_c;
                    uint32_t da = g_audio_status.isr_blocks - s_prev_aud_c;
                    s_led_hz = (dt > 0u) ? ((dl * 1000u) / dt) : 0u;
                    s_aud_hz = (dt > 0u) ? ((da * 1000u) / dt) : 0u;
                    s_prev_led_c = g_led_isr_count;
                    s_prev_aud_c = g_audio_status.isr_blocks;
                    s_prev_t = now;
                }
                ui::Canvas::fmt_int((int32_t)s_aud_hz, nb, 12);
                append_str(app->hw_diag_line2, 40, nb);
                append_str(app->hw_diag_line2, 40, " L:");
                ui::Canvas::fmt_int((int32_t)s_led_hz, nb, 12);
                append_str(app->hw_diag_line2, 40, nb);
                append_str(app->hw_diag_line2, 40, app->power_plugged_in ? " AC:" : " BT:");
                ui::Canvas::fmt_int((int32_t)app->battery_raw_adc, nb, 12);
                append_str(app->hw_diag_line2, 40, nb);
            }
        }

        /* 4. Update all 29 RGB LEDs */
        LedState leds;
        app->compute_leds(leds, now);
        push_leds_to_matrix(leds, app->tape.track_mute_mask != 0u);

        /* 5. Render authentic pitch-black OP-1 UI (240x320 RGB565) & zero-stall DMA flush */
        ui::Canvas canvas(g_fb);
        ui::render_app(canvas, *app, now);
        lcd_flush_fast();

        /* 6. Clean Power Button Shutdown: OP-1 minimalist shutdown screen, auto-save state to SD, then power off! */
        uint32_t pwr = gpio_read_pin(1u, 3u);
        if (pwr != pwr_idle) {
            pwr_hold++;
            if (pwr_hold >= 25u) {
                usb_audio_detach();
                TMR0_TCR = 0u;
                audio_hal_mute(1);
                /* Mask INT5 (Audio), INT6 (LEDs) & INT7 (USB) BEFORE SD shutdown save so zero ISRs fire! */
                IER &= ~((1u << 5) | (1u << 6) | (1u << 7));
                led_matrix_hw_off();

                /* Render sleek OP-1 minimalist shutdown screen in our exact vector typography */
                {
                    ui::Canvas sc(g_fb);
                    sc.clear(col::BG);
                    const int cx = 120, cy = 132;
                    sc.circle(cx, cy, 15, col::ENC_BLUE);
                    sc.circle(cx, cy, 14, col::ENC_BLUE);
                    sc.fill_rect(cx - 5, cy - 17, 11, 10, col::BG);
                    sc.fill_rect(cx - 1, cy - 18, 2, 13, col::TEXT);
                    sc.text_center(120, 166, "SHUTTING DOWN", col::TEXT, 1);
                    if (app->settings.auto_recovery) {
                        sc.text_center(120, 184, "SAVING STATE", col::DIM, 1);
                    }
                    lcd_flush_fast();
                }

                if (app->settings.auto_recovery) {
                    (void)app->save_session_for_shutdown();
                }
                delay_ms(160u);

                /* Fade to pure black right before cutting hardware power latch (zero flash!) */
                {
                    ui::Canvas sc(g_fb);
                    sc.clear(col::BG);
                    lcd_flush_fast();
                }
                gpio_set_dir_out(1u, 7u);
                gpio_set_dir_out(1u, 1u);
                gpio_write(1u, 7u, 1u);
                delay_ms(2u);
                gpio_write(1u, 7u, 0u);
                delay_ms(2u);
                gpio_write(1u, 1u, 0u);
                for (;;) {}
            }
        } else {
            pwr_hold = 0u;
        }
    }
}
