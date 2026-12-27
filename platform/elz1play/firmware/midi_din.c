/*
 * Bare-Metal TI TMS320C6748 5-Pin DIN MIDI IN / OUT Driver (UART0 @ 0x01C42000)
 *
 * Verified against stock Sonicware ELZ_1 play V3.1.149 disassembly:
 *   - 0xC270E42C: MIDI UART instance = 0 (UART0 @ 0x01C42000)
 *   - 0xC28923D0: PSC0 (0x01C10000) module 9 -> state 3 (ENABLE)
 *   - 0xC28922AC: PINMUX3 (0x01C1412C) = (PINMUX3 & 0xFF00FFFFu) | 0x00220000u (UART0_RXD / TXD)
 *   - 0xC28922A4: UART0 input clock = 0x0D970100 = 228,000,000 Hz (SYSCLK2)
 *   - 0xC285DAB8: baud = 0x7A12 (31,250 bps) -> DLL = 0xC8, DLH = 0x01 (divisor 456, 0.000% error)
 *   - 0xC2850080: PWREMU_MGMT = 0x6001 (UTRST | URRST | FREE)
 *   - Polled at 1 kHz inside main loop (31,250 bps <= 3.125 B/ms vs 16-byte HW RX FIFO -> 0 overruns, 0 ISR jitter!)
 */

#include "midi_din.h"

#ifdef __TMS320C6X__
#define REG32(a) (*(volatile uint32_t *)(a))

#define KICK0R          REG32(0x01C14038u)
#define KICK1R          REG32(0x01C1403Cu)
#define PINMUX3         REG32(0x01C1412Cu)

#define PSC0_PTCMD      REG32(0x01C10120u)
#define PSC0_PTSTAT     REG32(0x01C10128u)
#define PSC0_MDSTAT9    REG32(0x01C10824u)
#define PSC0_MDCTL9     REG32(0x01C10A24u)

#define UART0_BASE      0x01C42000u
#define UART0_RBR       REG32(UART0_BASE + 0x00u)
#define UART0_THR       REG32(UART0_BASE + 0x00u)
#define UART0_IER       REG32(UART0_BASE + 0x04u)
#define UART0_FCR       REG32(UART0_BASE + 0x08u)
#define UART0_LCR       REG32(UART0_BASE + 0x0Cu)
#define UART0_MCR       REG32(UART0_BASE + 0x10u)
#define UART0_LSR       REG32(UART0_BASE + 0x14u)
#define UART0_DLL       REG32(UART0_BASE + 0x20u)
#define UART0_DLH       REG32(UART0_BASE + 0x24u)
#define UART0_PWREMU    REG32(UART0_BASE + 0x30u)
#define UART0_MDR       REG32(UART0_BASE + 0x34u)

#define LSR_DR          0x01u
#define LSR_THRE        0x20u
#endif

/* Parsed incoming MIDI message queue (64 x 3-byte messages) */
#define DIN_RX_Q_CAP    64u
#define DIN_RX_Q_MASK   (DIN_RX_Q_CAP - 1u)
static uint8_t  g_din_rx_q[DIN_RX_Q_CAP][3];
static uint32_t g_din_rx_wr = 0u;
static uint32_t g_din_rx_rd = 0u;

/* Outgoing raw MIDI byte ring (128 bytes -> >40 ms burst buffer at 31,250 bps) */
#define DIN_TX_BUF_CAP  128u
#define DIN_TX_BUF_MASK (DIN_TX_BUF_CAP - 1u)
static uint8_t  g_din_tx_buf[DIN_TX_BUF_CAP];
static uint32_t g_din_tx_wr = 0u;
static uint32_t g_din_tx_rd = 0u;

/* MIDI 1.0 Running-Status Parser State */
static uint8_t  g_run_status = 0u;
static uint8_t  g_cur_status = 0u;
static uint8_t  g_need_bytes = 0u;
static uint8_t  g_have_bytes = 0u;
static uint8_t  g_data_buf[2];
static uint8_t  g_in_sysex   = 0u;

/* Diagnostics */
static uint32_t g_din_rx_msgs = 0u;
static uint32_t g_din_tx_msgs = 0u;

static void din_push_parsed(uint8_t b0, uint8_t b1, uint8_t b2) {
    if ((g_din_rx_wr - g_din_rx_rd) < DIN_RX_Q_CAP) {
        uint32_t idx = g_din_rx_wr & DIN_RX_Q_MASK;
        g_din_rx_q[idx][0] = b0;
        g_din_rx_q[idx][1] = b1;
        g_din_rx_q[idx][2] = b2;
        g_din_rx_wr++;
    }
    g_din_rx_msgs++;
}

