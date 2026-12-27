/*
 * Bare-Metal TI TMS320C6748 USB0 (0x01E00000, Mentor MUSBHDRC @ 0x01E00400)
 * Class-Compliant USB Audio 1.0 (48 kHz 16-bit Stereo In + Out) + USB-MIDI 1.0 Composite Device
 *
 * Verified against stock Sonicware ELZ_1 play V3.1.149 disassembly:
 *   - PSC1 module 1 (USB0), SYSCFG0 CFGCHIP2 = 0x00000972 (24 MHz AUXCLK, PHY PLL on, wait bit 17)
 *   - USB0_CTRLR (0x01E00004) reset = 1, UINT (bit 3) = 0 (wrapper INTMASKEDR/INTCLRR/EOIR mode)
 *   - USB0_INTMSKSETR (0x01E00030) = 0x01FF1E1F, INTC Event 19 -> CPU INT7
 *   - Full-Speed (POWER = 0x00 -> 0x40 SOFTCONN), Self-Powered 0 mA for instant iOS/Android phone attach!
 *   - FIFO plan (960 / 4096 B):
 *       EP0      :  64 B @ 0x0000 (control)
 *       EP1 OUT  : 256 B double-buffered (512 B @ 0x0040) — ISO Adaptive 48 kHz 16-bit Phone -> ELZ
 *       EP2 IN   : 256 B double-buffered (512 B @ 0x0240) — ISO Async    48 kHz 16-bit ELZ -> Phone
 *       EP3 OUT  :  64 B single (@ 0x0440) — Bulk USB-MIDI In
 *       EP3 IN   :  64 B single (@ 0x0480) — Bulk USB-MIDI Out
 */

#include "usb_audio.h"
#include <string.h>

#ifdef __TMS320C6X__
#include <c6x.h>
#endif

/* ==================== HARDWARE REGISTERS (TI TMS320C6748) ==================== */
#define REG32(a) (*(volatile uint32_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG8(a)  (*(volatile uint8_t  *)(a))

#define KICK0R          REG32(0x01C14038u)
#define KICK1R          REG32(0x01C1403Cu)
#define CFGCHIP2        REG32(0x01C14184u)

#define PSC1_PTCMD      REG32(0x01E27120u)
#define PSC1_PTSTAT     REG32(0x01E27128u)
#define PSC1_MDSTAT(m)  REG32(0x01E27800u + 4u * (m))
#define PSC1_MDCTL(m)   REG32(0x01E27A00u + 4u * (m))

#define INTC_EVTCLR0    REG32(0x01800040u)
#define INTC_INTMUX1    REG32(0x01800104u)

/* USB0 Wrapper Registers (0x01E00000) */
#define USB0_BASE       0x01E00000u
#define USB0_CTRLR      REG32(USB0_BASE + 0x0004u)
#define USB0_STATR      REG32(USB0_BASE + 0x0008u)
#define USB0_INTSRCR    REG32(USB0_BASE + 0x0020u)
#define USB0_INTCLRR    REG32(USB0_BASE + 0x0028u)
#define USB0_INTMSKSETR REG32(USB0_BASE + 0x0030u)
#define USB0_INTMSKCLRR REG32(USB0_BASE + 0x0034u)
#define USB0_INTMASKEDR REG32(USB0_BASE + 0x0038u)
#define USB0_EOIR       REG32(USB0_BASE + 0x003Cu)

/* Mentor Graphics MUSBHDRC Core Registers (0x01E00400) */
#define MUSB_BASE       0x01E00400u
#define MUSB_FADDR      REG8 (MUSB_BASE + 0x0000u)
#define MUSB_POWER      REG8 (MUSB_BASE + 0x0001u)
#define MUSB_INTRTX     REG16(MUSB_BASE + 0x0002u)
#define MUSB_INTRRX     REG16(MUSB_BASE + 0x0004u)
#define MUSB_INTRTXE    REG16(MUSB_BASE + 0x0006u)
#define MUSB_INTRRXE    REG16(MUSB_BASE + 0x0008u)
#define MUSB_INTRUSB    REG8 (MUSB_BASE + 0x000Au)
#define MUSB_INTRUSBE   REG8 (MUSB_BASE + 0x000Bu)
#define MUSB_INDEX      REG8 (MUSB_BASE + 0x000Eu)
#define MUSB_FIFO8(ep)  REG8 (MUSB_BASE + 0x0020u + 4u * (ep))
#define MUSB_FIFO16(ep) REG16(MUSB_BASE + 0x0020u + 4u * (ep))
#define MUSB_FIFO32(ep) REG32(MUSB_BASE + 0x0020u + 4u * (ep))
#define MUSB_TXFIFOSZ   REG8 (MUSB_BASE + 0x0062u)
#define MUSB_RXFIFOSZ   REG8 (MUSB_BASE + 0x0063u)
#define MUSB_TXFIFOADD  REG16(MUSB_BASE + 0x0064u)
#define MUSB_RXFIFOADD  REG16(MUSB_BASE + 0x0066u)

/* Non-indexed Per-Endpoint Registers (0x01E00500 + 0x10 * ep) — zero INDEX races! */
#define MUSB_EP_BASE(ep) (MUSB_BASE + 0x0100u + 0x10u * (ep))
#define MUSB_CSR0        REG16(MUSB_EP_BASE(0u) + 0x02u)
#define MUSB_COUNT0      REG8 (MUSB_EP_BASE(0u) + 0x08u)
#define MUSB_TXMAXP(ep)  REG16(MUSB_EP_BASE(ep) + 0x00u)
#define MUSB_TXCSR(ep)   REG16(MUSB_EP_BASE(ep) + 0x02u)
#define MUSB_RXMAXP(ep)  REG16(MUSB_EP_BASE(ep) + 0x04u)
#define MUSB_RXCSR(ep)   REG16(MUSB_EP_BASE(ep) + 0x06u)
#define MUSB_RXCOUNT(ep) REG16(MUSB_EP_BASE(ep) + 0x08u)

/* CSR0 Bits (Peripheral Mode) */
#define CSR0_RXPKTRDY          0x0001u
#define CSR0_TXPKTRDY          0x0002u
#define CSR0_SENTSTALL         0x0004u
#define CSR0_DATAEND           0x0008u
#define CSR0_SETUPEND          0x0010u
#define CSR0_SENDSTALL         0x0020u
#define CSR0_SERVICED_RXPKTRDY 0x0040u
#define CSR0_SERVICED_SETUPEND 0x0080u

