#!/usr/bin/env python3
"""
Compile and run tools/export_site_screens.cpp against the real ELZ_1 play C++
UI engine, convert all 32 raw 240x320 PPM renders into crisp 2x lossless
480x640 PNGs in site/screens/, rebuild site/ep1-views-grid.png (8x4),
refresh favicon.png/ico, and copy BubblerOne into site/fonts/.
"""

import shutil
import subprocess
import tempfile
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
GPP = Path(r"C:\msys64\ucrt64\bin\g++.exe")
SITE_DIR = ROOT / "site"
SCREENS_DIR = SITE_DIR / "screens"
FONTS_DIR = SITE_DIR / "fonts"
TMP_EXE = ROOT / "build" / "desktop" / "export_site_screens.exe"
OBJ_DIR = ROOT / "build" / "desktop" / "site_objs"

SRCS = [
    ROOT / "core" / "audio" / "dsp_math.cpp",
    ROOT / "core" / "audio" / "wavetable_bank.cpp",
    ROOT / "core" / "audio" / "multisample_bank.cpp",
    ROOT / "core" / "audio" / "macro_engine.cpp",
    ROOT / "core" / "audio" / "chord_engine.cpp",
    ROOT / "core" / "audio" / "synth_engine.cpp",
    ROOT / "core" / "audio" / "fx_eq.cpp",
    ROOT / "core" / "audio" / "sequencer.cpp",
    ROOT / "core" / "tape" / "tape_engine.cpp",
    ROOT / "core" / "app" / "groovebox_app.cpp",
    ROOT / "ui" / "gfx.cpp",
    ROOT / "ui" / "ui_views.cpp",
    ROOT / "platform" / "desktop" / "sd_storage_win32.cpp",
    ROOT / "tools" / "export_site_screens.cpp",
]

ACCENTS = {
    "cyan":   (0x38, 0xD8, 0xFF),
    "orange": (0xFF, 0x86, 0x38),
    "pink":   (0xFF, 0x4C, 0xA8),
    "violet": (0xB6, 0x7C, 0xFF),
    "amber":  (0xFF, 0xCC, 0x36),
    "leaf":   (0x40, 0xEC, 0x94),
    "red":    (0xFF, 0x26, 0x2E),
    "white":  (0xFF, 0xFF, 0xFF),
}

GRID_META = [
    ("01-engine-synth",     "ENGINE / SYNTH",    "cyan"),
    ("02-engine-string",    "ENGINE / STR",      "cyan"),
    ("03-engine-sampler",   "ENGINE / SMP",      "cyan"),
    ("04-engine-drum",      "ENGINE / DRM",      "cyan"),
    ("05-engine-wavetable", "ENGINE / WAVE",     "cyan"),
    ("06-engine-multi",     "ENGINE / MULTI",    "cyan"),
    ("07-engine-macro-fld", "LAB / BRAIDS",      "cyan"),
    ("08-engine-macro-fm4", "LAB / 4-OP FM",     "cyan"),
    ("09-engine-macro-chd", "LAB / CHORD",       "cyan"),
    ("10-layer-wave",       "LAYER / A",         "cyan"),
    ("11-layer-str-body",   "STR BODY",          "pink"),
    ("12-layer-smp-mode",   "SMP MODE",          "violet"),
    ("13-layer-slice",      "SLICE",             "orange"),
    ("14-layer-wt-morph",   "WT MORPH",          "pink"),
    ("15-layer-mlt-shape",  "MLT SHAPE",         "pink"),
    ("16-layer-mcr-shape",  "LAB SHAPE",         "violet"),
    ("17-motion-amp",       "MOTION / AMP",      "amber"),
    ("18-motion-mod",       "MOTION / MOD",      "amber"),
    ("19-motion-lfo",       "MOTION / LFO",      "leaf"),
    ("20-filter-lp",        "FILTER / LP",       "cyan"),
    ("21-filter-hp",        "FILTER / HP",       "violet"),
    ("22-filter-bp",        "FILTER / BP",       "pink"),
    ("23-filter-notch",     "FILTER / NOTCH",    "violet"),
    ("24-tone-eq",          "TONE / EQ",         "orange"),
    ("25-tone-delay-map",   "TONE / DLY MAP",    "orange"),
    ("26-tone-delay-globe", "TONE / DLY GLOBE",  "violet"),
    ("27-tone-reverb",      "TONE / RVB",        "orange"),
    ("28-tone-mod",         "TONE / MOD FX",     "cyan"),
    ("29-tape-play",        "TAPE / PLAY + FX",  "cyan"),
    ("30-tape-rec",         "TAPE / REC",        "red"),
    ("31-seq-endless",      "Endless Sequencer", "white"),
    ("32-mem-patch",        "MEM / PATCH",       "white"),
    ("33-mem-sample",       "MEM / SMP",         "orange"),
    ("34-mem-ram",          "MEM / RAM",         "leaf"),
    ("35-project-hub",      "PROJECT",           "violet"),
    ("36-project-switch",   "PROJECT / SWITCH",  "violet"),
    ("37-setup",            "SETUP",             "cyan"),
    ("38-popup-metronome",  "METRONOME",         "amber"),
    ("39-popup-credits",    "CREDITS",           "cyan"),
    ("40-shutdown",         "SHUTTING DOWN",     "cyan"),
]


