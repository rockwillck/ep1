#ifndef ELZ_SD_FAT32_H
#define ELZ_SD_FAT32_H

#include <stdint.h>

/* Error codes returned by sd_init / fat32_mount / fat32_load_elzboot */
#define SD_OK              0
#define SD_ERR_NOCARD     -1
#define SD_ERR_CMD0       -2
#define SD_ERR_ACMD41     -3
#define SD_ERR_CMD2       -4
#define SD_ERR_CMD3       -5
#define SD_ERR_CMD7       -6
#define SD_ERR_READ       -7
#define SD_ERR_NO_FAT32   -8
#define SD_ERR_NOT_FOUND  -9
#define SD_ERR_BAD_HDR   -10
#define SD_ERR_BAD_CRC   -11
#define SD_ERR_TOO_BIG   -12

typedef struct {
    int      initialized;
    int      is_sdhc;      /* CCS=1: block-addressed (SDHC/SDXC) */
    uint32_t rca;          /* RCA << 16 */
    uint32_t last_mmcst0;  /* Diagnostic: last MMCST0 flags on error */

    /* FAT32 geometry */
    uint32_t part_lba;
    uint32_t fat_lba;
    uint32_t data_lba;
    uint32_t sec_per_clus;
    uint32_t root_clus;
} sd_fat32_t;

int sd_init(sd_fat32_t *ctx);
int sd_read_sector(sd_fat32_t *ctx, uint32_t lba, uint8_t *buf512);
int fat32_mount(sd_fat32_t *ctx);

/* Searches root directory for 8.3 name (11 chars, e.g. "ELZBOOT BIN"),
 * validates elz_bin_hdr_t, loads payload to hdr.load_addr, checks CRC-32,
 * and outputs entry address in *out_entry and size in *out_size. */
int fat32_load_elzboot(sd_fat32_t *ctx, const char name11[11],
                       uint32_t *out_load, uint32_t *out_entry, uint32_t *out_size);

uint32_t crc32_ieee(const uint8_t *data, uint32_t len);

#endif /* ELZ_SD_FAT32_H */