/* TXCSR / RXCSR Bits (Peripheral Mode) */
#define TXCSR_TXPKTRDY         0x0001u
#define TXCSR_FIFONOTEMPTY     0x0002u
#define TXCSR_UNDERRUN         0x0004u
#define TXCSR_FLUSHFIFO        0x0008u
#define TXCSR_CLRDATATOG       0x0040u
#define TXCSR_ISO              0x4000u

#define RXCSR_RXPKTRDY         0x0001u
#define RXCSR_OVERRUN          0x0004u
#define RXCSR_FLUSHFIFO        0x0010u
#define RXCSR_CLRDATATOG       0x0080u
#define RXCSR_ISO              0x4000u

/* ==================== CLASS-COMPLIANT UAC1 + USB-MIDI DESCRIPTORS ==================== */
/* Exact verified lengths:
 *   Config(9) + IF0(9) + AC_CS(63) + IF1(52) + IF2(52) + IF3(74) = 259 bytes!
 *   Self-Powered (0xC0) & 0 mA -> enumerates cleanly on iPhone (USB-C), Android, macOS, Windows, Linux! */

static const uint8_t USB_DESC_DEVICE[18] = {
    18u, 0x01u,             /* bLength, DEVICE */
    0x10u, 0x01u,           /* bcdUSB = 1.10 (Full-Speed UAC1 + MIDI) */
    0x00u, 0x00u, 0x00u,    /* Class/Sub/Proto defined per interface */
    64u,                    /* bMaxPacketSize0 */
    0x09u, 0x12u,           /* idVendor  = 0x1209 (pid.codes open hardware) */
    0x21u, 0xE1u,           /* idProduct = 0xE121 (ELZ_1 play custom) */
    0x00u, 0x01u,           /* bcdDevice = 1.00 */
    1u, 2u, 3u,             /* iManufacturer, iProduct, iSerialNumber */
    1u                      /* bNumConfigurations */
};

#define USB_CFG_TOTAL_LEN 259u

static const uint8_t USB_DESC_CONFIG[USB_CFG_TOTAL_LEN] = {
    /* --- Configuration Descriptor (9 B) --- */
    9u, 0x02u,
    (uint8_t)(USB_CFG_TOTAL_LEN & 0xFFu), (uint8_t)(USB_CFG_TOTAL_LEN >> 8),
    4u,                     /* bNumInterfaces: IF0(AC), IF1(AS OUT), IF2(AS IN), IF3(MIDI) */
    1u,                     /* bConfigurationValue */
    0u,                     /* iConfiguration */
    0xC0u,                  /* bmAttributes: Self-Powered (CRITICAL for iPhone & Android!) */
    0x00u,                  /* bMaxPower: 0 mA */

    /* --- Interface 0: Audio Control (9 + 63 = 72 B) --- */
    9u, 0x04u, 0u, 0u, 0u, 0x01u, 0x01u, 0x00u, 0u,

    /* AC Header (11 B, 3 streaming interfaces: IF1, IF2, IF3; wTotalLength = 11+12+10+9+12+9 = 63) */
    11u, 0x24u, 0x01u, 0x00u, 0x01u, 63u, 0x00u, 3u, 1u, 2u, 3u,
    /* Input Terminal 1: USB Streaming -> Stereo L+R (12 B) */
    12u, 0x24u, 0x02u, 1u, 0x01u, 0x01u, 0u, 2u, 0x03u, 0x00u, 0u, 0u,
    /* Feature Unit 2: Mute + L/R Volume control for Phone/OS volume slider (10 B) */
    10u, 0x24u, 0x06u, 2u, 1u, 1u, 0x01u, 0x02u, 0x02u, 0u,
    /* Output Terminal 3: Headphones (0x0302) fed by FU 2 (9 B) */
    9u,  0x24u, 0x03u, 3u, 0x02u, 0x03u, 0u, 2u, 0u,
    /* Input Terminal 4: Line/Synth Capture (0x0201 Mic/Line) Stereo L+R (12 B) */
    12u, 0x24u, 0x02u, 4u, 0x01u, 0x02u, 0u, 2u, 0x03u, 0x00u, 0u, 0u,
    /* Output Terminal 5: USB Streaming fed by IT 4 (9 B) */
    9u,  0x24u, 0x03u, 5u, 0x01u, 0x01u, 0u, 4u, 0u,

    /* --- Interface 1: Audio Streaming OUT (Phone/PC -> ELZ_1 play, EP1 OUT 0x01) (52 B) --- */
    /* Alt 0: Idle (0 endpoints) */
    9u, 0x04u, 1u, 0u, 0u, 0x01u, 0x02u, 0x00u, 0u,
    /* Alt 1: Active 48 kHz 16-bit Stereo */
    9u, 0x04u, 1u, 1u, 1u, 0x01u, 0x02u, 0x00u, 0u,
    /* AS General (7 B): TerminalLink=1 (IT 1), Delay=1, Format=PCM (0x0001) */
    7u, 0x24u, 0x01u, 1u, 1u, 0x01u, 0x00u,
    /* AS Format Type I (11 B): 2ch, 2B/subframe, 16-bit, 1 freq = 48000 Hz */
    11u, 0x24u, 0x02u, 1u, 2u, 2u, 16u, 1u, 0x80u, 0xBBu, 0x00u,
    /* Standard AS ISO OUT EP 0x01 (9 B): Adaptive (0x09), MaxPkt=196 (49 stereo frames) */
    9u, 0x05u, 0x01u, 0x09u, 196u, 0x00u, 1u, 0u, 0u,
    /* CS AS ISO EP (7 B) */
    7u, 0x25u, 0x01u, 0x00u, 0u, 0x00u, 0x00u,

    /* --- Interface 2: Audio Streaming IN (ELZ_1 play -> Phone/PC, EP2 IN 0x82) (52 B) --- */
    /* Alt 0: Idle */
    9u, 0x04u, 2u, 0u, 0u, 0x01u, 0x02u, 0x00u, 0u,
    /* Alt 1: Active 48 kHz 16-bit Stereo */
    9u, 0x04u, 2u, 1u, 1u, 0x01u, 0x02u, 0x00u, 0u,
    /* AS General (7 B): TerminalLink=5 (OT 5), Delay=1, Format=PCM */
    7u, 0x24u, 0x01u, 5u, 1u, 0x01u, 0x00u,
    /* AS Format Type I (11 B): 2ch, 2B/subframe, 16-bit, 1 freq = 48000 Hz */
    11u, 0x24u, 0x02u, 1u, 2u, 2u, 16u, 1u, 0x80u, 0xBBu, 0x00u,
    /* Standard AS ISO IN EP 0x82 (9 B): Asynchronous (0x05), MaxPkt=196 */
    9u, 0x05u, 0x82u, 0x05u, 196u, 0x00u, 1u, 0u, 0u,
    /* CS AS ISO EP (7 B) */
    7u, 0x25u, 0x01u, 0x00u, 0u, 0x00u, 0x00u,

    /* --- Interface 3: USB-MIDI Streaming (EP3 OUT 0x03 & EP3 IN 0x83) (74 B) --- */
    9u, 0x04u, 3u, 0u, 2u, 0x01u, 0x03u, 0x00u, 0u,
    /* CS MS Header (7 B): bcdMSC=1.00, wTotalLength = 7+6+6+9+9+9+5+9+5 = 65 */
    7u, 0x24u, 0x01u, 0x00u, 0x01u, 65u, 0x00u,
    /* MIDI IN Jack 1 (Embedded, 6 B) */
    6u, 0x24u, 0x02u, 0x01u, 1u, 0u,
    /* MIDI IN Jack 2 (External, 6 B) */
    6u, 0x24u, 0x02u, 0x02u, 2u, 0u,
    /* MIDI OUT Jack 3 (Embedded, src=Jack 2, 9 B) */
    9u, 0x24u, 0x03u, 0x01u, 3u, 1u, 2u, 1u, 0u,
    /* MIDI OUT Jack 4 (External, src=Jack 1, 9 B) */
    9u, 0x24u, 0x03u, 0x02u, 4u, 1u, 1u, 1u, 0u,
    /* Standard Bulk OUT EP 0x03 (9 B, 64 B max) */
    9u, 0x05u, 0x03u, 0x02u, 64u, 0x00u, 0u, 0u, 0u,
    /* CS MS Bulk OUT EP (5 B): assoc Emb IN Jack 1 */
    5u, 0x25u, 0x01u, 1u, 1u,
    /* Standard Bulk IN EP 0x83 (9 B, 64 B max) */
    9u, 0x05u, 0x83u, 0x02u, 64u, 0x00u, 0u, 0u, 0u,
    /* CS MS Bulk IN EP (5 B): assoc Emb OUT Jack 3 */
    5u, 0x25u, 0x01u, 1u, 3u
};