def build_grid_poster(font_path: Path) -> None:
    cols, rows = 8, 5
    img_w, img_h = 480, 640
    card_w, card_h = img_w + 2, img_h + 2
    cap_h = 44
    pad = 48
    gap_x = 34
    gap_y = 38

    total_w = pad * 2 + cols * card_w + (cols - 1) * gap_x
    total_h = pad * 2 + rows * (card_h + cap_h) + (rows - 1) * gap_y
    canvas = Image.new("RGB", (total_w, total_h), (0, 0, 0))
    draw = ImageDraw.Draw(canvas)
    font = ImageFont.truetype(str(font_path), 24) if font_path.exists() else ImageFont.load_default()

    border_col = (0x4A, 0x4E, 0x5E)
    text_col = (0xB8, 0xBC, 0xCC)

    for idx, (slug, title, accent_key) in enumerate(GRID_META):
        r, c = divmod(idx, cols)
        x = pad + c * (card_w + gap_x)
        y = pad + r * (card_h + cap_h + gap_y)

        draw.rectangle([x, y, x + card_w - 1, y + card_h - 1], outline=border_col, width=1)
        tile = Image.open(SCREENS_DIR / f"{slug}.png").convert("RGB")
        canvas.paste(tile, (x + 1, y + 1))

        # Colored accent dot + Bubbler One caption
        dot_col = ACCENTS[accent_key]
        cy = y + card_h + 22
        draw.ellipse([x + 2, cy - 4, x + 10, cy + 4], fill=dot_col)
        draw.text((x + 20, cy - 13), title, fill=text_col, font=font)

    out_grid = SITE_DIR / "ep1-views-grid.png"
    canvas.save(out_grid, format="PNG", optimize=True)
    print(f"  Updated {out_grid} ({total_w}x{total_h}, {out_grid.stat().st_size / 1024:.1f} KiB)")


def main() -> int:
    TMP_EXE.parent.mkdir(parents=True, exist_ok=True)
    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    SCREENS_DIR.mkdir(parents=True, exist_ok=True)
    FONTS_DIR.mkdir(parents=True, exist_ok=True)

    # Copy exact hardware BubblerOne typeface for zero-CDN local typography
    src_font = ROOT / "tools" / "fonts" / "BubblerOne-Regular.ttf"
    dst_font = FONTS_DIR / "BubblerOne-Regular.ttf"
    if src_font.exists():
        shutil.copy2(src_font, dst_font)

    print("Compiling tools/export_site_screens.cpp...")
    objs = []
    for s in SRCS:
        op = OBJ_DIR / (s.stem + ".o")
        objs.append(str(op))
        opt = "-O1" if s.name == "groovebox_app.cpp" else "-O2"
        subprocess.run(
            [str(GPP), "-std=c++14", opt, "-Wall", "-Wextra", "-Wno-unused-parameter", "-c", str(s), "-o", str(op)],
            check=True,
        )
    subprocess.run([str(GPP), "-static", *objs, "-o", str(TMP_EXE)], check=True)

    # Clear stale numbered PNGs before regenerating all 40 views
    for old_png in SCREENS_DIR.glob("*.png"):
        old_png.unlink()

    with tempfile.TemporaryDirectory() as td:
        print("Rendering all 40 authentic 240x320 firmware views...")
        subprocess.run([str(TMP_EXE), td], check=True)

        ppms = sorted(Path(td).glob("*.ppm"))
        total_bytes = 0
        for ppm in ppms:
            img = Image.open(ppm)
            # Crisp 2x nearest-neighbor upscale (480x640) preserves exact TFT pixels on HiDPI!
            up = img.resize((img.width * 2, img.height * 2), Image.Resampling.NEAREST)
            out_png = SCREENS_DIR / f"{ppm.stem}.png"
            up.save(out_png, format="PNG", optimize=True)
            sz = out_png.stat().st_size
            total_bytes += sz
            print(f"  {out_png.name:28s} {up.width}x{up.height}  {sz:6d} B")

        # Refresh site favicon from the E.T. touching hands (FILTER / NOTCH) artwork
        notch_png = SCREENS_DIR / "23-filter-notch.png"
        if notch_png.exists():
            im = Image.open(notch_png).convert("RGBA")
            crop = im.crop((76, 140, 436, 500))
            icon180 = crop.resize((180, 180), Image.Resampling.LANCZOS)
            icon180.save(SITE_DIR / "favicon.png", optimize=True)
            icon180.save(SITE_DIR / "favicon.ico", format="ICO", sizes=[(16, 16), (32, 32), (48, 48), (64, 64)])
            print(f"  Updated {SITE_DIR / 'favicon.png'} & favicon.ico")

        build_grid_poster(dst_font if dst_font.exists() else src_font)
        print(f"Done: {len(ppms)} PNGs -> {SCREENS_DIR} ({total_bytes / 1024:.1f} KiB total)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
