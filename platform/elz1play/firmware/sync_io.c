/*
 * Bare-Metal TI TMS320C6748 Analog SYNC IN / SYNC OUT Driver (2 PPQN, 15 ms Pulse)
 *
 * Verified against stock Sonicware ELZ_1 play V3.1.149 disassembly:
 *   - 0xC28774F4: PINMUX18 (0x01C14168) nibbles 4 & 5 = 8 -> GP8[13] (SYNC IN) & GP8[12] (SYNC OUT)
 *   - 0xC287752C: GP8[12] (pin 141) output, init HIGH (1 -> 0V idle through NPN inverter)
 *   - 0xC2877374: pulse start drives GP8[12] LOW (0 -> +5V pulse at jack), 60 ms min guard
 *   - 0xC287742C: pulse ends after 15 ms -> GP8[12] HIGH (1 -> 0V idle at jack)
 *   - 0xC2877540: GP8[13] (pin 142) input, rising edge (0 -> 1) -> 2 PPQN BPM lock!
 */

#include "sync_io.h"

#ifdef __TMS320C6X__
#define REG32(a) (*(volatile uint32_t *)(a))
#define KICK0R      REG32(0x01C14038u)
#define KICK1R      REG32(0x01C1403Cu)
#define PINMUX18    REG32(0x01C14168u)

/* GPIO Bank 8 = Bank Pair 4 (base 0x01E260B0) */
#define GPIO8_DIR   REG32(0x01E260B0u)
#define GPIO8_SET   REG32(0x01E260B8u)
#define GPIO8_CLR   REG32(0x01E260BCu)
#define GPIO8_IN    REG32(0x01E260C0u)
#endif

/* Exact stock ELZ_1 play SYNC timing constants */
#define SYNC_PULSE_US        15000u    /* 15 ms active pulse (0xC287742C) */
#define SYNC_MIN_GUARD_US    60000u    /* 60 ms min re-trigger guard (0xC2877352) */
#define SYNC_DEBOUNCE_US     20000u    /* 20 ms input debounce (allows up to 300 BPM @ 2 PPQN = 100 ms) */
#define SYNC_TIMEOUT_US    1600000u    /* 1.6 s silence releases external SYNC IN lock */

static uint32_t g_prev_us         = 0u;
static int      g_has_prev_us     = 0;

/* SYNC OUT state (2 PPQN phase accumulator) */
static int      g_out_pin         = 1; /* 1 = idle (0V at jack), 0 = active pulse (+5V at jack) */
static int      g_was_running     = 0;
static uint32_t g_out_phase_us    = 0u;
static uint32_t g_out_pulse_us    = 0u;
static uint32_t g_out_since_us    = SYNC_MIN_GUARD_US;
static uint32_t g_sync_tx_pulses  = 0u;

/* SYNC IN state (4-interval smoothed 2 PPQN BPM tracker matching stock!) */
static int      g_in_prev         = 0;
static int      g_in_has_edge     = 0;
static uint32_t g_in_last_edge_us = 0u;
static uint32_t g_in_ring_us[4]   = {0u, 0u, 0u, 0u};
static uint8_t  g_in_ring_cnt     = 0u;
static uint8_t  g_in_ring_idx     = 0u;
static float    g_in_bpm          = 120.0f;
static int      g_in_locked       = 0;
static uint32_t g_sync_rx_pulses  = 0u;

static void hw_write_sync_out(int level) {
    g_out_pin = level ? 1 : 0;
#ifdef __TMS320C6X__
    if (g_out_pin) GPIO8_SET = (1u << 12);
    else           GPIO8_CLR = (1u << 12);
#endif
}

void sync_io_init(void) {
    g_prev_us         = 0u;
    g_has_prev_us     = 0;
    g_out_pin         = 1;
    g_was_running     = 0;
    g_out_phase_us    = 0u;
    g_out_pulse_us    = 0u;
    g_out_since_us    = SYNC_MIN_GUARD_US;
    g_sync_tx_pulses  = 0u;

    g_in_prev         = 0;
    g_in_has_edge     = 0;
    g_in_last_edge_us = 0u;
    g_in_ring_cnt     = 0u;
    g_in_ring_idx     = 0u;
    g_in_bpm          = 120.0f;
    g_in_locked       = 0;
    g_sync_rx_pulses  = 0u;

#ifdef __TMS320C6X__
    /* Exact stock 0xC28774F4: mux PINMUX18 nibbles 4 & 5 = 8 (GP8[13] SYNC IN, GP8[12] SYNC OUT)
     * while preserving GP8[10] (buttons), GP8[14] (LCD reset) & GP8[15] (codec reset)! */
    KICK0R   = 0x83E70B13u;
    KICK1R   = 0x95A4F1E0u;
    PINMUX18 = (PINMUX18 & 0xFF00FFFFu) | 0x00880000u;

    GPIO8_DIR &= ~(1u << 12); /* GP8[12] = SYNC OUT (output) */
    GPIO8_DIR |=  (1u << 13); /* GP8[13] = SYNC IN  (input) */
    GPIO8_SET  =  (1u << 12); /* Idle HIGH (0V at jack through inverting stage!) */
    g_in_prev  = (int)((GPIO8_IN >> 13) & 1u);
#endif
}

