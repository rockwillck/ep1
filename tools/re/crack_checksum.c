#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name;
    uint32_t poly;
    int refin;
    int refout;
    uint32_t init;
    uint32_t xorout;
} CrcModel;

static uint32_t reflect32(uint32_t x) {
    x = ((x & 0x55555555u) << 1) | ((x >> 1) & 0x55555555u);
    x = ((x & 0x33333333u) << 2) | ((x >> 2) & 0x33333333u);
    x = ((x & 0x0F0F0F0Fu) << 4) | ((x >> 4) & 0x0F0F0F0Fu);
    return (x << 24) | ((x & 0xFF00u) << 8) | ((x >> 8) & 0xFF00u) | (x >> 24);
}

static uint8_t reflect8(uint8_t b) {
    b = (uint8_t)(((b & 0x55u) << 1) | ((b >> 1) & 0x55u));
    b = (uint8_t)(((b & 0x33u) << 2) | ((b >> 2) & 0x33u));
    return (uint8_t)((b << 4) | (b >> 4));
}

static uint32_t bswap32(uint32_t v) {
    return ((v & 0xFFu) << 24) | ((v & 0xFF00u) << 8) |
           ((v & 0xFF0000u) >> 8) | ((v >> 24) & 0xFFu);
}

static void build_table_norm(uint32_t poly, uint32_t tbl[256]) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i << 24;
        for (int j = 0; j < 8; j++) {
            c = (c & 0x80000000u) ? ((c << 1) ^ poly) : (c << 1);
        }
        tbl[i] = c;
    }
}

static void build_table_refl(uint32_t poly, uint32_t tbl[256]) {
    uint32_t rpoly = reflect32(poly);
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int j = 0; j < 8; j++) {
            c = (c & 1u) ? ((c >> 1) ^ rpoly) : (c >> 1);
        }
        tbl[i] = c;
    }
}

static uint32_t run_crc_norm(const uint8_t *buf, size_t len, const uint32_t tbl[256], uint32_t init) {
    uint32_t c = init;
    for (size_t i = 0; i < len; i++) {
        c = tbl[((c >> 24) ^ buf[i]) & 0xFFu] ^ (c << 8);
    }
    return c;
}

static uint32_t run_crc_refl(const uint8_t *buf, size_t len, const uint32_t tbl[256], uint32_t init) {
    uint32_t c = init;
    for (size_t i = 0; i < len; i++) {
        c = tbl[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    }
    return c;
}

/* STM32-style 32-bit word MSB-first CRC (poly 0x04C11DB7) */
static uint32_t run_crc_word32(const uint8_t *buf, size_t len, uint32_t poly, uint32_t init) {
    uint32_t crc = init;
    size_t n = len / 4;
    for (size_t i = 0; i < n; i++) {
        uint32_t w;
        memcpy(&w, buf + i * 4, 4);
        crc ^= w;
        for (int b = 0; b < 32; b++) {
            crc = (crc & 0x80000000u) ? ((crc << 1) ^ poly) : (crc << 1);
        }
    }
    return crc;
}

static uint32_t fnv1a_32(const uint8_t *buf, size_t len) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < len; i++) {
        h ^= buf[i];
        h *= 0x01000193u;
    }
    return h;
}

static uint32_t fnv1_32(const uint8_t *buf, size_t len) {
    uint32_t h = 0x811c9dc5u;
    for (size_t i = 0; i < len; i++) {
        h *= 0x01000193u;
        h ^= buf[i];
    }
    return h;
}

static uint32_t djb2_32(const uint8_t *buf, size_t len) {
    uint32_t h = 5381u;
    for (size_t i = 0; i < len; i++) {
        h = ((h << 5) + h) + buf[i];
    }
    return h;
}

static uint32_t sdbm_32(const uint8_t *buf, size_t len) {
    uint32_t h = 0;
    for (size_t i = 0; i < len; i++) {
        h = buf[i] + (h << 6) + (h << 16) - h;
    }
    return h;
}

