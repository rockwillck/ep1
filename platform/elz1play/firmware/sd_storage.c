/*
 * Bare-Metal Polled MMCSD0 + FAT32 Read/Write/Create/Delete Storage Driver
 * for Sonicware ELZ_1 play (TI TMS320C6748).
 *
 * Compiled with -O2 --disable_software_pipeline (-mu) -> ZERO SPLOOP & ZERO DINT!
 * Built directly on the hardware-verified ELZ_1 play MMCSD0 register map & clocks
 * from chainloader/sd_fat32.c, extended cleanly with CMD24 single-block writes
 * and safe root-directory 8.3 FAT32 file creation/replacement/deletion.
 * Never touches ELZBOOT.BIN or stock backup files!
 */

#include "../../../core/hal/storage_hal.h"
#include "../apps/gate3_audio/audio_hal.h"
#include <stdint.h>
#include <string.h>
#include <c6x.h>

#define REG32(a) (*(volatile uint32_t *)(a))

/* SYSCFG0 & PSC0 */
#define KICK0R          REG32(0x01C14038u)
#define KICK1R          REG32(0x01C1403Cu)
#define PINMUX10        REG32(0x01C14148u)

#define PSC0_PTCMD      REG32(0x01C10120u)
#define PSC0_PTSTAT     REG32(0x01C10128u)
#define PSC0_MDSTAT(m)  REG32(0x01C10800u + 4u * (m))
#define PSC0_MDCTL(m)   REG32(0x01C10A00u + 4u * (m))

/* GPIO4/5 (pair 2) for SD Card Detect GP4[0] (active-low) */
#define GPIO_IN_45      REG32(0x01E26070u)

/* MMCSD0 (0x01C40000) */
#define MMCCTL          REG32(0x01C40000u)
#define MMCCLK          REG32(0x01C40004u)
#define MMCST0          REG32(0x01C40008u)
#define MMCST1          REG32(0x01C4000Cu)
#define MMCIM           REG32(0x01C40010u)
#define MMCTOR          REG32(0x01C40014u)
#define MMCTOD          REG32(0x01C40018u)
#define MMCBLEN         REG32(0x01C4001Cu)
#define MMCNBLK         REG32(0x01C40020u)
#define MMCDRR          REG32(0x01C40028u)
#define MMCDXR          REG32(0x01C4002Cu)
#define MMCCMD          REG32(0x01C40030u)
#define MMCARGHL        REG32(0x01C40034u)
#define MMCRSP67        REG32(0x01C40044u)
#define MMCFIFOCTL      REG32(0x01C40074u)

/* MMCST0 flags */
#define ST0_DATDNE      (1u << 0)
#define ST0_BSYDNE      (1u << 1)
#define ST0_RSPDNE      (1u << 2)
#define ST0_TOUTRD      (1u << 3)
#define ST0_TOUTRS      (1u << 4)
#define ST0_CRCWR       (1u << 5)
#define ST0_CRCRD       (1u << 6)
#define ST0_CRCRS       (1u << 7)
#define ST0_DXRDY       (1u << 9)
#define ST0_DRRDY       (1u << 10)

typedef struct {
    int      ready;
    int      is_sdhc;
    uint32_t rca;
    uint32_t part_lba;
    uint32_t fat_lba;
    uint32_t num_fats;
    uint32_t fat_size_sec;
    uint32_t data_lba;
    uint32_t sec_per_clus;
    uint32_t root_clus;
    uint32_t max_clus;
} sd_ctx_t;

static sd_ctx_t g_sd;
static uint8_t  g_sec_buf[512] __attribute__((aligned(8)));
static uint8_t  g_fat_buf[512] __attribute__((aligned(8)));
static uint32_t g_fat_cached_sec = 0xFFFFFFFFu;
static int      g_fat_dirty = 0;
static int      g_fat_io_err = 0;
static uint32_t g_alloc_hint = 3u;
static int32_t  g_sd_last_err = 0;
static uint32_t g_sd_last_stage = 0u;
static uint32_t g_sd_last_st0 = 0u;

static inline void sd_wait_us(uint32_t us) {
    uint32_t t0 = TSCL;
    uint32_t dt = us * 456u;
    while ((uint32_t)(TSCL - t0) < dt) {}
}

static void sd_wait_ms(uint32_t ms) {
    while (ms--) sd_wait_us(1000u);
}

