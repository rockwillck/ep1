/*
 * Standalone Internal-Flash Bootloader Stub for ELZ_1 play Custom Groovebox (v9.1.0)
 * Linked at proven 0xC28B0500 entry address inside stock 7-section mmtd carrier.
 *
 * Boot flow:
 *   1. Init upright 240x320 LCD (exact stock MADCTL=0x40) & verified panel GPIOs.
 *   2. Normal boot (instant, works with OR without SD card!):
 *        - Validates embedded /ELZBOOT.BIN payload at 0xC25C9800 (loaded from SPI Flash
 *          by bmtd v1.06 inside sect[3]), verifies IEEE CRC-32, copies payload to
 *          0xC0100000 (cached MAR192 DDR2), flushes caches, and jumps to _elz_ram_entry!
 *   3. Hold FN at power-on (developer override / recovery):
 *        - Mounts SD card and boots /ELZBOOT.BIN from SD if present (so future firmware
 *          builds can still be tested from SD without reflashing internal Flash!),
 *          otherwise enters built-in upright Hardware Diagnostic screen.
 */

#include <stdint.h>
#include "../chainloader/elz_hw_ui.h"
#include "../chainloader/elz_bin_hdr.h"
#include "../chainloader/sd_fat32.h"

#define EMBEDDED_ELZBOOT_VA  0xC25C9800u
#define EMBEDDED_MAX_SIZE    0x00200000u  /* 2 MiB safety ceiling below 0xC2800000 stack */

static void show_boot_msg(const char *line1, uint16_t col1,
                          const char *line2, const char *line3) {
    fill_rect(0, 0, LCD_W, LCD_H, COL_BG);
    fill_rect(0, 0, LCD_W, 32, COL_PANEL);
    draw_str(12, 11, "ELZ-TAPE FLASH BOOT v9.1", COL_WHITE, 1);
    draw_str(12, 54, line1, col1, 1);
    if (line2) draw_str(12, 72, line2, COL_DIM, 1);
    if (line3) draw_str(12, 90, line3, COL_AMBER, 1);
    lcd_flush();
}

