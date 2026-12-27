/*
 * ELZ_1 play Hardware Faceplate Button, Encoder, Key & RGB LED Mapper (/ELZBOOT.BIN)
 *
 * Interactive 60-second verification tool:
 *   - Press any panel button -> shows exact (R5/R6, Bit 0..F) + recent history log
 *   - Turn E0 -> walks through all 30 RGB LED slots (Row 0..5, LED 0..4) one by one
 *   - Turn E1 -> cycles LED color (WHITE / CH0 / CH1 / CH2 / ALL-ROWS)
 *   - Turn E2..E4 -> verifies exact 1-step-per-detent (4 quadrature edges)
 *   - Press any of the 37 keys -> shows exact key index (0..39) & velocity delta
 *   - Hold POWER -> clean shutdown
 */

#include <stdint.h>
#include "../../chainloader/elz_hw_ui.h"

interrupt void edma_audio_isr(void) {}

#define GPIO_OUT_GP5 (*(volatile uint16_t *)0x01E26066u)

static void led_matrix_init(void) {
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;

    /* GP4[8..13] (6 LED rows, active-low) -> PINMUX9[31:8] = 0x888888 (preserve GP4[14..15]) */
    PINMUX(9)  = (PINMUX(9) & 0x000000FFu) | 0x88888800u;
    /* GP5[0..14] (15 LED cols, active-high) -> PINMUX11 & PINMUX12 */
    PINMUX(11) = (PINMUX(11) & 0x0000000Fu) | 0x88888880u;
    PINMUX(12) = 0x88888888u;

    /* Disable all 6 rows first (active-low -> SET bits 8..13 = 1), zero cols */
    GPIO_SET(2) = 0x00003F00u;
    GPIO_OUT_GP5 = 0x0000u;

    /* Set GP4[8..13] and GP5[0..14] as outputs (DIR bit = 0) */
    GPIO_DIR(2) &= ~0x7FFF3F00u;
}

static inline void led_matrix_all_off(void) {
    GPIO_SET(2) = 0x00003F00u;
    GPIO_OUT_GP5 = 0x0000u;
}

static inline void led_matrix_drive_row(int row, uint16_t col_mask15) {
    GPIO_SET(2) = 0x00003F00u;
    GPIO_OUT_GP5 = (uint16_t)(col_mask15 & 0x7FFFu);
    if (row >= 0 && row < 6 && (col_mask15 & 0x7FFFu)) {
        GPIO_CLR(2) = (1u << (8u + (uint32_t)row));
    }
}

static void fmt_btn(int row, int bit, char out[8]) {
    static const char H[] = "0123456789ABCDEF";
    out[0] = 'R';
    out[1] = (char)('5' + row);
    out[2] = ':';
    out[3] = 'B';
    out[4] = H[bit & 15];
    out[5] = '\0';
}

