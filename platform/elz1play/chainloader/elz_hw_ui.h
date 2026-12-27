#ifndef ELZ_HW_UI_H
#define ELZ_HW_UI_H

#include <stdint.h>
#include "../bringup/font5x7.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* C674x Cache control */
#define L2WIBAR         REG32(0x01844010u)
#define L2WIWC          REG32(0x01844014u)
#define L1PINV          REG32(0x01845028u)

/* SYSCFG0 & SYSCFG1 */
#define KICK0R          REG32(0x01C14038u)
#define KICK1R          REG32(0x01C1403Cu)
#define PINMUX(n)       REG32(0x01C14120u + 4u * (n))
#define SYSCFG1_PUPD    REG32(0x01E2C00Cu)

/* GPIO (0x01E26000) — bank pair p = 0 (GP0/1), 1 (GP2/3), 2 (GP4/5), 3 (GP6/7), 4 (GP8) */
#define GPIO_DIR(p)     REG32(0x01E26010u + 0x28u * (p))
#define GPIO_SET(p)     REG32(0x01E26018u + 0x28u * (p))
#define GPIO_CLR(p)     REG32(0x01E2601Cu + 0x28u * (p))
#define GPIO_IN(p)      REG32(0x01E26020u + 0x28u * (p))

/* LCDC (0x01E13000) */
#define LCD_CTRL            REG32(0x01E13004u)
#define LCD_STAT            REG32(0x01E13008u)
#define LIDD_CTRL           REG32(0x01E1300Cu)
#define LIDD_CS0_CONF       REG32(0x01E13010u)
#define LIDD_CS0_ADDR       REG32(0x01E13014u)
#define LIDD_CS0_DATA       REG32(0x01E13018u)
#define LCDDMA_CTRL         REG32(0x01E13040u)
#define LCDDMA_FB0_BASE     REG32(0x01E13044u)
#define LCDDMA_FB0_CEILING  REG32(0x01E13048u)

/* Verified stock upright geometry: 240 wide x 320 tall, row-major fb[y * 240 + x] */
#define LCD_W       240
#define LCD_H       320
#define FB_PIXELS   (LCD_W * LCD_H)
#define FB_BYTES    (FB_PIXELS * 2u)

#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8) | (((g)&0xFC)<<3) | (((b)&0xF8)>>3)))
#define COL_BLACK   RGB565(0,   0,   0)
#define COL_BG      RGB565(12,  14,  18)
#define COL_PANEL   RGB565(24,  28,  34)
#define COL_WHITE   RGB565(255, 255, 255)
#define COL_DIM     RGB565(120, 126, 138)
#define COL_GRID    RGB565(44,  48,  58)
#define COL_BLUE    RGB565(63,  169, 245)
#define COL_CYAN    RGB565(70,  220, 230)
#define COL_GREEN   RGB565(76,  217, 100)
#define COL_AMBER   RGB565(245, 215, 110)
#define COL_ORANGE  RGB565(255, 118, 52)
#define COL_RED     RGB565(255, 68,  68)

/* Framebuffer in clean DDR2 RAM (0xC2400000, shared by chainloader & RAM apps) */
static uint16_t * const g_fb = (uint16_t *)0xC2400000u;

static inline void spin_cycles(uint32_t iters) {
    volatile uint32_t i = iters;
    while (i-- > 0u) {}
}

static inline void delay_us(uint32_t us) {
    spin_cycles(us * 30u);
}

static inline void delay_ms(uint32_t ms) {
    while (ms--) spin_cycles(30000u);
}

static void cache_wbinv_range(uint32_t addr, uint32_t bytes) {
    uint32_t a = addr & ~3u;
    uint32_t words = (bytes + 3u + (addr & 3u)) >> 2;
    while (words > 0u) {
        uint32_t n = (words > 0xFFFFu) ? 0xFFFFu : words;
        L2WIBAR = a;
        L2WIWC  = n;
        for (volatile uint32_t g = 0; g < 1000000u && L2WIWC != 0u; g++) {}
        a += (n << 2);
        words -= n;
    }
}

