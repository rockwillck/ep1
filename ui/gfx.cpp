#include "gfx.h"
#include "font_smooth.h"
#include "art_sprites.h"
#include <math.h>

namespace elz {
namespace ui {

static int str_len(const char* s) {
    int n = 0;
    while (s && s[n]) n++;
    return n;
}

static uint16_t s_retro_bg[LCD_W * LCD_H];
static bool s_retro_ready = false;
/* Zero-heap scratch decode buffer for scaled/rotated sprites (max 176x132 = 23 KB in cached .far DDR2) */
static uint8_t s_spr_dec[176 * 132];

static inline uint16_t blend565_a4(uint16_t dst, uint16_t src, uint8_t a4) {
    if (a4 >= 15u) return src;
    if (a4 == 0u)  return dst;
    /* Channel-symmetric for both RGB565 (Desktop) and BGR565 (ELZ_1 play TFT)! */
    uint32_t dr = (dst >> 11) & 0x1Fu, dg = (dst >> 5) & 0x3Fu, db = dst & 0x1Fu;
    uint32_t sr = (src >> 11) & 0x1Fu, sg = (src >> 5) & 0x3Fu, sb = src & 0x1Fu;
    uint32_t ia = 15u - a4;
    uint32_t r = (sr * a4 + dr * ia + 7u) / 15u;
    uint32_t g = (sg * a4 + dg * ia + 7u) / 15u;
    uint32_t b = (sb * a4 + db * ia + 7u) / 15u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint16_t add565_shift(uint16_t dst, uint16_t src, int shift) {
    uint32_t dr = (dst >> 11) & 0x1Fu, dg = (dst >> 5) & 0x3Fu, db = dst & 0x1Fu;
    uint32_t sr = ((src >> 11) & 0x1Fu) >> shift;
    uint32_t sg = ((src >> 5)  & 0x3Fu) >> shift;
    uint32_t sb = ( src        & 0x1Fu) >> shift;
    uint32_t r = dr + sr; if (r > 31u) r = 31u;
    uint32_t g = dg + sg; if (g > 63u) g = 63u;
    uint32_t b = db + sb; if (b > 31u) b = 31u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

void Canvas::init_retro_backdrop() {
    if (s_retro_ready) return;
    uint32_t rng = 0x5A3C9E17u;
    auto next_u8 = [&]() -> uint8_t {
        rng = rng * 1664525u + 1013904223u;
        return (uint8_t)(rng >> 24);
    };

    /* 1. High-contrast 90s Deep Cosmic Space-Blue Nebula + Authentic Analog Film Grain!
     * Calibrated specifically for backlit TFT so the cool cobalt/indigo space glow is rich & unmistakable! */
    for (int y = 0; y < LCD_H; y++) {
        float fy = (float)y;
        for (int x = 0; x < LCD_W; x++) {
            float fx = (float)x;
            float dx1 = (fx - 108.0f) / 135.0f;
            float dy1 = (fy - 138.0f) / 145.0f;
            float d1 = dx1 * dx1 + dy1 * dy1;
            float neb1 = (d1 < 2.2f) ? (1.0f - d1 * 0.45f) : 0.0f;
            if (neb1 > 0.0f) neb1 *= neb1;

            float dx2 = (fx - 178.0f) / 120.0f;
            float dy2 = (fy - 210.0f) / 130.0f;
            float d2 = dx2 * dx2 + dy2 * dy2;
            float neb2 = (d2 < 2.0f) ? (1.0f - d2 * 0.5f) : 0.0f;
            if (neb2 > 0.0f) neb2 *= neb2;

            int grain = (int)(next_u8() % 23u) - 11; /* crisp vintage -11..+11 grain */
            int r  = 10 + (int)(neb1 * 18.0f + neb2 * 28.0f) + grain;
            int gr = 20 + (int)(neb1 * 42.0f + neb2 * 14.0f) + grain;
            int b  = 48 + (int)(neb1 * 76.0f + neb2 * 52.0f) + grain;
            if (r < 4) r = 4; else if (r > 78) r = 78;
            if (gr < 8) gr = 8; else if (gr > 110) gr = 110;
            if (b < 24) b = 24; else if (b > 165) b = 165;
            s_retro_bg[y * LCD_W + x] = rgb565((uint8_t)r, (uint8_t)gr, (uint8_t)b);
        }
    }

    /* 2. Sprinkle ~95 crisp stars + soft retrofuture hero star glints */
    for (int s = 0; s < 95; s++) {
        int sx = 6 + (int)(next_u8() % (LCD_W - 12));
        int sy = 34 + (int)(next_u8() % 236);
        uint8_t kind = next_u8();
        uint16_t scol = (kind < 45) ? col::CYAN : ((kind < 85) ? col::VIOLET : ((kind < 115) ? col::AMBER : col::TEXT));
        s_retro_bg[sy * LCD_W + sx] = add565_shift(s_retro_bg[sy * LCD_W + sx], scol, (kind & 1) ? 0 : 1);
        if (kind > 220) {
            s_retro_bg[sy * LCD_W + sx - 1] = add565_shift(s_retro_bg[sy * LCD_W + sx - 1], scol, 1);
            s_retro_bg[sy * LCD_W + sx + 1] = add565_shift(s_retro_bg[sy * LCD_W + sx + 1], scol, 1);
            s_retro_bg[(sy - 1) * LCD_W + sx] = add565_shift(s_retro_bg[(sy - 1) * LCD_W + sx], scol, 1);
            s_retro_bg[(sy + 1) * LCD_W + sx] = add565_shift(s_retro_bg[(sy + 1) * LCD_W + sx], scol, 1);
        }
    }
    s_retro_ready = true;
}

static bool decode_rle_to_scratch(const art::RleSprite& sp) {
    uint32_t total = (uint32_t)sp.w * (uint32_t)sp.h;
    if (total > sizeof(s_spr_dec)) return false;
    uint32_t out = 0;
    const uint8_t* p = sp.data;
    const uint32_t n = sp.data_len;
    for (uint32_t i = 0; i < n && out < total; i++) {
        uint8_t b = p[i];
        if (b & 0x80u) {
            uint32_t cnt = (uint32_t)(b & 0x7Fu) + 1u;
            while (cnt-- && out < total) s_spr_dec[out++] = 0xFFu; /* transparent */
        } else {
            s_spr_dec[out++] = b;
        }
    }
    while (out < total) s_spr_dec[out++] = 0xFFu;
    return true;
}

void Canvas::draw_sprite(const art::RleSprite& sp, int x0, int y0) {
    const int sw = (int)sp.w;
    const int sh = (int)sp.h;
    int x = 0, y = 0;
    const uint8_t* p = sp.data;
    const uint32_t n = sp.data_len;
    for (uint32_t i = 0; i < n && y < sh; i++) {
        uint8_t b = p[i];
        if (b & 0x80u) {
            int skip = (int)(b & 0x7Fu) + 1;
            x += skip;
            while (x >= sw) { x -= sw; y++; }
        } else {
            int dx = x0 + x;
            int dy = y0 + y;
            if ((unsigned)dx < (unsigned)LCD_W && (unsigned)dy < (unsigned)LCD_H) {
                uint8_t a4 = sp.pal_a4[b];
                uint16_t sc = sp.pal_col[b];
                int idx = dy * LCD_W + dx;
                fb_[idx] = (a4 >= 15u) ? sc : blend565_a4(fb_[idx], sc, a4);
            }
            if (++x >= sw) { x = 0; y++; }
        }
    }
}

void Canvas::draw_sprite_scaled(const art::RleSprite& sp, int cx, int cy, float sx, float sy) {
    if (sx < 0.1f || sy < 0.1f) return;
    if (!decode_rle_to_scratch(sp)) return;
    const int sw = (int)sp.w, sh = (int)sp.h;
    int dw = (int)((float)sw * sx + 0.5f);
    int dh = (int)((float)sh * sy + 0.5f);
    if (dw < 2 || dh < 2) return;
    int x0 = cx - dw / 2;
    int y0 = cy - dh / 2;
    /* Fixed-point 16.16 inverse step for ultra-fast C6748 blit */
    uint32_t step_x = (uint32_t)(((uint32_t)sw << 16) / (uint32_t)dw);
    uint32_t step_y = (uint32_t)(((uint32_t)sh << 16) / (uint32_t)dh);

    int dy0 = (y0 < 0) ? -y0 : 0;
    int dy1 = (y0 + dh > LCD_H) ? (LCD_H - y0) : dh;
    int dx0 = (x0 < 0) ? -x0 : 0;
    int dx1 = (x0 + dw > LCD_W) ? (LCD_W - x0) : dw;

    for (int dy = dy0; dy < dy1; dy++) {
        int src_y = (int)(((uint32_t)dy * step_y) >> 16);
        if (src_y >= sh) src_y = sh - 1;
        const uint8_t* row = s_spr_dec + src_y * sw;
        uint16_t* dst = fb_ + (y0 + dy) * LCD_W;
        uint32_t ux = (uint32_t)dx0 * step_x;
        for (int dx = dx0; dx < dx1; dx++) {
            int src_x = (int)(ux >> 16);
            ux += step_x;
            uint8_t pi = row[src_x];
            if (pi != 0xFFu) {
                uint8_t a4 = sp.pal_a4[pi];
                uint16_t sc = sp.pal_col[pi];
                int px = x0 + dx;
                dst[px] = (a4 >= 15u) ? sc : blend565_a4(dst[px], sc, a4);
            }
        }
    }
}

void Canvas::draw_sprite_rot(const art::RleSprite& sp, int pivot_x, int pivot_y,
                             float anchor_x, float anchor_y, float angle_rad, float scale) {
    if (scale < 0.1f) return;
    if (!decode_rle_to_scratch(sp)) return;
    const int sw = (int)sp.w, sh = (int)sp.h;
    float ca = cosf(angle_rad) / scale;
    float sa = sinf(angle_rad) / scale;
    int rad = (int)(hypotf((float)sw, (float)sh) * scale) + 2;
    int x0 = pivot_x - rad; if (x0 < 0) x0 = 0;
    int x1 = pivot_x + rad; if (x1 >= LCD_W) x1 = LCD_W - 1;
    int y0 = pivot_y - rad; if (y0 < 0) y0 = 0;
    int y1 = pivot_y + rad; if (y1 >= LCD_H) y1 = LCD_H - 1;

    for (int py = y0; py <= y1; py++) {
        float dy = (float)(py - pivot_y);
        uint16_t* dst = fb_ + py * LCD_W;
        for (int px = x0; px <= x1; px++) {
            float dx = (float)(px - pivot_x);
            int sx = (int)(dx * ca + dy * sa + anchor_x + 0.5f);
            int sy = (int)(-dx * sa + dy * ca + anchor_y + 0.5f);
            if ((unsigned)sx < (unsigned)sw && (unsigned)sy < (unsigned)sh) {
                uint8_t pi = s_spr_dec[sy * sw + sx];
                if (pi != 0xFFu) {
                    uint8_t a4 = sp.pal_a4[pi];
                    uint16_t sc = sp.pal_col[pi];
                    dst[px] = (a4 >= 15u) ? sc : blend565_a4(dst[px], sc, a4);
                }
            }
        }
    }
}

void Canvas::draw_sprite_arch(const art::RleSprite& sp, int cx, int base_y,
                              float sx, float sy, float arch_dy, bool is_upper) {
    /* Draws upper or lower shaded lip anchored at exact mouth-corner seam base_y:
     * Corners (|u|=1) stay 100% locked together at base_y, while center (u=0) arches smoothly open by arch_dy! */
    if (sx < 0.1f || sy < 0.1f) return;
    if (!decode_rle_to_scratch(sp)) return;
    const int sw = (int)sp.w, sh = (int)sp.h;
    int dw = (int)((float)sw * sx + 0.5f);
    int dh = (int)((float)sh * sy + 0.5f);
    if (dw < 4 || dh < 2) return;
    int x0 = cx - dw / 2;
    /* Upper lip seam sits near y=32/38 of sprite; lower lip seam sits near y=5/36 of sprite */
    int seam_px = is_upper ? (int)(32.0f * sy) : (int)(5.0f * sy);
    int y_anchor = base_y - seam_px;

    uint32_t step_x = (uint32_t)(((uint32_t)sw << 16) / (uint32_t)dw);
    uint32_t step_y = (uint32_t)(((uint32_t)sh << 16) / (uint32_t)dh);
    float inv_half = 2.0f / (float)dw;

    for (int dx = 0; dx < dw; dx++) {
        int px = x0 + dx;
        if ((unsigned)px >= (unsigned)LCD_W) continue;
        float u = ((float)dx * inv_half - 1.0f) / 0.86f; /* exact 0 arch right at lip corners (x=8 & x=108)! */
        if (u < -1.0f) u = -1.0f;
        if (u >  1.0f) u =  1.0f;
        float c = cosf(u * 1.5707963f);
        if (c < 0.0f) c = 0.0f;
        float arch = c * sqrtf(c); /* smooth natural cosine^1.5 mouth opening curve: 0 at corners, 1 at center! */
        int col_shift = (int)(arch * arch_dy + 0.5f);
        int col_y0 = y_anchor + (is_upper ? -col_shift : col_shift);
        int src_x = (int)(((uint32_t)dx * step_x) >> 16);
        if (src_x >= sw) src_x = sw - 1;

        uint32_t uy = 0u;
        for (int dy = 0; dy < dh; dy++) {
            int py = col_y0 + dy;
            int src_y = (int)(uy >> 16);
            uy += step_y;
            if ((unsigned)py >= (unsigned)LCD_H) continue;
            if (src_y >= sh) src_y = sh - 1;
            uint8_t pi = s_spr_dec[src_y * sw + src_x];
            if (pi != 0xFFu) {
                uint8_t a4 = sp.pal_a4[pi];
                uint16_t sc = sp.pal_col[pi];
                int idx = py * LCD_W + px;
                fb_[idx] = (a4 >= 15u) ? sc : blend565_a4(fb_[idx], sc, a4);
            }
        }
    }
}

void Canvas::clear_retro() {
    if (!s_retro_ready) init_retro_backdrop();
    const uint32_t* src = (const uint32_t*)s_retro_bg;
    uint32_t* dst = (uint32_t*)fb_;
    uint32_t words = (uint32_t)(LCD_W * LCD_H) >> 1;
    for (uint32_t i = 0; i < words; i++) dst[i] = src[i];
}

void Canvas::add_pixel(int x, int y, uint16_t color, int shift) {
    if ((unsigned)x < (unsigned)LCD_W && (unsigned)y < (unsigned)LCD_H) {
        fb_[y * LCD_W + x] = add565_shift(fb_[y * LCD_W + x], color, shift);
    }
}

void Canvas::blend_pixel(int x, int y, uint16_t color, uint8_t a4) {
    if ((unsigned)x < (unsigned)LCD_W && (unsigned)y < (unsigned)LCD_H) {
        int idx = y * LCD_W + x;
        fb_[idx] = blend565_a4(fb_[idx], color, a4);
    }
}

void Canvas::glow_disc(int cx, int cy, int r, uint16_t color, uint8_t max_a4) {
    if (r < 2 || max_a4 == 0u) return;
    int x0 = cx - r; if (x0 < 0) x0 = 0;
    int x1 = cx + r; if (x1 >= LCD_W) x1 = LCD_W - 1;
    int y0 = cy - r; if (y0 < 0) y0 = 0;
    int y1 = cy + r; if (y1 >= LCD_H) y1 = LCD_H - 1;
    int r2 = r * r;
    for (int y = y0; y <= y1; y++) {
        int dy = y - cy;
        int dy2 = dy * dy;
        uint16_t* row = fb_ + y * LCD_W;
        for (int x = x0; x <= x1; x++) {
            int dx = x - cx;
            int d2 = dx * dx + dy2;
            if (d2 >= r2) continue;
            /* Smooth quadratic airbrush falloff: (1 - d2/r2)^2 */
            uint32_t rem = (uint32_t)(r2 - d2);
            uint32_t fall = (rem * rem) / (uint32_t)r2;
            uint8_t a4 = (uint8_t)((fall * (uint32_t)max_a4) / (uint32_t)r2);
            if (a4 > 0u) row[x] = blend565_a4(row[x], color, a4);
        }
    }
}

void Canvas::line_glow(int x0, int y0, int x1, int y1, uint16_t core_col, uint16_t glow_col) {
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 512; guard++) {
        add_pixel(x0 - 1, y0, glow_col, 2);
        add_pixel(x0 + 1, y0, glow_col, 2);
        add_pixel(x0, y0 - 1, glow_col, 2);
        add_pixel(x0, y0 + 1, glow_col, 2);
        pixel(x0, y0, core_col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Canvas::circle_glow(int cx, int cy, int r, uint16_t core_col, uint16_t glow_col) {
    if (r <= 0) { pixel(cx, cy, core_col); return; }
    int x = r, y = 0, err = 1 - r;
    auto plot = [&](int px, int py) {
        add_pixel(px - 1, py, glow_col, 2);
        add_pixel(px + 1, py, glow_col, 2);
        add_pixel(px, py - 1, glow_col, 2);
        add_pixel(px, py + 1, glow_col, 2);
        pixel(px, py, core_col);
    };
    while (x >= y) {
        plot(cx + x, cy + y); plot(cx + y, cy + x);
        plot(cx - y, cy + x); plot(cx - x, cy + y);
        plot(cx - x, cy - y); plot(cx - y, cy - x);
        plot(cx + y, cy - x); plot(cx + x, cy - y);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void Canvas::star_flare(int cx, int cy, int r, uint16_t core_col, uint16_t halo_col) {
    if (r < 2) r = 2;
    /* Soft circular airbrush halo */
    int hr = (r * 3) / 4;
    if (hr > 3) {
        circle_glow(cx, cy, hr, halo_col, halo_col);
        if (hr > 6) circle_glow(cx, cy, hr - 1, halo_col, halo_col);
    }
    /* Soft glowing 4-point star-cross rays (classic 90s space-age optical flare!) */
    for (int d = 1; d <= r; d++) {
        int sh = (d < r / 3) ? 0 : ((d < (r * 2) / 3) ? 1 : 2);
        add_pixel(cx + d, cy, core_col, sh);
        add_pixel(cx - d, cy, core_col, sh);
        add_pixel(cx, cy + d, core_col, sh);
        add_pixel(cx, cy - d, core_col, sh);
        if (d < r / 2) {
            add_pixel(cx + d, cy - 1, halo_col, sh + 1);
            add_pixel(cx + d, cy + 1, halo_col, sh + 1);
            add_pixel(cx - d, cy - 1, halo_col, sh + 1);
            add_pixel(cx - d, cy + 1, halo_col, sh + 1);
            add_pixel(cx - 1, cy + d, halo_col, sh + 1);
            add_pixel(cx + 1, cy + d, halo_col, sh + 1);
            add_pixel(cx - 1, cy - d, halo_col, sh + 1);
            add_pixel(cx + 1, cy - d, halo_col, sh + 1);
        }
    }
    /* Diagonal mini shimmer + bright white core */
    int dr = r / 2;
    for (int d = 1; d <= dr; d++) {
        int sh = (d < dr / 2) ? 1 : 2;
        add_pixel(cx + d, cy + d, halo_col, sh);
        add_pixel(cx - d, cy - d, halo_col, sh);
        add_pixel(cx + d, cy - d, halo_col, sh);
        add_pixel(cx - d, cy + d, halo_col, sh);
    }
    fill_circle(cx, cy, 3, col::TEXT);
}

void Canvas::clear(uint16_t color) {
    /* Fast 32-bit packed fill using local pointer (halves DDR2 bus writes & stays interruptible!) */
    uint32_t pair = (uint32_t)color | ((uint32_t)color << 16);
    uint32_t* p = (uint32_t*)fb_;
    uint32_t words = (uint32_t)(LCD_W * LCD_H) >> 1;
    for (uint32_t i = 0; i < words; i++) p[i] = pair;
}

void Canvas::fill_rect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w) > LCD_W ? LCD_W : (x + w);
    int y1 = (y + h) > LCD_H ? LCD_H : (y + h);
    for (int cy = y0; cy < y1; cy++) {
        uint16_t* row = &fb_[cy * LCD_W + x0];
        for (int cx = x0; cx < x1; cx++) *row++ = color;
    }
}

void Canvas::hline(int x, int y, int w, uint16_t color) {
    fill_rect(x, y, w, 1, color);
}

void Canvas::vline(int x, int y, int h, uint16_t color) {
    fill_rect(x, y, 1, h, color);
}

void Canvas::stroke_rect(int x, int y, int w, int h, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    hline(x, y, w, color);
    hline(x, y + h - 1, w, color);
    vline(x, y, h, color);
    vline(x + w - 1, y, h, color);
}

void Canvas::fill_rrect(int x, int y, int w, int h, int r, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    if (r <= 1) { fill_rect(x, y, w, h, color); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    fill_rect(x + r, y, w - 2 * r, h, color);
    fill_rect(x, y + r, r, h - 2 * r, color);
    fill_rect(x + w - r, y + r, r, h - 2 * r, color);
    for (int dy = 0; dy < r; dy++) {
        int dx = (int)sqrtf((float)(r * r - (r - 1 - dy) * (r - 1 - dy)));
        int inset = r - dx;
        hline(x + inset, y + dy, w - 2 * inset, color);
        hline(x + inset, y + h - 1 - dy, w - 2 * inset, color);
    }
}

void Canvas::stroke_rrect(int x, int y, int w, int h, int r, uint16_t color) {
    if (w <= 0 || h <= 0) return;
    if (r <= 1) { stroke_rect(x, y, w, h, color); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    hline(x + r, y, w - 2 * r, color);
    hline(x + r, y + h - 1, w - 2 * r, color);
    vline(x, y + r, h - 2 * r, color);
    vline(x + w - 1, y + r, h - 2 * r, color);
    int px = r, py = 0, err = 1 - r;
    int cx0 = x + r, cy0 = y + r;
    int cx1 = x + w - 1 - r, cy1 = y + h - 1 - r;
    while (px >= py) {
        pixel(cx0 - px, cy0 - py, color); pixel(cx0 - py, cy0 - px, color);
        pixel(cx1 + px, cy0 - py, color); pixel(cx1 + py, cy0 - px, color);
        pixel(cx0 - px, cy1 + py, color); pixel(cx0 - py, cy1 + px, color);
        pixel(cx1 + px, cy1 + py, color); pixel(cx1 + py, cy1 + px, color);
        py++;
        if (err < 0) err += 2 * py + 1;
        else { px--; err += 2 * (py - px) + 1; }
    }
}

void Canvas::line(int x0, int y0, int x1, int y1, uint16_t color) {
    /* Clamp coordinates & bound iterations so bad/NaN coordinates can NEVER infinite-loop! */
    if (x0 < -64) x0 = -64;
    if (x0 > LCD_W + 64) x0 = LCD_W + 64;
    if (x1 < -64) x1 = -64;
    if (x1 > LCD_W + 64) x1 = LCD_W + 64;
    if (y0 < -64) y0 = -64;
    if (y0 > LCD_H + 64) y0 = LCD_H + 64;
    if (y1 < -64) y1 = -64;
    if (y1 > LCD_H + 64) y1 = LCD_H + 64;
    int dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 1024; guard++) {
        pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void Canvas::line_thick(int x0, int y0, int x1, int y1, uint16_t color) {
    line(x0, y0, x1, y1, color);
    line(x0, y0 + 1, x1, y1 + 1, color);
    line(x0 + 1, y0, x1 + 1, y1, color);
}

void Canvas::quad_bezier(int x0, int y0, int cx, int cy, int x1, int y1, uint16_t color, bool thick) {
    int px = x0, py = y0;
    const int steps = 14;
    for (int i = 1; i <= steps; i++) {
        float t = (float)i / (float)steps;
        float it = 1.0f - t;
        int x = (int)(it * it * (float)x0 + 2.0f * it * t * (float)cx + t * t * (float)x1 + 0.5f);
        int y = (int)(it * it * (float)y0 + 2.0f * it * t * (float)cy + t * t * (float)y1 + 0.5f);
        if (thick) line_thick(px, py, x, y, color);
        else       line(px, py, x, y, color);
        px = x; py = y;
    }
}

void Canvas::circle(int cx, int cy, int r, uint16_t color) {
    if (r <= 0) { pixel(cx, cy, color); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        pixel(cx + x, cy + y, color); pixel(cx + y, cy + x, color);
        pixel(cx - y, cy + x, color); pixel(cx - x, cy + y, color);
        pixel(cx - x, cy - y, color); pixel(cx - y, cy - x, color);
        pixel(cx + y, cy - x, color); pixel(cx + x, cy - y, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void Canvas::fill_circle(int cx, int cy, int r, uint16_t color) {
    if (r <= 0) { pixel(cx, cy, color); return; }
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        hline(cx - dx, cy + dy, 2 * dx + 1, color);
    }
}

void Canvas::fill_poly(const int16_t* xs, const int16_t* ys, int n, uint16_t color) {
    if (!xs || !ys || n < 3) return;
    int min_y = ys[0], max_y = ys[0];
    for (int i = 1; i < n; i++) {
        if (ys[i] < min_y) min_y = ys[i];
        if (ys[i] > max_y) max_y = ys[i];
    }
    if (max_y < 0 || min_y >= LCD_H) return;
    if (min_y < 0) min_y = 0;
    if (max_y >= LCD_H) max_y = LCD_H - 1;

    int16_t nodes[32];
    for (int y = min_y; y <= max_y; y++) {
        int cnt = 0;
        for (int i = 0; i < n; i++) {
            int j = (i + 1 == n) ? 0 : (i + 1);
            int y0 = ys[i], y1 = ys[j];
            if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) {
                if (cnt < 32) {
                    int x0 = xs[i], x1 = xs[j];
                    int32_t ix = (int32_t)x0 + ((int32_t)(y - y0) * (int32_t)(x1 - x0)) / (int32_t)(y1 - y0);
                    nodes[cnt++] = (int16_t)ix;
                }
            }
        }
        /* Insertion sort intersections ascending */
        for (int i = 1; i < cnt; i++) {
            int16_t key = nodes[i];
            int j = i - 1;
            while (j >= 0 && nodes[j] > key) {
                nodes[j + 1] = nodes[j];
                j--;
            }
            nodes[j + 1] = key;
        }
        for (int k = 0; k + 1 < cnt; k += 2) {
            int x0 = nodes[k];
            int x1 = nodes[k + 1];
            if (x1 < 0 || x0 >= LCD_W) continue;
            if (x0 < 0) x0 = 0;
            if (x1 >= LCD_W) x1 = LCD_W - 1;
            if (x1 >= x0) hline(x0, y, x1 - x0 + 1, color);
        }
    }
}

void Canvas::stroke_poly(const int16_t* xs, const int16_t* ys, int n, uint16_t color, bool thick) {
    if (!xs || !ys || n < 2) return;
    for (int i = 0; i < n; i++) {
        int j = (i + 1 == n) ? 0 : (i + 1);
        if (thick) line_thick(xs[i], ys[i], xs[j], ys[j], color);
        else       line(xs[i], ys[i], xs[j], ys[j], color);
    }
}

static inline const SmoothFont& pick_font(int scale) {
    if (scale >= 3) return FONT_XL;
    if (scale == 2) return FONT_MD;
    return FONT_SM;
}

static inline const SmoothGlyph* find_glyph(const SmoothFont& f, char ch) {
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    uint8_t u = (uint8_t)ch;
    for (uint16_t i = 0; i < f.count; i++) {
        if (f.glyphs[i].ch == u) return &f.glyphs[i];
    }
    return nullptr;
}

/* Fast 4-bit alpha blend of foreground RGB565 onto current framebuffer pixel */
static inline uint16_t blend565_a4(uint16_t bg, uint16_t fg, uint32_t a4) {
    if (a4 >= 15u) return fg;
    if (a4 == 0u)  return bg;
    if (bg == 0u) {
        /* Fast path on pure #000000 OP-1 black canvas! */
        uint32_t r = (((fg >> 11) & 0x1Fu) * a4 + 7u) / 15u;
        uint32_t g = (((fg >>  5) & 0x3Fu) * a4 + 7u) / 15u;
        uint32_t b = (( fg        & 0x1Fu) * a4 + 7u) / 15u;
        return (uint16_t)((r << 11) | (g << 5) | b);
    }
    uint32_t inv = 15u - a4;
    uint32_t r = (((fg >> 11) & 0x1Fu) * a4 + ((bg >> 11) & 0x1Fu) * inv + 7u) / 15u;
    uint32_t g = (((fg >>  5) & 0x3Fu) * a4 + ((bg >>  5) & 0x3Fu) * inv + 7u) / 15u;
    uint32_t b = (( fg        & 0x1Fu) * a4 + ( bg        & 0x1Fu) * inv + 7u) / 15u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static int measure_text_px(const SmoothFont& f, const char* s) {
    int w = 0;
    while (s && *s) {
        const SmoothGlyph* g = find_glyph(f, *s++);
        w += g ? (int)g->adv : (f.px_size / 3);
    }
    return w;
}

void Canvas::draw_char(int x, int y, char ch, uint16_t color, int scale) {
    const SmoothFont& f = pick_font(scale);
    const SmoothGlyph* g = find_glyph(f, ch);
    if (!g || g->w == 0 || g->h == 0) return;

    const int gx0 = x + g->ox;
    const int gy0 = y + g->oy;
    const uint8_t* src = f.data + g->offset;
    const int row_bytes = (g->w + 1) >> 1;

    for (int r = 0; r < (int)g->h; r++) {
        int py = gy0 + r;
        if ((unsigned)py >= (unsigned)LCD_H) continue;
        const uint8_t* srow = src + r * row_bytes;
        uint16_t* drow = &fb_[py * LCD_W];
        for (int c = 0; c < (int)g->w; c++) {
            int px = gx0 + c;
            if ((unsigned)px >= (unsigned)LCD_W) continue;
            uint8_t byte = srow[c >> 1];
            uint32_t a4 = (c & 1) ? (byte & 0x0Fu) : (byte >> 4);
            if (a4) {
                drow[px] = blend565_a4(drow[px], color, a4);
            }
        }
    }
}

void Canvas::text(int x, int y, const char* s, uint16_t color, int scale) {
    if (!s) return;
    const SmoothFont& f = pick_font(scale);
    while (*s) {
        char ch = *s++;
        const SmoothGlyph* g = find_glyph(f, ch);
        if (g) {
            draw_char(x, y, ch, color, scale);
            x += (int)g->adv;
        } else {
            x += f.px_size / 3;
        }
    }
}

void Canvas::text_right(int x_right, int y, const char* s, uint16_t color, int scale) {
    const SmoothFont& f = pick_font(scale);
    int w = measure_text_px(f, s);
    text(x_right - w, y, s, color, scale);
}

void Canvas::text_center(int cx, int y, const char* s, uint16_t color, int scale) {
    const SmoothFont& f = pick_font(scale);
    int w = measure_text_px(f, s);
    text(cx - w / 2, y, s, color, scale);
}

int Canvas::text_width(const char* s, int scale) const {
    if (!s) return 0;
    const SmoothFont& f = pick_font(scale);
    return measure_text_px(f, s);
}

void Canvas::fmt_int(int32_t v, char* out, int cap) {
    if (cap <= 1) { if (cap == 1) out[0] = '\0'; return; }
    char tmp[16];
    int p = 0;
    uint32_t u;
    if (v < 0) {
        out[p++] = '-';
        u = (uint32_t)(-v);
    } else {
        u = (uint32_t)v;
    }
    int n = 0;
    if (u == 0u) tmp[n++] = '0';
    while (u > 0u && n < 12) {
        tmp[n++] = (char)('0' + (u % 10u));
        u /= 10u;
    }
    for (int i = n - 1; i >= 0 && p < cap - 1; i--) out[p++] = tmp[i];
    out[p] = '\0';
}

void Canvas::fmt_signed(int32_t v, char* out, int cap) {
    if (v > 0 && cap > 2) {
        out[0] = '+';
        fmt_int(v, out + 1, cap - 1);
    } else {
        fmt_int(v, out, cap);
    }
}

void Canvas::fmt_pct(float norm01, char* out, int cap) {
    int pct = (int)(norm01 * 100.0f + 0.5f);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    fmt_int(pct, out, cap - 1);
    int l = str_len(out);
    if (l < cap - 1) { out[l] = '%'; out[l + 1] = '\0'; }
}

void Canvas::fmt_time(float seconds, char* out, int cap) {
    if (seconds < 0.0f) seconds = 0.0f;
    int total_tenths = (int)(seconds * 10.0f + 0.5f);
    int tenths = total_tenths % 10;
    int total_sec = total_tenths / 10;
    int sec = total_sec % 60;
    int min = (total_sec / 60) % 100;
    if (cap < 8) { if (cap > 0) out[0] = '\0'; return; }
    out[0] = (char)('0' + (min / 10));
    out[1] = (char)('0' + (min % 10));
    out[2] = ':';
    out[3] = (char)('0' + (sec / 10));
    out[4] = (char)('0' + (sec % 10));
    out[5] = '.';
    out[6] = (char)('0' + tenths);
    out[7] = '\0';
}

void Canvas::fmt_hz(float hz, char* out, int cap) {
    if (hz >= 1000.0f) {
        int khz10 = (int)(hz / 100.0f + 0.5f);
        int whole = khz10 / 10;
        int frac = khz10 % 10;
        char b1[8];
        fmt_int(whole, b1, sizeof(b1));
        int l = str_len(b1);
        int p = 0;
        for (int i = 0; i < l && p < cap - 4; i++) out[p++] = b1[i];
        out[p++] = '.';
        out[p++] = (char)('0' + frac);
        out[p++] = 'K';
        out[p] = '\0';
    } else {
        int ihz = (int)(hz + 0.5f);
        fmt_int(ihz, out, cap - 2);
        int l = str_len(out);
        if (l + 2 < cap) { out[l] = 'H'; out[l + 1] = 'Z'; out[l + 2] = '\0'; }
    }
}

/* Authentic OP-1 Minimal Bare Parameter Legend on Pure Black (no boxes, no bars!) */
void Canvas::draw_knob_min(int slot0_3, const char* label, const char* val_str, uint16_t accent, bool highlight) {
    const int cx = 30 + slot0_3 * 60;
    const int y  = 286;
    if (highlight) fill_rect(cx - 10, y - 4, 20, 2, accent);
    else           fill_circle(cx, y - 3, 2, accent);
    text_center(cx, y + 2,  val_str, accent, 1);
    text_center(cx, y + 15, label,   col::DIM, 1);
}

/* Signature OP-1 Bottom 4-Encoder Color Bar (kept for compatibility) */
void Canvas::draw_knob_bar(int slot0_3, const char* label, const char* val_str,
                           float norm01, uint16_t accent, bool highlight) {
    (void)norm01;
    draw_knob_min(slot0_3, label, val_str, accent, highlight);
}

void Canvas::draw_pill(int x, int y, int w, int h, const char* label,
                       uint16_t bg, uint16_t fg, uint16_t border) {
    fill_rrect(x, y, w, h, 3, bg);
    if (border != 0) stroke_rrect(x, y, w, h, 3, border);
    text_center(x + w / 2, y + (h - 7) / 2, label, fg, 1);
}

} // namespace ui
} // namespace elz
