/*
 * Windows Desktop Simulator Storage Backend (maps 11-byte FAT32 8.3 names into build/desktop/sd_sim/)
 * Allows full end-to-end testing of Project Save/Load/Switch/Delete/Export WAV & Patch/Sample persistence!
 */

#include "../../core/hal/storage_hal.h"
#include <stdio.h>
#include <string.h>
#include <direct.h>
#include <windows.h>

static int g_sim_mounted = 0;

static void format_sim_path(const char name11[11], char* out, int cap) {
    char base[16];
    int bi = 0;
    for (int i = 0; i < 8 && name11[i] != ' '; i++) base[bi++] = name11[i];
    int has_ext = 0;
    for (int i = 8; i < 11; i++) if (name11[i] != ' ') has_ext = 1;
    if (has_ext) {
        base[bi++] = '.';
        for (int i = 8; i < 11 && name11[i] != ' '; i++) base[bi++] = name11[i];
    }
    base[bi] = '\0';
    snprintf(out, (size_t)cap, "build/desktop/sd_sim/%s", base);
}

extern "C" int elz_sd_mount(void) {
    _mkdir("build");
    _mkdir("build/desktop");
    _mkdir("build/desktop/sd_sim");
    g_sim_mounted = 1;
    return 0;
}

extern "C" int elz_sd_is_ready(void) {
    return g_sim_mounted;
}

extern "C" int elz_sd_read_file(const char name11[11], void* dst, uint32_t max_bytes, uint32_t* out_size) {
    if (!g_sim_mounted) elz_sd_mount();
    char path[128];
    format_sim_path(name11, path, sizeof(path));
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return -2; }
    uint32_t to_read = ((uint32_t)sz > max_bytes) ? max_bytes : (uint32_t)sz;
    uint32_t rd = (uint32_t)fread(dst, 1, to_read, f);
    fclose(f);
    if (out_size) *out_size = rd;
    return 0;
}

extern "C" int elz_sd_write_file(const char name11[11], const void* src, uint32_t size) {
    if (!g_sim_mounted) elz_sd_mount();
    char path[128];
    format_sim_path(name11, path, sizeof(path));
    FILE* f = fopen(path, "wb");
    if (!f) return -1;
    uint32_t wr = (size > 0u) ? (uint32_t)fwrite(src, 1, size, f) : 0u;
    fclose(f);
    return (wr == size) ? 0 : -2;
}

extern "C" int elz_sd_delete_file(const char name11[11]) {
    if (!g_sim_mounted) elz_sd_mount();
    char path[128];
    format_sim_path(name11, path, sizeof(path));
    return (remove(path) == 0) ? 0 : -1;
}

extern "C" void elz_sd_get_diag(int32_t* out_err, uint32_t* out_stage, uint32_t* out_st0) {
    if (out_err)   *out_err   = 0;
    if (out_stage) *out_stage = 0u;
    if (out_st0)   *out_st0   = 0u;
}

static uint32_t sim_rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

