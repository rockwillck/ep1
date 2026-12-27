#ifndef ELZ_BIN_HDR_H
#define ELZ_BIN_HDR_H

#include <stdint.h>

#define ELZ_BIN_MAGIC    0x465A4C45u  /* 'ELZF' little-endian */
#define ELZ_BIN_VERSION  1u

/* Safe DDR2 load region for RAM-booted payloads (below 0xC2400000 LCD FB and 0xC28B0500 chainloader) */
#define ELZ_RAM_LOAD_MIN 0xC0010000u
#define ELZ_RAM_LOAD_MAX 0xC2300000u

typedef struct {
    uint32_t magic;        /* ELZ_BIN_MAGIC */
    uint32_t version;      /* ELZ_BIN_VERSION */
    uint32_t load_addr;    /* DDR2 destination address (e.g. 0xC0100000) */
    uint32_t entry_addr;   /* Entry point inside [load_addr, load_addr + payload_size) */
    uint32_t payload_size; /* Payload byte count immediately following this 32-byte header */
    uint32_t payload_crc;  /* Standard IEEE CRC-32 (0xEDB88320) of payload bytes */
    uint32_t reserved[2];
} elz_bin_hdr_t;

#endif /* ELZ_BIN_HDR_H */