static uint8_t midi_expected_data_len(uint8_t status) {
    if (status < 0xF0u) {
        uint8_t hi = (uint8_t)(status & 0xF0u);
        if (hi == 0xC0u || hi == 0xD0u) return 1u; /* Program Change / Channel Pressure */
        return 2u;                                 /* Note Off/On, Poly AT, CC, Pitch Bend */
    }
    if (status == 0xF1u || status == 0xF3u) return 1u; /* MTC Quarter Frame / Song Select */
    if (status == 0xF2u)                    return 2u; /* Song Position Pointer */
    return 0u;
}

void midi_din_feed_rx_byte(uint8_t b) {
    /* System Real-Time messages (0xF8..0xFF) can arrive mid-message without altering running status! */
    if (b >= 0xF8u) {
        /* Pass Start/Continue/Stop (0xFA..0xFC) if needed; ignore Active Sensing (0xFE) & Clock flood */
        if (b == 0xFAu || b == 0xFBu || b == 0xFCu) {
            din_push_parsed(b, 0u, 0u);
        }
        return;
    }

    /* Status byte (MSB = 1) */
    if (b & 0x80u) {
        if (b == 0xF0u) {
            /* Start of SysEx: cancel running status & ignore payload until 0xF7 or next status */
            g_in_sysex   = 1u;
            g_run_status = 0u;
            g_cur_status = 0u;
            g_need_bytes = 0u;
            g_have_bytes = 0u;
            return;
        }
        if (b == 0xF7u) {
            /* End of SysEx */
            g_in_sysex   = 0u;
            g_cur_status = 0u;
            g_need_bytes = 0u;
            g_have_bytes = 0u;
            return;
        }
        g_in_sysex = 0u;
        if (b < 0xF0u) {
            /* Channel Voice status: persists as running status! */
            g_run_status = b;
            g_cur_status = b;
            g_need_bytes = midi_expected_data_len(b);
            g_have_bytes = 0u;
        } else {
            /* System Common (0xF1..0xF6): cancels running status per MIDI 1.0 spec */
            g_run_status = 0u;
            g_cur_status = b;
            g_need_bytes = midi_expected_data_len(b);
            g_have_bytes = 0u;
        }
        return;
    }

    /* Data byte (0x00..0x7F) */
    if (g_in_sysex) return;
    if (g_cur_status == 0u) {
        if (g_run_status == 0u) return;
        g_cur_status = g_run_status;
        g_need_bytes = midi_expected_data_len(g_cur_status);
        g_have_bytes = 0u;
    }
    if (g_need_bytes == 0u) return;

    g_data_buf[g_have_bytes++] = b;
    if (g_have_bytes >= g_need_bytes) {
        if (g_cur_status < 0xF0u) {
            uint8_t d1 = g_data_buf[0];
            uint8_t d2 = (g_need_bytes >= 2u) ? g_data_buf[1] : 0u;
            din_push_parsed(g_cur_status, d1, d2);
            /* Ready for next running-status data bytes on this channel status */
            g_have_bytes = 0u;
        } else {
            /* Completed System Common message: clear status until next status byte */
            g_cur_status = 0u;
            g_need_bytes = 0u;
            g_have_bytes = 0u;
        }
    }
}

static void din_flush_tx_hw(void) {
#ifdef __TMS320C6X__
    /* When THRE is set on C6748 UART0 with FIFO enabled, all 16 TX FIFO slots are free! */
    if ((g_din_tx_wr != g_din_tx_rd) && (UART0_LSR & LSR_THRE)) {
        uint32_t sent = 0u;
        while ((g_din_tx_wr != g_din_tx_rd) && (sent < 16u)) {
            UART0_THR = (uint32_t)g_din_tx_buf[g_din_tx_rd & DIN_TX_BUF_MASK];
            g_din_tx_rd++;
            sent++;
        }
    }
#endif
}