static const uint8_t USB_STR_LANG[4] = { 4u, 0x03u, 0x09u, 0x04u };
static const uint8_t USB_STR_MFG[20] = {
    20u, 0x03u, 'S',0,'O',0,'N',0,'I',0,'C',0,'W',0,'A',0,'R',0,'E',0
};
static const uint8_t USB_STR_PROD[22] = {
    22u, 0x03u, 'E',0,'L',0,'Z',0,'_',0,'1',0,' ',0,'p',0,'l',0,'a',0,'y',0
};
static const uint8_t USB_STR_SER[18] = {
    18u, 0x03u, 'E',0,'L',0,'Z',0,'1',0,'0',0,'0',0,'0',0,'1',0
};

/* ==================== LOCK-FREE AUDIO & MIDI RING BUFFERS ==================== */
/* 1024 stereo frames = 21.3 ms buffer -> zero drift glitches between USB 1 ms SOF & McASP 1.33 ms! */
#define USB_RING_FRAMES 1024u
#define USB_RING_MASK   (USB_RING_FRAMES - 1u)

static int16_t  g_rx_ring_l[USB_RING_FRAMES];
static int16_t  g_rx_ring_r[USB_RING_FRAMES];
static volatile uint32_t g_rx_wr = 0u; /* Producer-only (INT7 USB0) */
static volatile uint32_t g_rx_rd = 0u; /* Consumer-only (INT5 Audio) */

static int16_t  g_tx_ring_l[USB_RING_FRAMES];
static int16_t  g_tx_ring_r[USB_RING_FRAMES];
static volatile uint32_t g_tx_wr = 0u; /* Producer-only (INT5 Audio) */
static volatile uint32_t g_tx_rd = 0u; /* Consumer-only (INT7 USB0) */

/* Lock-free SPSC USB-MIDI In & Out queues (64 packets each -> zero dropped chords or rapid notes!) */
#define MIDI_Q_CAP  64u
#define MIDI_Q_MASK (MIDI_Q_CAP - 1u)
static uint8_t  g_midi_in_q[MIDI_Q_CAP][3];
static volatile uint32_t g_midi_wr = 0u; /* Producer: INT7 USB0 */
static volatile uint32_t g_midi_rd = 0u; /* Consumer: main() */

static uint32_t g_midi_tx_q[MIDI_Q_CAP];
static volatile uint32_t g_midi_tx_wr = 0u; /* Producer: main() */
static volatile uint32_t g_midi_tx_rd = 0u; /* Consumer: INT7 USB0 */

/* ==================== EP0 CONTROL & DEVICE STATE ==================== */
static volatile uint8_t  g_usb_configured = 0u;
static volatile uint8_t  g_if1_alt        = 0u; /* 1 = Phone -> ELZ audio streaming */
static volatile uint8_t  g_if2_alt        = 0u; /* 1 = ELZ -> Phone audio streaming */
static volatile uint8_t  g_pending_addr   = 0u;
static volatile uint8_t  g_has_pend_addr  = 0u;

static const uint8_t*    g_ep0_tx_ptr     = 0;
static uint32_t          g_ep0_tx_rem     = 0u;
static uint8_t           g_ep0_tx_zlp     = 0u;
static uint8_t           g_ep0_rx_expect  = 0u; /* bytes expected in Control OUT data stage */
static uint8_t           g_ep0_rx_req     = 0u;
static uint8_t           g_ep0_rx_cs      = 0u;
static uint8_t           g_ep0_rx_ch      = 0u;
static uint8_t           g_ep0_resp_buf[8];

/* UAC1 Feature Unit 2 state (so iPhone/Android/macOS volume slider works smoothly!) */
static volatile uint8_t  g_uac_mute       = 0u;
static volatile int16_t  g_uac_vol_l      = 0;     /* 0 dB in 1/256 dB units */
static volatile int16_t  g_uac_vol_r      = 0;

/* Diagnostics */
static volatile uint32_t g_usb_rx_pkts     = 0u;
static volatile uint32_t g_usb_tx_pkts     = 0u;
static volatile uint32_t g_usb_resets      = 0u;
static volatile uint32_t g_usb_midi_rx_cnt = 0u;
static volatile uint32_t g_usb_midi_tx_cnt = 0u;

/* ==================== INTERNAL HELPERS (ZERO SPLOOP / ZERO DINT) ==================== */
#ifdef __TMS320C6X__
static void usb_delay_us(uint32_t us) {
    uint32_t t0 = TSCL;
    uint32_t wait = us * 456u;
    while ((uint32_t)(TSCL - t0) < wait) {}
}

