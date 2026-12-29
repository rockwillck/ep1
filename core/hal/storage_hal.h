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
/* Scan SD root for manufacturer stock `.bin` (`cmtd` -> `pmtd` -> `PWDD` chunk)
 * regardless of filename (e.g. `ELZ_1 play.bin`, `STOCK.BIN`, `ELZ_1 play.bin.stock_backup`)
 * and read the raw `PWDD` (`WTLS`) wavetable chunk into `dst`. Returns 0 on success. */
int elz_sd_load_stock_wt_pwdd(void* dst, uint32_t max_bytes, uint32_t* out_size);

typedef void (*elz_wt_progress_cb_t)(int done_tables, int total_tables);

/* Check if any root file on SD is a manufacturer `ELZ_1 play Contents.bin` (`WTLS`, 24 x 256 x 2048 f32).
 * Returns 0 if present (writing exact file size in bytes to *out_file_size), non-zero if absent. */
int elz_sd_find_contents_wt24(uint32_t* out_file_size);

/* Stream all 24 wavetables (64 evenly-spaced frames x 128 anti-aliased int16 samples each) directly
 * from the manufacturer's `ELZ_1 play Contents.bin` on SD using forward-only cluster walking.
 * Writes 24 uppercase names into `out_names` and 24*64*128 int16 samples into `out_pcm`. */
int elz_sd_stream_contents_wt24(char out_names[24][16], int16_t* out_pcm, elz_wt_progress_cb_t progress_cb);

/* User Xfer Serum / WaveEdit .wav wavetable discovery (SD:/WaveTableData/ + 1-level subfolders) */
typedef struct {
    char     name[16];     /* Clean uppercase display name (no .wav, max 15 chars + NUL) */
    uint32_t file_size;    /* Exact byte size on SD */
    uint32_t dir_handle;   /* Backend file handle (FAT32 first_clus on C6748, table idx on Win32) */
    uint32_t name_hash;    /* FNV-1a hash of relative path + filename for stable sorting & caching */
} elz_sd_wt_entry_t;

int elz_sd_list_user_wt_wavs(elz_sd_wt_entry_t* out_entries, int max_entries,
                             int* out_count, uint32_t* out_sig_hash);
int elz_sd_read_user_wt_wav(const elz_sd_wt_entry_t* entry, void* dst, uint32_t max_bytes, uint32_t* out_size);

void elz_sd_get_diag(int32_t* out_err, uint32_t* out_stage, uint32_t* out_st0);

/* Hardware TLV320AIC3106 Aux/Mic Preamp hook (no-op on Desktop Simulator) */
void elz_hw_set_aux_gain(float gain01);

#ifdef __cplusplus
}
#endif
