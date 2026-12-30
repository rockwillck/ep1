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

/* Locate an existing 8.3 entry in any directory cluster chain (want_dir=0: file, want_dir=1: subdir) */
static int find_entry_in_dir(uint32_t dir_clus, const char name11[11], int want_dir,
                             uint32_t* out_lba, uint32_t* out_off,
                             uint32_t* out_clus, uint32_t* out_size,
                             uint32_t* free_lba, uint32_t* free_off,
                             uint32_t* last_clus) {
    if (free_lba)  *free_lba  = 0u;
    if (free_off)  *free_off  = 0u;
    if (last_clus) *last_clus = dir_clus;
    int got_free = 0;

    uint32_t clus = dir_clus;
    for (int hop = 0; hop < 64 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        if (last_clus) *last_clus = clus;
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
                if (attr == 0x0Fu || (attr & 0x08u)) continue; /* skip LFN / Volume */
                if (want_dir) {
                    if ((attr & 0x10u) == 0u) continue;
                } else {
                    if ((attr & 0x10u) != 0u) continue;
                }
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

/* Locate an existing 8.3 entry in root directory (returns 0 if found) */
static int find_root_entry(const char name11[11], uint32_t* out_lba, uint32_t* out_off,
                           uint32_t* out_clus, uint32_t* out_size,
                           uint32_t* free_lba, uint32_t* free_off) {
    return find_entry_in_dir(g_sd.root_clus, name11, 0, out_lba, out_off, out_clus, out_size, free_lba, free_off, 0);
}

/* ---------- Public Storage API ---------- */

typedef struct {
    uint32_t first_clus;
    uint32_t file_size;
    uint32_t cur_clus;
    uint32_t cur_cidx;
    uint32_t age;
} sd_ms_cursor_t;

static sd_ms_cursor_t g_ms_cursors[16];
static uint32_t       g_ms_cursor_age = 0u;

int elz_sd_mount(void) {
    memset(&g_sd, 0, sizeof(g_sd));
    memset(g_ms_cursors, 0, sizeof(g_ms_cursors));
    g_ms_cursor_age = 0u;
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
            if (rem >= 512u && (((uintptr_t)outp & 3u) == 0u)) {
                /* Direct 32-bit-aligned sector read straight into caller buffer (zero memcpy overhead!) */
                if (sd_read_sec(base + s, outp) != 0) return -3;
                outp += 512u;
                rem  -= 512u;
            } else {
                if (sd_read_sec(base + s, g_sec_buf) != 0) return -3;
                uint32_t n = (rem > 512u) ? 512u : rem;
                memcpy(outp, g_sec_buf, n);
                outp += n;
                rem  -= n;
            }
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

static uint32_t sd_extend_dir_cluster(uint32_t last_clus) {
    uint32_t c = fat_alloc_cluster(g_alloc_hint);
    if (c == 0u) return 0u;
    memset(g_sec_buf, 0, 512u);
    uint32_t base = clus_to_lba(c);
    for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
        if (sd_write_sec(base + s, g_sec_buf) != 0) {
            fat_free_chain(c);
            return 0u;
        }
    }
    if (fat_set(last_clus, c) != 0 || fat_flush() != 0) {
        fat_free_chain(c);
        return 0u;
    }
    return c;
}

static int sd_write_file_in_dir(uint32_t dir_clus, const char name11[11], const void* src, uint32_t size) {
    if (!g_sd.ready || dir_clus < 2u) { g_sd_last_stage = 10u; g_sd_last_err = -1; return -1; }
    uint32_t dlba = 0u, doff = 0u, old_clus = 0u, old_size = 0u;
    uint32_t flba = 0u, foff = 0u, last_clus = dir_clus;
    int exists = (find_entry_in_dir(dir_clus, name11, 0, &dlba, &doff, &old_clus, &old_size, &flba, &foff, &last_clus) == 0);
    if (!exists) {
        if (flba == 0u) {
            uint32_t ext_c = sd_extend_dir_cluster(last_clus);
            if (ext_c < 2u) { g_sd_last_stage = 11u; g_sd_last_err = -2; return -2; }
            flba = clus_to_lba(ext_c);
            foff = 0u;
        }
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
            memcpy(g_sec_buf, inp, n);
            inp += n;
            if (n < 512u) memset(g_sec_buf + n, 0, 512u - n);
            if (sd_write_sec(base + s, g_sec_buf) != 0) {
                fat_free_chain(first_clus);
                return -4;
            }
            rem -= n;
            if (rem == 0u) break;
        }
    }
    if (fat_flush() != 0) { g_sd_last_stage = 14u; g_sd_last_err = -5; return -5; }

    /* Atomically update directory entry */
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

int elz_sd_write_file(const char name11[11], const void* src, uint32_t size) {
    return sd_write_file_in_dir(g_sd.root_clus, name11, src, size);
}

void elz_sd_get_diag(int32_t* out_err, uint32_t* out_stage, uint32_t* out_st0) {
    if (out_err)   *out_err   = g_sd_last_err;
    if (out_stage) *out_stage = g_sd_last_stage;
    if (out_st0)   *out_st0   = g_sd_last_st0;
}

/* Read an arbitrary byte range [file_off .. file_off + len) from a FAT32 cluster chain
 * by skipping preceding clusters via FAT lookup without reading their data sectors! */
static int sd_read_file_range(uint32_t start_clus, uint32_t file_size,
                              uint32_t file_off, void* dst, uint32_t len) {
    if (!g_sd.ready || start_clus < 2u || file_off + len > file_size) return -1;
    uint32_t clus_bytes = g_sd.sec_per_clus * 512u;
    if (clus_bytes == 0u) return -2;

    uint32_t skip_clus = file_off / clus_bytes;
    uint32_t in_clus   = file_off % clus_bytes;
    uint32_t clus = start_clus;
    for (uint32_t k = 0u; k < skip_clus; k++) {
        clus = fat_get(clus);
        if (clus < 2u || clus >= 0x0FFFFFF8u) return -3;
    }

    uint8_t* outp = (uint8_t*)dst;
    uint32_t rem = len;
    while (rem > 0u && clus >= 2u && clus < 0x0FFFFFF8u) {
        uint32_t base = clus_to_lba(clus);
        uint32_t s = in_clus >> 9;
        uint32_t boff = in_clus & 511u;
        in_clus = 0u;
        for (; s < g_sd.sec_per_clus && rem > 0u; s++) {
            if (boff == 0u && rem >= 512u && (((uintptr_t)outp & 3u) == 0u)) {
                if (sd_read_sec(base + s, outp) != 0) return -4;
                outp += 512u;
                rem  -= 512u;
            } else {
                if (sd_read_sec(base + s, g_sec_buf) != 0) return -4;
                uint32_t avail = 512u - boff;
                uint32_t n = (rem < avail) ? rem : avail;
                memcpy(outp, g_sec_buf + boff, n);
                outp += n;
                rem  -= n;
                boff = 0u;
            }
        }
        if (rem > 0u) clus = fat_get(clus);
    }
    return (rem == 0u) ? 0 : -5;
}

/* Scan SD root directory for ANY manufacturer stock firmware `.bin` (`cmtd` containing
 * `type 2 pmtd` -> `PWDD` chunk) and extract ONLY the 132 KB `PWDD` wavetable payload.
 * Uses a dedicated 512-byte directory snapshot so probing candidates never clobbers root scan! */
static uint8_t g_dir_scan_buf[512] __attribute__((aligned(8)));
static uint8_t g_hdr_probe_buf[256] __attribute__((aligned(8)));

int elz_sd_load_stock_wt_pwdd(void* dst, uint32_t max_bytes, uint32_t* out_size) {
    if (!g_sd.ready || !dst || max_bytes < 0x700u) return -1;

    uint32_t clus = g_sd.root_clus;
    for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return -2;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                uint8_t first = g_dir_scan_buf[off];
                if (first == 0x00u) return -3;
                if (first == 0xE5u) continue;
                uint8_t attr = g_dir_scan_buf[off + 11u];
                if (attr & 0x18u) continue; /* skip LFN / Volume / Subdir */

                uint32_t fsize = rd32(g_dir_scan_buf + off + 28u);
                /* Manufacturer stock firmware `.bin` is ~10.5 MB; quickly skip small state/proj files */
                if (fsize < 1048576u) continue;
                uint32_t fclus = ((uint32_t)rd16(g_dir_scan_buf + off + 20u) << 16) |
                                  (uint32_t)rd16(g_dir_scan_buf + off + 26u);
                if (fclus < 2u) continue;

                /* Probe first 256 bytes for `cmtd` container with a `type 2 pmtd` entry */
                if (sd_read_file_range(fclus, fsize, 0u, g_hdr_probe_buf, 256u) != 0) continue;
                if (g_hdr_probe_buf[0] != 'c' || g_hdr_probe_buf[1] != 'm' ||
                    g_hdr_probe_buf[2] != 't' || g_hdr_probe_buf[3] != 'd') continue;
                uint32_t family = rd32(g_hdr_probe_buf + 0x10u);
                uint32_t cnt    = rd32(g_hdr_probe_buf + 0x14u);
                if (family != 8u || cnt < 2u || cnt > 8u) continue;

                uint32_t pmtd_off = 0u, pmtd_sz = 0u;
                for (uint32_t e = 0u; e < cnt; e++) {
                    uint32_t eo = 0x18u + e * 24u;
                    if (eo + 24u > 256u) break;
                    uint32_t etype = rd32(g_hdr_probe_buf + eo);
                    if (etype == 2u) {
                        pmtd_off = rd32(g_hdr_probe_buf + eo + 16u);
                        pmtd_sz  = rd32(g_hdr_probe_buf + eo + 20u);
                        break;
                    }
                }
                if (pmtd_sz < 0x1000u || pmtd_off + pmtd_sz > fsize) continue;

                /* Probe `pmtd` header (first 256 bytes) to locate `PWDD` chunk */
                if (sd_read_file_range(fclus, fsize, pmtd_off, g_hdr_probe_buf, 256u) != 0) continue;
                if (g_hdr_probe_buf[0] != 'p' || g_hdr_probe_buf[1] != 'm' ||
                    g_hdr_probe_buf[2] != 't' || g_hdr_probe_buf[3] != 'd') continue;

                uint32_t chunk_off = 0x80u;
                uint32_t pwdd_off = 0u, pwdd_sz = 0u;
                for (uint32_t c = 0u; c < 8u; c++) {
                    uint32_t co = 0x20u + c * 12u;
                    uint32_t csz = rd32(g_hdr_probe_buf + co + 8u);
                    if (g_hdr_probe_buf[co] == 'P' && g_hdr_probe_buf[co + 1u] == 'W' &&
                        g_hdr_probe_buf[co + 2u] == 'D' && g_hdr_probe_buf[co + 3u] == 'D') {
                        pwdd_off = pmtd_off + chunk_off;
                        pwdd_sz  = csz;
                        break;
                    }
                    chunk_off += csz;
                }
                if (pwdd_sz < 0x700u || pwdd_sz > max_bytes || pwdd_off + pwdd_sz > fsize) continue;

                /* Stream ONLY the 132 KB PWDD wavetable payload! */
                if (sd_read_file_range(fclus, fsize, pwdd_off, dst, pwdd_sz) == 0) {
                    if (out_size) *out_size = pwdd_sz;
                    return 0;
                }
            }
        }
        clus = fat_get(clus);
    }
    return -4;
}