static void cache_inv_l1p(void) {
    L1PINV = 1u;
    for (volatile uint32_t g = 0; g < 1000000u && (L1PINV & 1u); g++) {}
}

static inline void gpio_set_dir_out(uint32_t bank, uint32_t bit) {
    uint32_t p = bank >> 1;
    uint32_t sh = ((bank & 1u) << 4) + bit;
    GPIO_DIR(p) &= ~(1u << sh);
}
static inline void gpio_set_dir_in(uint32_t bank, uint32_t bit) {
    uint32_t p = bank >> 1;
    uint32_t sh = ((bank & 1u) << 4) + bit;
    GPIO_DIR(p) |= (1u << sh);
}
static inline void gpio_write(uint32_t bank, uint32_t bit, uint32_t val) {
    uint32_t p = bank >> 1;
    uint32_t sh = ((bank & 1u) << 4) + bit;
    if (val) GPIO_SET(p) = (1u << sh);
    else     GPIO_CLR(p) = (1u << sh);
}
static inline uint32_t gpio_read_bank(uint32_t bank) {
    uint32_t p = bank >> 1;
    uint32_t v = GPIO_IN(p);
    return (bank & 1u) ? (v >> 16) : (v & 0xFFFFu);
}
static inline uint32_t gpio_read_pin(uint32_t bank, uint32_t bit) {
    return (gpio_read_bank(bank) >> bit) & 1u;
}

static void lcd_init_stock(void) {
    gpio_set_dir_out(8u, 14u);
    gpio_write(8u, 14u, 0u);

    LCD_CTRL      = (15u << 8);      /* CLKDIV=15 (15.2 MHz @ 228 MHz), LIDD mode */
    LIDD_CTRL     = 0x00000003u;     /* ASYNC_MPU80, CS0 */
    LIDD_CS0_CONF = 0x00220045u;
    LCDDMA_CTRL   = 0x00000044u;

    delay_ms(50u);
    gpio_write(8u, 14u, 1u);
    delay_ms(10u);

    /* Exact MIPI DCS sequence from stock 0xC27C3BD2..0xC27C3C00 */
    LIDD_CS0_ADDR = 0x0011u;
    delay_ms(120u);
    LIDD_CS0_ADDR = 0x0036u;
    LIDD_CS0_DATA = 0x0040u;
    LIDD_CS0_ADDR = 0x003Au;
    LIDD_CS0_DATA = 0x5555u;
    LIDD_CS0_ADDR = 0x0029u;
}

static void lcd_flush(void) {
    uint32_t fb_addr = (uint32_t)(uintptr_t)g_fb;
    uint32_t g;
    /* Writeback-invalidate all L1D + range so zero dirty 32-px cache strips appear black! */
    REG32(0x01845044u) = 1u; /* L1DWBINV */
    for (g = 0; g < 1000000u && (REG32(0x01845044u) & 1u); g++) {}
    cache_wbinv_range(fb_addr, FB_BYTES);
    /* Clear stale EOF0 (bit 8) & DONE (bit 0) flags BEFORE launching DMA so we truly wait! */
    LCD_STAT           = 0x00000101u;
    LIDD_CS0_ADDR      = 0x002Cu;
    LCDDMA_FB0_BASE    = fb_addr;
    LCDDMA_FB0_CEILING = fb_addr + (FB_BYTES - 2u);
    LIDD_CTRL |= (1u << 8);
    for (g = 0; g < 2000000u && (LCD_STAT & (1u << 8)) == 0u; g++) {}
    LIDD_CTRL &= ~(1u << 8);
    LCD_STAT = (1u << 8);
    for (g = 0; g < 2000000u && (LCD_STAT & 1u) == 0u; g++) {}
    LCD_STAT = 1u;
}

/* Upright 240x320 row-major pixel write matching stock 0xC2629F6C & 0xC267AF08 */
static inline void put_px(int x, int y, uint16_t col) {
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H) {
        g_fb[y * LCD_W + x] = col;
    }
}