int sync_io_step_ex(uint32_t now_us, int in_pin_high, int clock_running, float bpm, float* out_ext_bpm) {
    uint32_t dt_us = 0u;
    if (g_has_prev_us) {
        dt_us = now_us - g_prev_us;
        if (dt_us > 100000u) dt_us = 100000u; /* clamp huge pause jumps */
    }
    g_prev_us = now_us;
    g_has_prev_us = 1;

    /* ==================== 1. SYNC IN (GP8[13], Rising Edge, 2 PPQN) ==================== */
    int cur_in = in_pin_high ? 1 : 0;
    if (cur_in && !g_in_prev) {
        if (!g_in_has_edge) {
            g_in_has_edge     = 1;
            g_in_last_edge_us = now_us;
            g_sync_rx_pulses++;
        } else {
            uint32_t edge_dt = now_us - g_in_last_edge_us;
            if (edge_dt >= SYNC_DEBOUNCE_US) {
                g_in_last_edge_us = now_us;
                g_sync_rx_pulses++;
                /* Valid 2 PPQN interval: 40 BPM = 750 ms/pulse, 240 BPM = 125 ms/pulse */
                if (edge_dt >= 115000u && edge_dt <= 800000u) {
                    float inst_bpm = 30000000.0f / (float)edge_dt;
                    float diff = inst_bpm - g_in_bpm;
                    if (diff < 0.0f) diff = -diff;
                    if (g_in_ring_cnt == 0u || diff > 5.0f) {
                        /* Instant lock on first beat or >5 BPM tempo jump (exact stock rule!) */
                        for (int i = 0; i < 4; i++) g_in_ring_us[i] = edge_dt;
                        g_in_ring_cnt = 4u;
                        g_in_ring_idx = 0u;
                    } else {
                        g_in_ring_us[g_in_ring_idx] = edge_dt;
                        g_in_ring_idx = (uint8_t)((g_in_ring_idx + 1u) & 3u);
                        if (g_in_ring_cnt < 4u) g_in_ring_cnt++;
                    }
                    uint32_t sum = 0u;
                    for (uint8_t i = 0u; i < g_in_ring_cnt; i++) sum += g_in_ring_us[i];
                    float avg_us = (float)sum / (float)g_in_ring_cnt;
                    float locked_bpm = 30000000.0f / avg_us;
                    if (locked_bpm < 40.0f)  locked_bpm = 40.0f;
                    if (locked_bpm > 240.0f) locked_bpm = 240.0f;
                    g_in_bpm    = locked_bpm;
                    g_in_locked = 1;
                } else if (edge_dt > SYNC_TIMEOUT_US) {
                    /* First edge after a long gap: restart measurement cleanly */
                    g_in_ring_cnt = 0u;
                    g_in_locked   = 0;
                }
            }
        }
    }
    g_in_prev = cur_in;

    if (g_in_locked && (uint32_t)(now_us - g_in_last_edge_us) > SYNC_TIMEOUT_US) {
        g_in_locked   = 0;
        g_in_ring_cnt = 0u;
    }

    float eff_bpm = g_in_locked ? g_in_bpm : bpm;
    if (eff_bpm < 40.0f)  eff_bpm = 40.0f;
    if (eff_bpm > 240.0f) eff_bpm = 240.0f;
    if (g_in_locked && out_ext_bpm) *out_ext_bpm = eff_bpm;

    /* ==================== 2. SYNC OUT (GP8[12], 2 PPQN, 15 ms Active-Low -> +5V Pulse) ==================== */
    if (g_out_since_us < SYNC_MIN_GUARD_US) {
        g_out_since_us += dt_us;
    }
    if (g_out_pin == 0) {
        g_out_pulse_us += dt_us;
        if (g_out_pulse_us >= SYNC_PULSE_US) {
            hw_write_sync_out(1); /* End 15 ms pulse -> back to 0V idle! */
            g_out_pulse_us = 0u;
        }
    }

    if (clock_running) {
        /* 2 PPQN = 2 pulses per quarter note -> period_us = 30,000,000 / BPM */
        uint32_t period_us = (uint32_t)(30000000.0f / eff_bpm + 0.5f);
        if (period_us < SYNC_MIN_GUARD_US) period_us = SYNC_MIN_GUARD_US;

        if (!g_was_running) {
            /* Emit Beat-1 pulse immediately on transport start! */
            g_out_phase_us = 0u;
            if (g_out_since_us >= SYNC_MIN_GUARD_US) {
                hw_write_sync_out(0); /* Active +5V pulse! */
                g_out_pulse_us = 0u;
                g_out_since_us = 0u;
                g_sync_tx_pulses++;
            }
        } else {
            g_out_phase_us += dt_us;
            if (g_out_phase_us >= period_us) {
                g_out_phase_us -= period_us;
                if (g_out_phase_us >= period_us) g_out_phase_us = 0u;
                if (g_out_since_us >= SYNC_MIN_GUARD_US) {
                    hw_write_sync_out(0); /* Active +5V pulse! */
                    g_out_pulse_us = 0u;
                    g_out_since_us = 0u;
                    g_sync_tx_pulses++;
                }
            }
        }
    } else {
        g_out_phase_us = 0u;
    }
    g_was_running = clock_running ? 1 : 0;

    return g_in_locked;
}

int sync_io_out_pin_level(void) {
    return g_out_pin;
}

int sync_io_poll_4khz(uint32_t now_us, int clock_running, float bpm, float* out_ext_bpm) {
    int in_hi = 0;
#ifdef __TMS320C6X__
    in_hi = (int)((GPIO8_IN >> 13) & 1u);
#endif
    return sync_io_step_ex(now_us, in_hi, clock_running, bpm, out_ext_bpm);
}

void sync_io_get_diag(uint32_t* rx_pulses, uint32_t* tx_pulses, int* ext_locked) {
    if (rx_pulses)  *rx_pulses  = g_sync_rx_pulses;
    if (tx_pulses)  *tx_pulses  = g_sync_tx_pulses;
    if (ext_locked) *ext_locked = g_in_locked;
}