static void ep0_load_tx_chunk(void) {
    uint32_t n = g_ep0_tx_rem;
    if (n > 64u) n = 64u;
    for (uint32_t i = 0u; i < n; i++) {
        MUSB_FIFO8(0u) = g_ep0_tx_ptr[i];
    }
    g_ep0_tx_ptr += n;
    g_ep0_tx_rem -= n;

    uint16_t csr = CSR0_TXPKTRDY;
    if (g_ep0_tx_rem == 0u) {
        if (n == 64u && g_ep0_tx_zlp) {
            /* More to go: send trailing ZLP on next EP0 TX interrupt */
        } else {
            csr |= CSR0_DATAEND;
            g_ep0_tx_ptr = 0;
            g_ep0_tx_zlp = 0u;
        }
    }
    MUSB_CSR0 = csr;
}

static void ep0_start_tx(const uint8_t* data, uint32_t len, uint32_t req_len) {
    uint32_t send_len = (len < req_len) ? len : req_len;
    g_ep0_tx_ptr = data;
    g_ep0_tx_rem = send_len;
    g_ep0_tx_zlp = (send_len < req_len && (send_len & 63u) == 0u) ? 1u : 0u;
    MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY;
    ep0_load_tx_chunk();
}

static void usb_configure_endpoints(void) {
    /* Configure dynamic FIFO allocations (exact stock layout, 960 / 4096 B) */
    /* EP1 OUT: ISO 256 B double-buffered (512 B @ 0x0040 -> addr = 8) */
    MUSB_INDEX     = 1u;
    MUSB_RXFIFOSZ  = 0x15u; /* DPB=1, SZ=5 -> 2^(5+3)=256 B x2 = 512 B */
    MUSB_RXFIFOADD = 8u;
    MUSB_RXMAXP(1u)= 196u;
    MUSB_RXCSR(1u) = RXCSR_ISO | RXCSR_FLUSHFIFO | RXCSR_CLRDATATOG;
    MUSB_RXCSR(1u) = RXCSR_ISO | RXCSR_FLUSHFIFO;

    /* EP2 IN: ISO 256 B double-buffered (512 B @ 0x0240 -> addr = 72) */
    MUSB_INDEX     = 2u;
    MUSB_TXFIFOSZ  = 0x15u; /* DPB=1, SZ=5 -> 256 B x2 = 512 B */
    MUSB_TXFIFOADD = 72u;
    MUSB_TXMAXP(2u)= 196u;
    MUSB_TXCSR(2u) = TXCSR_ISO | TXCSR_FLUSHFIFO | TXCSR_CLRDATATOG;
    MUSB_TXCSR(2u) = TXCSR_ISO | TXCSR_FLUSHFIFO;

    /* EP3 OUT & IN: Bulk 64 B single-buffered (@ 0x0440 -> 136, @ 0x0480 -> 144) */
    MUSB_INDEX     = 3u;
    MUSB_RXFIFOSZ  = 0x03u; /* 64 B */
    MUSB_RXFIFOADD = 136u;
    MUSB_TXFIFOSZ  = 0x03u; /* 64 B */
    MUSB_TXFIFOADD = 144u;
    MUSB_RXMAXP(3u)= 64u;
    MUSB_TXMAXP(3u)= 64u;
    MUSB_RXCSR(3u) = RXCSR_FLUSHFIFO | RXCSR_CLRDATATOG;
    MUSB_TXCSR(3u) = TXCSR_FLUSHFIFO | TXCSR_CLRDATATOG;

    MUSB_INDEX     = 0u;
    MUSB_INTRTXE   = 0x000Du; /* EP0, EP2, EP3 TX */
    MUSB_INTRRXE   = 0x000Au; /* EP1, EP3 RX */
    MUSB_INTRUSBE  = 0x2Fu;   /* SUSPEND, RESUME, RESET, SOF, DISCON (exact stock!) */
}

static void ep2_pump_iso_tx(void) {
    if (!g_if2_alt) return;
    if (MUSB_TXCSR(2u) & TXCSR_TXPKTRDY) return; /* already loaded for this 1 ms frame */

    /* Pull ~48 stereo frames (adaptive 47..49 frames to track host SOF vs 48 kHz codec crystal!) */
    uint32_t avail = g_tx_wr - g_tx_rd;
    uint32_t n = 48u;
    if (avail > 640u)      n = 49u;
    else if (avail < 320u) n = 47u;

    uint32_t rd = g_tx_rd;
    if (avail >= n) {
        for (uint32_t i = 0u; i < n; i++) {
            uint32_t idx = (rd + i) & USB_RING_MASK;
            uint32_t w = ((uint32_t)(uint16_t)g_tx_ring_l[idx]) |
                         (((uint32_t)(uint16_t)g_tx_ring_r[idx]) << 16);
            MUSB_FIFO32(2u) = w;
        }
        g_tx_rd = rd + n;
    } else {
        /* Prime silence cleanly if audio ISR hasn't filled ring yet */
        for (uint32_t i = 0u; i < 48u; i++) {
            MUSB_FIFO32(2u) = 0u;
        }
    }
    MUSB_TXCSR(2u) = TXCSR_ISO | TXCSR_TXPKTRDY;
    g_usb_tx_pkts++;
}

static void ep1_handle_iso_rx(void) {
    uint16_t csr = MUSB_RXCSR(1u);
    if (!(csr & RXCSR_RXPKTRDY)) return;

    uint32_t cnt = (uint32_t)(MUSB_RXCOUNT(1u) & 0x1FFFu);
    uint32_t frames = cnt >> 2; /* 4 bytes per stereo 16-bit frame (L16 + R16) */
    if (frames > 49u) frames = 49u;

    uint32_t wr = g_rx_wr;
    uint32_t rd = g_rx_rd;
    /* Strict SPSC: producer NEVER touches g_rx_rd; if ring is nearly full, drain FIFO & drop excess */
    uint32_t free_space = USB_RING_FRAMES - (wr - rd);
    uint32_t keep = (frames < free_space) ? frames : 0u;

    for (uint32_t i = 0u; i < frames; i++) {
        uint32_t w = MUSB_FIFO32(1u);
        if (i < keep) {
            uint32_t idx = (wr + i) & USB_RING_MASK;
            g_rx_ring_l[idx] = (int16_t)(w & 0xFFFFu);
            g_rx_ring_r[idx] = (int16_t)(w >> 16);
        }
    }
    /* Drain any odd trailing bytes */
    uint32_t rem = cnt - (frames << 2);
    while (rem--) (void)MUSB_FIFO8(1u);

    if (keep > 0u) g_rx_wr = wr + keep;
    g_usb_rx_pkts++;

    /* Clear RXPKTRDY & OVERRUN, preserving ISO bit */
    MUSB_RXCSR(1u) = RXCSR_ISO;
}

