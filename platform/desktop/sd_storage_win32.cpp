/*
 * Windows Desktop Simulator Storage Backend (maps 11-byte FAT32 8.3 names into build/desktop/sd_sim/)
 * Allows full end-to-end testing of Project Save/Load/Switch/Delete/Export WAV & Patch/Sample persistence!
 */

#include "../../core/hal/storage_hal.h"
#include <stdio.h>
#include <string.h>
#include <direct.h>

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

extern "C" void elz_hw_set_aux_gain(float /*gain01*/) {
    /* No-op on Desktop Simulator */
}