extern "C" int elz_sd_load_stock_wt_pwdd(void* dst, uint32_t max_bytes, uint32_t* out_size) {
    if (!g_sim_mounted) elz_sd_mount();
    if (!dst || max_bytes < 0x700u) return -1;

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("build/desktop/sd_sim/*", &fd);
    if (h == INVALID_HANDLE_VALUE) return -2;

    int rc = -3;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (fd.nFileSizeHigh == 0 && fd.nFileSizeLow < 1048576u) continue;

        char path[320];
        snprintf(path, sizeof(path), "build/desktop/sd_sim/%s", fd.cFileName);
        FILE* f = fopen(path, "rb");
        if (!f) continue;

        uint8_t hdr[256];
        if (fread(hdr, 1, 256, f) == 256 &&
            hdr[0] == 'c' && hdr[1] == 'm' && hdr[2] == 't' && hdr[3] == 'd') {
            uint32_t family = sim_rd32(hdr + 0x10);
            uint32_t cnt    = sim_rd32(hdr + 0x14);
            if (family == 8u && cnt >= 2u && cnt <= 8u) {
                uint32_t pmtd_off = 0u, pmtd_sz = 0u;
                for (uint32_t e = 0u; e < cnt; e++) {
                    uint32_t eo = 0x18u + e * 24u;
                    if (eo + 24u > 256u) break;
                    if (sim_rd32(hdr + eo) == 2u) {
                        pmtd_off = sim_rd32(hdr + eo + 16u);
                        pmtd_sz  = sim_rd32(hdr + eo + 20u);
                        break;
                    }
                }
                if (pmtd_sz >= 0x1000u && fseek(f, (long)pmtd_off, SEEK_SET) == 0 &&
                    fread(hdr, 1, 256, f) == 256 &&
                    hdr[0] == 'p' && hdr[1] == 'm' && hdr[2] == 't' && hdr[3] == 'd') {
                    uint32_t chunk_off = 0x80u;
                    uint32_t pwdd_off = 0u, pwdd_sz = 0u;
                    for (uint32_t c = 0u; c < 8u; c++) {
                        uint32_t co = 0x20u + c * 12u;
                        uint32_t csz = sim_rd32(hdr + co + 8u);
                        if (hdr[co] == 'P' && hdr[co + 1u] == 'W' &&
                            hdr[co + 2u] == 'D' && hdr[co + 3u] == 'D') {
                            pwdd_off = pmtd_off + chunk_off;
                            pwdd_sz  = csz;
                            break;
                        }
                        chunk_off += csz;
                    }
                    if (pwdd_sz >= 0x700u && pwdd_sz <= max_bytes &&
                        fseek(f, (long)pwdd_off, SEEK_SET) == 0 &&
                        fread(dst, 1, pwdd_sz, f) == pwdd_sz) {
                        if (out_size) *out_size = pwdd_sz;
                        rc = 0;
                        fclose(f);
                        break;
                    }
                }
            }
        }
        fclose(f);
    } while (FindNextFileA(h, &fd));

    FindClose(h);
    return rc;
}

static char     g_sim_contents_path[320] = {0};
static uint32_t g_sim_contents_size      = 0u;