static void ep3_handle_midi_rx(void) {
    uint16_t csr = MUSB_RXCSR(3u);
    if (!(csr & RXCSR_RXPKTRDY)) return;

    uint32_t cnt = (uint32_t)(MUSB_RXCOUNT(3u) & 0x1FFFu);
    uint32_t pkts = cnt >> 2; /* 4-byte USB-MIDI Event Packets */
    for (uint32_t i = 0u; i < pkts; i++) {
        uint32_t w = MUSB_FIFO32(3u);
        uint8_t cin = (uint8_t)(w & 0x0Fu);
        /* Accept Note Off (8), Note On (9), Poly AT (A), CC (B), Prog Chg (C), Ch Pressure (D), Pitch Bend (E), 1-byte RT (F) */
        if (cin >= 0x08u && cin <= 0x0Fu) {
            uint32_t wr = g_midi_wr;
            if ((wr - g_midi_rd) < MIDI_Q_CAP) {
                uint32_t idx = wr & MIDI_Q_MASK;
                g_midi_in_q[idx][0] = (uint8_t)((w >> 8)  & 0xFFu);
                g_midi_in_q[idx][1] = (uint8_t)((w >> 16) & 0xFFu);
                g_midi_in_q[idx][2] = (uint8_t)((w >> 24) & 0xFFu);
                g_midi_wr = wr + 1u;
                g_usb_midi_rx_cnt++;
            }
        }
    }
    uint32_t rem = cnt - (pkts << 2);
    while (rem--) (void)MUSB_FIFO8(3u);

    MUSB_RXCSR(3u) = 0u; /* clear RXPKTRDY */
}

static void ep3_pump_midi_tx(void) {
    if (!g_usb_configured) return;
    if (MUSB_TXCSR(3u) & TXCSR_TXPKTRDY) return; /* previous Bulk IN still in flight */

    uint32_t rd    = g_midi_tx_rd;
    uint32_t wr    = g_midi_tx_wr;
    uint32_t avail = wr - rd;
    if (avail == 0u) return;

    /* Pack up to 16 USB-MIDI Event Packets (64 bytes = 1 Full-Speed Bulk packet!) */
    if (avail > 16u) avail = 16u;
    for (uint32_t i = 0u; i < avail; i++) {
        MUSB_FIFO32(3u) = g_midi_tx_q[(rd + i) & MIDI_Q_MASK];
    }
    g_midi_tx_rd = rd + avail;
    g_usb_midi_tx_cnt += avail;
    MUSB_TXCSR(3u) = TXCSR_TXPKTRDY;
}

