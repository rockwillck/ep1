#pragma once

#include <stdint.h>
#include "../core/hal/hal_types.h"

namespace elz {
namespace art { struct RleSprite; }
namespace ui {

/* Lightweight zero-heap 240x320 RGB565 vector & pixel renderer */
class Canvas {
public:
    explicit Canvas(uint16_t* fb) : fb_(fb) {}

    uint16_t* data() { return fb_; }

    void clear(uint16_t color);
    static void init_retro_backdrop();
    void clear_retro();

    inline void pixel(int x, int y, uint16_t color) {
        if ((unsigned)x < (unsigned)LCD_W && (unsigned)y < (unsigned)LCD_H) {
            fb_[y * LCD_W + x] = color;
        }
    }

    /* Fast additive RGB565 glow pixel (scale_div2 = 1 for half, 2 for quarter brightness) */
    void add_pixel(int x, int y, uint16_t color, int shift = 1);
    void blend_pixel(int x, int y, uint16_t color, uint8_t a4);
    void glow_disc(int cx, int cy, int r, uint16_t color, uint8_t max_a4 = 8);
    void line_glow(int x0, int y0, int x1, int y1, uint16_t core_col, uint16_t glow_col);
    void circle_glow(int cx, int cy, int r, uint16_t core_col, uint16_t glow_col);
    void star_flare(int cx, int cy, int r, uint16_t core_col, uint16_t halo_col);

    void fill_rect(int x, int y, int w, int h, uint16_t color);
    void stroke_rect(int x, int y, int w, int h, uint16_t color);
    void fill_rrect(int x, int y, int w, int h, int r, uint16_t color);
    void stroke_rrect(int x, int y, int w, int h, int r, uint16_t color);
    void hline(int x, int y, int w, uint16_t color);
    void vline(int x, int y, int h, uint16_t color);
    void line(int x0, int y0, int x1, int y1, uint16_t color);
    void line_thick(int x0, int y0, int x1, int y1, uint16_t color);
    void quad_bezier(int x0, int y0, int cx, int cy, int x1, int y1, uint16_t color, bool thick = false);
    void circle(int cx, int cy, int r, uint16_t color);
    void fill_circle(int cx, int cy, int r, uint16_t color);
    void fill_poly(const int16_t* xs, const int16_t* ys, int n, uint16_t color);
    void stroke_poly(const int16_t* xs, const int16_t* ys, int n, uint16_t color, bool thick = false);

    /* Procedural Retrofuture Shaded Sprite Blitters (zero-heap, auto RGB/BGR, 4-bit alpha!) */
    void draw_sprite(const art::RleSprite& sp, int x0, int y0);
    void draw_sprite_scaled(const art::RleSprite& sp, int cx, int cy, float sx, float sy);
    void draw_sprite_rot(const art::RleSprite& sp, int pivot_x, int pivot_y,
                         float anchor_x, float anchor_y, float angle_rad, float scale = 1.0f);
    /* Corner-locked cosine-arch vertical warp blitter for animated shaded lips (keeps corners joined!) */
    void draw_sprite_arch(const art::RleSprite& sp, int cx, int base_y,
                          float sx, float sy, float arch_dy, bool is_upper);

    /* Crisp 5x7 uppercase/symbols bitmap font (scale = 1 or 2) */
    void draw_char(int x, int y, char ch, uint16_t color, int scale = 1);
    void text(int x, int y, const char* s, uint16_t color, int scale = 1);
    void text_right(int x_right, int y, const char* s, uint16_t color, int scale = 1);
    void text_center(int cx, int y, const char* s, uint16_t color, int scale = 1);
    int  text_width(const char* s, int scale = 1) const;

    /* Formatting helpers (no printf/malloc dependency!) */
    static void fmt_int(int32_t v, char* out, int cap);
    static void fmt_pct(float norm01, char* out, int cap);
    static void fmt_signed(int32_t v, char* out, int cap);
    static void fmt_time(float seconds, char* out, int cap);
    static void fmt_hz(float hz, char* out, int cap);

    /* Minimal OP-1 bare footer parameter (pure black, tiny color dot + value, zero boxes) */
    void draw_knob_min(int slot0_3, const char* label, const char* val_str, uint16_t accent, bool highlight = false);
    void draw_knob_bar(int slot0_3, const char* label, const char* val_str,
                       float norm01, uint16_t accent, bool highlight = false);
    void draw_pill(int x, int y, int w, int h, const char* label,
                   uint16_t bg, uint16_t fg, uint16_t border = 0);

private:
    uint16_t* fb_;
};

} // namespace ui
} // namespace elz
