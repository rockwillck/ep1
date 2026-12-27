/*
 * Gate 1 v5 Bare-Metal Bring-Up for Sonicware ELZ_1 play (TI TMS320C6748)
 * Linked at proven 0xC28B0500 entry address.
 *
 * - Plain register countdown delays (exact match to proven bisect.asm)
 * - No PSC1 calls before LCD reset (bmtd already enables GPIO + LCDC)
 * - Proven GP8[14] LCD reset -> exact stock MIPI DCS init -> L2WIBAR + LCDDMA flush
 * - Live 7-row scan readout (keys, buttons, 5 encoders) + proven Power shutdown
 */

#include <stdint.h>
#include "font5x7.h"

#define REG32(addr) (*(volatile uint32_t *)(addr))

/* C674x Cache Block Writeback-Invalidate (works regardless of L2CFG) */
#define L2WIBAR     REG32(0x01844010u)
#define L2WIWC      REG32(0x01844014u)

/* SYSCFG0 */
#define KICK0R      REG32(0x01C14038u)
#define KICK1R      REG32(0x01C1403Cu)
#define PINMUX(n)   REG32(0x01C14120u + 4u * (n))

/* GPIO (0x01E26000) — bank pair p = 0 (GP0/1), 1 (GP2/3), 2 (GP4/5), 3 (GP6/7), 4 (GP8) */
#define GPIO_DIR(p) REG32(0x01E26010u + 0x28u * (p))
#define GPIO_SET(p) REG32(0x01E26018u + 0x28u * (p))
#define GPIO_CLR(p) REG32(0x01E2601Cu + 0x28u * (p))
#define GPIO_IN(p)  REG32(0x01E26020u + 0x28u * (p))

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

#define LCD_W 320
#define LCD_H 240
#define FB_PIXELS (LCD_W * LCD_H)
#define FB_BYTES  (FB_PIXELS * 2u)

#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8) | (((g)&0xFC)<<3) | (((b)&0xF8)>>3)))
#define COL_BLACK   RGB565(0,   0,   0)
#define COL_WHITE   RGB565(255, 255, 255)
#define COL_DIM     RGB565(84,  84,  92)
#define COL_GRID    RGB565(40,  40,  46)
#define COL_BLUE    RGB565(63,  169, 245)
#define COL_GREEN   RGB565(76,  217, 100)
#define COL_AMBER   RGB565(245, 230, 202)
#define COL_ORANGE  RGB565(255, 107, 53)
#define COL_RED     RGB565(255, 64,  64)

/* Framebuffer in clean DDR2 RAM (0xC2400000, inside cached MAR 194, well below code) */
static uint16_t * const g_fb = (uint16_t *)0xC2400000u;

static void spin_cycles(uint32_t iters) {
    volatile uint32_t i = iters;
    while (i-- > 0u) {}
}

static void delay_ms(uint32_t ms) {
    /* ~30,000 volatile loop iterations ~ 1 ms @ 456 MHz */
    while (ms--) spin_cycles(30000u);
}

static void delay_us(uint32_t us) {
    spin_cycles(us * 30u);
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
    /* Proven hardware reset pulse on GP8[14] (bmtd already enabled LCDC & PINMUX16..19) */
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
    cache_wbinv_range(fb_addr, FB_BYTES);
    LIDD_CS0_ADDR      = 0x002Cu;
    LCDDMA_FB0_BASE    = fb_addr;
    LCDDMA_FB0_CEILING = fb_addr + (FB_BYTES - 2u);
    LIDD_CTRL |= (1u << 8);
    for (g = 0; g < 2000000u && (LCD_STAT & (1u << 8)) == 0u; g++) {}
    LIDD_CTRL &= ~(1u << 8);
    for (g = 0; g < 2000000u && (LCD_STAT & 1u) == 0u; g++) {}
}

static inline void put_px(int x, int y, uint16_t col) {
    if ((unsigned)x < LCD_W && (unsigned)y < LCD_H) {
        g_fb[x * LCD_H + y] = col;
    }
}

