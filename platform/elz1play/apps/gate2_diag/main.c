/*
 * First RAM-booted /ELZBOOT.BIN payload for Sonicware ELZ_1 play (loaded @ 0xC0100000)
 *
 * Proves:
 *   1. Gate 2 SD-Card Chainloader mounted 232 GB FAT32 SD card via MMCSD0,
 *      read /ELZBOOT.BIN into DDR2 RAM, verified IEEE CRC-32, flushed caches,
 *      and jumped cleanly to 0xC0100000 — zero SPI Flash writes!
 *   2. Upright 240x320 LCD rendering (exact stock MADCTL=0x40, fb[y*240+x]).
 *   3. Live readout of all 5 rotary encoders (GP2[0..9]), all panel buttons
 *      including FN (GP0[5..6] x GP6[15:1]|GP8[10]), all 37 instrument keys
 *      (GP0[0..4] x GP3[0..15]), and clean Power button shutdown.
 */

#include <stdint.h>
#include "../../chainloader/elz_hw_ui.h"

int main(void) {
    /* Chainloader already initialized LCD & inputs; re-init inputs defensively */
    inputs_init_all();

    /* Bright GREEN banner unmistakably proves this ran from SD card /ELZBOOT.BIN in RAM! */
    run_full_diagnostic("RAM BOOT OK! /ELZBOOT.BIN", COL_GREEN, "DDR2 0xC0100000  240x320 UP");
    return 0;
}
