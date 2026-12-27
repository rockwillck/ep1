#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Portable SD Card FAT32 Storage Backend (shared by ELZ_1 play C6748 & Desktop Simulator)
 * Uses clean 11-byte FAT32 8.3 root filenames (e.g. "ELZSTAT BIN", "ELZPRJ1 BIN", "ELZSMP1 WAV").
 * All calls execute in the main UI loop (NEVER inside audio/LED ISRs!). */

int elz_sd_mount(void);
int elz_sd_is_ready(void);
int elz_sd_read_file(const char name11[11], void* dst, uint32_t max_bytes, uint32_t* out_size);
int elz_sd_write_file(const char name11[11], const void* src, uint32_t size);
int elz_sd_delete_file(const char name11[11]);
void elz_sd_get_diag(int32_t* out_err, uint32_t* out_stage, uint32_t* out_st0);

/* Hardware TLV320AIC3106 Aux/Mic Preamp hook (no-op on Desktop Simulator) */
void elz_hw_set_aux_gain(float gain01);

#ifdef __cplusplus
}
#endif