static void ep0_handle_setup(void) {
    uint8_t s[8];
    for (int i = 0; i < 8; i++) s[i] = MUSB_FIFO8(0u);

    uint8_t  bmReq  = s[0];
    uint8_t  bReq   = s[1];
    uint16_t wVal   = (uint16_t)s[2] | ((uint16_t)s[3] << 8);
    uint16_t wIdx   = (uint16_t)s[4] | ((uint16_t)s[5] << 8);
    uint16_t wLen   = (uint16_t)s[6] | ((uint16_t)s[7] << 8);

    uint8_t req_type = (uint8_t)(bmReq & 0x60u);

    if (req_type == 0x00u) {
        /* Standard USB Device / Interface / Endpoint Requests */
        switch (bReq) {
            case 0x06u: { /* GET_DESCRIPTOR */
                uint8_t dtype = (uint8_t)(wVal >> 8);
                uint8_t didx  = (uint8_t)(wVal & 0xFFu);
                if (dtype == 0x01u) {
                    ep0_start_tx(USB_DESC_DEVICE, sizeof(USB_DESC_DEVICE), wLen);
                    return;
                } else if (dtype == 0x02u) {
                    ep0_start_tx(USB_DESC_CONFIG, sizeof(USB_DESC_CONFIG), wLen);
                    return;
                } else if (dtype == 0x03u) {
                    if (didx == 0u)      { ep0_start_tx(USB_STR_LANG, sizeof(USB_STR_LANG), wLen); return; }
                    else if (didx == 1u) { ep0_start_tx(USB_STR_MFG,  sizeof(USB_STR_MFG),  wLen); return; }
                    else if (didx == 2u) { ep0_start_tx(USB_STR_PROD, sizeof(USB_STR_PROD), wLen); return; }
                    else if (didx == 3u) { ep0_start_tx(USB_STR_SER,  sizeof(USB_STR_SER),  wLen); return; }
                }
                break;
            }
            case 0x05u: /* SET_ADDRESS (apply AFTER status stage ZLP completes!) */
                g_pending_addr  = (uint8_t)(wVal & 0x7Fu);
                g_has_pend_addr = 1u;
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
                return;

            case 0x09u: /* SET_CONFIGURATION */
                g_usb_configured = (uint8_t)(wVal & 0xFFu);
                g_if1_alt = 0u;
                g_if2_alt = 0u;
                usb_configure_endpoints();
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
                return;

            case 0x08u: /* GET_CONFIGURATION */
                g_ep0_resp_buf[0] = g_usb_configured;
                ep0_start_tx(g_ep0_resp_buf, 1u, wLen);
                return;

            case 0x0Bu: { /* SET_INTERFACE (Host starts/stops Phone Audio Streaming!) */
                uint8_t iface = (uint8_t)(wIdx & 0xFFu);
                uint8_t alt   = (uint8_t)(wVal & 0xFFu);
                if (iface == 1u) {
                    g_if1_alt = alt;
                    MUSB_RXCSR(1u) = RXCSR_ISO | RXCSR_FLUSHFIFO | RXCSR_CLRDATATOG;
                    MUSB_RXCSR(1u) = RXCSR_ISO;
                } else if (iface == 2u) {
                    g_if2_alt = alt;
                    g_tx_rd = g_tx_wr; /* consumer-owned pointer sync */
                    MUSB_TXCSR(2u) = TXCSR_ISO | TXCSR_FLUSHFIFO | TXCSR_CLRDATATOG;
                    MUSB_TXCSR(2u) = TXCSR_ISO;
                    if (alt == 1u) ep2_pump_iso_tx();
                } else if (iface == 3u) {
                    /* Reset EP3 Bulk data toggles per USB 2.0 §9.1.1.5 when host re-selects MIDI IF */
                    MUSB_RXCSR(3u) = RXCSR_CLRDATATOG;
                    MUSB_TXCSR(3u) = TXCSR_CLRDATATOG;
                    ep3_pump_midi_tx();
                }
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
                return;
            }
            case 0x0Au: { /* GET_INTERFACE */
                uint8_t iface = (uint8_t)(wIdx & 0xFFu);
                g_ep0_resp_buf[0] = (iface == 1u) ? g_if1_alt : ((iface == 2u) ? g_if2_alt : 0u);
                ep0_start_tx(g_ep0_resp_buf, 1u, wLen);
                return;
            }
            case 0x00u: /* GET_STATUS */
                g_ep0_resp_buf[0] = ((bmReq & 0x1Fu) == 0u) ? 0x01u : 0x00u; /* Self-Powered */
                g_ep0_resp_buf[1] = 0x00u;
                ep0_start_tx(g_ep0_resp_buf, 2u, wLen);
                return;

            case 0x01u: /* CLEAR_FEATURE (handle ENDPOINT_HALT toggle reset cleanly for macOS/Win MIDI!) */
                if ((bmReq & 0x1Fu) == 0x02u && wVal == 0u) {
                    uint8_t ep_num = (uint8_t)(wIdx & 0x0Fu);
                    uint8_t is_in  = (uint8_t)(wIdx & 0x80u);
                    if (ep_num == 3u) {
                        if (is_in) {
                            MUSB_TXCSR(3u) = TXCSR_CLRDATATOG;
                            ep3_pump_midi_tx();
                        } else {
                            MUSB_RXCSR(3u) = RXCSR_CLRDATATOG;
                        }
                    } else if (ep_num == 1u && !is_in) {
                        MUSB_RXCSR(1u) = RXCSR_ISO | RXCSR_CLRDATATOG;
                    } else if (ep_num == 2u && is_in) {
                        MUSB_TXCSR(2u) = TXCSR_ISO | TXCSR_CLRDATATOG;
                    }
                }
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
                return;

            case 0x03u: /* SET_FEATURE */
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
                return;

            default:
                break;
        }
    } else if (req_type == 0x20u) {
        /* UAC1 Audio Class Requests (Feature Unit 2 Mute/Volume + Sampling Freq) */
        uint8_t cs = (uint8_t)(wVal >> 8);
        uint8_t ch = (uint8_t)(wVal & 0xFFu);
        if ((bmReq & 0x80u) == 0u) {
            /* SET_CUR / SET_MIN / SET_MAX / SET_RES (Host -> Device OUT data stage) */
            if (wLen > 0u && wLen <= 8u) {
                g_ep0_rx_expect = (uint8_t)wLen;
                g_ep0_rx_req    = bReq;
                g_ep0_rx_cs     = cs;
                g_ep0_rx_ch     = ch;
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY; /* wait for OUT data packet */
            } else {
                MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
            }
            return;
        } else {
            /* GET_CUR (0x81), GET_MIN (0x82), GET_MAX (0x83), GET_RES (0x84) */
            if (cs == 0x01u) { /* MUTE_CONTROL (1 byte) */
                g_ep0_resp_buf[0] = g_uac_mute;
                ep0_start_tx(g_ep0_resp_buf, 1u, wLen);
                return;
            } else if (cs == 0x02u) { /* VOLUME_CONTROL (2 bytes, 1/256 dB) */
                int16_t v = 0;
                if (bReq == 0x81u)      v = (ch == 2u) ? g_uac_vol_r : g_uac_vol_l;
                else if (bReq == 0x82u) v = (int16_t)0xD000; /* -48 dB min */
                else if (bReq == 0x83u) v = (int16_t)0x0000; /*   0 dB max */
                else                    v = (int16_t)0x0100; /*   1 dB res */
                g_ep0_resp_buf[0] = (uint8_t)(v & 0xFFu);
                g_ep0_resp_buf[1] = (uint8_t)((v >> 8) & 0xFFu);
                ep0_start_tx(g_ep0_resp_buf, 2u, wLen);
                return;
            } else if (wLen == 3u) { /* SAMPLING_FREQ_CONTROL = 48000 Hz */
                g_ep0_resp_buf[0] = 0x80u;
                g_ep0_resp_buf[1] = 0xBBu;
                g_ep0_resp_buf[2] = 0x00u;
                ep0_start_tx(g_ep0_resp_buf, 3u, wLen);
                return;
            } else {
                uint32_t zl = (wLen <= 8u) ? (uint32_t)wLen : 1u;
                for (uint32_t i = 0u; i < zl; i++) g_ep0_resp_buf[i] = 0u;
                ep0_start_tx(g_ep0_resp_buf, zl, wLen);
                return;
            }
        }
    }

    /* Unsupported request: STALL cleanly */
    MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_SENDSTALL;
}

static void ep0_service(void) {
    uint16_t csr = MUSB_CSR0;

    if (csr & CSR0_SENTSTALL) {
        MUSB_CSR0 = 0u;
        g_ep0_tx_ptr = 0;
        g_ep0_tx_rem = 0u;
        g_ep0_rx_expect = 0u;
    }
    if (csr & CSR0_SETUPEND) {
        MUSB_CSR0 = CSR0_SERVICED_SETUPEND;
        g_ep0_tx_ptr = 0;
        g_ep0_tx_rem = 0u;
        g_ep0_rx_expect = 0u;
    }

    /* Apply deferred SET_ADDRESS right after status ZLP finishes */
    if (g_has_pend_addr) {
        MUSB_FADDR = g_pending_addr;
        g_has_pend_addr = 0u;
    }

    /* Continue multi-packet IN transfer (e.g., 259-byte Config Descriptor) */
    if (g_ep0_tx_ptr && !(csr & CSR0_TXPKTRDY)) {
        if (g_ep0_tx_rem > 0u || g_ep0_tx_zlp) {
            ep0_load_tx_chunk();
            return;
        }
    }

    /* Handle incoming EP0 packet (either Control OUT data stage or fresh 8-byte SETUP) */
    if (csr & CSR0_RXPKTRDY) {
        uint8_t cnt = MUSB_COUNT0;
        if (g_ep0_rx_expect > 0u) {
            uint8_t buf[8];
            uint8_t n = (cnt <= 8u) ? cnt : 8u;
            for (uint8_t i = 0u; i < n; i++) buf[i] = MUSB_FIFO8(0u);
            for (uint8_t i = n; i < cnt; i++) (void)MUSB_FIFO8(0u);
            if (g_ep0_rx_req == 0x01u) { /* SET_CUR */
                if (g_ep0_rx_cs == 0x01u && n >= 1u) {
                    g_uac_mute = (buf[0] != 0u) ? 1u : 0u;
                } else if (g_ep0_rx_cs == 0x02u && n >= 2u) {
                    int16_t v = (int16_t)((uint16_t)buf[0] | ((uint16_t)buf[1] << 8));
                    if (g_ep0_rx_ch == 0u) { g_uac_vol_l = v; g_uac_vol_r = v; }
                    else if (g_ep0_rx_ch == 1u) g_uac_vol_l = v;
                    else if (g_ep0_rx_ch == 2u) g_uac_vol_r = v;
                }
            }
            g_ep0_rx_expect = 0u;
            MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY | CSR0_DATAEND;
        } else if (cnt == 8u) {
            ep0_handle_setup();
        } else {
            while (cnt--) (void)MUSB_FIFO8(0u);
            MUSB_CSR0 = CSR0_SERVICED_RXPKTRDY;
        }
    }
}