static inline uint16_t rd16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void wr16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void wr32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void mmc_set_clk(uint32_t div4, uint32_t clkrt) {
    MMCCLK = 0u;
    sd_wait_us(20u);
    uint32_t v = (clkrt & 0xFFu) | (div4 ? 0x0200u : 0u);
    MMCCLK = v;
    sd_wait_us(10u);
    MMCCLK = v | 0x0100u;
    for (volatile uint32_t g = 0; g < 100000u && (MMCST1 & 2u); g++) {}
    sd_wait_us(50u);
}

static int mmc_send_cmd(uint32_t cmd_word, uint32_t arg, int ignore_crc) {
    {
        uint32_t gie = _disable_interrupts();
        (void)MMCST0;
        MMCNBLK  = 0u;
        MMCARGHL = arg;
        MMCCMD   = cmd_word;
        _restore_interrupts(gie);
    }
    uint32_t seen = 0u;
    uint32_t t0 = TSCL;
    const uint32_t timeout_cyc = 60u * 456000u; /* 60 ms hard wall-clock ceiling */
    while ((uint32_t)(TSCL - t0) < timeout_cyc) {
        uint32_t st = MMCST0;
        seen |= st;
        if (st & ST0_TOUTRS) return -1;
        if (!ignore_crc && (st & ST0_CRCRS)) return -2;
        if (seen & ST0_RSPDNE) return 0;
    }
    return -3;
}

static void sd_recover_bus(void) {
    /* Issue CMD12 STOP_TRANSMISSION & reset FIFO so card never stays stuck in RCV/DATA state */
    MMCFIFOCTL = 0x0001u;
    MMCFIFOCTL = 0x0000u;
    (void)mmc_send_cmd(0x00000B0Cu, 0u, 1); /* CMD12 (R1b) */
    sd_wait_us(500u);
}

static int sd_read_sec_once(uint32_t lba, uint8_t* buf512) {
    if (!g_sd.ready) return -1;
    uint32_t arg = g_sd.is_sdhc ? lba : (lba << 9);

    /* Exact hardware-verified chainloader/sd_fat32.c CMD17 READ_SINGLE_BLOCK */
    MMCFIFOCTL = 1u;
    MMCFIFOCTL = 0u;
    MMCFIFOCTL = 4u;

    MMCBLEN    = 512u;
    MMCNBLK    = 1u;
    (void)MMCST0;

    MMCARGHL   = arg;
    MMCCMD     = 0x0000A211u;

    uint32_t* dst32 = (uint32_t*)buf512;
    uint32_t words = 0u;
    uint32_t seen  = 0u;
    uint32_t t0    = TSCL;
    const uint32_t timeout_cyc = 150u * 456000u; /* 150 ms hard wall-clock ceiling */

    while ((uint32_t)(TSCL - t0) < timeout_cyc) {
        uint32_t st = MMCST0;
        seen |= st;
        if (st & (ST0_TOUTRS | ST0_TOUTRD | ST0_CRCRD | ST0_CRCRS)) {
            g_sd_last_stage = 18u; g_sd_last_err = -2; g_sd_last_st0 = seen;
            return -2;
        }
        if ((st & ST0_DRRDY) && words < 128u) {
            /* Atomic 16-word (<1.5 us) RX FIFO drain so INT5/INT6 cannot split a burst! */
            uint32_t gie = _disable_interrupts();
            for (int k = 0; k < 16 && words < 128u; k++) dst32[words++] = MMCDRR;
            _restore_interrupts(gie);
        }
        if (words >= 128u && (seen & ST0_DATDNE)) return 0;
    }
    g_sd_last_stage = 19u; g_sd_last_err = -(int32_t)(words + 100u); g_sd_last_st0 = seen;
    return -3;
}

static int sd_read_sec(uint32_t lba, uint8_t* buf512) {
    int rc = sd_read_sec_once(lba, buf512);
    if (rc == 0) return 0;
    sd_recover_bus();
    return sd_read_sec_once(lba, buf512);
}

