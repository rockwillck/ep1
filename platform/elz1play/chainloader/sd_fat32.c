/*
 * Read-only polled MMCSD0 (0x01C40000) + FAT32 loader for Sonicware ELZ_1 play (C6748).
 * Strictly READ-ONLY: issues zero write/erase commands to SD or Flash.
 *
 * Verified ELZ_1 play clocks & pinmux:
 *   - MMCSD0 input clock = 228 MHz (PLL0_SYSCLK2)
 *   - Init clock (~398.6 kHz): DIV4=1 (0x0200), CLKRT=142 (0x8E) -> MMCCLK = 0x038E
 *   - Data clock (~19.0 MHz):  DIV4=0,          CLKRT=5   (0x05) -> MMCCLK = 0x0105
 *   - PINMUX10 = 0x88222222 (GP4[0] CD active-low, GP4[1] in, MMCSD0_DAT3..0/CMD/CLK)
 *   - PSC0 module 5 enabled
 */

#include "sd_fat32.h"
#include "elz_bin_hdr.h"

#define REG32(a) (*(volatile uint32_t *)(a))

/* SYSCFG0 & PSC0 */
#define KICK0R          REG32(0x01C14038u)
#define KICK1R          REG32(0x01C1403Cu)
#define PINMUX10        REG32(0x01C14148u)

#define PSC0_PTCMD      REG32(0x01C10120u)
#define PSC0_PTSTAT     REG32(0x01C10128u)
#define PSC0_MDSTAT(m)  REG32(0x01C10800u + 4u * (m))
#define PSC0_MDCTL(m)   REG32(0x01C10A00u + 4u * (m))

/* GPIO4/5 (pair 2) for SD CD GP4[0] */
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
#define MMCCMD          REG32(0x01C40030u)
#define MMCARGHL        REG32(0x01C40034u)
#define MMCRSP67        REG32(0x01C40044u)
#define MMCFIFOCTL      REG32(0x01C40074u)

/* MMCST0 bits */
#define ST0_DATDNE      (1u << 0)
#define ST0_BSYDNE      (1u << 1)
#define ST0_RSPDNE      (1u << 2)
#define ST0_TOUTRD      (1u << 3)
#define ST0_TOUTRS      (1u << 4)
#define ST0_CRCWR       (1u << 5)
#define ST0_CRCRD       (1u << 6)
#define ST0_CRCRS       (1u << 7)
#define ST0_DRRDY       (1u << 10)

static void sd_delay_us(uint32_t us) {
    volatile uint32_t i = us * 30u;
    while (i-- > 0u) {}
}

static void sd_delay_ms(uint32_t ms) {
    while (ms--) sd_delay_us(1000u);
}

static void mmc_set_clk(uint32_t div4, uint32_t clkrt) {
    /* Disable clock first */
    MMCCLK = 0u;
    sd_delay_us(20u);
    uint32_t v = (clkrt & 0xFFu) | (div4 ? 0x0200u : 0u);
    MMCCLK = v;
    sd_delay_us(10u);
    MMCCLK = v | 0x0100u; /* CLKEN = 1 */
    /* Wait until MMCST1.CLKSTP (bit 1) clears */
    for (volatile uint32_t g = 0; g < 100000u && (MMCST1 & 2u); g++) {}
    sd_delay_us(50u);
}

static int mmc_send_cmd(sd_fat32_t *ctx, uint32_t cmd_word, uint32_t arg, int ignore_crc) {
    (void)MMCST0; /* clear stale status */
    MMCNBLK  = 0u;
    MMCARGHL = arg;
    MMCCMD   = cmd_word;

    uint32_t seen = 0u;
    for (uint32_t t = 0; t < 2000000u; t++) {
        uint32_t st = MMCST0;
        seen |= st;
        if (st & ST0_TOUTRS) {
            ctx->last_mmcst0 = seen;
            return -1;
        }
        if (!ignore_crc && (st & ST0_CRCRS)) {
            ctx->last_mmcst0 = seen;
            return -2;
        }
        if (seen & ST0_RSPDNE) {
            ctx->last_mmcst0 = seen;
            return 0;
        }
    }
    ctx->last_mmcst0 = seen;
    return -3;
}