/* ==================== C674x INT7 USB0 ISR (INTC Event 19) ==================== */
interrupt void usb0_isr(void) {
    uint32_t wstat = USB0_INTMASKEDR;
    USB0_INTCLRR   = wstat;
    INTC_EVTCLR0   = (1u << 19);

    /* Clear-on-read Mentor core status merged with wrapper status (matches stock StarterWare!) */
    uint16_t mtx  = MUSB_INTRTX;
    uint16_t mrx  = MUSB_INTRRX;
    uint8_t  musb = MUSB_INTRUSB;

    uint32_t usb_ev  = ((wstat >> 16) & 0xFFu) | (uint32_t)musb;
    uint32_t tx_ev   = (wstat & 0x1Fu)         | (uint32_t)(mtx & 0x1Fu);
    uint32_t rx_ev   = ((wstat >> 8) & 0x1Eu)  | (uint32_t)(mrx & 0x1Eu);

    /* USB Disconnect / Suspend -> immediately release streaming flags cleanly */
    if (usb_ev & 0x21u) {
        g_if1_alt = 0u;
        g_if2_alt = 0u;
        if (usb_ev & 0x20u) g_usb_configured = 0u;
    }

    /* USB Bus Reset */
    if (usb_ev & 0x04u) {
        g_usb_resets++;
        g_usb_configured = 0u;
        g_if1_alt        = 0u;
        g_if2_alt        = 0u;
        g_has_pend_addr  = 0u;
        g_pending_addr   = 0u;
        g_ep0_tx_ptr     = 0;
        g_ep0_tx_rem     = 0u;
        g_ep0_rx_expect  = 0u;
        g_tx_rd          = g_tx_wr;
        g_midi_tx_rd     = g_midi_tx_wr;
        MUSB_FADDR = 0u;
        usb_configure_endpoints();
    }

    /* EP0 Control Enumeration & UAC1 Class Requests */
    if (tx_ev & 0x01u) {
        ep0_service();
    }

    /* EP1 OUT Isochronous Audio (Phone/PC -> ELZ_1 play) */
    if (rx_ev & 0x02u) {
        ep1_handle_iso_rx();
    }

    /* EP2 IN Isochronous Audio (ELZ_1 play -> Phone/PC) */
    if ((tx_ev & 0x04u) || ((usb_ev & 0x08u) && g_if2_alt)) {
        ep2_pump_iso_tx();
    }

    /* EP3 OUT Bulk USB-MIDI In */
    if (rx_ev & 0x08u) {
        ep3_handle_midi_rx();
    }

    /* EP3 IN Bulk USB-MIDI Out (pump immediately on TX complete OR every 1 ms SOF!) */
    if ((tx_ev & 0x08u) || ((usb_ev & 0x08u) && (g_midi_tx_wr != g_midi_tx_rd))) {
        ep3_pump_midi_tx();
    }

    /* Signal End-of-Interrupt to TI C6748 USB0 wrapper so next edge fires! */
    USB0_EOIR = 0u;
}

void usb_audio_init(void) {
    /* 1. Reset internal ring & descriptor state */
    g_usb_configured = 0u;
    g_if1_alt = 0u;
    g_if2_alt = 0u;
    g_rx_wr = g_rx_rd = 0u;
    g_tx_wr = g_tx_rd = 0u;
    g_midi_wr = g_midi_rd = 0u;
    g_midi_tx_wr = g_midi_tx_rd = 0u;
    g_usb_midi_rx_cnt = 0u;
    g_usb_midi_tx_cnt = 0u;
    g_uac_mute = 0u;
    g_uac_vol_l = 0;
    g_uac_vol_r = 0;

    /* 2. Power on PSC1 module 1 (USB0) */
    if ((PSC1_MDSTAT(1u) & 0x3Fu) != 3u) {
        PSC1_MDCTL(1u) = (PSC1_MDCTL(1u) & ~0x1Fu) | 3u;
        PSC1_PTCMD = 1u;
        for (volatile uint32_t g = 0u; g < 1000000u && (PSC1_PTSTAT & 1u); g++) {}
        for (volatile uint32_t g = 0u; g < 1000000u && ((PSC1_MDSTAT(1u) & 0x3Fu) != 3u); g++) {}
    }

    /* 3. Exact stock ELZ_1 play USB0 PHY bring-up (0xC28A81A4 & 0xC28B0A00) */
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;
    CFGCHIP2 = 0x00000972u; /* 24 MHz AUXCLK, internal mux, D+/D- normal, PLL on, OTG/PHY up */
    usb_delay_us(50u);
    CFGCHIP2 = (CFGCHIP2 & 0xFFFF79FFu) | (1u << 6); /* ensure reset/pwdn cleared, PLLON set */
    for (volatile uint32_t g = 0u; g < 500000u && !(CFGCHIP2 & (1u << 17)); g++) {} /* wait USB0PHYCLKGD */

    /* 4. Soft-reset USB0 controller & keep UINT = 0 (wrapper interrupt mode) */
    USB0_CTRLR = 1u;
    for (volatile uint32_t g = 0u; g < 200000u && (USB0_CTRLR & 1u); g++) {}
    USB0_CTRLR &= ~(1u << 3); /* UINT = 0 */

    /* 5. Configure Full-Speed (clear HSENAB) & attach endpoints before SOFTCONN */
    MUSB_POWER = 0x00u; /* Full-Speed 12 Mbps (matches UAC1 bcdUSB 1.10) */
    usb_configure_endpoints();

    /* 6. Clear stale wrapper interrupts & enable wrapper mask (exact stock 0x01FF1E1F) */
    USB0_INTCLRR    = USB0_INTSRCR;
    USB0_INTMSKSETR = 0x01FF1E1Fu;
    USB0_EOIR       = 0u;

    /* 7. Route INTC Event 19 (USB0_INT) -> CPU INT7 */
    INTC_INTMUX1 = (INTC_INTMUX1 & 0x00FFFFFFu) | (19u << 24);
    INTC_EVTCLR0 = (1u << 19);
    ICR = (1u << 7);
    IER |= (1u << 7);

    /* 8. Assert SOFTCONN (D+ pull-up) -> Phone/Computer enumerates immediately! */
    MUSB_POWER = 0x40u;
}