static void fill_rect(int x, int y, int w, int h, uint16_t col) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w) > LCD_W ? LCD_W : (x + w);
    int y1 = (y + h) > LCD_H ? LCD_H : (y + h);
    for (int cy = y0; cy < y1; cy++) {
        uint16_t *p = &g_fb[cy * LCD_W + x0];
        for (int cx = x0; cx < x1; cx++) *p++ = col;
    }
}

static void draw_char(int x, int y, char ch, uint16_t col, int scale) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    if (ch < 32 || ch > 95) ch = '?';
    const uint8_t *g = FONT5X7[ch - 32];
    for (int col_i = 0; col_i < 5; col_i++) {
        uint8_t bits = g[col_i];
        for (int row_i = 0; row_i < 7; row_i++) {
            if (bits & (1u << row_i)) {
                if (scale == 1) put_px(x + col_i, y + row_i, col);
                else fill_rect(x + col_i * scale, y + row_i * scale, scale, scale, col);
            }
        }
    }
}

static void draw_str(int x, int y, const char *s, uint16_t col, int scale) {
    int adv = 6 * scale;
    while (*s) {
        draw_char(x, y, *s++, col, scale);
        x += adv;
    }
}

static void hex16(uint16_t v, char out[5]) {
    static const char H[] = "0123456789ABCDEF";
    out[0] = H[(v >> 12) & 0xFu];
    out[1] = H[(v >>  8) & 0xFu];
    out[2] = H[(v >>  4) & 0xFu];
    out[3] = H[(v      ) & 0xFu];
    out[4] = '\0';
}

static void hex32(uint32_t v, char out[9]) {
    static const char H[] = "0123456789ABCDEF";
    for (int i = 0; i < 8; i++) {
        out[i] = H[(v >> (28 - 4 * i)) & 0xFu];
    }
    out[8] = '\0';
}

static void dec_i32(int32_t v, char *out) {
    char tmp[12];
    int n = 0;
    uint32_t u;
    if (v < 0) {
        *out++ = '-';
        u = (uint32_t)(-v);
    } else {
        u = (uint32_t)v;
    }
    if (u == 0u) { out[0] = '0'; out[1] = '\0'; return; }
    while (u > 0u && n < 11) { tmp[n++] = (char)('0' + (u % 10u)); u /= 10u; }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = '\0';
}

static void power_shutdown(void) {
    fill_rect(0, 0, LCD_W, LCD_H, COL_BLACK);
    draw_str(24, 148, "SHUTTING DOWN...", COL_ORANGE, 2);
    lcd_flush();
    delay_ms(200u);

    gpio_set_dir_out(1u, 7u);
    gpio_set_dir_out(1u, 1u);
    gpio_write(1u, 7u, 1u);
    delay_ms(2u);
    gpio_write(1u, 7u, 0u);
    delay_ms(2u);
    gpio_write(1u, 1u, 0u);
    for (;;) {}
}

