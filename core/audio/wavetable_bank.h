#pragma once
/*
 * Runtime Wavetable Bank (Up to 512 Tables x 64 Morph Frames x 128 Samples = 8 MiB in DDR2 .far)
 *
 * Clean-room open-source design (ZERO proprietary wavetable data embedded in binary!):
 *   - Default (no manufacturer files on SD): 16 original mathematically synthesized wavetables.
 *   - With `ELZ_1 play Contents.bin` or `/ELZ_1 play/WaveTableData/PresetWaveTable.bin` on SD:
 *     Loads all 24 Sonicware wavetables (`TRI-PHASE` .. `RANDOM`), cached locally in `ELZWT24.BIN`.
 *   - With `STOCK.BIN` (manufacturer `ELZ_1 play.bin`) on SD: Appends all 16 Waldorf PPG/Microwave
 *     wavetables (`RESONT 2` .. `ANOTHERWT`) directly from `pmtd -> PWDD` (<0.25s).
 *   - With `/ELZ_1 play/WaveTableData/`, `/WaveTableData/`, `/WAVETABLES/`, or `/WT/` `.wav` files
 *     (up to 2 subfolders deep): Appends up to 472 Xfer Serum / WaveEdit wavetables
 *     (32-bit float or 16/24/32-bit PCM, mono/stereo, `clm ` or 2048-sample frames), cached in `ELZWTU.BIN`!
 */

#include <stdint.h>

namespace elz {

static constexpr int WT_MAX_TABLES      = 512;
static constexpr int WT_MAX_USER_TABLES = 472;
static constexpr int WT_FALLBACK_TABLES = 16;
static constexpr int WT_CONTENTS_TABLES = 24;
static constexpr int WT_PWDD_TABLES     = 16;
static constexpr int WT_NUM_FRAMES      = 64;
static constexpr int WT_FRAME_LEN       = 128;
static constexpr int WT_FRAME_MASK      = 127;

class WavetableBank {
public:
    /* Populate 16 original mathematically synthesized fallback wavetables */
    static void init_fallback();

    /* Reset OEM staging before loading from SD (call finish_oem_load() after attempting OEM loads!) */
    static void begin_oem_load();

    /* Append 24 Sonicware tables (`TRI-PHASE` .. `RANDOM`) decoded from `ELZ_1 play Contents.bin` or SD cache */
    static bool append_contents_tables(const char names[WT_CONTENTS_TABLES][16],
                                       const int16_t* pcm_24x64x128);

    /* Parse and append 16 Waldorf tables from a raw `PWDD` (`WTLS`, 132 KB) chunk */
    static bool append_from_pwdd_wtls(const uint8_t* data, uint32_t size);

    /* Finalize OEM stock bank: if 0 OEM tables loaded, restores clean-room fallback automatically */
    static void finish_oem_load();

    /* Decode a single Xfer Serum / WaveEdit `.wav` wavetable into 64 x 128 normalized int16 PCM */
    static bool decode_serum_wav(const uint8_t* wav_data, uint32_t wav_size,
                                 int16_t out_pcm[WT_NUM_FRAMES * WT_FRAME_LEN]);

    /* Append decoded user Serum `.wav` tables AFTER stock/fallback tables (call after finish_oem_load()!) */
    static bool append_user_tables(int num_user, const char names[][16], const int16_t* pcm_nx64x128);

    /* Zero-copy user WAV staging directly into DDR2 tables_[] (avoids duplicate 8 MiB scratch RAM!) */
    static int16_t*       reserve_user_slot_pcm(int rel_idx);
    static void           set_user_slot_name(int rel_idx, const char* name);
    static void           commit_user_tables(int num_user);
    static const int16_t* table_pcm(int table_idx);

    /* Runtime inspection */
    static int         num_tables()             { return count_; }
    static bool        has_contents_bank()      { return has_contents_; }
    static bool        has_waldorf_bank()       { return has_waldorf_; }
    static bool        has_user_bank()          { return user_count_ > 0; }
    static int         waldorf_start()          { return waldorf_start_; }
    static int         user_start()             { return user_start_; }
    static int         user_count()             { return user_count_; }
    static bool        is_manufacturer_loaded() { return has_contents_ || has_waldorf_; }
    static const char* table_name(int table_idx);

    /* Fast real-time bilinear wavetable lookup (zero divisions, safe phase wrapping) */
    static inline float sample_bilinear(int table_idx, float pos01, float phase01) {
        const int n = count_;
        if (n <= 0) return 0.0f;
        if (table_idx < 0) table_idx = 0;
        else if (table_idx >= n) table_idx = n - 1;

        if (pos01 < 0.0f) pos01 = 0.0f;
        else if (pos01 > 1.0f) pos01 = 1.0f;

        const float fpos = pos01 * (float)(WT_NUM_FRAMES - 1);
        int f0 = (int)fpos;
        if (f0 >= WT_NUM_FRAMES - 1) f0 = WT_NUM_FRAMES - 2;
        const int f1 = f0 + 1;
        const float ffrac = fpos - (float)f0;

        float ph = phase01 - (float)((int)phase01);
        if (ph < 0.0f) ph += 1.0f;
        const float spos = ph * (float)WT_FRAME_LEN;
        const int i0 = ((int)spos) & WT_FRAME_MASK;
        const int i1 = (i0 + 1) & WT_FRAME_MASK;
        const float sfrac = spos - (float)((int)spos);

        const int16_t* row0 = tables_[table_idx][f0];
        const int16_t* row1 = tables_[table_idx][f1];

        const float a0 = (float)row0[i0];
        const float a1 = (float)row0[i1];
        const float v0 = a0 + sfrac * (a1 - a0);

        const float b0 = (float)row1[i0];
        const float b1 = (float)row1[i1];
        const float v1 = b0 + sfrac * (b1 - b0);

        return (v0 + ffrac * (v1 - v0)) * (1.0f / 32768.0f);
    }

private:
    static int16_t tables_[WT_MAX_TABLES][WT_NUM_FRAMES][WT_FRAME_LEN];
    static char    names_[WT_MAX_TABLES][16];
    static int     count_;
    static bool    has_contents_;
    static bool    has_waldorf_;
    static int     waldorf_start_;
    static int     user_start_;
    static int     user_count_;
};

} // namespace elz