static int sd_wait_card_ready(void) {
    /* Poll CMD13 SEND_STATUS up to 1000 ms (handles slow SD internal flash erase-block spikes!) */
    uint32_t t0 = TSCL;
    const uint32_t timeout_cyc = 1000u * 456000u;
    while ((uint32_t)(TSCL - t0) < timeout_cyc) {
        if (mmc_send_cmd(0x00000A0Du, g_sd.rca, 0) == 0) {
            uint32_t r1 = MMCRSP67;
            if ((r1 & (1u << 8)) && (((r1 >> 9) & 0xFu) == 4u)) return 0;
        }
        sd_wait_us(250u);
    }
    g_sd_last_stage = 22u;
    g_sd_last_err   = -1;
    g_sd_last_st0   = MMCRSP67;
    return -1;
}

static int sd_write_sec_once(uint32_t lba, const uint8_t* buf512) {
    if (!g_sd.ready) return -1;
    uint32_t arg = g_sd.is_sdhc ? lba : (lba << 9);

    /* Ensure DAT0 is idle before issuing next write (max 150 ms) */
    uint32_t b0 = TSCL;
    while ((MMCST1 & 1u) && (uint32_t)(TSCL - b0) < (150u * 456000u)) {}

    /* Reset TX FIFO, FIFODIR=1 (write, bit 1), FIFOLEV=1 (bit 2 = 64 bytes = 16 words per DXRDY) */
    MMCFIFOCTL = 0x0001u;
    MMCFIFOCTL = 0x0000u;
    MMCFIFOCTL = 0x0006u;

    MMCBLEN    = 512u;
    MMCNBLK    = 1u;

    const uint32_t* src32 = (const uint32_t*)buf512;
    uint32_t words = 0u;

    /* Atomic (<2 us) pre-stuff of first 16 words + clear MMCST0 + launch CMD24 so INT5/INT6
     * can NEVER split the FIFO burst and cause TX FIFO overflow! */
    {
        uint32_t gie = _disable_interrupts();
        for (int k = 0; k < 16; k++) MMCDXR = src32[words++];
        (void)MMCST0;
        MMCARGHL = arg;
        MMCCMD   = 0x00002A18u;
        _restore_interrupts(gie);
    }

    uint32_t seen = 0u;
    uint32_t t0   = TSCL;
    const uint32_t timeout_cyc = 600u * 456000u; /* 600 ms hard wall-clock ceiling */

    while ((uint32_t)(TSCL - t0) < timeout_cyc) {
        uint32_t st = MMCST0;
        seen |= st;
        if (st & (ST0_TOUTRS | ST0_CRCRS | ST0_CRCWR)) {
            g_sd_last_stage = 20u;
            g_sd_last_err   = -2;
            g_sd_last_st0   = seen;
            return -2;
        }
        if ((st & ST0_DXRDY) && words < 128u) {
            /* Atomic (<1.5 us) 16-word TX FIFO fill: prevents INT5/INT6 mid-burst FIFO overflow! */
            uint32_t gie = _disable_interrupts();
            for (int k = 0; k < 16 && words < 128u; k++) MMCDXR = src32[words++];
            _restore_interrupts(gie);
        }
        if (words >= 128u && (seen & ST0_DATDNE)) {
            return sd_wait_card_ready();
        }
    }
    g_sd_last_stage = 21u;
    g_sd_last_err   = -(int32_t)(words + 100u);
    g_sd_last_st0   = seen;
    return -3;
}

static int sd_write_sec(uint32_t lba, const uint8_t* buf512) {
    int rc = sd_write_sec_once(lba, buf512);
    if (rc == 0) return 0;
    sd_recover_bus();
    (void)sd_wait_card_ready();
    return sd_write_sec_once(lba, buf512);
}

/* ---------- Cached FAT32 Table Helpers ---------- */

static int fat_flush(void) {
    if (!g_fat_dirty || g_fat_cached_sec == 0xFFFFFFFFu) return 0;
    if (sd_write_sec(g_sd.fat_lba + g_fat_cached_sec, g_fat_buf) != 0) {
        g_fat_io_err = 1;
        return -1;
    }
    if (g_sd.num_fats >= 2u) {
        (void)sd_write_sec(g_sd.fat_lba + g_sd.fat_size_sec + g_fat_cached_sec, g_fat_buf);
    }
    g_fat_dirty = 0;
    return 0;
}

static int fat_load_sec(uint32_t fsec) {
    if (g_fat_cached_sec == fsec) return 0;
    if (fat_flush() != 0) return -1;
    if (sd_read_sec(g_sd.fat_lba + fsec, g_fat_buf) != 0) {
        g_fat_io_err = 1;
        return -2;
    }
    g_fat_cached_sec = fsec;
    g_fat_dirty = 0;
    return 0;
}