/* Cached location of `ELZ_1 play Contents.bin` or `/ELZ_1 play/WaveTableData/PresetWaveTable.bin` */
static uint32_t g_contents_clus = 0u;
static uint32_t g_contents_size = 0u;
static uint8_t  g_wtls_hdr_buf[2560] __attribute__((aligned(8)));
static float    g_wt_fbuf[64 * 128]  __attribute__((aligned(8)));

static int collect_wt_root_dirs(uint32_t* out_dirs, uint32_t* out_seeds, int max_dirs);

static int find_wt24_in_dir(uint32_t dir_clus, uint32_t* out_file_size) {
    uint32_t clus = dir_clus;
    for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return -2;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                uint8_t first = g_dir_scan_buf[off];
                if (first == 0x00u) return -3;
                if (first == 0xE5u) continue;
                uint8_t attr = g_dir_scan_buf[off + 11u];
                if (attr & 0x18u) continue;

                uint32_t fsize = rd32(g_dir_scan_buf + off + 28u);
                /* 24 tables x 256 frames x 2048 floats = 50,331,648 B + header (~50.3 MB) */
                if (fsize < 40000000u) continue;
                uint32_t fclus = ((uint32_t)rd16(g_dir_scan_buf + off + 20u) << 16) |
                                  (uint32_t)rd16(g_dir_scan_buf + off + 26u);
                if (fclus < 2u) continue;

                if (sd_read_file_range(fclus, fsize, 0u, g_hdr_probe_buf, 64u) != 0) continue;
                if (g_hdr_probe_buf[0] != 'W' || g_hdr_probe_buf[1] != 'T' ||
                    g_hdr_probe_buf[2] != 'L' || g_hdr_probe_buf[3] != 'S') continue;
                uint32_t cnt = rd32(g_hdr_probe_buf + 12u);
                if (cnt != 24u) continue;

                g_contents_clus = fclus;
                g_contents_size = fsize;
                if (out_file_size) *out_file_size = fsize;
                return 0;
            }
        }
        clus = fat_get(clus);
    }
    return -4;
}

