/*
 * Gate 2: SD-Card Chainloader for Sonicware ELZ_1 play (TI TMS320C6748)
 * Linked at proven 0xC28B0500 entry address inside stock mmtd carrier.
 *
 * Boot flow:
 *   1. Init upright 240x320 LCD (exact stock MADCTL=0x40, row-major fb[y*240+x]).
 *   2. Init all verified input GPIOs (5 encoders GP2[0..9], buttons GP0[5..6] x
 *      GP6[15:1]|GP8[10] incl. FN, 37-key matrix GP0[0..4] x GP3[0..15]).
 *   3. If any panel button is held at power-on -> skip auto-boot, enter built-in
 *      upright hardware diagnostic.
 *   4. Otherwise mount SD card (MMCSD0 0x01C40000, read-only) and load
 *      /ELZBOOT.BIN into DDR2 (0xC0100000+), verify CRC-32, flush L2/L1D +
 *      invalidate L1P, and jump to entry_addr!
 *   5. If /ELZBOOT.BIN is absent or SD init fails -> show exact diagnostic code
 *      and enter built-in upright hardware diagnostic (zero brick risk).
 */

#include <stdint.h>
#include "elz_hw_ui.h"
#include "sd_fat32.h"

static void show_boot_msg(const char *line1, uint16_t col1,
                          const char *line2, const char *line3) {
    fill_rect(0, 0, LCD_W, LCD_H, COL_BG);
    fill_rect(0, 0, LCD_W, 32, COL_PANEL);
    draw_str(12, 11, "ELZ-TAPE CHAINLOADER v1", COL_WHITE, 1);
    draw_str(12, 54, line1, col1, 1);
    if (line2) draw_str(12, 72, line2, COL_DIM, 1);
    if (line3) draw_str(12, 90, line3, COL_AMBER, 1);
    draw_str(12, 296, "HOLD ANY BTN AT BOOT = DIAG", COL_DIM, 1);
    lcd_flush();
}

static void fmt_sd_err(int err, uint32_t st0, char out[40]) {
    char *p = out;
    const char *pre = "SD ERR:";
    while (*pre) *p++ = *pre++;
    dec_i32(err, p);
    while (*p) p++;
    const char *mid = " ST:";
    while (*mid) *p++ = *mid++;
    char hx[5];
    hex16((uint16_t)(st0 & 0xFFFFu), hx);
    for (int i = 0; i < 4; i++) *p++ = hx[i];
    *p = '\0';
}

int main(void) {
    /* 1. Init upright 240x320 LCD & all verified inputs */
    lcd_init_stock();
    inputs_init_all();

    /* 2. Check if user held a panel button at boot to force diagnostic mode */
    uint16_t b0 = scan_panel_row(0u);
    uint16_t b1 = scan_panel_row(1u);
    if ((b0 | b1) != 0u) {
        run_full_diagnostic("CHAINLOADER DIAG (FORCED)", COL_AMBER, "BTN HELD AT BOOT");
    }

    /* 3. Mount SD card & load /ELZBOOT.BIN */
    show_boot_msg("MOUNTING SD CARD (MMCSD0)...", COL_CYAN, "LOOKING FOR /ELZBOOT.BIN", 0);

    sd_fat32_t sd;
    int rc = sd_init(&sd);
    if (rc != SD_OK) {
        char msg[40];
        fmt_sd_err(rc, sd.last_mmcst0, msg);
        run_full_diagnostic("CHAINLOADER (SD INIT FAIL)", COL_RED, msg);
    }

    rc = fat32_mount(&sd);
    if (rc != SD_OK) {
        char msg[40];
        fmt_sd_err(rc, sd.last_mmcst0, msg);
        run_full_diagnostic("CHAINLOADER (FAT32 FAIL)", COL_RED, msg);
    }

    uint32_t load_addr = 0u, entry_addr = 0u, payload_size = 0u;
    rc = fat32_load_elzboot(&sd, "ELZBOOT BIN", &load_addr, &entry_addr, &payload_size);
    if (rc != SD_OK) {
        char msg[40];
        if (rc == SD_ERR_NOT_FOUND) {
            run_full_diagnostic("SD OK! NO /ELZBOOT.BIN", COL_AMBER, "FAT32 MOUNTED - DIAG MODE");
        }
        fmt_sd_err(rc, sd.last_mmcst0, msg);
        run_full_diagnostic("CHAINLOADER (LOAD FAIL)", COL_RED, msg);
    }

    /* 4. Announce launch, flush caches, and jump into DDR2 RAM payload! */
    char info[40];
    char hx[9];
    hex32(entry_addr, hx);
    info[0]='E'; info[1]='N'; info[2]='T'; info[3]='R'; info[4]='Y'; info[5]=':'; info[6]='0'; info[7]='X';
    for (int i = 0; i < 8; i++) info[8 + i] = hx[i];
    info[16] = '\0';
    show_boot_msg("CRC OK! BOOTING /ELZBOOT.BIN", COL_GREEN, info, "JUMPING TO DDR2 RAM...");

    cache_wbinv_range(load_addr, payload_size);
    cache_inv_l1p();

    void (*ram_entry)(void) = (void (*)(void))(uintptr_t)entry_addr;
    ram_entry();

    /* Should never return */
    run_full_diagnostic("RAM APP RETURNED", COL_ORANGE, info);
    return 0;
}