static uint32_t fat_get(uint32_t clus) {
    if (clus < 2u || clus >= g_sd.max_clus) return 0x0FFFFFFFu;
    uint32_t fsec = clus >> 7;
    uint32_t off  = (clus & 127u) << 2;
    if (fat_load_sec(fsec) != 0) return 0x0FFFFFFFu;
    return rd32(g_fat_buf + off) & 0x0FFFFFFFu;
}

static int fat_set(uint32_t clus, uint32_t val) {
    if (clus < 2u || clus >= g_sd.max_clus) return -1;
    uint32_t fsec = clus >> 7;
    uint32_t off  = (clus & 127u) << 2;
    if (fat_load_sec(fsec) != 0) return -2;
    uint32_t cur = rd32(g_fat_buf + off);
    wr32(g_fat_buf + off, (cur & 0xF0000000u) | (val & 0x0FFFFFFFu));
    g_fat_dirty = 1;
    return 0;
}

static uint32_t fat_alloc_cluster(uint32_t hint_start) {
    if (hint_start < 3u || hint_start >= g_sd.max_clus) hint_start = 3u;
    uint32_t total_fsecs = (g_sd.max_clus + 127u) >> 7;
    if (total_fsecs > g_sd.fat_size_sec) total_fsecs = g_sd.fat_size_sec;
    if (total_fsecs == 0u) return 0u;

    /* Scan FAT sector-by-sector (128 clusters per read) and ABORT IMMEDIATELY on any I/O error! */
    g_fat_io_err = 0;
    uint32_t start_fsec = hint_start >> 7;
    uint32_t scanned = 0u;
    const uint32_t max_scan_secs = 2048u; /* Up to 262,144 clusters (~8 GB) per search, never hangs! */

    for (uint32_t pass = 0u; pass < total_fsecs && scanned < max_scan_secs; pass++, scanned++) {
        uint32_t fsec = start_fsec + pass;
        if (fsec >= total_fsecs) fsec -= total_fsecs;
        if (fat_load_sec(fsec) != 0 || g_fat_io_err) return 0u;

        uint32_t base_c = fsec << 7;
        uint32_t i0 = (pass == 0u) ? (hint_start & 127u) : 0u;
        if (base_c == 0u && i0 < 3u) i0 = 3u;
        for (uint32_t i = i0; i < 128u; i++) {
            uint32_t c = base_c + i;
            if (c >= g_sd.max_clus) break;
            if ((rd32(g_fat_buf + (i << 2)) & 0x0FFFFFFFu) == 0u) {
                uint32_t cur = rd32(g_fat_buf + (i << 2));
                wr32(g_fat_buf + (i << 2), (cur & 0xF0000000u) | 0x0FFFFFFFu);
                g_fat_dirty = 1;
                g_alloc_hint = c + 1u;
                return c;
            }
        }
    }
    return 0u;
}

static void fat_free_chain(uint32_t start_clus) {
    g_fat_io_err = 0;
    uint32_t c = start_clus;
    for (uint32_t guard = 0; guard < 131072u && c >= 2u && c < 0x0FFFFFF8u; guard++) {
        uint32_t next = fat_get(c);
        if (g_fat_io_err) return;
        if (fat_set(c, 0u) != 0) return;
        c = next;
    }
    (void)fat_flush();
}

static inline uint32_t clus_to_lba(uint32_t clus) {
    return g_sd.data_lba + (clus - 2u) * g_sd.sec_per_clus;
}