int elz_sd_find_contents_wt24(uint32_t* out_file_size) {
    g_contents_clus = 0u;
    g_contents_size = 0u;
    if (!g_sd.ready) return -1;

    /* 1. Check SD root first (`ELZ_1 play Contents.bin` or `PresetWaveTable.bin`) */
    if (find_wt24_in_dir(g_sd.root_clus, out_file_size) == 0) return 0;

    /* 2. Check stock ELZ_1 play library folders (`/ELZ_1 play/WaveTableData/`, `/WaveTableData/`, etc.) */
    uint32_t wt_dirs[8];
    uint32_t wt_seeds[8];
    int n_dirs = collect_wt_root_dirs(wt_dirs, wt_seeds, 8);
    for (int d = 0; d < n_dirs; d++) {
        if (find_wt24_in_dir(wt_dirs[d], out_file_size) == 0) return 0;
    }
    return -4;
}

static void clean_wt_name_c(char dst[16], const uint8_t* src, uint32_t max_in) {
    int out = 0;
    for (uint32_t i = 0u; i < max_in && src[i] != 0u && out < 15; i++) {
        char c = (char)src[i];
        if (c == '.' && (i + 1u < max_in) && (src[i + 1u] == 'w' || src[i + 1u] == 'W')) break;
        if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
        dst[out++] = c;
    }
    while (out > 1 && dst[out - 1] == ' ') out--;
    dst[out] = '\0';
}

/* Forward-only streaming cursor to read 16-sector (8,192 B) frames out of 50.3 MB Contents.bin
 * with O(1) incremental cluster hops (zero redundant FAT walks!). */
typedef struct {
    uint32_t start_clus;
    uint32_t file_size;
    uint32_t cur_clus;
    uint32_t cur_cidx;
} sd_stream_t;

static int sd_stream_read_frame8k(sd_stream_t* st, uint32_t target_off, float out128[128]) {
    uint32_t clus_bytes = g_sd.sec_per_clus * 512u;
    if (clus_bytes == 0u || target_off + 8192u > st->file_size) return -1;

    uint32_t want_cidx = target_off / clus_bytes;
    uint32_t in_clus   = target_off % clus_bytes;
    if (want_cidx < st->cur_cidx) {
        st->cur_clus = st->start_clus;
        st->cur_cidx = 0u;
    }
    while (st->cur_cidx < want_cidx) {
        st->cur_clus = fat_get(st->cur_clus);
        if (st->cur_clus < 2u || st->cur_clus >= 0x0FFFFFF8u) return -2;
        st->cur_cidx++;
    }

    uint32_t c = st->cur_clus;
    uint32_t s = in_clus >> 9;
    /* All WTLS float32 frames start on 512-byte boundaries (0xA00 + k*8192), read 16 sectors! */
    for (int sec = 0; sec < 16; sec++) {
        if (s >= g_sd.sec_per_clus) {
            c = fat_get(c);
            if (c < 2u || c >= 0x0FFFFFF8u) return -3;
            st->cur_clus = c;
            st->cur_cidx++;
            s = 0u;
        }
        if (sd_read_sec(clus_to_lba(c) + s, g_sec_buf) != 0) return -4;
        const float* fsec = (const float*)g_sec_buf;
        for (int b = 0; b < 8; b++) {
            float acc = 0.0f;
            const float* grp = fsec + (b * 16);
            for (int k = 0; k < 16; k++) acc += grp[k];
            out128[sec * 8 + b] = acc * (1.0f / 16.0f);
        }
        s++;
    }
    return 0;
}

int elz_sd_stream_contents_wt24(char out_names[24][16], int16_t* out_pcm, elz_wt_progress_cb_t progress_cb) {
    if (!g_sd.ready || !out_names || !out_pcm) return -1;
    if (g_contents_clus < 2u) {
        if (elz_sd_find_contents_wt24(0) != 0) return -2;
    }

    /* Read 2,560-byte WTLS header */
    if (sd_read_file_range(g_contents_clus, g_contents_size, 0u, g_wtls_hdr_buf, 2560u) != 0) return -3;
    if (g_wtls_hdr_buf[0] != 'W' || g_wtls_hdr_buf[1] != 'T' ||
        g_wtls_hdr_buf[2] != 'L' || g_wtls_hdr_buf[3] != 'S') return -4;

    uint32_t hdr_sz = rd32(g_wtls_hdr_buf + 4u);
    uint32_t count  = rd32(g_wtls_hdr_buf + 12u);
    if (count != 24u || hdr_sz < 64u || hdr_sz > 2560u) return -5;
    uint32_t payload_base = (hdr_sz + 255u) & ~255u;

    uint32_t rel_off[24];
    uint32_t pos = 16u;
    for (int t = 0; t < 24; t++) {
        if (pos + 16u > hdr_sz) return -6;
        uint32_t esz  = rd32(g_wtls_hdr_buf + pos + 4u);
        uint32_t esub = rd32(g_wtls_hdr_buf + pos + 12u);
        if (esz < 16u || pos + esz > hdr_sz) return -7;
        out_names[t][0] = '\0';
        rel_off[t] = (uint32_t)t * 0x200000u;
        uint32_t epos = pos + 16u;
        for (uint32_t s = 0u; s < esub && epos + 16u <= pos + esz; s++) {
            uint32_t ssz = rd32(g_wtls_hdr_buf + epos + 4u);
            if (ssz < 16u || epos + ssz > pos + esz) break;
            const uint8_t* sp = g_wtls_hdr_buf + epos + 16u;
            uint32_t plen = ssz - 16u;
            if (g_wtls_hdr_buf[epos] == 'W' && g_wtls_hdr_buf[epos + 1u] == 'T' &&
                g_wtls_hdr_buf[epos + 2u] == 'N' && g_wtls_hdr_buf[epos + 3u] == 'M') {
                clean_wt_name_c(out_names[t], sp, plen);
            } else if (g_wtls_hdr_buf[epos] == 'W' && g_wtls_hdr_buf[epos + 1u] == 'T' &&
                       g_wtls_hdr_buf[epos + 2u] == 'P' && g_wtls_hdr_buf[epos + 3u] == 'L' && plen >= 8u) {
                rel_off[t] = rd32(sp);
            }
            epos += ssz;
        }
        if (!out_names[t][0]) { out_names[t][0] = 'W'; out_names[t][1] = 'T'; out_names[t][2] = '\0'; }
        pos += esz;
    }

    if (progress_cb) progress_cb(0, 24);

    sd_stream_t st;
    st.start_clus = g_contents_clus;
    st.file_size  = g_contents_size;
    st.cur_clus   = g_contents_clus;
    st.cur_cidx   = 0u;

    for (int t = 0; t < 24; t++) {
        float tbl_pk = 1e-5f;
        for (int fi = 0; fi < 64; fi++) {
            uint32_t src_f = ((uint32_t)fi * 255u + 31u) / 63u;
            uint32_t foff  = payload_base + rel_off[t] + src_f * 8192u;
            float* dst_row = g_wt_fbuf + fi * 128;
            if (sd_stream_read_frame8k(&st, foff, dst_row) != 0) return -8;

            /* Remove per-frame DC offset cleanly (prevents PWM-Phase / Bass morph thumps!) */
            float mean = 0.0f;
            for (int i = 0; i < 128; i++) mean += dst_row[i];
            mean *= (1.0f / 128.0f);
            for (int i = 0; i < 128; i++) {
                float v = dst_row[i] - mean;
                dst_row[i] = v;
                float a = (v < 0.0f) ? -v : v;
                if (a > tbl_pk) tbl_pk = a;
            }
        }
        float scale = 31500.0f / tbl_pk;
        int16_t* dst_tbl = out_pcm + (uint32_t)t * (64u * 128u);
        for (int i = 0; i < 64 * 128; i++) {
            float v = g_wt_fbuf[i] * scale;
            if (v >  32760.0f) v =  32760.0f;
            if (v < -32760.0f) v = -32760.0f;
            dst_tbl[i] = (int16_t)v;
        }
        if (progress_cb) progress_cb(t + 1, 24);
    }
    return 0;
}