int sd_init(sd_fat32_t *ctx) {
    ctx->initialized = 0;
    ctx->is_sdhc = 0;
    ctx->rca = 0;
    ctx->last_mmcst0 = 0;

    /* 1. Unlock SYSCFG0 & mux MMCSD0 + GP4[0..1] */
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;
    PINMUX10 = 0x88222222u;

    /* Check card detect GP4[0] (active low: 0 = present) */
    if ((GPIO_IN_45 & 1u) != 0u) {
        return SD_ERR_NOCARD;
    }

    /* 2. Enable PSC0 module 5 (MMCSD0) */
    if ((PSC0_MDSTAT(5u) & 0x3Fu) != 3u) {
        PSC0_MDCTL(5u) = (PSC0_MDCTL(5u) & ~0x1Fu) | 3u;
        PSC0_PTCMD = 1u;
        for (volatile uint32_t g = 0; g < 1000000u && (PSC0_PTSTAT & 1u); g++) {}
        for (volatile uint32_t g = 0; g < 1000000u && ((PSC0_MDSTAT(5u) & 0x3Fu) != 3u); g++) {}
    }

    /* 3. Reset controller & set 398.6 kHz identification clock */
    MMCCTL = 0x0003u; /* DATRST | CMDRST */
    MMCCLK = 0x0000u;
    MMCCTL = 0x0003u;
    MMCTOR = 0x0003FFFFu;
    MMCTOD = 0x0000FFFFu;
    MMCIM  = 0x00000000u;
    MMCCTL = 0x0000u; /* release reset, 1-bit bus width */
    mmc_set_clk(1u, 142u); /* 228 MHz / (4 * 143) = 398.6 kHz */
    sd_delay_ms(5u);

    /* 4. CMD0 GO_IDLE_STATE with INITCK (80 clock cycles) */
    if (mmc_send_cmd(ctx, 0x00004800u, 0u, 1) != 0) {
        return SD_ERR_CMD0;
    }
    sd_delay_ms(5u);

    /* 5. CMD8 SEND_IF_COND (0x1AA) */
    int sd_v2 = 0;
    if (mmc_send_cmd(ctx, 0x00000A08u, 0x000001AAu, 0) == 0) {
        if ((MMCRSP67 & 0xFFu) == 0xAAu) {
            sd_v2 = 1;
        }
    }

    /* 6. ACMD41 SD_SEND_OP_COND loop (up to 2000 tries x 1 ms = 2 s) */
    uint32_t ocr = 0u;
    int ready = 0;
    uint32_t acmd41_arg = sd_v2 ? 0x40FF8000u : 0x00FF8000u;
    for (int tries = 0; tries < 2000; tries++) {
        if (mmc_send_cmd(ctx, 0x00000A37u, 0u, 0) != 0) {
            sd_delay_ms(1u);
            continue;
        }
        if (mmc_send_cmd(ctx, 0x00000E29u, acmd41_arg, 1) != 0) {
            sd_delay_ms(1u);
            continue;
        }
        ocr = MMCRSP67;
        if (ocr & 0x80000000u) {
            ready = 1;
            break;
        }
        sd_delay_ms(1u);
    }
    if (!ready) {
        return SD_ERR_ACMD41;
    }
    ctx->is_sdhc = (int)((ocr >> 30) & 1u);

    /* 7. CMD2 ALL_SEND_CID (R2) */
    if (mmc_send_cmd(ctx, 0x00000C02u, 0u, 1) != 0) {
        return SD_ERR_CMD2;
    }

    /* 8. CMD3 SEND_RELATIVE_ADDR (R6/R1) */
    if (mmc_send_cmd(ctx, 0x00000A03u, 0u, 0) != 0) {
        return SD_ERR_CMD3;
    }
    ctx->rca = MMCRSP67 & 0xFFFF0000u;

    /* 9. CMD7 SELECT_CARD (R1b) */
    if (mmc_send_cmd(ctx, 0x00000B07u, ctx->rca, 0) != 0) {
        return SD_ERR_CMD7;
    }
    sd_delay_ms(2u);

    /* 10. CMD16 SET_BLOCKLEN = 512 for non-SDHC cards */
    if (!ctx->is_sdhc) {
        (void)mmc_send_cmd(ctx, 0x00000A10u, 512u, 0);
    }

    /* 11. Bump clock to ~19.0 MHz (DIV4=0, CLKRT=5: 228 MHz / 12 = 19.0 MHz) in rock-solid 1-bit mode */
    mmc_set_clk(0u, 5u);

    ctx->initialized = 1;
    return SD_OK;
}