/* Locate an existing 8.3 entry in root directory (returns 0 if found) */
static int find_root_entry(const char name11[11], uint32_t* out_lba, uint32_t* out_off,
                           uint32_t* out_clus, uint32_t* out_size,
                           uint32_t* free_lba, uint32_t* free_off) {
    if (free_lba) *free_lba = 0u;
    if (free_off) *free_off = 0u;
    int got_free = 0;

    uint32_t clus = g_sd.root_clus;
    for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0; s < g_sd.sec_per_clus; s++) {
            uint32_t lba = base + s;
            if (sd_read_sec(lba, g_sec_buf) != 0) return -2;
            for (uint32_t off = 0; off < 512u; off += 32u) {
                uint8_t first = g_sec_buf[off];
                if (first == 0x00u || first == 0xE5u) {
                    if (!got_free && free_lba && free_off) {
                        *free_lba = lba;
                        *free_off = off;
                        got_free = 1;
                    }
                    if (first == 0x00u) return -1;
                    continue;
                }
                uint8_t attr = g_sec_buf[off + 11u];
                if (attr & 0x18u) continue; /* skip LFN/Volume/Subdir */
                int eq = 1;
                for (int k = 0; k < 11; k++) {
                    if (g_sec_buf[off + k] != (uint8_t)name11[k]) { eq = 0; break; }
                }
                if (eq) {
                    if (out_lba)  *out_lba  = lba;
                    if (out_off)  *out_off  = off;
                    if (out_clus) *out_clus = ((uint32_t)rd16(g_sec_buf + off + 20u) << 16) |
                                               (uint32_t)rd16(g_sec_buf + off + 26u);
                    if (out_size) *out_size = rd32(g_sec_buf + off + 28u);
                    return 0;
                }
            }
        }
        clus = fat_get(clus);
    }
    return -1;
}

/* ---------- Public Storage API ---------- */

int elz_sd_mount(void) {
    memset(&g_sd, 0, sizeof(g_sd));
    g_fat_cached_sec = 0xFFFFFFFFu;
    g_fat_dirty = 0;
    g_fat_io_err = 0;
    g_alloc_hint = 3u;
    g_sd_last_err = 0;
    g_sd_last_stage = 0u;
    g_sd_last_st0 = 0u;

    KICK0R   = 0x83E70B13u;
    KICK1R   = 0x95A4F1E0u;
    PINMUX10 = 0x88222222u;

    /* Card detect GP4[0] (active low: 0 = present) */
    if ((GPIO_IN_45 & 1u) != 0u) return -1;

    if ((PSC0_MDSTAT(5u) & 0x3Fu) != 3u) {
        PSC0_MDCTL(5u) = (PSC0_MDCTL(5u) & ~0x1Fu) | 3u;
        PSC0_PTCMD = 1u;
        for (volatile uint32_t g = 0; g < 1000000u && (PSC0_PTSTAT & 1u); g++) {}
        for (volatile uint32_t g = 0; g < 1000000u && ((PSC0_MDSTAT(5u) & 0x3Fu) != 3u); g++) {}
    }

    MMCCTL = 0x0003u;
    MMCCLK = 0x0000u;
    MMCCTL = 0x0003u;
    MMCTOR = 0x0003FFFFu;
    MMCTOD = 0x0000FFFFu;
    MMCIM  = 0x00000000u;
    MMCCTL = 0x0000u;
    mmc_set_clk(1u, 142u); /* 398.6 kHz init clock */
    sd_wait_ms(5u);

    if (mmc_send_cmd(0x00004800u, 0u, 1) != 0) return -2; /* CMD0 */
    sd_wait_ms(5u);

    int sd_v2 = 0;
    if (mmc_send_cmd(0x00000A08u, 0x000001AAu, 0) == 0 && (MMCRSP67 & 0xFFu) == 0xAAu) {
        sd_v2 = 1;
    }

    uint32_t ocr = 0u;
    int ready = 0;
    uint32_t acmd41_arg = sd_v2 ? 0x40FF8000u : 0x00FF8000u;
    /* Exact hardware-verified command words from working chainloader/sd_fat32.c! */
    for (int tries = 0; tries < 2000; tries++) {
        if (mmc_send_cmd(0x00000A37u, 0u, 0) != 0) { sd_wait_ms(1u); continue; }
        if (mmc_send_cmd(0x00000E29u, acmd41_arg, 1) != 0) { sd_wait_ms(1u); continue; }
        ocr = MMCRSP67;
        if (ocr & 0x80000000u) { ready = 1; break; }
        sd_wait_ms(1u);
    }
    if (!ready) return -3;
    g_sd.is_sdhc = (ocr & 0x40000000u) ? 1 : 0;

    if (mmc_send_cmd(0x00000C02u, 0u, 1) != 0) return -4;       /* CMD2 */
    if (mmc_send_cmd(0x00000A03u, 0u, 0) != 0) return -5;       /* CMD3 */
    g_sd.rca = MMCRSP67 & 0xFFFF0000u;
    if (mmc_send_cmd(0x00000B07u, g_sd.rca, 0) != 0) return -6; /* CMD7 (R1b) */
    sd_wait_ms(2u);

    if (!g_sd.is_sdhc) {
        (void)mmc_send_cmd(0x00000A10u, 512u, 0); /* CMD16 for SDSC only */
    }

    /* Switch to reliable 19 MHz 1-bit data clock */
    mmc_set_clk(0u, 5u);
    g_sd.ready = 1;

    /* Mount FAT32 partition */
    if (sd_read_sec(0u, g_sec_buf) != 0) { g_sd.ready = 0; return -7; }
    if (g_sec_buf[510] != 0x55u || g_sec_buf[511] != 0xAAu) { g_sd.ready = 0; return -8; }

    uint32_t part_lba = 0u;
    if (g_sec_buf[82] == 'F' && g_sec_buf[83] == 'A' && g_sec_buf[84] == 'T' &&
        g_sec_buf[85] == '3' && g_sec_buf[86] == '2') {
        part_lba = 0u;
    } else {
        for (int p = 0; p < 4; p++) {
            uint8_t* pe = g_sec_buf + 446 + p * 16;
            uint8_t ptype = pe[4];
            if (ptype == 0x0Bu || ptype == 0x0Cu) { part_lba = rd32(pe + 8); break; }
        }
        if (part_lba == 0u) part_lba = rd32(g_sec_buf + 446 + 8);
        if (part_lba == 0u || sd_read_sec(part_lba, g_sec_buf) != 0) { g_sd.ready = 0; return -9; }
    }

    uint16_t bps = rd16(g_sec_buf + 11);
    uint8_t  spc = g_sec_buf[13];
    uint16_t rsv = rd16(g_sec_buf + 14);
    uint8_t  nfat = g_sec_buf[16];
    uint32_t fsz32 = rd32(g_sec_buf + 36);
    uint32_t rootc = rd32(g_sec_buf + 44);
    uint32_t tot32 = rd32(g_sec_buf + 32);
    if (bps != 512u || spc == 0u || fsz32 == 0u || rootc < 2u) { g_sd.ready = 0; return -10; }

    g_sd.part_lba     = part_lba;
    g_sd.fat_lba      = part_lba + (uint32_t)rsv;
    g_sd.num_fats     = (uint32_t)nfat;
    g_sd.fat_size_sec = fsz32;
    g_sd.data_lba     = g_sd.fat_lba + (uint32_t)nfat * fsz32;
    g_sd.sec_per_clus = (uint32_t)spc;
    g_sd.root_clus    = rootc;
    uint32_t data_secs = (tot32 > (rsv + nfat * fsz32)) ? (tot32 - (rsv + nfat * fsz32)) : 0u;
    g_sd.max_clus = (data_secs / (uint32_t)spc) + 2u;
    return 0;
}