static void sim_clean_wt_name(char dst[16], const uint8_t* src, uint32_t max_in) {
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

extern "C" int elz_sd_find_contents_wt24(uint32_t* out_file_size) {
    g_sim_contents_path[0] = '\0';
    g_sim_contents_size = 0u;
    if (!g_sim_mounted) elz_sd_mount();

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("build/desktop/sd_sim/*", &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;

    int rc = -2;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (fd.nFileSizeHigh == 0 && fd.nFileSizeLow < 40000000u) continue;
        char path[320];
        snprintf(path, sizeof(path), "build/desktop/sd_sim/%s", fd.cFileName);
        FILE* f = fopen(path, "rb");
        if (!f) continue;
        uint8_t hdr[64];
        if (fread(hdr, 1, 64, f) == 64 &&
            hdr[0] == 'W' && hdr[1] == 'T' && hdr[2] == 'L' && hdr[3] == 'S' &&
            sim_rd32(hdr + 12) == 24u) {
            strncpy(g_sim_contents_path, path, sizeof(g_sim_contents_path) - 1);
            g_sim_contents_path[sizeof(g_sim_contents_path) - 1] = '\0';
            g_sim_contents_size = fd.nFileSizeLow;
            if (out_file_size) *out_file_size = fd.nFileSizeLow;
            rc = 0;
            fclose(f);
            break;
        }
        fclose(f);
    } while (FindNextFileA(h, &fd));

    FindClose(h);
    return rc;
}

extern "C" int elz_sd_stream_contents_wt24(char out_names[24][16], int16_t* out_pcm, elz_wt_progress_cb_t progress_cb) {
    if (!out_names || !out_pcm) return -1;
    if (!g_sim_contents_path[0]) {
        if (elz_sd_find_contents_wt24(nullptr) != 0) return -2;
    }
    FILE* f = fopen(g_sim_contents_path, "rb");
    if (!f) return -3;

    uint8_t hdr[2560];
    if (fread(hdr, 1, 2560, f) != 2560 ||
        hdr[0] != 'W' || hdr[1] != 'T' || hdr[2] != 'L' || hdr[3] != 'S') {
        fclose(f);
        return -4;
    }
    uint32_t hdr_sz = sim_rd32(hdr + 4);
    uint32_t count  = sim_rd32(hdr + 12);
    if (count != 24u || hdr_sz < 64u || hdr_sz > 2560u) { fclose(f); return -5; }
    uint32_t payload_base = (hdr_sz + 255u) & ~255u;

    uint32_t rel_off[24];
    uint32_t pos = 16u;
    for (int t = 0; t < 24; t++) {
        uint32_t esz  = sim_rd32(hdr + pos + 4);
        uint32_t esub = sim_rd32(hdr + pos + 12);
        out_names[t][0] = '\0';
        rel_off[t] = (uint32_t)t * 0x200000u;
        uint32_t epos = pos + 16u;
        for (uint32_t s = 0; s < esub && epos + 16u <= pos + esz; s++) {
            uint32_t ssz = sim_rd32(hdr + epos + 4);
            const uint8_t* sp = hdr + epos + 16u;
            uint32_t plen = ssz - 16u;
            if (hdr[epos] == 'W' && hdr[epos + 1] == 'T' && hdr[epos + 2] == 'N' && hdr[epos + 3] == 'M') {
                sim_clean_wt_name(out_names[t], sp, plen);
            } else if (hdr[epos] == 'W' && hdr[epos + 1] == 'T' && hdr[epos + 2] == 'P' && hdr[epos + 3] == 'L' && plen >= 8u) {
                rel_off[t] = sim_rd32(sp);
            }
            epos += ssz;
        }
        pos += esz;
    }

    if (progress_cb) progress_cb(0, 24);
    static float fframe[2048];
    static float tbuf[64 * 128];

    for (int t = 0; t < 24; t++) {
        float tbl_pk = 1e-5f;
        for (int fi = 0; fi < 64; fi++) {
            uint32_t src_f = ((uint32_t)fi * 255u + 31u) / 63u;
            uint32_t foff  = payload_base + rel_off[t] + src_f * 8192u;
            if (fseek(f, (long)foff, SEEK_SET) != 0 || fread(fframe, sizeof(float), 2048, f) != 2048) {
                fclose(f);
                return -6;
            }
            float* dst_row = tbuf + fi * 128;
            float mean = 0.0f;
            for (int b = 0; b < 128; b++) {
                float acc = 0.0f;
                for (int k = 0; k < 16; k++) acc += fframe[b * 16 + k];
                dst_row[b] = acc * (1.0f / 16.0f);
                mean += dst_row[b];
            }
            mean *= (1.0f / 128.0f);
            for (int b = 0; b < 128; b++) {
                float v = dst_row[b] - mean;
                dst_row[b] = v;
                float a = (v < 0.0f) ? -v : v;
                if (a > tbl_pk) tbl_pk = a;
            }
        }
        float scale = 31500.0f / tbl_pk;
        int16_t* dst_tbl = out_pcm + (size_t)t * (64u * 128u);
        for (int i = 0; i < 64 * 128; i++) {
            float v = tbuf[i] * scale;
            if (v >  32760.0f) v =  32760.0f;
            if (v < -32760.0f) v = -32760.0f;
            dst_tbl[i] = (int16_t)v;
        }
        if (progress_cb) progress_cb(t + 1, 24);
    }
    fclose(f);
    return 0;
}

extern "C" void elz_hw_set_aux_gain(float /*gain01*/) {
    /* No-op on Desktop Simulator */
}