/* ==================== USER SERUM `.WAV` WAVETABLE SCANNER (/WaveTableData/) ==================== */

static uint8_t fat_lfn_checksum_u8(const uint8_t name11[11]) {
    uint8_t sum = 0u;
    for (int i = 0; i < 11; i++) {
        sum = (uint8_t)(((sum & 1u) ? 0x80u : 0u) + (sum >> 1) + name11[i]);
    }
    return sum;
}

static uint32_t fnv1a_update_ci(uint32_t h, const char* s) {
    while (s && *s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        h ^= (uint32_t)(uint8_t)c;
        h *= 16777619u;
    }
    return h;
}

static uint32_t fnv1a_update_u32(uint32_t h, uint32_t v) {
    for (int i = 0; i < 4; i++) {
        h ^= (v >> (i * 8)) & 0xFFu;
        h *= 16777619u;
    }
    return h;
}

static int str_eq_ci_c(const char* a, const char* b) {
    while (*a && *b) {
        char ca = *a++, cb = *b++;
        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - ('a' - 'A'));
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - ('a' - 'A'));
        if (ca != cb) return 0;
    }
    return (*a == '\0' && *b == '\0');
}

static int ends_with_wav_ci_c(const char* s) {
    int n = 0;
    while (s[n]) n++;
    if (n < 5) return 0;
    return (s[n - 4] == '.') &&
           (s[n - 3] == 'w' || s[n - 3] == 'W') &&
           (s[n - 2] == 'a' || s[n - 2] == 'A') &&
           (s[n - 1] == 'v' || s[n - 1] == 'V');
}

static void format_short_83_c(const uint8_t de[11], char out[16]) {
    int p = 0;
    for (int i = 0; i < 8 && de[i] != ' '; i++) out[p++] = (char)de[i];
    int has_ext = 0;
    for (int i = 8; i < 11; i++) if (de[i] != ' ') has_ext = 1;
    if (has_ext) {
        out[p++] = '.';
        for (int i = 8; i < 11 && de[i] != ' '; i++) out[p++] = (char)de[i];
    }
    out[p] = '\0';
}

typedef struct {
    char    buf[140];
    uint8_t checksum;
    uint8_t expected_seq;
    uint8_t valid;
} fat_lfn_state_t;

static void lfn_feed_entry(fat_lfn_state_t* st, const uint8_t de[32]) {
    static const uint8_t LFN_OFFS[13] = {1u, 3u, 5u, 7u, 9u, 14u, 16u, 18u, 20u, 22u, 24u, 28u, 30u};
    uint8_t ord = de[0];
    uint8_t seq = ord & 0x1Fu;
    if (ord & 0x40u) {
        memset(st->buf, 0, sizeof(st->buf));
        st->checksum     = de[13];
        st->expected_seq = seq;
        st->valid        = (seq >= 1u && seq <= 10u) ? 1u : 0u;
    } else if (!st->valid || seq != st->expected_seq || de[13] != st->checksum) {
        st->valid = 0u;
    }
    if (st->valid) {
        int base = (int)(seq - 1u) * 13;
        for (int k = 0; k < 13; k++) {
            uint16_t ch = rd16(de + LFN_OFFS[k]);
            if (ch == 0x0000u || ch == 0xFFFFu) st->buf[base + k] = '\0';
            else st->buf[base + k] = (ch >= 0x20u && ch <= 0x7Eu) ? (char)ch : '_';
        }
        st->expected_seq = (uint8_t)(seq - 1u);
    }
}

static const char* lfn_resolve_name(fat_lfn_state_t* st, const uint8_t de[32], char short_buf[16]) {
    const char* res;
    if (st->valid && st->expected_seq == 0u && st->checksum == fat_lfn_checksum_u8(de)) {
        st->buf[139] = '\0';
        res = st->buf;
    } else {
        format_short_83_c(de, short_buf);
        res = short_buf;
    }
    st->valid = 0u;
    return res;
}

static int is_wt_root_folder_name(const char* nm) {
    return str_eq_ci_c(nm, "WAVETABLEDATA") ||
           str_eq_ci_c(nm, "WAVETABLES") ||
           str_eq_ci_c(nm, "WT");
}

static int is_elz_library_root_name(const char* nm) {
    return str_eq_ci_c(nm, "ELZ_1 PLAY") ||
           str_eq_ci_c(nm, "ELZ_1_PLAY") ||
           str_eq_ci_c(nm, "ELZ1 PLAY") ||
           str_eq_ci_c(nm, "ELZ1_PLAY") ||
           str_eq_ci_c(nm, "ELZ1PLAY");
}

/* Collect all candidate wavetable library directories (root /WaveTableData, /WAVETABLES, /WT
 * AND stock ELZ_1 play library /ELZ_1 play/WaveTableData/!) without overlapping g_dir_scan_buf. */
