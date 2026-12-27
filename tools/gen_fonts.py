#!/usr/bin/env python3
"""
Generate smooth 4-bit anti-aliased Bubbler One minimalist font tables (ui/font_smooth.h).
Produces three matched sizes of the EXACT same ultra-thin circular typeface:
  - FONT_SM (14 px): ASCII 32..95 (UI labels, values, lists, headers)
  - FONT_MD (22 px): ASCII 32..95 (Sub-headers, popups)
  - FONT_XL (116 px): Digits '0'..'9' (Giant smooth Endless Sequencer numerals)
"""

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
OUT_H = ROOT / "ui" / "font_smooth.h"
FONT_PATH = str(ROOT / "tools" / "fonts" / "BubblerOne-Regular.ttf")


def bake_font(name: str, px_size: int, chars: str, gamma: float = 0.72):
    font = ImageFont.truetype(FONT_PATH, px_size)

    ascent, descent = font.getmetrics()
    line_h = ascent + descent

    # Normalize vertical origin to top of capital 'H' / '0' so text(x, y, ...) aligns cleanly
    ref_bb = font.getbbox("0") or font.getbbox("H")
    cap_top = ref_bb[1] if ref_bb else 0

    glyphs = []
    bitmap_bytes = bytearray()

    for ch in chars:
        bbox = font.getbbox(ch)
        adv = int(round(font.getlength(ch)))
        if bbox is None or ch == " ":
            glyphs.append((ord(ch), 0, 0, 0, 0, max(adv, px_size // 3), len(bitmap_bytes)))
            continue

        x0, y0, x1, y1 = bbox
        gw = max(0, x1 - x0)
        gh = max(0, y1 - y0)
        if gw == 0 or gh == 0:
            glyphs.append((ord(ch), 0, 0, 0, 0, max(adv, 2), len(bitmap_bytes)))
            continue

        img = Image.new("L", (gw + 4, gh + 4), 0)
        draw = ImageDraw.Draw(img)
        draw.text((2 - x0, 2 - y0), ch, fill=255, font=font)

        # Tighten to actual non-zero alpha bounds
        tb = img.getbbox()
        if tb is None:
            glyphs.append((ord(ch), 0, 0, 0, 0, max(adv, 2), len(bitmap_bytes)))
            continue
        cropped = img.crop(tb)
        cw, ch_h = cropped.size
        ox = x0 + (tb[0] - 2)
        oy = (y0 + (tb[1] - 2)) - cap_top

        offset = len(bitmap_bytes)
        px = list(cropped.getdata())
        # Pack two 4-bit alpha pixels per byte with subtle LCD gamma boost for thin strokes
        for row in range(ch_h):
            row_start = row * cw
            for col in range(0, cw, 2):
                v0 = px[row_start + col]
                a0 = int(round(((v0 / 255.0) ** gamma) * 15.0)) if v0 > 0 else 0
                if a0 > 15:
                    a0 = 15
                if col + 1 < cw:
                    v1 = px[row_start + col + 1]
                    a1 = int(round(((v1 / 255.0) ** gamma) * 15.0)) if v1 > 0 else 0
                    if a1 > 15:
                        a1 = 15
                else:
                    a1 = 0
                bitmap_bytes.append((a0 << 4) | a1)

        glyphs.append((ord(ch), cw, ch_h, ox, oy, max(adv, cw + 1), offset))

    return {
        "name": name,
        "px_size": px_size,
        "ascent": ascent,
        "line_h": line_h,
        "glyphs": glyphs,
        "data": bytes(bitmap_bytes),
    }


def emit_font(f, info):
    n = info["name"]
    f.write(f"static const uint8_t {n}_DATA[{len(info['data'])}] = {{\n")
    data = info["data"]
    for i in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in data[i : i + 16])
        f.write(f"    {chunk},\n")
    f.write("};\n\n")

    f.write(f"static const SmoothGlyph {n}_GLYPHS[{len(info['glyphs'])}] = {{\n")
    for ch, w, h, ox, oy, adv, off in info["glyphs"]:
        f.write(f"    {{{ch}, {w}, {h}, {ox}, {oy}, {adv}, {off}u}},\n")
    f.write("};\n\n")

    f.write(
        f"static const SmoothFont {n} = {{{info['px_size']}, {info['ascent']}, {info['line_h']}, "
        f"{len(info['glyphs'])}, {n}_GLYPHS, {n}_DATA}};\n\n"
    )


def main():
    ascii_chars = "".join(chr(c) for c in range(32, 96))
    digits = "0123456789"

    sm = bake_font("FONT_SM", 14, ascii_chars, gamma=0.68)
    md = bake_font("FONT_MD", 22, ascii_chars, gamma=0.72)
    xl = bake_font("FONT_XL", 116, digits,     gamma=0.82)

    with open(OUT_H, "w", encoding="utf-8") as f:
        f.write("#pragma once\n#include <stdint.h>\n\n")
        f.write("namespace elz {\nnamespace ui {\n\n")
        f.write("struct SmoothGlyph {\n")
        f.write("    uint8_t  ch;\n")
        f.write("    uint8_t  w;\n")
        f.write("    uint8_t  h;\n")
        f.write("    int8_t   ox;\n")
        f.write("    int8_t   oy;\n")
        f.write("    uint8_t  adv;\n")
        f.write("    uint32_t offset;\n")
        f.write("};\n\n")
        f.write("struct SmoothFont {\n")
        f.write("    uint8_t            px_size;\n")
        f.write("    uint8_t            ascent;\n")
        f.write("    uint8_t            line_h;\n")
        f.write("    uint16_t           count;\n")
        f.write("    const SmoothGlyph* glyphs;\n")
        f.write("    const uint8_t*     data;\n")
        f.write("};\n\n")
        emit_font(f, sm)
        emit_font(f, md)
        emit_font(f, xl)
        f.write("} // namespace ui\n} // namespace elz\n")

    total = len(sm["data"]) + len(md["data"]) + len(xl["data"])
    print(f"Generated {OUT_H}: SM={len(sm['data'])}B, MD={len(md['data'])}B, XL={len(xl['data'])}B (total={total}B)")


if __name__ == "__main__":
    main()