void midi_din_init(void) {
    g_din_rx_wr  = g_din_rx_rd = 0u;
    g_din_tx_wr  = g_din_tx_rd = 0u;
    g_run_status = 0u;
    g_cur_status = 0u;
    g_need_bytes = 0u;
    g_have_bytes = 0u;
    g_in_sysex   = 0u;
    g_din_rx_msgs = 0u;
    g_din_tx_msgs = 0u;

#ifdef __TMS320C6X__
    /* 1. Power on PSC0 Module 9 (UART0) */
    if ((PSC0_MDSTAT9 & 0x3Fu) != 3u) {
        PSC0_MDCTL9 = (PSC0_MDCTL9 & ~0x1Fu) | 3u;
        PSC0_PTCMD  = 1u;
        for (volatile uint32_t g = 0u; g < 1000000u && (PSC0_PTSTAT & 1u); g++) {}
        for (volatile uint32_t g = 0u; g < 1000000u && ((PSC0_MDSTAT9 & 0x3Fu) != 3u); g++) {}
    }

    /* 2. Mux PINMUX3 nibbles 4 & 5 = 2 (UART0_RXD, UART0_TXD), preserving SPI0 on nibbles 0..3 */
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;
    PINMUX3 = (PINMUX3 & 0xFF00FFFFu) | 0x00220000u;

    /* 3. Clean UART0 reset & exact 31,250 bps configuration (228,000,000 / (16 * 456) = 31,250.0 Hz!) */
    UART0_PWREMU = 0x0000u; /* Hold TX/RX in reset during setup */
    UART0_IER    = 0x0000u; /* Polled at 1 kHz: zero ISR jitter */
    UART0_MDR    = 0x0000u; /* 16x oversampling mode */
    UART0_DLL    = 0x00C8u; /* 456 & 0xFF = 200 (0xC8) */
    UART0_DLH    = 0x0001u; /* 456 >> 8   = 1   (0x01) */
    UART0_LCR    = 0x0003u; /* 8 data bits, no parity, 1 stop bit (8N1) */
    UART0_MCR    = 0x0000u; /* No flow control / no loopback */
    UART0_FCR    = 0x0007u; /* Enable + clear RX & TX 16-byte FIFOs */
    UART0_FCR    = 0x0001u; /* Keep 16-byte FIFOs enabled */
    UART0_PWREMU = 0x6001u; /* UTRST | URRST | FREE -> UART0 TX & RX live! */

    /* Drain any stale boot garbage sitting in RBR */
    for (uint32_t i = 0u; i < 32u && (UART0_LSR & LSR_DR); i++) {
        (void)UART0_RBR;
    }
#endif
}

void midi_din_poll(void) {
#ifdef __TMS320C6X__
    /* Drain up to 32 bytes from hardware 16-byte RX FIFO (never blocks!) */
    uint32_t guard = 0u;
    while ((UART0_LSR & LSR_DR) && guard < 32u) {
        uint8_t b = (uint8_t)(UART0_RBR & 0xFFu);
        midi_din_feed_rx_byte(b);
        guard++;
    }
    din_flush_tx_hw();
#endif
}

int midi_din_pop(uint8_t out_msg[3]) {
    if (g_din_rx_rd == g_din_rx_wr) return 0;
    uint32_t idx = g_din_rx_rd & DIN_RX_Q_MASK;
    out_msg[0] = g_din_rx_q[idx][0];
    out_msg[1] = g_din_rx_q[idx][1];
    out_msg[2] = g_din_rx_q[idx][2];
    g_din_rx_rd++;
    return 1;
}

void midi_din_send_msg(uint8_t status, uint8_t d1, uint8_t d2, uint8_t len) {
    if (len < 1u || len > 3u) return;
    if ((DIN_TX_BUF_CAP - (g_din_tx_wr - g_din_tx_rd)) < (uint32_t)len) {
        din_flush_tx_hw();
        if ((DIN_TX_BUF_CAP - (g_din_tx_wr - g_din_tx_rd)) < (uint32_t)len) return;
    }
    g_din_tx_buf[g_din_tx_wr++ & DIN_TX_BUF_MASK] = status;
    if (len >= 2u) g_din_tx_buf[g_din_tx_wr++ & DIN_TX_BUF_MASK] = (uint8_t)(d1 & 0x7Fu);
    if (len >= 3u) g_din_tx_buf[g_din_tx_wr++ & DIN_TX_BUF_MASK] = (uint8_t)(d2 & 0x7Fu);
    g_din_tx_msgs++;
    din_flush_tx_hw();
}

void midi_din_send_note(uint8_t ch_0_15, uint8_t note, uint8_t vel, int is_on) {
    uint8_t status = (uint8_t)((is_on ? 0x90u : 0x80u) | (ch_0_15 & 0x0Fu));
    midi_din_send_msg(status, (uint8_t)(note & 0x7Fu), (uint8_t)(vel & 0x7Fu), 3u);
}

void midi_din_get_diag(uint32_t* rx_msgs, uint32_t* tx_msgs) {
    if (rx_msgs) *rx_msgs = g_din_rx_msgs;
    if (tx_msgs) *tx_msgs = g_din_tx_msgs;
}