static uint32_t rd_le32(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static void boot_sd_override(void) {
    show_boot_msg("FN HELD: SD OVERRIDE MODE", COL_CYAN, "LOADING /ELZBOOT.BIN...", 0);

    sd_fat32_t sd;
    int rc = sd_init(&sd);
    if (rc != SD_OK) {
        run_full_diagnostic("FLASH DIAG (NO SD CARD)", COL_AMBER, "RELEASE FN TO BOOT FLASH");
    }
    rc = fat32_mount(&sd);
    if (rc != SD_OK) {
        run_full_diagnostic("FLASH DIAG (FAT32 ERR)", COL_RED, "SD MOUNT FAILED");
    }

    uint32_t load_addr = 0u, entry_addr = 0u, payload_size = 0u;
    rc = fat32_load_elzboot(&sd, "ELZBOOT BIN", &load_addr, &entry_addr, &payload_size);
    if (rc != SD_OK) {
        run_full_diagnostic("SD OK - NO /ELZBOOT.BIN", COL_AMBER, "HARDWARE DIAGNOSTIC MODE");
    }

    cache_wbinv_range(load_addr, payload_size);
    cache_inv_l1p();
    void (*ram_entry)(void) = (void (*)(void))(uintptr_t)entry_addr;
    ram_entry();
}

/* Seamless zero-flash LCD takeover from bmtd v1.06:
 * bmtd already woke the LCD and shows the black-background Sonicware logo.
 * On this normally-white TFT panel, BOTH LCD_RESET low AND DISPLAY OFF (0x28) flash bright white!
 * Keeping DISPLAY ON while updating MADCTL/window and flushing pure #000000 black directly into GRAM
 * transitions seamlessly black -> black with zero white flash! */
static void lcd_takeover_black(void) {
    uint32_t *fb32 = (uint32_t *)g_fb;
    for (uint32_t i = 0; i < (FB_BYTES >> 2); i++) fb32[i] = 0u;

    LCD_CTRL      = (15u << 8);      /* CLKDIV=15, LIDD mode */
    LIDD_CTRL     = 0x00000003u;     /* ASYNC_MPU80, CS0 */
    LIDD_CS0_CONF = 0x00220045u;
    LCDDMA_CTRL   = 0x00000044u;

    LIDD_CS0_ADDR = 0x0036u;         /* MADCTL upright */
    LIDD_CS0_DATA = 0x0040u;
    LIDD_CS0_ADDR = 0x003Au;         /* COLMOD 16-bit RGB565 */
    LIDD_CS0_DATA = 0x5555u;
    LIDD_CS0_ADDR = 0x002Au;         /* CASET 0..239 */
    LIDD_CS0_DATA = 0x0000u; LIDD_CS0_DATA = 0x0000u;
    LIDD_CS0_DATA = 0x0000u; LIDD_CS0_DATA = 0x00EFu;
    LIDD_CS0_ADDR = 0x002Bu;         /* PASET 0..319 */
    LIDD_CS0_DATA = 0x0000u; LIDD_CS0_DATA = 0x0000u;
    LIDD_CS0_DATA = 0x0001u; LIDD_CS0_DATA = 0x003Fu;

    lcd_flush();                     /* Fill panel GRAM directly with pure #000000 black */
}

int main(void) {
    /* 1. Seamless black LCD takeover (zero white reset flash!) & verified faceplate GPIOs */
    lcd_takeover_black();
    inputs_init_all();

    /* 2. Hold FN (row 0, bit 15) at power-on -> optional SD /ELZBOOT.BIN override or Diag */
    uint16_t r5 = scan_panel_row(0u);
    if (((r5 >> 15) & 1u) != 0u) {
        boot_sd_override();
    }

    /* 3. Instant standalone boot from internal-Flash embedded payload @ 0xC25C9800 */
    const uint8_t *emb = (const uint8_t *)(uintptr_t)EMBEDDED_ELZBOOT_VA;
    uint32_t magic        = rd_le32(emb + 0);
    uint32_t version      = rd_le32(emb + 4);
    uint32_t load_addr    = rd_le32(emb + 8);
    uint32_t entry_addr   = rd_le32(emb + 12);
    uint32_t payload_size = rd_le32(emb + 16);
    uint32_t payload_crc  = rd_le32(emb + 20);

    if (magic != ELZ_BIN_MAGIC || version != ELZ_BIN_VERSION ||
        payload_size == 0u || payload_size > EMBEDDED_MAX_SIZE ||
        load_addr < ELZ_RAM_LOAD_MIN || load_addr >= ELZ_RAM_LOAD_MAX ||
        entry_addr < load_addr || entry_addr >= load_addr + payload_size) {
        run_full_diagnostic("EMBEDDED HDR ERROR", COL_RED, "HOLD SYNTH+PWR TO REFLASH");
    }

    const uint8_t *src = emb + 32u;
    uint32_t calc = crc32_ieee(src, payload_size);
    if (calc != payload_crc) {
        run_full_diagnostic("EMBEDDED CRC ERROR", COL_RED, "HOLD SYNTH+PWR TO REFLASH");
    }

    /* Copy embedded firmware cleanly into cached DDR2 @ 0xC0100000 (<3 ms!) */
    uint8_t *dst = (uint8_t *)(uintptr_t)load_addr;
    uint32_t words = payload_size >> 2;
    const uint32_t *src32 = (const uint32_t *)src;
    uint32_t *dst32 = (uint32_t *)dst;
    for (uint32_t i = 0; i < words; i++) {
        dst32[i] = src32[i];
    }
    for (uint32_t i = words << 2; i < payload_size; i++) {
        dst[i] = src[i];
    }

    cache_wbinv_range(load_addr, payload_size);
    cache_inv_l1p();

    void (*ram_entry)(void) = (void (*)(void))(uintptr_t)entry_addr;
    ram_entry();

    /* Should never return */
    run_full_diagnostic("FIRMWARE RETURNED", COL_ORANGE, "HOLD SYNTH+PWR TO REFLASH");
    return 0;
}