int sd_read_sector(sd_fat32_t *ctx, uint32_t lba, uint8_t *buf512) {
    if (!ctx->initialized) return SD_ERR_READ;

    /* Reset RX FIFO, FIFODIR=0 (read), FIFOLEV=1 (64 bytes = 16 words per DRRDY) */
    MMCFIFOCTL = 1u;
    MMCFIFOCTL = 0u;
    MMCFIFOCTL = 4u;

    MMCBLEN = 512u;
    MMCNBLK = 1u;
    (void)MMCST0; /* clear stale bits */

    uint32_t arg = ctx->is_sdhc ? lba : (lba << 9);
    MMCARGHL = arg;
    /* CMD17 READ_SINGLE_BLOCK: DCLR(0x8000) | WDATX(0x2000) | RSPFMT=01(0x0200) | 17 (DTRW=0 read, DMATRIG=0 CPU) */
    MMCCMD = 0x0000A211u;

    uint32_t words_read = 0u;
    uint32_t seen = 0u;
    uint32_t *dst32 = (uint32_t *)buf512;

    for (uint32_t t = 0; t < 4000000u; t++) {
        uint32_t st = MMCST0;
        seen |= st;
        if (st & (ST0_TOUTRD | ST0_TOUTRS | ST0_CRCRD | ST0_CRCRS)) {
            ctx->last_mmcst0 = seen;
            return SD_ERR_READ;
        }
        if (st & ST0_DRRDY) {
            for (int k = 0; k < 16 && words_read < 128u; k++) {
                dst32[words_read++] = MMCDRR;
            }
        }
        if (words_read >= 128u && (seen & ST0_DATDNE)) {
            ctx->last_mmcst0 = seen;
            return SD_OK;
        }
    }
    ctx->last_mmcst0 = seen;
    return SD_ERR_READ;
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static int is_fat32_vbr(const uint8_t *sec) {
    if (rd16(sec + 510) != 0xAA55u) return 0;
    if (rd16(sec + 11) != 512u) return 0;
    if (sec[13] == 0u) return 0; /* sec_per_clus */
    if (rd16(sec + 22) != 0u) return 0; /* FATSz16 must be 0 for FAT32 */
    if (rd32(sec + 36) == 0u) return 0; /* FATSz32 must be non-zero */
    if (rd32(sec + 44) < 2u) return 0;  /* RootClus >= 2 */
    return 1;
}

static uint8_t g_sec_buf[512] __attribute__((aligned(8)));
static uint8_t g_fat_buf[512] __attribute__((aligned(8)));
static uint32_t g_fat_cached_lba = 0xFFFFFFFFu;

int fat32_mount(sd_fat32_t *ctx) {
    g_fat_cached_lba = 0xFFFFFFFFu;
    if (sd_read_sector(ctx, 0u, g_sec_buf) != SD_OK) {
        return SD_ERR_READ;
    }

    uint32_t part_lba = 0u;
    if (is_fat32_vbr(g_sec_buf)) {
        part_lba = 0u;
    } else if (rd16(g_sec_buf + 510) == 0xAA55u) {
        /* Scan MBR 4 partition entries for FAT32 (0x0B or 0x0C) or any valid partition */
        int found = 0;
        for (int i = 0; i < 4; i++) {
            const uint8_t *pe = g_sec_buf + 446 + i * 16;
            uint8_t ptype = pe[4];
            uint32_t plba = rd32(pe + 8);
            if ((ptype == 0x0Bu || ptype == 0x0Cu || ptype == 0x0Eu || ptype == 0x07u) && plba != 0u) {
                part_lba = plba;
                found = 1;
                break;
            }
        }
        if (!found) {
            /* Fallback: take first non-zero partition */
            for (int i = 0; i < 4; i++) {
                const uint8_t *pe = g_sec_buf + 446 + i * 16;
                uint32_t plba = rd32(pe + 8);
                if (pe[4] != 0u && plba != 0u) {
                    part_lba = plba;
                    found = 1;
                    break;
                }
            }
        }
        if (!found) return SD_ERR_NO_FAT32;
        if (sd_read_sector(ctx, part_lba, g_sec_buf) != SD_OK) {
            return SD_ERR_READ;
        }
        if (!is_fat32_vbr(g_sec_buf)) {
            return SD_ERR_NO_FAT32;
        }
    } else {
        return SD_ERR_NO_FAT32;
    }

    uint32_t rsvd = rd16(g_sec_buf + 14);
    uint32_t nfats = g_sec_buf[16];
    uint32_t fatsz = rd32(g_sec_buf + 36);
    ctx->part_lba     = part_lba;
    ctx->sec_per_clus = g_sec_buf[13];
    ctx->fat_lba      = part_lba + rsvd;
    ctx->data_lba     = ctx->fat_lba + nfats * fatsz;
    ctx->root_clus    = rd32(g_sec_buf + 44);
    return SD_OK;
}

static uint32_t clus_to_lba(const sd_fat32_t *ctx, uint32_t clus) {
    return ctx->data_lba + (clus - 2u) * ctx->sec_per_clus;
}

static int fat32_next_clus(sd_fat32_t *ctx, uint32_t clus, uint32_t *out_next) {
    uint32_t fat_sec = ctx->fat_lba + (clus >> 7); /* 128 FAT32 entries per 512B sector */
    uint32_t fat_off = (clus & 127u) << 2;
    if (g_fat_cached_lba != fat_sec) {
        if (sd_read_sector(ctx, fat_sec, g_fat_buf) != SD_OK) {
            return SD_ERR_READ;
        }
        g_fat_cached_lba = fat_sec;
    }
    *out_next = rd32(g_fat_buf + fat_off) & 0x0FFFFFFFu;
    return SD_OK;
}

uint32_t crc32_ieee(const uint8_t *data, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

int fat32_load_elzboot(sd_fat32_t *ctx, const char name11[11],
                       uint32_t *out_load, uint32_t *out_entry, uint32_t *out_size) {
    uint32_t clus = ctx->root_clus;
    uint32_t file_clus = 0u;
    uint32_t file_size = 0u;
    int found = 0;

    /* 1. Scan root directory cluster chain */
    for (int guard = 0; guard < 1024 && clus >= 2u && clus < 0x0FFFFFF8u && !found; guard++) {
        uint32_t base_lba = clus_to_lba(ctx, clus);
        for (uint32_t s = 0; s < ctx->sec_per_clus && !found; s++) {
            if (sd_read_sector(ctx, base_lba + s, g_sec_buf) != SD_OK) {
                return SD_ERR_READ;
            }
            for (uint32_t off = 0; off < 512u; off += 32u) {
                const uint8_t *e = g_sec_buf + off;
                if (e[0] == 0x00u) {
                    guard = 9999; /* end of directory */
                    break;
                }
                if (e[0] == 0xE5u) continue;
                uint8_t attr = e[11];
                if (attr == 0x0Fu || (attr & 0x18u)) continue; /* skip LFN, vol label, dir */
                int match = 1;
                for (int k = 0; k < 11; k++) {
                    if ((char)e[k] != name11[k]) { match = 0; break; }
                }
                if (match) {
                    file_clus = ((uint32_t)rd16(e + 20) << 16) | (uint32_t)rd16(e + 26);
                    file_size = rd32(e + 28);
                    found = 1;
                    break;
                }
            }
        }
        if (!found) {
            if (fat32_next_clus(ctx, clus, &clus) != SD_OK) return SD_ERR_READ;
        }
    }

    if (!found) return SD_ERR_NOT_FOUND;
    if (file_size < sizeof(elz_bin_hdr_t) || file_clus < 2u) return SD_ERR_BAD_HDR;

    /* 2. Read first sector to parse elz_bin_hdr_t */
    if (sd_read_sector(ctx, clus_to_lba(ctx, file_clus), g_sec_buf) != SD_OK) {
        return SD_ERR_READ;
    }
    elz_bin_hdr_t hdr;
    hdr.magic        = rd32(g_sec_buf + 0);
    hdr.version      = rd32(g_sec_buf + 4);
    hdr.load_addr    = rd32(g_sec_buf + 8);
    hdr.entry_addr   = rd32(g_sec_buf + 12);
    hdr.payload_size = rd32(g_sec_buf + 16);
    hdr.payload_crc  = rd32(g_sec_buf + 20);

    if (hdr.magic != ELZ_BIN_MAGIC || hdr.version != ELZ_BIN_VERSION) return SD_ERR_BAD_HDR;
    if (hdr.payload_size == 0u || hdr.payload_size + 32u > file_size) return SD_ERR_BAD_HDR;
    if (hdr.load_addr < ELZ_RAM_LOAD_MIN || hdr.load_addr >= ELZ_RAM_LOAD_MAX) return SD_ERR_TOO_BIG;
    if (hdr.payload_size > (ELZ_RAM_LOAD_MAX - hdr.load_addr)) return SD_ERR_TOO_BIG;
    if (hdr.entry_addr < hdr.load_addr || hdr.entry_addr >= hdr.load_addr + hdr.payload_size) return SD_ERR_BAD_HDR;

    /* 3. Stream payload bytes straight into DDR2 at hdr.load_addr */
    uint8_t *dst = (uint8_t *)(uintptr_t)hdr.load_addr;
    uint32_t rem = hdr.payload_size;
    uint32_t cur_clus = file_clus;

    /* Copy first 480 payload bytes from already-read first sector */
    uint32_t first_copy = (rem < 480u) ? rem : 480u;
    for (uint32_t i = 0; i < first_copy; i++) dst[i] = g_sec_buf[32u + i];
    dst += first_copy;
    rem -= first_copy;

    uint32_t sec_in_clus = 1u;
    while (rem > 0u) {
        if (sec_in_clus >= ctx->sec_per_clus) {
            if (fat32_next_clus(ctx, cur_clus, &cur_clus) != SD_OK) return SD_ERR_READ;
            if (cur_clus < 2u || cur_clus >= 0x0FFFFFF8u) return SD_ERR_READ;
            sec_in_clus = 0u;
        }
        uint32_t lba = clus_to_lba(ctx, cur_clus) + sec_in_clus;
        sec_in_clus++;

        if (rem >= 512u && (((uintptr_t)dst) & 3u) == 0u) {
            if (sd_read_sector(ctx, lba, dst) != SD_OK) return SD_ERR_READ;
            dst += 512u;
            rem -= 512u;
        } else {
            if (sd_read_sector(ctx, lba, g_sec_buf) != SD_OK) return SD_ERR_READ;
            uint32_t n = (rem < 512u) ? rem : 512u;
            for (uint32_t i = 0; i < n; i++) dst[i] = g_sec_buf[i];
            dst += n;
            rem -= n;
        }
    }

    /* 4. Verify IEEE CRC-32 */
    uint32_t calc = crc32_ieee((const uint8_t *)(uintptr_t)hdr.load_addr, hdr.payload_size);
    if (calc != hdr.payload_crc) {
        return SD_ERR_BAD_CRC;
    }

    *out_load  = hdr.load_addr;
    *out_entry = hdr.entry_addr;
    *out_size  = hdr.payload_size;
    return SD_OK;
}