static int collect_wt_root_dirs(uint32_t* out_dirs, uint32_t* out_seeds, int max_dirs) {
    int wt_dir_cnt = 0;
    uint32_t elz_roots[2];
    uint32_t elz_seeds[2];
    int elz_root_cnt = 0;

    fat_lfn_state_t lfn;
    memset(&lfn, 0, sizeof(lfn));
    char short_buf[16];

    uint32_t clus = g_sd.root_clus;
    for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        int done_root = 0;
        for (uint32_t s = 0u; s < g_sd.sec_per_clus && !done_root; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return wt_dir_cnt;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                const uint8_t* de = g_dir_scan_buf + off;
                uint8_t first = de[0];
                if (first == 0x00u) { done_root = 1; break; }
                if (first == 0xE5u) { lfn.valid = 0u; continue; }
                uint8_t attr = de[11];
                if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }

                const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                if ((attr & 0x10u) == 0u || (attr & 0x0Eu) != 0u) continue;
                uint32_t dc = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                if (dc < 2u) continue;

                if (is_wt_root_folder_name(nm) && wt_dir_cnt < max_dirs) {
                    uint32_t seed = fnv1a_update_ci(2166136261u, nm);
                    seed = fnv1a_update_ci(seed, "/");
                    out_dirs[wt_dir_cnt]  = dc;
                    out_seeds[wt_dir_cnt] = seed;
                    wt_dir_cnt++;
                } else if (is_elz_library_root_name(nm) && elz_root_cnt < 2) {
                    uint32_t seed = fnv1a_update_ci(2166136261u, nm);
                    seed = fnv1a_update_ci(seed, "/");
                    elz_roots[elz_root_cnt] = dc;
                    elz_seeds[elz_root_cnt] = seed;
                    elz_root_cnt++;
                }
            }
        }
        if (done_root) break;
        clus = fat_get(clus);
    }

    /* Check inside stock `/ELZ_1 play/` for `WaveTableData` / `WAVETABLES` / `WT` */
    for (int er = 0; er < elz_root_cnt && wt_dir_cnt < max_dirs; er++) {
        memset(&lfn, 0, sizeof(lfn));
        clus = elz_roots[er];
        for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
            uint32_t base = clus_to_lba(clus);
            int done = 0;
            for (uint32_t s = 0u; s < g_sd.sec_per_clus && !done; s++) {
                if (sd_read_sec(base + s, g_dir_scan_buf) != 0) break;
                for (uint32_t off = 0u; off < 512u; off += 32u) {
                    const uint8_t* de = g_dir_scan_buf + off;
                    uint8_t first = de[0];
                    if (first == 0x00u) { done = 1; break; }
                    if (first == 0xE5u) { lfn.valid = 0u; continue; }
                    uint8_t attr = de[11];
                    if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }

                    const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                    if ((attr & 0x10u) == 0u || (attr & 0x0Eu) != 0u) continue;
                    if (is_wt_root_folder_name(nm) && wt_dir_cnt < max_dirs) {
                        uint32_t dc = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                        if (dc >= 2u) {
                            uint32_t seed = fnv1a_update_ci(elz_seeds[er], nm);
                            seed = fnv1a_update_ci(seed, "/");
                            out_dirs[wt_dir_cnt]  = dc;
                            out_seeds[wt_dir_cnt] = seed;
                            wt_dir_cnt++;
                        }
                    }
                }
            }
            if (done) break;
            clus = fat_get(clus);
        }
    }
    return wt_dir_cnt;
}

static void scan_wt_dir_wavs(uint32_t dir_clus, uint32_t path_hash_seed,
                             elz_sd_wt_entry_t* out_entries, int max_entries, int* io_count,
                             uint32_t* out_sub_clus, uint32_t* out_sub_hash, int max_subs, int* io_sub_cnt) {
    fat_lfn_state_t lfn;
    memset(&lfn, 0, sizeof(lfn));
    char short_buf[16];

    uint32_t clus = dir_clus;
    for (int hop = 0; hop < 64 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                const uint8_t* de = g_dir_scan_buf + off;
                uint8_t first = de[0];
                if (first == 0x00u) return;
                if (first == 0xE5u) { lfn.valid = 0u; continue; }
                uint8_t attr = de[11];
                if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }

                const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                if (attr & 0x08u) continue; /* Volume label */
                if (attr & 0x06u) continue; /* Hidden / System */
                if (nm[0] == '.' || nm[0] == '\0') continue; /* Skip ., .., ._AppleDouble, .DS_Store */

                uint32_t fclus = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                if (attr & 0x10u) {
                    /* Subdirectory: queue for next-depth scan (up to 2 subfolder levels deep!) */
                    if (out_sub_clus && io_sub_cnt && *io_sub_cnt < max_subs && fclus >= 2u) {
                        uint32_t sh = fnv1a_update_ci(path_hash_seed, nm);
                        sh = fnv1a_update_ci(sh, "/");
                        out_sub_clus[*io_sub_cnt] = fclus;
                        out_sub_hash[*io_sub_cnt] = sh;
                        (*io_sub_cnt)++;
                    }
                    continue;
                }

                uint32_t fsize = rd32(de + 28u);
                if (fclus < 2u || fsize < 64u || fsize > 7340032u) continue;
                if (!ends_with_wav_ci_c(nm)) continue;
                if (*io_count >= max_entries) continue;

                elz_sd_wt_entry_t* e = &out_entries[*io_count];
                clean_wt_name_c(e->name, (const uint8_t*)nm, 139u);
                if (!e->name[0]) { e->name[0] = 'W'; e->name[1] = 'T'; e->name[2] = '\0'; }
                e->file_size  = fsize;
                e->dir_handle = fclus;
                e->name_hash  = fnv1a_update_ci(path_hash_seed, nm);
                (*io_count)++;
            }
        }
        clus = fat_get(clus);
    }
}

/* Static subdir BFS queues (in .far DDR2, zero C6748 stack bloat!) */
static uint32_t g_wt_sub1_clus[64];
static uint32_t g_wt_sub1_hash[64];
static uint32_t g_wt_sub2_clus[96];
static uint32_t g_wt_sub2_hash[96];

int elz_sd_list_user_wt_wavs(elz_sd_wt_entry_t* out_entries, int max_entries,
                             int* out_count, uint32_t* out_sig_hash) {
    if (out_count)    *out_count    = 0;
    if (out_sig_hash) *out_sig_hash = 0u;
    if (!g_sd.ready || !out_entries || max_entries <= 0) return -1;

    uint32_t wt_dirs[8];
    uint32_t wt_seeds[8];
    int wt_dir_cnt = collect_wt_root_dirs(wt_dirs, wt_seeds, 8);
    if (wt_dir_cnt == 0) return 0;

    /* Pass 2: Scan each matching library folder + up to 2 subfolder levels cleanly! */
    int cnt = 0;
    int sub1_cnt = 0;
    int sub2_cnt = 0;
    for (int d = 0; d < wt_dir_cnt && cnt < max_entries; d++) {
        scan_wt_dir_wavs(wt_dirs[d], wt_seeds[d], out_entries, max_entries, &cnt,
                         g_wt_sub1_clus, g_wt_sub1_hash, 64, &sub1_cnt);
    }
    for (int sb = 0; sb < sub1_cnt && cnt < max_entries; sb++) {
        scan_wt_dir_wavs(g_wt_sub1_clus[sb], g_wt_sub1_hash[sb], out_entries, max_entries, &cnt,
                         g_wt_sub2_clus, g_wt_sub2_hash, 96, &sub2_cnt);
    }
    for (int sb = 0; sb < sub2_cnt && cnt < max_entries; sb++) {
        scan_wt_dir_wavs(g_wt_sub2_clus[sb], g_wt_sub2_hash[sb], out_entries, max_entries, &cnt,
                         0, 0, 0, 0);
    }

    /* Deterministic lexicographical insertion sort (keeps patch indices stable across reboots!) */
    for (int i = 1; i < cnt; i++) {
        elz_sd_wt_entry_t key = out_entries[i];
        int j = i - 1;
        while (j >= 0) {
            int cmp = strcmp(out_entries[j].name, key.name);
            if (cmp < 0 || (cmp == 0 && out_entries[j].name_hash <= key.name_hash)) break;
            out_entries[j + 1] = out_entries[j];
            j--;
        }
        out_entries[j + 1] = key;
    }

    uint32_t sig = fnv1a_update_u32(2166136261u, (uint32_t)cnt);
    for (int i = 0; i < cnt; i++) {
        sig = fnv1a_update_u32(sig, out_entries[i].name_hash);
        sig = fnv1a_update_u32(sig, out_entries[i].file_size);
    }
    if (out_count)    *out_count    = cnt;
    if (out_sig_hash) *out_sig_hash = sig;
    return 0;
}