/* Configure all verified ELZ_1 play input PINMUX & GPIO directions (preserving LCD & backlight!) */
static void inputs_init_all(void) {
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;

    /* 1. GP0[0..6] outputs (5 keyboard rows + 2 panel button rows), preserve GP0[7] nibble 0 */
    PINMUX(1) = (PINMUX(1) & 0x0000000Fu) | 0x88888880u;
    for (uint32_t b = 0; b <= 6u; b++) {
        gpio_set_dir_out(0u, b);
        gpio_write(0u, b, 0u);
    }

    /* 2. 5 Rotary Encoders: GP2[0..9] inputs (stock 0xC285E214) — preserve PINMUX5[23:0] (EPWM1A!) */
    PINMUX(6) = 0x88888888u;
    PINMUX(5) = (PINMUX(5) & 0x00FFFFFFu) | 0x88000000u;
    GPIO_DIR(1) |= 0x000003FFu; /* GP2[0..9] inputs */

    /* 3. 37-Key Velocity Keyboard: GP3[0..15] inputs (stock 0xC288F2E4..0xC288F374) */
    PINMUX(7) = 0x88888888u;
    PINMUX(8) = 0x88888888u;
    SYSCFG1_PUPD &= ~0x00030000u; /* clear CP[16..17] pull enable for GP3 */
    GPIO_DIR(1) |= 0xFFFF0000u;   /* GP3[0..15] inputs */

    /* 4. Panel Button Matrix columns: GP6[1..15] + GP8[10] inputs (exact stock 0xC28975F0..0xC28976B8) */
    PINMUX(13) = 0x88888888u;
    PINMUX(14) = (PINMUX(14) & 0xFFFFFF00u) | 0x00000088u;
    PINMUX(16) = (PINMUX(16) & 0xFFFFFF0Fu) | 0x00000080u;
    PINMUX(18) = (PINMUX(18) & 0x0FFFFFFFu) | 0x80000000u; /* GP8[10], preserves GP8[14] & LCD */
    PINMUX(19) = (PINMUX(19) & 0xFF0000FFu) | 0x00888800u; /* GP6[1..4], preserves LCD */
    GPIO_DIR(3) |= 0x0000FFFEu; /* GP6[1..15] inputs */
    gpio_set_dir_in(8u, 10u);

    /* 5. System status inputs */
    gpio_set_dir_in(1u, 3u);   /* Power button */
    gpio_set_dir_in(1u, 2u);   /* Headphone detect */
    gpio_set_dir_in(4u, 0u);   /* SD Card detect (active low) */
    gpio_set_dir_in(4u, 14u);  /* AC / Battery detect */
}

/* Read exact stock panel button column word: GP6[15:1] | GP8[10] (bit 15 = GP6[15], bit 0 = GP8[10]) */
static uint16_t scan_panel_row(uint32_t row_idx_0_or_1) {
    GPIO_CLR(0) = 0x7Fu;
    GPIO_SET(0) = (1u << (5u + row_idx_0_or_1));
    delay_us(35u);
    uint32_t g6 = gpio_read_bank(6u);
    uint32_t g8 = gpio_read_bank(8u);
    GPIO_CLR(0) = 0x7Fu;
    return (uint16_t)((g6 & 0xFFFEu) | ((g8 >> 10) & 1u));
}

/* Read 37-key keyboard row (row = 0..4 on GP0[0..4] -> 16 cols on GP3[0..15]) */
static uint16_t scan_key_row(uint32_t row_0_to_4) {
    GPIO_CLR(0) = 0x7Fu;
    GPIO_SET(0) = (1u << row_0_to_4);
    delay_us(35u);
    uint32_t g3 = gpio_read_bank(3u);
    GPIO_CLR(0) = 0x7Fu;
    return (uint16_t)(g3 & 0xFFFFu);
}