static uint32_t adler32_calc(const uint8_t *buf, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) {
        a = (a + buf[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static uint32_t fletcher32_16(const uint8_t *buf, size_t len) {
    uint32_t c0 = 0, c1 = 0;
    size_t n = len / 2;
    for (size_t i = 0; i < n; i++) {
        uint16_t v = (uint16_t)(buf[2 * i] | (buf[2 * i + 1] << 8));
        c0 = (c0 + v) % 65535u;
        c1 = (c1 + c0) % 65535u;
    }
    return (c1 << 16) | c0;
}

static uint32_t jenkins_oaat(const uint8_t *buf, size_t len) {
    uint32_t h = 0;
    for (size_t i = 0; i < len; i++) {
        h += buf[i];
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

static uint32_t cksum_posix(const uint8_t *buf, size_t len, const uint32_t tbl[256]) {
    uint32_t c = run_crc_norm(buf, len, tbl, 0);
    size_t n = len;
    while (n > 0) {
        c = tbl[((c >> 24) ^ (uint8_t)(n & 0xFFu)) & 0xFFu] ^ (c << 8);
        n >>= 8;
    }
    return ~c;
}

static uint8_t *read_file_all(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    *out_len = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    return buf;
}

static void check_hit(const char *file, const char *slice_desc, const char *algo, uint32_t val, uint32_t target) {
    uint32_t tbe = bswap32(target);
    if (val == target) {
        printf("!!! EXACT HIT [%s] slice=%s algo=%s -> 0x%08x\n", file, slice_desc, algo, val);
    } else if (val == tbe) {
        printf("!!! BE HIT    [%s] slice=%s algo=%s -> 0x%08x (target LE=0x%08x)\n", file, slice_desc, algo, val, target);
    } else if ((~val) == target) {
        printf("!!! ~VAL HIT  [%s] slice=%s algo=%s -> ~0x%08x = 0x%08x\n", file, slice_desc, algo, val, target);
    } else if (reflect32(val) == target) {
        printf("!!! REFL HIT  [%s] slice=%s algo=%s -> refl(0x%08x) = 0x%08x\n", file, slice_desc, algo, val, target);
    } else if (reflect32(~val) == target) {
        printf("!!! ~REFL HIT [%s] slice=%s algo=%s -> refl(~0x%08x) = 0x%08x\n", file, slice_desc, algo, val, target);
    }
}

static void test_slice(const char *fname, const char *sdesc, const uint8_t *buf, size_t len, uint32_t target) {
    /* All standard Rocksoft CRC-32 polynomials */
    static const struct { const char *name; uint32_t poly; } polys[] = {
        {"IEEE-04C11DB7", 0x04C11DB7u},
        {"CRC32C-1EDC6F41", 0x1EDC6F41u},
        {"CRC32K-741B8CD7", 0x741B8CD7u},
        {"CRC32K2-32583499", 0x32583499u},
        {"CRC32Q-814141AB", 0x814141ABu},
        {"CRC32D-A833982B", 0xA833982Bu},
        {"XFER-000000AF", 0x000000AFu},
        {"AUTOSAR-F4ACFB13", 0xF4ACFB13u},
        {"CDROM-8001801B", 0x8001801Bu},
    };
    uint32_t tbl_n[256], tbl_r[256];

    for (size_t p = 0; p < sizeof(polys) / sizeof(polys[0]); p++) {
        build_table_norm(polys[p].poly, tbl_n);
        build_table_refl(polys[p].poly, tbl_r);
        char label[96];

        uint32_t inits[2] = {0x00000000u, 0xFFFFFFFFu};
        for (int ii = 0; ii < 2; ii++) {
            uint32_t v1 = run_crc_norm(buf, len, tbl_n, inits[ii]);
            snprintf(label, sizeof(label), "%s/norm/init=%08x", polys[p].name, inits[ii]);
            check_hit(fname, sdesc, label, v1, target);

            uint32_t v2 = run_crc_refl(buf, len, tbl_r, inits[ii]);
            snprintf(label, sizeof(label), "%s/refl/init=%08x", polys[p].name, inits[ii]);
            check_hit(fname, sdesc, label, v2, target);
        }
        if (p == 0) {
            check_hit(fname, sdesc, "POSIX-cksum", cksum_posix(buf, len, tbl_n), target);
            check_hit(fname, sdesc, "STM32-word32-initFF", run_crc_word32(buf, len, polys[p].poly, 0xFFFFFFFFu), target);
            check_hit(fname, sdesc, "STM32-word32-init00", run_crc_word32(buf, len, polys[p].poly, 0x00000000u), target);
        }
    }

    check_hit(fname, sdesc, "FNV1a", fnv1a_32(buf, len), target);
    check_hit(fname, sdesc, "FNV1", fnv1_32(buf, len), target);
    check_hit(fname, sdesc, "DJB2", djb2_32(buf, len), target);
    check_hit(fname, sdesc, "SDBM", sdbm_32(buf, len), target);
    check_hit(fname, sdesc, "Adler32", adler32_calc(buf, len), target);
    check_hit(fname, sdesc, "Fletcher32", fletcher32_16(buf, len), target);
    check_hit(fname, sdesc, "JenkinsOAAT", jenkins_oaat(buf, len), target);

    /* Simple sums / XORs */
    uint32_t sum8 = 0, sum16 = 0, sum32 = 0, xor32 = 0;
    for (size_t i = 0; i < len; i++) sum8 += buf[i];
    for (size_t i = 0; i + 1 < len; i += 2) sum16 += (uint16_t)(buf[i] | (buf[i + 1] << 8));
    for (size_t i = 0; i + 3 < len; i += 4) {
        uint32_t w;
        memcpy(&w, buf + i, 4);
        sum32 += w;
        xor32 ^= w;
    }
    check_hit(fname, sdesc, "sum8", sum8, target);
    check_hit(fname, sdesc, "-sum8", (uint32_t)(0u - sum8), target);
    check_hit(fname, sdesc, "sum16", sum16, target);
    check_hit(fname, sdesc, "-sum16", (uint32_t)(0u - sum16), target);
    check_hit(fname, sdesc, "sum32", sum32, target);
    check_hit(fname, sdesc, "-sum32", (uint32_t)(0u - sum32), target);
    check_hit(fname, sdesc, "xor32", xor32, target);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <mmtd.bin|pmtd.bin|ELZ_1_play.bin>\n", argv[0]);
        return 1;
    }
    size_t len = 0;
    uint8_t *buf = read_file_all(argv[1], &len);
    if (!buf || len < 0x80) {
        fprintf(stderr, "Failed to read %s\n", argv[1]);
        return 1;
    }
    uint32_t target;
    memcpy(&target, buf + 8, 4);
    printf("Testing %s (len=%zu, magic=%.4s, target=0x%08x)\n", argv[1], len, (char *)buf, target);

    /* 1. Suffix slices from key header offsets */
    static const size_t offs[] = {0x0c, 0x10, 0x14, 0x18, 0x1c, 0x20, 0x24, 0x30, 0x48, 0x80};
    for (size_t i = 0; i < sizeof(offs) / sizeof(offs[0]); i++) {
        if (offs[i] < len) {
            char desc[32];
            snprintf(desc, sizeof(desc), "[0x%zx:]", offs[i]);
            test_slice(argv[1], desc, buf + offs[i], len - offs[i], target);
        }
    }

    /* 2. Full buffer with checksum field zeroed / 0xFF / skipped */
    uint8_t *tmp = (uint8_t *)malloc(len);
    memcpy(tmp, buf, len);
    memset(tmp + 8, 0x00, 4);
    test_slice(argv[1], "zero[8..11]", tmp, len, target);

    memset(tmp + 8, 0xFF, 4);
    test_slice(argv[1], "ff[8..11]", tmp, len, target);

    /* Zero [8..15] */
    memset(tmp + 8, 0x00, 8);
    test_slice(argv[1], "zero[8..15]", tmp, len, target);

    /* Skip [8..11] */
    memcpy(tmp, buf, 8);
    memcpy(tmp + 8, buf + 12, len - 12);
    test_slice(argv[1], "skip[8..11]", tmp, len - 4, target);

    /* Skip [8..15] */
    memcpy(tmp, buf, 8);
    memcpy(tmp + 8, buf + 16, len - 16);
    test_slice(argv[1], "skip[8..15]", tmp, len - 8, target);

    /* 3. Only the section payloads concatenated (for mmtd) */
    if (memcmp(buf, "mmtd", 4) == 0) {
        uint32_t nsect;
        memcpy(&nsect, buf + 0x20, 4);
        size_t pos = 0x24, out = 0;
        for (uint32_t s = 0; s < nsect && pos + 12 <= len; s++) {
            uint32_t ssize;
            memcpy(&ssize, buf + pos + 8, 4);
            memcpy(tmp + out, buf + pos + 12, ssize);
            out += ssize;
            pos += 12 + ssize;
        }
        test_slice(argv[1], "mmtd_sect_payloads_only", tmp, out, target);
    }

    free(tmp);
    free(buf);
    printf("Done testing %s.\n", argv[1]);
    return 0;
}