int main(void) {
    inputs_init_all();
    led_matrix_init();

    static const int8_t QDEC[16] = {
         0, -1, +1,  0,
        +1,  0,  0, -1,
        -1,  0,  0, +1,
         0, +1, -1,  0
    };

    uint8_t enc_prev[5];
    int32_t enc_acc[5] = {0, 0, 0, 0, 0};
    int32_t enc_val[5] = {0, 0, 0, 0, 0};

    uint32_t g2_init = gpio_read_bank(2u);
    for (int i = 0; i < 5; i++) {
        enc_prev[i] = (uint8_t)((g2_init >> (2 * i)) & 3u);
    }

    int led_idx = 0;    /* 0..29 (row = led_idx / 5, led = led_idx % 5) */
    int led_color = 0;  /* 0=WHITE(all 3), 1=CH0, 2=CH1, 3=CH2, 4=ALL 30 ON */

    uint16_t prev_p[2] = {0u, 0u};
    int hist_row[8];
    int hist_bit[8];
    int hist_cnt = 0;
    int cur_btn_row = -1, cur_btn_bit = -1;

    int last_key_idx = -1;
    int last_key_raw_r = -1;
    int last_key_raw_pair = -1;
    int active_keys = 0;

    uint32_t pwr_idle = gpio_read_pin(1u, 3u);
    uint32_t pwr_hold = 0u;
    int mux_row = 0;

    for (;;) {
        /* 1. High-rate encoder polling + LED multiplex (~20 ms window) */
        for (int s = 0; s < 48; s++) {
            /* Drive LED matrix */
            if (led_color == 4) {
                /* ALL 30 LEDs ON -> multiplex 6 rows */
                led_matrix_drive_row(mux_row, 0x7FFFu);
                mux_row = (mux_row + 1) % 6;
            } else {
                int r = led_idx / 5;
                int k = led_idx % 5;
                uint16_t cbits = (led_color == 0) ? 0x7u : (uint16_t)(1u << (led_color - 1));
                uint16_t mask = (uint16_t)(cbits << (k * 3));
                /* 25% duty cycle so single LED isn't blinding */
                if ((s & 3) == 0) led_matrix_drive_row(r, mask);
                else              led_matrix_all_off();
            }

            /* Poll 5 quadrature encoders */
            uint32_t g2 = gpio_read_bank(2u);
            for (int i = 0; i < 5; i++) {
                uint8_t cur = (uint8_t)((g2 >> (2 * i)) & 3u);
                if (cur != enc_prev[i]) {
                    enc_acc[i] += QDEC[(enc_prev[i] << 2) | cur];
                    enc_prev[i] = cur;
                }
            }
            delay_us(400u);
        }
        led_matrix_all_off();

        /* 4 quadrature edges = 1 physical detent! */
        for (int i = 0; i < 5; i++) {
            if (enc_acc[i] >= 4 || enc_acc[i] <= -4) {
                int32_t steps = enc_acc[i] / 4;
                enc_acc[i] %= 4;
                enc_val[i] += steps;
                if (i == 0) {
                    led_idx = (led_idx + steps) % 30;
                    if (led_idx < 0) led_idx += 30;
                } else if (i == 1) {
                    led_color = (led_color + steps) % 5;
                    if (led_color < 0) led_color += 5;
                }
            }
        }

        /* 2. Scan 2 panel button rows */
        uint16_t p[2];
        p[0] = scan_panel_row(0u);
        p[1] = scan_panel_row(1u);

        cur_btn_row = -1;
        cur_btn_bit = -1;
        for (int r = 0; r < 2; r++) {
            uint16_t rising = (uint16_t)(p[r] & ~prev_p[r]);
            for (int b = 0; b < 16; b++) {
                if ((p[r] >> b) & 1u) {
                    cur_btn_row = r;
                    cur_btn_bit = b;
                }
                if ((rising >> b) & 1u) {
                    for (int h = 7; h > 0; h--) {
                        hist_row[h] = hist_row[h - 1];
                        hist_bit[h] = hist_bit[h - 1];
                    }
                    hist_row[0] = r;
                    hist_bit[0] = b;
                    if (hist_cnt < 8) hist_cnt++;
                }
            }
            prev_p[r] = p[r];
        }

        /* 3. Scan 37-key keyboard */
        active_keys = 0;
        for (int r = 0; r < 5; r++) {
            uint16_t kr = scan_key_row((uint32_t)r);
            for (int pair = 0; pair < 8; pair++) {
                if ((kr >> (pair * 2)) & 3u) {
                    active_keys++;
                    last_key_idx = r * 8 + pair;
                    last_key_raw_r = r;
                    last_key_raw_pair = pair;
                }
            }
        }

        /* 4. Render crisp OP-1 Matte Dark Mapper UI (240x320) */
        fill_rect(0, 0, LCD_W, LCD_H, RGB565(13, 14, 17));
        fill_rect(0, 0, LCD_W, 28, RGB565(23, 25, 31));
        draw_str(8, 5,  "ELZ HW MAPPER (BTN + RGB LED)", COL_CYAN, 1);
        draw_str(8, 16, "E0=LED  E1=COLOR  4-EDGE/CLICK", COL_DIM, 1);

        /* --- ACTIVE BUTTON BOX --- */
        fill_rect(8, 36, LCD_W - 16, 42, RGB565(23, 25, 31));
        draw_str(14, 41, "PRESSED BUTTON:", COL_DIM, 1);
        if (cur_btn_row >= 0) {
            char bstr[8];
            fmt_btn(cur_btn_row, cur_btn_bit, bstr);
            draw_str(126, 44, bstr, COL_ORANGE, 2);
        } else {
            draw_str(126, 48, "NONE", COL_GRID, 1);
        }
        {
            char h5[5], h6[5];
            hex16(p[0], h5);
            hex16(p[1], h6);
            draw_str(14, 62, "R5:", COL_DIM, 1);
            draw_str(32, 62, h5, COL_WHITE, 1);
            draw_str(68, 62, "R6:", COL_DIM, 1);
            draw_str(86, 62, h6, COL_WHITE, 1);
        }

        /* --- RECENT BUTTON HISTORY (2 cols x 4 rows) --- */
        draw_str(8, 84, "RECENT PRESSES (NEWEST FIRST):", COL_GREEN, 1);
        for (int i = 0; i < 8; i++) {
            int col = i / 4;
            int row = i % 4;
            int hx = 8 + col * 116;
            int hy = 96 + row * 12;
            char idx_s[4] = {(char)('1' + i), '.', ' ', '\0'};
            draw_str(hx, hy, idx_s, COL_DIM, 1);
            if (i < hist_cnt) {
                char bs[8];
                fmt_btn(hist_row[i], hist_bit[i], bs);
                draw_str(hx + 18, hy, bs, (i == 0) ? COL_ORANGE : COL_WHITE, 1);
            } else {
                draw_str(hx + 18, hy, "---", COL_GRID, 1);
            }
        }

        /* --- RGB LED WALKER --- */
        fill_rect(8, 148, LCD_W - 16, 54, RGB565(23, 25, 31));
        draw_str(14, 153, "RGB LED WALKER (E0 / E1):", COL_BLUE, 1);
        {
            static const char *CNAMES[5] = {"WHITE", "CH0(B?)", "CH1(G?)", "CH2(R?)", "ALL 30"};
            int r = led_idx / 5;
            int k = led_idx % 5;
            char nb[12];
            draw_str(14, 168, "IDX:", COL_DIM, 1);
            dec_i32(led_idx, nb); draw_str(40, 168, nb, COL_WHITE, 2);

            draw_str(78, 168, "ROW:", COL_DIM, 1);
            dec_i32(r, nb); draw_str(106, 168, nb, COL_CYAN, 2);

            draw_str(132, 168, "LED:", COL_DIM, 1);
            dec_i32(k, nb); draw_str(160, 168, nb, COL_AMBER, 2);

            draw_str(14, 188, "MODE:", COL_DIM, 1);
            draw_str(50, 188, CNAMES[led_color], COL_ORANGE, 1);
        }

        /* --- 5 ENCODERS (1 STEP PER DETENT) --- */
        draw_str(8, 209, "ENCODERS (1 CLICK = +/-1):", COL_AMBER, 1);
        const uint16_t ecols[5] = {
            RGB565(77, 166, 255), RGB565(63, 224, 168),
            RGB565(242, 239, 233), RGB565(255, 107, 74), COL_CYAN
        };
        for (int i = 0; i < 5; i++) {
            int ex = 8 + i * 46;
            fill_rect(ex, 221, 42, 28, RGB565(23, 25, 31));
            fill_rect(ex, 221, 42, 3, ecols[i]);
            char el[3] = {'E', (char)('0' + i), '\0'};
            draw_str(ex + 4, 226, el, ecols[i], 1);
            char vb[12];
            dec_i32(enc_val[i], vb);
            draw_str(ex + 4, 238, vb, COL_WHITE, 1);
        }

        /* --- 37 KEYS --- */
        fill_rect(8, 256, LCD_W - 16, 28, RGB565(23, 25, 31));
        draw_str(14, 261, "LAST KEY:", COL_DIM, 1);
        if (last_key_idx >= 0) {
            char kb[12];
            dec_i32(last_key_idx, kb);
            draw_str(74, 261, kb, COL_CYAN, 1);
            draw_str(102, 261, "(K", COL_DIM, 1);
            dec_i32(last_key_raw_r, kb); draw_str(114, 261, kb, COL_WHITE, 1);
            draw_str(122, 261, ":P", COL_DIM, 1);
            dec_i32(last_key_raw_pair, kb); draw_str(134, 261, kb, COL_WHITE, 1);
            draw_str(142, 261, ")", COL_DIM, 1);
        } else {
            draw_str(74, 261, "---", COL_GRID, 1);
        }
        draw_str(168, 261, "HELD:", COL_DIM, 1);
        {
            char hb[12];
            dec_i32(active_keys, hb);
            draw_str(202, 261, hb, active_keys ? COL_GREEN : COL_WHITE, 1);
        }
        draw_str(14, 273, "LOWEST KEY SHOULD BE IDX 0", COL_DIM, 1);

        /* Footer */
        draw_str(8, 294, "HOLD PWR TO SHUT DOWN", COL_DIM, 1);
        draw_str(8, 306, "ALL LEDS? TURN E1 TO 'ALL 30'", COL_DIM, 1);

        lcd_flush();

        uint32_t pwr = gpio_read_pin(1u, 3u);
        if (pwr != pwr_idle) {
            pwr_hold++;
            if (pwr_hold >= 25u) {
                led_matrix_all_off();
                power_shutdown();
            }
        } else {
            pwr_hold = 0u;
        }
    }
}