/* Interactive upright 240x320 diagnostic screen for encoders, FN + panel buttons, 37 keys, and power */
static void run_full_diagnostic(const char *banner, uint16_t banner_col, const char *subline) {
    /* Standard 4-bit Gray-code quadrature lookup table */
    static const int8_t QDEC[16] = {
         0, -1, +1,  0,
        +1,  0,  0, -1,
        -1,  0,  0, +1,
         0, +1, -1,  0
    };

    uint8_t enc_prev[5];
    int32_t enc_cnt[5] = {0, 0, 0, 0, 0};
    uint32_t enc_flash[5] = {0, 0, 0, 0, 0};

    uint32_t g2_init = gpio_read_bank(2u);
    for (int i = 0; i < 5; i++) {
        enc_prev[i] = (uint8_t)((g2_init >> (2 * i)) & 3u);
    }

    uint32_t frame = 0;
    uint32_t pwr_hold_frames = 0;
    uint32_t pwr_idle_state = gpio_read_pin(1u, 3u);

    int last_btn_row = -1, last_btn_bit = -1;
    int last_key_row = -1, last_key_bit = -1;

    for (;;) {
        /* 1. High-rate encoder polling (~50 samples over 25 ms = 2 kHz!) */
        for (int s = 0; s < 50; s++) {
            uint32_t g2 = gpio_read_bank(2u);
            for (int i = 0; i < 5; i++) {
                uint8_t cur = (uint8_t)((g2 >> (2 * i)) & 3u);
                if (cur != enc_prev[i]) {
                    int8_t d = QDEC[(enc_prev[i] << 2) | cur];
                    if (d != 0) {
                        enc_cnt[i] += d;
                        enc_flash[i] = 12u;
                    }
                    enc_prev[i] = cur;
                }
            }
            delay_us(450u);
        }

        /* 2. Scan 2 panel button rows & 5 keyboard rows */
        uint16_t p_rows[2];
        uint16_t k_rows[5];
        p_rows[0] = scan_panel_row(0u);
        p_rows[1] = scan_panel_row(1u);
        for (uint32_t r = 0; r < 5u; r++) {
            k_rows[r] = scan_key_row(r);
        }

        /* Track last active panel button & key contact */
        for (int r = 0; r < 2; r++) {
            for (int b = 0; b < 16; b++) {
                if ((p_rows[r] >> b) & 1u) { last_btn_row = r + 5; last_btn_bit = b; }
            }
        }
        int active_key_contacts = 0;
        for (int r = 0; r < 5; r++) {
            for (int b = 0; b < 16; b++) {
                if ((k_rows[r] >> b) & 1u) {
                    active_key_contacts++;
                    last_key_row = r;
                    last_key_bit = b;
                }
            }
        }

        /* 3. Render upright 240x320 UI */
        fill_rect(0, 0, LCD_W, LCD_H, COL_BG);

        /* Header bar */
        fill_rect(0, 0, LCD_W, 28, COL_PANEL);
        draw_str(6, 5, banner, banner_col, 1);
        draw_str(6, 16, subline, COL_DIM, 1);

        /* 4 animated tape bars */
        const uint16_t tcols[4] = {COL_BLUE, COL_GREEN, COL_AMBER, COL_ORANGE};
        for (int i = 0; i < 4; i++) {
            int bx = 6 + i * 58;
            int fw = (int)((frame * (uint32_t)(i + 2)) % 52u);
            fill_rect(bx, 32, 52, 5, COL_GRID);
            fill_rect(bx, 32, fw, 5, tcols[i]);
        }

        /* --- ENCODERS (GP2[0..9]) --- */
        draw_str(6, 43, "ENCODERS (GP2[0..9])", COL_CYAN, 1);
        for (int i = 0; i < 5; i++) {
            int ex = 6 + i * 46;
            uint16_t box_col = enc_flash[i] ? COL_ORANGE : COL_PANEL;
            if (enc_flash[i] > 0u) enc_flash[i]--;
            fill_rect(ex, 54, 42, 34, box_col);

            char elbl[3] = {'E', (char)('0' + i), '\0'};
            draw_str(ex + 4, 57, elbl, COL_WHITE, 1);

            char raw[3] = {(char)('0' + ((enc_prev[i] >> 1) & 1u)),
                           (char)('0' + (enc_prev[i] & 1u)), '\0'};
            draw_str(ex + 24, 57, raw, COL_DIM, 1);

            char cbuf[12];
            dec_i32(enc_cnt[i], cbuf);
            draw_str(ex + 4, 72, cbuf, COL_AMBER, 1);
        }

        /* --- PANEL BUTTONS (GP0[5..6] x GP6[15:1],GP8[10]) --- */
        draw_str(6, 95, "BUTTONS (R5,R6  BIT F=GP6[15])", COL_GREEN, 1);
        draw_str(44, 106, "0 1 2 3 4 5 6 7 8 9 A B C D E F", COL_DIM, 1);
        for (int r = 0; r < 2; r++) {
            int ry = 117 + r * 16;
            char rl[4] = {'R', (char)('5' + r), ':', '\0'};
            draw_str(6, ry + 1, rl, COL_WHITE, 1);
            for (int b = 0; b < 16; b++) {
                int act = (p_rows[r] >> b) & 1u;
                uint16_t c = act ? COL_ORANGE : ((b == 15) ? RGB565(60, 44, 72) : COL_GRID);
                fill_rect(42 + b * 12, ry, 10, 11, c);
            }
        }
        {
            char binfo[36];
            char h5[5], h6[5];
            hex16(p_rows[0], h5);
            hex16(p_rows[1], h6);
            draw_str(6, 151, "R5:", COL_DIM, 1);
            draw_str(24, 151, h5, COL_WHITE, 1);
            draw_str(54, 151, "R6:", COL_DIM, 1);
            draw_str(72, 151, h6, COL_WHITE, 1);
            if (last_btn_row >= 0) {
                static const char H[] = "0123456789ABCDEF";
                binfo[0] = 'L'; binfo[1] = 'A'; binfo[2] = 'S'; binfo[3] = 'T'; binfo[4] = ':';
                binfo[5] = 'R'; binfo[6] = (char)('0' + last_btn_row);
                binfo[7] = '-'; binfo[8] = 'B'; binfo[9] = H[last_btn_bit & 15];
                binfo[10] = '\0';
                draw_str(116, 151, binfo, COL_ORANGE, 1);
            }
        }

        /* --- 37-KEY INSTRUMENT KEYBOARD (GP0[0..4] x GP3[0..15]) --- */
        draw_str(6, 167, "37 KEYS (K0..K4 x GP3[0..15])", COL_BLUE, 1);
        for (int r = 0; r < 5; r++) {
            int ry = 179 + r * 14;
            char kl[4] = {'K', (char)('0' + r), ':', '\0'};
            draw_str(6, ry + 1, kl, COL_WHITE, 1);
            for (int b = 0; b < 16; b++) {
                int act = (k_rows[r] >> b) & 1u;
                fill_rect(42 + b * 12, ry, 10, 10, act ? COL_CYAN : COL_GRID);
            }
        }
        {
            char kcnt[12];
            dec_i32(active_key_contacts, kcnt);
            draw_str(6, 252, "KEY CONTACTS:", COL_DIM, 1);
            draw_str(88, 252, kcnt, active_key_contacts ? COL_CYAN : COL_WHITE, 1);
            if (last_key_row >= 0) {
                static const char H[] = "0123456789ABCDEF";
                char klast[12];
                klast[0] = 'L'; klast[1] = 'A'; klast[2] = 'S'; klast[3] = 'T'; klast[4] = ':';
                klast[5] = 'K'; klast[6] = (char)('0' + last_key_row);
                klast[7] = '-'; klast[8] = 'B'; klast[9] = H[last_key_bit & 15];
                klast[10] = '\0';
                draw_str(126, 252, klast, COL_AMBER, 1);
            }
        }

        /* --- SYSTEM STATUS FOOTER --- */
        fill_rect(6, 267, LCD_W - 12, 1, COL_GRID);
        uint32_t pwr = gpio_read_pin(1u, 3u);
        uint32_t ac  = gpio_read_pin(4u, 14u);
        uint32_t hp  = gpio_read_pin(1u, 2u);
        uint32_t sd  = gpio_read_pin(4u, 0u);

        draw_str(6,   273, pwr ? "PWR:1" : "PWR:0", (pwr != pwr_idle_state) ? COL_RED : COL_WHITE, 1);
        draw_str(54,  273, ac  ? "AC:1"  : "AC:0",  COL_GREEN, 1);
        draw_str(96,  273, hp  ? "HP:1"  : "HP:0",  COL_BLUE,  1);
        draw_str(138, 273, sd  ? "SD:1"  : "SD:0",  COL_AMBER, 1);

        char fbuf[12];
        dec_i32((int32_t)frame, fbuf);
        draw_str(186, 273, fbuf, COL_DIM, 1);

        draw_str(6, 288, "VOL KNOB = ANALOG POT (HW)", COL_DIM, 1);
        draw_str(6, 300, "HOLD PWR=OFF  SYNTH+PWR=UPD", COL_DIM, 1);

        lcd_flush();

        if (pwr != pwr_idle_state) {
            pwr_hold_frames++;
            if (pwr_hold_frames >= 30u) {
                power_shutdown();
            }
        } else {
            pwr_hold_frames = 0u;
        }

        frame++;
    }
}

#endif /* ELZ_HW_UI_H */