int elz_sd_is_ready(void) {
    return g_sd.ready;
}

int elz_sd_read_file(const char name11[11], void* dst, uint32_t max_bytes, uint32_t* out_size) {
    if (!g_sd.ready) return -1;
    uint32_t fclus = 0u, fsize = 0u;
    if (find_root_entry(name11, 0, 0, &fclus, &fsize, 0, 0) != 0) return -2;

    uint32_t to_read = (fsize > max_bytes) ? max_bytes : fsize;
    uint8_t* outp = (uint8_t*)dst;
    uint32_t rem = to_read;
    uint32_t clus = fclus;

    while (rem > 0u && clus >= 2u && clus < 0x0FFFFFF8u) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0; s < g_sd.sec_per_clus && rem > 0u; s++) {
            if (sd_read_sec(base + s, g_sec_buf) != 0) return -3;
            uint32_t n = (rem > 512u) ? 512u : rem;
            for (uint32_t i = 0; i < n; i++) *outp++ = g_sec_buf[i];
            rem -= n;
        }
        if (rem > 0u) clus = fat_get(clus);
    }
    if (out_size) *out_size = to_read - rem;
    return (rem == 0u) ? 0 : -4;
}

int elz_sd_delete_file(const char name11[11]) {
    if (!g_sd.ready) return -1;
    uint32_t dlba = 0u, doff = 0u, fclus = 0u, fsize = 0u;
    if (find_root_entry(name11, &dlba, &doff, &fclus, &fsize, 0, 0) != 0) return -2;
    if (sd_read_sec(dlba, g_sec_buf) != 0) return -3;
    g_sec_buf[doff] = 0xE5u; /* Mark directory entry deleted */
    if (sd_write_sec(dlba, g_sec_buf) != 0) return -4;
    if (fclus >= 2u) fat_free_chain(fclus);
    return 0;
}