static void fill_rect(int x, int y, int w, int h, uint16_t col) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w) > LCD_W ? LCD_W : (x + w);
    int y1 = (y + h) > LCD_H ? LCD_H : (y + h);
    for (int cx = x0; cx < x1; cx++) {
        uint16_t *p = &g_fb[cx * LCD_H + y0];
        for (int cy = y0; cy < y1; cy++) *p++ = col;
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

static void dec_u32(uint32_t v, char *out) {
    char tmp[12];
    int n = 0;
    if (v == 0) { out[0] = '0'; out[1] = '\0'; return; }
    while (v > 0 && n < 11) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = '\0';
}

static void power_shutdown(void) {
    fill_rect(0, 0, LCD_W, LCD_H, COL_BLACK);
    draw_str(64, 112, "SHUTTING DOWN...", COL_ORANGE, 2);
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

int main(void) {
    /* 1. Reset & init LCD first (proven GP8[14] flash + stock DCS + DMA) */
    lcd_init_stock();

    /* 2. Unlock SYSCFG0 & configure GP0[0..6] outputs for 7-row scan */
    KICK0R = 0x83E70B13u;
    KICK1R = 0x95A4F1E0u;
    PINMUX(1) = (PINMUX(1) & 0x0000000Fu) | 0x88888880u;
    for (uint32_t b = 0; b <= 6; b++) {
        gpio_set_dir_out(0u, b);
        gpio_write(0u, b, 0u);
    }
    gpio_set_dir_in(1u, 3u);
    gpio_set_dir_in(1u, 2u);
    gpio_set_dir_in(4u, 0u);
    gpio_set_dir_in(4u, 14u);

    uint32_t frame = 0;
    uint32_t pwr_hold_frames = 0;
    uint32_t pwr_idle_state = gpio_read_pin(1u, 3u);

    for (;;) {
        fill_rect(0, 0, LCD_W, LCD_H, COL_BLACK);
        draw_str(10, 8, "ELZ-TAPE  GATE 1 LIVE", COL_WHITE, 1);
        char fbuf[16];
        dec_u32(frame, fbuf);
        draw_str(250, 8, fbuf, COL_DIM, 1);
        fill_rect(10, 20, 300, 1, COL_GRID);

        const uint16_t cols[4] = {COL_BLUE, COL_GREEN, COL_AMBER, COL_ORANGE};
        for (int i = 0; i < 4; i++) {
            int bx = 10 + i * 76;
            int fill_w = (int)(((frame * (uint32_t)(i + 2)) % 68u));
            fill_rect(bx, 26, 68, 6, COL_GRID);
            fill_rect(bx, 26, fill_w, 6, cols[i]);
        }

        draw_str(10, 42, "ROW   GP6/8    GP3      BITS(GP6/8)", COL_DIM, 1);
        for (uint32_t row = 0; row < 7u; row++) {
            GPIO_CLR(0) = 0x7Fu;
            GPIO_SET(0) = (1u << row);
            delay_us(40u);

            uint32_t g6 = gpio_read_bank(6u);
            uint32_t g8 = gpio_read_bank(8u);
            uint32_t g3 = gpio_read_bank(3u);
            uint16_t c68 = (uint16_t)(((g6 & 0x7FFFu) << 1) | ((g8 >> 10) & 1u));
            uint16_t c3  = (uint16_t)(g3 & 0xFFFFu);

            int ry = 56 + (int)row * 18;
            char rlbl[4] = {'R', (char)('0' + row), ':', '\0'};
            draw_str(10, ry, rlbl, (row < 5u) ? COL_BLUE : COL_GREEN, 1);

            char h68[5], h3[5];
            hex16(c68, h68);
            hex16(c3,  h3);
            draw_str(44,  ry, h68, COL_WHITE, 1);
            draw_str(98,  ry, h3,  COL_AMBER, 1);

            for (int b = 0; b < 16; b++) {
                int active = (c68 >> b) & 1u;
                fill_rect(152 + b * 10, ry, 8, 8, active ? COL_ORANGE : COL_GRID);
            }
        }
        GPIO_CLR(0) = 0x7Fu;

        uint32_t pwr = gpio_read_pin(1u, 3u);
        uint32_t ac  = gpio_read_pin(4u, 14u);
        uint32_t hp  = gpio_read_pin(1u, 2u);
        uint32_t sd  = gpio_read_pin(4u, 0u);

        fill_rect(10, 188, 300, 1, COL_GRID);
        draw_str(10,  196, pwr ? "PWR:1" : "PWR:0", (pwr != pwr_idle_state) ? COL_RED : COL_WHITE, 1);
        draw_str(76,  196, ac  ? "AC:1"  : "AC:0",  COL_GREEN, 1);
        draw_str(136, 196, hp  ? "HP:1"  : "HP:0",  COL_BLUE,  1);
        draw_str(196, 196, sd  ? "SD:1"  : "SD:0",  COL_AMBER, 1);
        draw_str(10,  214, "PRESS KEYS/BTNS/KNOBS  HOLD PWR=OFF", COL_DIM, 1);
        draw_str(10,  226, "RECOVERY: HOLD SYNTH + POWER", COL_DIM, 1);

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
        delay_ms(30u);
    }
}