int elz_sd_read_user_wt_wav(const elz_sd_wt_entry_t* entry, void* dst, uint32_t max_bytes, uint32_t* out_size) {
    if (!g_sd.ready || !entry || !dst || entry->dir_handle < 2u) return -1;
    if (entry->file_size < 64u || entry->file_size > max_bytes) return -2;
    if (sd_read_file_range(entry->dir_handle, entry->file_size, 0u, dst, entry->file_size) != 0) return -3;
    if (out_size) *out_size = entry->file_size;
    return 0;
}

/* ==================== VELOCITY-LAYERED SD / SFZ MULTISAMPLER SCANNER ==================== */

static int ends_with_sfz_ci_c(const char* s) {
    int n = 0;
    while (s[n]) n++;
    if (n < 5) return 0;
    return (s[n - 4] == '.') &&
           (s[n - 3] == 's' || s[n - 3] == 'S') &&
           (s[n - 2] == 'f' || s[n - 2] == 'F') &&
           (s[n - 1] == 'z' || s[n - 1] == 'Z');
}

static int is_ms_root_folder_name(const char* nm) {
    return str_eq_ci_c(nm, "MULTISAMPLES") ||
           str_eq_ci_c(nm, "MULTISAMPLE") ||
           str_eq_ci_c(nm, "MS");
}

int elz_sd_list_multisample_insts(elz_sd_ms_inst_t* out_insts, int max_insts, int* out_count) {
    if (out_count) *out_count = 0;
    if (!g_sd.ready || !out_insts || max_insts <= 0) return -1;

    uint32_t ms_roots[3];
    int ms_root_cnt = 0;

    fat_lfn_state_t lfn;
    memset(&lfn, 0, sizeof(lfn));
    char short_buf[16];

    /* Pass 1: Find /MultiSamples/ (or /MULTISAMPLE/ or /MS/) in SD root */
    uint32_t clus = g_sd.root_clus;
    for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        int done = 0;
        for (uint32_t s = 0u; s < g_sd.sec_per_clus && !done; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return -2;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                const uint8_t* de = g_dir_scan_buf + off;
                uint8_t first = de[0];
                if (first == 0x00u) { done = 1; break; }
                if (first == 0xE5u) { lfn.valid = 0u; continue; }
                uint8_t attr = de[11];
                if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }
                const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                if ((attr & 0x10u) == 0u || (attr & 0x0Eu) != 0u) continue;
                if (is_ms_root_folder_name(nm) && ms_root_cnt < 3) {
                    uint32_t dc = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                    if (dc >= 2u) ms_roots[ms_root_cnt++] = dc;
                }
            }
        }
        if (done) break;
        clus = fat_get(clus);
    }

    if (ms_root_cnt == 0) return 0;

    /* Pass 2: List instrument subfolders inside /MultiSamples/ */
    int cnt = 0;
    for (int r = 0; r < ms_root_cnt && cnt < max_insts; r++) {
        memset(&lfn, 0, sizeof(lfn));
        clus = ms_roots[r];
        for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
            uint32_t base = clus_to_lba(clus);
            int done = 0;
            for (uint32_t s = 0u; s < g_sd.sec_per_clus && !done; s++) {
                if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return -3;
                for (uint32_t off = 0u; off < 512u; off += 32u) {
                    const uint8_t* de = g_dir_scan_buf + off;
                    uint8_t first = de[0];
                    if (first == 0x00u) { done = 1; break; }
                    if (first == 0xE5u) { lfn.valid = 0u; continue; }
                    uint8_t attr = de[11];
                    if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }
                    const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                    if ((attr & 0x10u) == 0u || (attr & 0x0Eu) != 0u) continue;
                    if (nm[0] == '.' || nm[0] == '\0') continue;
                    uint32_t dc = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                    if (dc >= 2u && cnt < max_insts) {
                        clean_wt_name_c(out_insts[cnt].name, (const uint8_t*)nm, 139u);
                        if (!out_insts[cnt].name[0]) { out_insts[cnt].name[0] = 'M'; out_insts[cnt].name[1] = 'S'; out_insts[cnt].name[2] = '\0'; }
                        out_insts[cnt].dir_handle = dc;
                        cnt++;
                    }
                }
            }
            if (done) break;
            clus = fat_get(clus);
        }
    }

    /* Deterministic alphabetical sort */
    for (int i = 1; i < cnt; i++) {
        elz_sd_ms_inst_t key = out_insts[i];
        int j = i - 1;
        while (j >= 0 && strcmp(out_insts[j].name, key.name) > 0) {
            out_insts[j + 1] = out_insts[j];
            j--;
        }
        out_insts[j + 1] = key;
    }
    if (out_count) *out_count = cnt;
    return 0;
}