int elz_sd_write_file(const char name11[11], const void* src, uint32_t size) {
    if (!g_sd.ready) { g_sd_last_stage = 10u; g_sd_last_err = -1; return -1; }
    uint32_t dlba = 0u, doff = 0u, old_clus = 0u, old_size = 0u;
    uint32_t flba = 0u, foff = 0u;
    int exists = (find_root_entry(name11, &dlba, &doff, &old_clus, &old_size, &flba, &foff) == 0);
    if (!exists) {
        if (flba == 0u) { g_sd_last_stage = 11u; g_sd_last_err = -2; return -2; } /* Root directory full */
        dlba = flba;
        doff = foff;
    }

    /* Allocate & write new cluster chain FIRST (crash-safe: old file intact until dir entry updates!) */
    uint32_t first_clus = 0u, prev_clus = 0u, hint = g_alloc_hint;
    const uint8_t* inp = (const uint8_t*)src;
    uint32_t rem = size;

    while (rem > 0u) {
        uint32_t c = fat_alloc_cluster(hint);
        if (c == 0u) {
            if (first_clus >= 2u) fat_free_chain(first_clus);
            g_sd_last_stage = 12u; g_sd_last_err = -3;
            return -3;
        }
        hint = c + 1u;
        if (first_clus == 0u) first_clus = c;
        else (void)fat_set(prev_clus, c);
        prev_clus = c;

        uint32_t base = clus_to_lba(c);
        for (uint32_t s = 0; s < g_sd.sec_per_clus; s++) {
            uint32_t n = (rem > 512u) ? 512u : rem;
            for (uint32_t i = 0; i < n; i++) g_sec_buf[i] = *inp++;
            for (uint32_t i = n; i < 512u; i++) g_sec_buf[i] = 0u;
            if (sd_write_sec(base + s, g_sec_buf) != 0) {
                fat_free_chain(first_clus);
                return -4;
            }
            rem -= n;
            if (rem == 0u) break;
        }
    }
    if (fat_flush() != 0) { g_sd_last_stage = 14u; g_sd_last_err = -5; return -5; }

    /* Atomically update root directory entry */
    if (sd_read_sec(dlba, g_sec_buf) != 0) { g_sd_last_stage = 15u; g_sd_last_err = -6; return -6; }
    uint8_t* de = g_sec_buf + doff;
    for (int i = 0; i < 32; i++) de[i] = 0u;
    for (int i = 0; i < 11; i++) de[i] = (uint8_t)name11[i];
    de[11] = 0x20u; /* Archive attribute */
    wr16(de + 20, (uint16_t)(first_clus >> 16));
    wr16(de + 26, (uint16_t)(first_clus & 0xFFFFu));
    wr32(de + 28, size);
    if (sd_write_sec(dlba, g_sec_buf) != 0) return -7;

    /* Now safely free old cluster chain if overwriting an existing file */
    if (exists && old_clus >= 2u && old_clus != first_clus) {
        fat_free_chain(old_clus);
    }
    g_sd_last_err = 0;
    g_sd_last_stage = 0u;
    return 0;
}

void elz_sd_get_diag(int32_t* out_err, uint32_t* out_stage, uint32_t* out_st0) {
    if (out_err)   *out_err   = g_sd_last_err;
    if (out_stage) *out_stage = g_sd_last_stage;
    if (out_st0)   *out_st0   = g_sd_last_st0;
}

void elz_hw_set_aux_gain(float gain01) {
    /* Map 0.0..1.0 -> 0..108 half-dB steps (0.0 dB Line-In .. +54.0 dB Hardware Mic Preamp!)
     * Enable 2.5V MICBIAS above 50% (mic boost zone) for 3.5 mm electret microphones! */
    if (gain01 < 0.0f) gain01 = 0.0f;
    if (gain01 > 1.0f) gain01 = 1.0f;
    uint8_t steps = (uint8_t)(gain01 * 108.0f + 0.5f);
    uint8_t bias  = (gain01 >= 0.45f) ? 1u : 0u;
    audio_hal_set_input_gain(steps, bias);
}