void usb_audio_detach(void) {
    IER &= ~(1u << 7);
    MUSB_POWER = 0x00u;
    USB0_INTMSKCLRR = 0xFFFFFFFFu;
    USB0_EOIR = 0u;
}
#else
/* Host / Desktop Simulator stubs (descriptor length & ring tests still run on host!) */
void usb_audio_init(void) {}
void usb_audio_detach(void) {}
#endif

/* ==================== PORTABLE LOCK-FREE AUDIO RING & MIDI API ==================== */

static float uac_vol_to_lin(int16_t vol_q8) {
    /* Fast branchless-ish 0 dB .. -48 dB approximation (zero powf in ISR!) */
    if (vol_q8 >= 0) return 1.0f;
    int db = (int)(-vol_q8) >> 8; /* 0..48 dB attenuation */
    if (db >= 48) return 0.0f;
    /* Each 6 dB halves amplitude; smooth linear interp within 6 dB octaves */
    int oct = db / 6;
    int rem = db - oct * 6;
    float base = 1.0f / (float)(1u << oct);
    return base * (1.0f - (float)rem * 0.0833f);
}

int usb_audio_rx_pop(float* out_l, float* out_r, uint32_t nframes) {
    /* Strict SPSC consumer (INT5 Audio ISR only!): detects live USB RX packets safely */
    static uint32_t s_last_pkts = 0u;
    static uint32_t s_hold_cnt  = 0u;

    uint32_t pkts = g_usb_rx_pkts;
    if (pkts != s_last_pkts) {
        s_last_pkts = pkts;
        s_hold_cnt  = 45u; /* ~60 ms grace window */
    }
    if (s_hold_cnt == 0u || !g_if1_alt) {
        g_rx_rd = g_rx_wr; /* keep read cursor flushed when idle */
        return 0;
    }
    s_hold_cnt--;

    uint32_t wr    = g_rx_wr;
    uint32_t rd    = g_rx_rd;
    uint32_t avail = wr - rd;
    if (avail < nframes) {
        /* Brief startup pre-buffer cushion (~5 ms) */
        for (uint32_t i = 0u; i < nframes; i++) { out_l[i] = 0.0f; out_r[i] = 0.0f; }
        return 1;
    }

    /* Smoothly keep buffer centered near ~384 frames (8 ms latency) if host clock runs faster */
    if (avail > 768u) {
        rd = wr - 384u;
    }

    const float gl = g_uac_mute ? 0.0f : (uac_vol_to_lin(g_uac_vol_l) * (1.0f / 32768.0f));
    const float gr = g_uac_mute ? 0.0f : (uac_vol_to_lin(g_uac_vol_r) * (1.0f / 32768.0f));
    for (uint32_t i = 0u; i < nframes; i++) {
        uint32_t idx = (rd + i) & USB_RING_MASK;
        out_l[i] = (float)g_rx_ring_l[idx] * gl;
        out_r[i] = (float)g_rx_ring_r[idx] * gr;
    }
    g_rx_rd = rd + nframes;
    return 1;
}

void usb_audio_tx_push(const float* in_l, const float* in_r, uint32_t nframes) {
    if (!g_if2_alt) return;
    uint32_t wr = g_tx_wr;
    uint32_t rd = g_tx_rd;
    /* Strict SPSC: producer NEVER modifies g_tx_rd */
    if ((wr - rd) > (USB_RING_FRAMES - nframes - 16u)) {
        return;
    }
    for (uint32_t i = 0u; i < nframes; i++) {
        float fl = in_l[i];
        float fr = in_r[i];
        if (fl >  0.99f) fl =  0.99f;
        if (fl < -0.99f) fl = -0.99f;
        if (fr >  0.99f) fr =  0.99f;
        if (fr < -0.99f) fr = -0.99f;
        uint32_t idx = (wr + i) & USB_RING_MASK;
        g_tx_ring_l[idx] = (int16_t)(fl * 32760.0f);
        g_tx_ring_r[idx] = (int16_t)(fr * 32760.0f);
    }
    g_tx_wr = wr + nframes;
}

int usb_midi_pop(uint8_t out_msg[3]) {
    uint32_t rd = g_midi_rd;
    if (rd == g_midi_wr) return 0;
    uint32_t idx = rd & MIDI_Q_MASK;
    out_msg[0] = g_midi_in_q[idx][0];
    out_msg[1] = g_midi_in_q[idx][1];
    out_msg[2] = g_midi_in_q[idx][2];
    g_midi_rd = rd + 1u;
    return 1;
}

void usb_midi_send_msg(uint8_t status, uint8_t d1, uint8_t d2) {
    if (!g_usb_configured) return;
    uint8_t cin = (uint8_t)((status >> 4) & 0x0Fu);
    if (cin < 0x08u || cin > 0x0Eu) {
        if (status >= 0xF8u) cin = 0x0Fu;
        else return;
    }
    uint32_t wr = g_midi_tx_wr;
    if ((wr - g_midi_tx_rd) >= MIDI_Q_CAP) return;
    uint32_t pkt = ((uint32_t)cin) |
                   ((uint32_t)status << 8) |
                   ((uint32_t)(d1 & 0x7Fu) << 16) |
                   ((uint32_t)(d2 & 0x7Fu) << 24);
    g_midi_tx_q[wr & MIDI_Q_MASK] = pkt;
    g_midi_tx_wr = wr + 1u;
}

void usb_midi_send_note(uint8_t ch_0_15, uint8_t note, uint8_t vel, int is_on) {
    uint8_t status = (uint8_t)((is_on ? 0x90u : 0x80u) | (ch_0_15 & 0x0Fu));
    usb_midi_send_msg(status, (uint8_t)(note & 0x7Fu), (uint8_t)(vel & 0x7Fu));
}

int usb_audio_is_configured(void)   { return (g_usb_configured != 0u) ? 1 : 0; }
int usb_audio_is_rx_streaming(void) { return (g_if1_alt != 0u) ? 1 : 0; }
int usb_audio_is_tx_streaming(void) { return (g_if2_alt != 0u) ? 1 : 0; }

void usb_audio_get_diag(uint32_t* rx_pkts, uint32_t* tx_pkts, uint32_t* resets) {
    if (rx_pkts) *rx_pkts = g_usb_rx_pkts;
    if (tx_pkts) *tx_pkts = g_usb_tx_pkts;
    if (resets)  *resets  = g_usb_resets;
}

void usb_midi_get_diag(uint32_t* rx_msgs, uint32_t* tx_msgs) {
    if (rx_msgs) *rx_msgs = g_usb_midi_rx_cnt;
    if (tx_msgs) *tx_msgs = g_usb_midi_tx_cnt;
}