static void scan_ms_folder_files(uint32_t dir_clus, elz_sd_ms_file_t* out_files, int max_files,
                                 int* io_cnt, uint32_t* out_sub_clus, int max_subs, int* io_sub_cnt) {
    fat_lfn_state_t lfn;
    memset(&lfn, 0, sizeof(lfn));
    char short_buf[16];

    uint32_t clus = dir_clus;
    for (int hop = 0; hop < 64 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                const uint8_t* de = g_dir_scan_buf + off;
                uint8_t first = de[0];
                if (first == 0x00u) return;
                if (first == 0xE5u) { lfn.valid = 0u; continue; }
                uint8_t attr = de[11];
                if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }
                const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                if (attr & 0x0Eu) continue;
                if (nm[0] == '.' || nm[0] == '\0') continue;

                uint32_t fc = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                if (attr & 0x10u) {
                    if (out_sub_clus && io_sub_cnt && *io_sub_cnt < max_subs && fc >= 2u) {
                        out_sub_clus[(*io_sub_cnt)++] = fc;
                    }
                    continue;
                }

                uint32_t fsz = rd32(de + 28u);
                int is_sfz = ends_with_sfz_ci_c(nm);
                int is_wav = ends_with_wav_ci_c(nm);
                if (!is_sfz && !is_wav) continue;
                uint32_t max_fsz = is_sfz ? 1048576u : 67108864u; /* Up to 64 MiB per streamed studio WAV! */
                if (fc < 2u || fsz < 16u || fsz > max_fsz) continue;
                if (*io_cnt >= max_files) continue;

                elz_sd_ms_file_t* mf = &out_files[*io_cnt];
                int pi = 0;
                while (nm[pi] && pi < 63) { mf->filename[pi] = nm[pi]; pi++; }
                mf->filename[pi] = '\0';
                mf->file_size   = fsz;
                mf->file_handle = fc;
                mf->is_sfz      = (uint8_t)(is_sfz ? 1u : 0u);
                (*io_cnt)++;
            }
        }
        clus = fat_get(clus);
    }
}

int elz_sd_list_multisample_files(const elz_sd_ms_inst_t* inst, elz_sd_ms_file_t* out_files,
                                  int max_files, int* out_count) {
    if (out_count) *out_count = 0;
    if (!g_sd.ready || !inst || !out_files || max_files <= 0 || inst->dir_handle < 2u) return -1;
    int cnt = 0;
    uint32_t subs[8];
    int sub_cnt = 0;
    scan_ms_folder_files(inst->dir_handle, out_files, max_files, &cnt, subs, 8, &sub_cnt);
    /* Also scan 1-level subfolders (e.g. standard SFZ `Samples/` subfolder!) */
    for (int s = 0; s < sub_cnt && cnt < max_files; s++) {
        scan_ms_folder_files(subs[s], out_files, max_files, &cnt, 0, 0, 0);
    }
    if (out_count) *out_count = cnt;
    return 0;
}

int elz_sd_read_multisample_file(const elz_sd_ms_file_t* file, void* dst, uint32_t max_bytes, uint32_t* out_size) {
    if (!g_sd.ready || !file || !dst || file->file_handle < 2u) return -1;
    if (file->file_size < 16u || file->file_size > max_bytes) return -2;
    if (sd_read_file_range(file->file_handle, file->file_size, 0u, dst, file->file_size) != 0) return -3;
    if (out_size) *out_size = file->file_size;
    return 0;
}

int elz_sd_read_multisample_chunk(const elz_sd_ms_file_t* file, uint32_t byte_offset,
                                  void* dst, uint32_t num_bytes, uint32_t* out_read) {
    if (out_read) *out_read = 0u;
    if (!g_sd.ready || !file || !dst || file->file_handle < 2u) return -1;
    if (byte_offset >= file->file_size || num_bytes == 0u) return 0;

    uint32_t to_read = file->file_size - byte_offset;
    if (to_read > num_bytes) to_read = num_bytes;

    uint32_t clus_bytes = g_sd.sec_per_clus * 512u;
    if (clus_bytes == 0u) return -2;

    uint32_t want_cidx = byte_offset / clus_bytes;
    uint32_t in_clus   = byte_offset % clus_bytes;

    /* Find or allocate a cached FAT32 cluster-walk cursor for this file (O(1) sequential hops!) */
    int slot = -1;
    int lru  = 0;
    uint32_t oldest = 0xFFFFFFFFu;
    for (int i = 0; i < 16; i++) {
        if (g_ms_cursors[i].first_clus == file->file_handle &&
            g_ms_cursors[i].file_size  == file->file_size) {
            slot = i;
            break;
        }
        if (g_ms_cursors[i].first_clus == 0u) {
            lru = i;
            oldest = 0u;
        } else if (g_ms_cursors[i].age < oldest) {
            oldest = g_ms_cursors[i].age;
            lru = i;
        }
    }
    if (slot < 0) {
        slot = lru;
        g_ms_cursors[slot].first_clus = file->file_handle;
        g_ms_cursors[slot].file_size  = file->file_size;
        g_ms_cursors[slot].cur_clus   = file->file_handle;
        g_ms_cursors[slot].cur_cidx   = 0u;
    }
    sd_ms_cursor_t* cur = &g_ms_cursors[slot];
    cur->age = ++g_ms_cursor_age;

    if (want_cidx < cur->cur_cidx || cur->cur_clus < 2u || cur->cur_clus >= 0x0FFFFFF8u) {
        cur->cur_clus = cur->first_clus;
        cur->cur_cidx = 0u;
    }
    while (cur->cur_cidx < want_cidx) {
        uint32_t nxt = fat_get(cur->cur_clus);
        if (nxt < 2u || nxt >= 0x0FFFFFF8u) return -3;
        cur->cur_clus = nxt;
        cur->cur_cidx++;
    }

    uint8_t* outp = (uint8_t*)dst;
    uint32_t rem  = to_read;
    uint32_t clus = cur->cur_clus;
    uint32_t cidx = cur->cur_cidx;

    while (rem > 0u && clus >= 2u && clus < 0x0FFFFFF8u) {
        uint32_t base = clus_to_lba(clus);
        uint32_t s    = in_clus >> 9;
        uint32_t boff = in_clus & 511u;
        in_clus = 0u;
        for (; s < g_sd.sec_per_clus && rem > 0u; s++) {
            if (boff == 0u && rem >= 512u && (((uintptr_t)outp & 3u) == 0u)) {
                if (sd_read_sec(base + s, outp) != 0) {
                    cur->cur_clus = clus; cur->cur_cidx = cidx;
                    if (out_read) *out_read = to_read - rem;
                    return -4;
                }
                outp += 512u;
                rem  -= 512u;
            } else {
                if (sd_read_sec(base + s, g_sec_buf) != 0) {
                    cur->cur_clus = clus; cur->cur_cidx = cidx;
                    if (out_read) *out_read = to_read - rem;
                    return -4;
                }
                uint32_t avail = 512u - boff;
                uint32_t n = (rem < avail) ? rem : avail;
                memcpy(outp, g_sec_buf + boff, n);
                outp += n;
                rem  -= n;
                boff = 0u;
            }
        }
        if (rem > 0u) {
            uint32_t nxt = fat_get(clus);
            if (nxt < 2u || nxt >= 0x0FFFFFF8u) break;
            clus = nxt;
            cidx++;
        }
    }

    cur->cur_clus = clus;
    cur->cur_cidx = cidx;
    if (out_read) *out_read = to_read - rem;
    return 0;
}

static void make_83_dir_name_c(const char* src, char out11[11]) {
    for (int i = 0; i < 11; i++) out11[i] = ' ';
    int o = 0;
    for (int i = 0; src && src[i] && o < 8; i++) {
        char c = src[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
            out11[o++] = c;
        } else if (c == ' ') {
            out11[o++] = '_';
        }
    }
    if (o == 0) { out11[0] = 'M'; out11[1] = 'L'; out11[2] = 'T'; }
}

static void make_83_file_name_c(const char* src, char out11[11]) {
    for (int i = 0; i < 11; i++) out11[i] = ' ';
    if (!src) return;
    int dot = -1, len = 0;
    while (src[len]) { if (src[len] == '.') dot = len; len++; }
    int base_end = (dot >= 0) ? dot : len;
    int o = 0;
    for (int i = 0; i < base_end && o < 8; i++) {
        char c = src[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') out11[o++] = c;
    }
    if (dot >= 0) {
        int eo = 8;
        for (int i = dot + 1; i < len && eo < 11; i++) {
            char c = src[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out11[eo++] = c;
        }
    }
}

static uint32_t sd_find_subdir_lfn_ci(uint32_t parent_clus, const char* target_name, int match_ms_root) {
    fat_lfn_state_t lfn;
    memset(&lfn, 0, sizeof(lfn));
    char short_buf[16];
    uint32_t clus = parent_clus;
    for (int hop = 0; hop < 32 && clus >= 2u && clus < 0x0FFFFFF8u; hop++) {
        uint32_t base = clus_to_lba(clus);
        for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
            if (sd_read_sec(base + s, g_dir_scan_buf) != 0) return 0u;
            for (uint32_t off = 0u; off < 512u; off += 32u) {
                const uint8_t* de = g_dir_scan_buf + off;
                uint8_t first = de[0];
                if (first == 0x00u) return 0u;
                if (first == 0xE5u) { lfn.valid = 0u; continue; }
                uint8_t attr = de[11];
                if (attr == 0x0Fu) { lfn_feed_entry(&lfn, de); continue; }
                const char* nm = lfn_resolve_name(&lfn, de, short_buf);
                if ((attr & 0x10u) == 0u || (attr & 0x0Eu) != 0u) continue;
                int matched = match_ms_root ? is_ms_root_folder_name(nm) : str_eq_ci_c(nm, target_name);
                if (matched) {
                    uint32_t dc = ((uint32_t)rd16(de + 20u) << 16) | (uint32_t)rd16(de + 26u);
                    if (dc >= 2u) return dc;
                }
            }
        }
        clus = fat_get(clus);
    }
    return 0u;
}

static uint32_t sd_ensure_subdir_in_dir(uint32_t parent_clus, const char* lfn_name, const char name11[11]) {
    uint32_t existing = sd_find_subdir_lfn_ci(parent_clus, lfn_name, 0);
    if (existing >= 2u) return existing;

    uint32_t dlba = 0u, doff = 0u, dclus = 0u, dsize = 0u;
    uint32_t flba = 0u, foff = 0u, last_clus = parent_clus;
    if (find_entry_in_dir(parent_clus, name11, 1, &dlba, &doff, &dclus, &dsize, &flba, &foff, &last_clus) == 0 && dclus >= 2u) {
        return dclus;
    }
    if (flba == 0u) {
        uint32_t ext_c = sd_extend_dir_cluster(last_clus);
        if (ext_c < 2u) return 0u;
        flba = clus_to_lba(ext_c);
        foff = 0u;
    }

    /* Allocate and format new subdirectory cluster with valid '.' and '..' entries */
    uint32_t new_c = fat_alloc_cluster(g_alloc_hint);
    if (new_c < 2u) return 0u;
    uint32_t base = clus_to_lba(new_c);
    for (uint32_t s = 0u; s < g_sd.sec_per_clus; s++) {
        memset(g_sec_buf, 0, 512u);
        if (s == 0u) {
            /* '.' entry */
            memset(g_sec_buf, ' ', 11u);
            g_sec_buf[0]  = '.';
            g_sec_buf[11] = 0x10u;
            wr16(g_sec_buf + 20, (uint16_t)(new_c >> 16));
            wr16(g_sec_buf + 26, (uint16_t)(new_c & 0xFFFFu));
            /* '..' entry (FAT32 spec: 0 when parent is root directory!) */
            uint32_t p_ref = (parent_clus == g_sd.root_clus) ? 0u : parent_clus;
            memset(g_sec_buf + 32, ' ', 11u);
            g_sec_buf[32] = '.'; g_sec_buf[33] = '.';
            g_sec_buf[43] = 0x10u;
            wr16(g_sec_buf + 52, (uint16_t)(p_ref >> 16));
            wr16(g_sec_buf + 58, (uint16_t)(p_ref & 0xFFFFu));
        }
        if (sd_write_sec(base + s, g_sec_buf) != 0) {
            fat_free_chain(new_c);
            return 0u;
        }
    }
    if (fat_flush() != 0) { fat_free_chain(new_c); return 0u; }

    /* Atomically add directory entry in parent_clus */
    if (sd_read_sec(flba, g_sec_buf) != 0) { fat_free_chain(new_c); return 0u; }
    uint8_t* de = g_sec_buf + foff;
    memset(de, 0, 32u);
    for (int i = 0; i < 11; i++) de[i] = (uint8_t)name11[i];
    de[11] = 0x10u; /* Subdirectory attribute */
    wr16(de + 20, (uint16_t)(new_c >> 16));
    wr16(de + 26, (uint16_t)(new_c & 0xFFFFu));
    if (sd_write_sec(flba, g_sec_buf) != 0) { fat_free_chain(new_c); return 0u; }
    return new_c;
}

int elz_sd_save_multisample_file(const char* inst_name, const char* filename,
                                 const void* src, uint32_t size) {
    if (!g_sd.ready || !inst_name || !filename || !src) return -1;

    /* 1. Reuse existing /MultiSamples/, /MULTISAMPLE/, or /MS/ root folder, else create /MS/ */
    uint32_t ms_root = sd_find_subdir_lfn_ci(g_sd.root_clus, 0, 1);
    if (ms_root < 2u) {
        ms_root = sd_ensure_subdir_in_dir(g_sd.root_clus, "MS", "MS         ");
        if (ms_root < 2u) return -2;
    }

    /* 2. Ensure clean 8.3 instrument folder inside ms_root */
    char inst11[11];
    make_83_dir_name_c(inst_name, inst11);
    uint32_t inst_clus = sd_ensure_subdir_in_dir(ms_root, inst_name, inst11);
    if (inst_clus < 2u) return -3;

    /* 3. Write clean 8.3 file (e.g. INSTR.SFZ, Z01.WAV) inside inst_clus */
    char file11[11];
    make_83_file_name_c(filename, file11);
    return sd_write_file_in_dir(inst_clus, file11, src, size);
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
