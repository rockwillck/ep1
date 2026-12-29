#!/usr/bin/env python3
"""
Compile and run tools/export_site_screens.cpp against the real ELZ_1 play C++
UI engine, then convert all 30 raw 240x320 PPM renders into crisp 2x lossless
480x640 PNGs in site/screens/ and copy the exact BubblerOne font into site/fonts/.
"""

import shutil
import subprocess
import tempfile
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
GPP = Path(r"C:\msys64\ucrt64\bin\g++.exe")
SITE_DIR = ROOT / "site"
SCREENS_DIR = SITE_DIR / "screens"
FONTS_DIR = SITE_DIR / "fonts"
TMP_EXE = ROOT / "build" / "desktop" / "export_site_screens.exe"

SRCS = [
    ROOT / "core" / "audio" / "dsp_math.cpp",
    ROOT / "core" / "audio" / "wavetable_bank.cpp",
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


def main() -> int:
    TMP_EXE.parent.mkdir(parents=True, exist_ok=True)
    SCREENS_DIR.mkdir(parents=True, exist_ok=True)
    FONTS_DIR.mkdir(parents=True, exist_ok=True)

    # Copy exact hardware BubblerOne typeface for zero-CDN local typography
    src_font = ROOT / "tools" / "fonts" / "BubblerOne-Regular.ttf"
    if src_font.exists():
        shutil.copy2(src_font, FONTS_DIR / "BubblerOne-Regular.ttf")

    cmd = [
        str(GPP),
        "-std=c++14",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-static",
        *[str(s) for s in SRCS],
        "-o",
        str(TMP_EXE),
    ]
    print("Compiling tools/export_site_screens.cpp...")
    subprocess.run(cmd, check=True)

    with tempfile.TemporaryDirectory() as td:
        print("Rendering all 30 authentic 240x320 firmware views...")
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
        notch_png = SCREENS_DIR / "15-filter-notch.png"
        if notch_png.exists():
            im = Image.open(notch_png).convert("RGBA")
            crop = im.crop((76, 140, 436, 500))
            icon180 = crop.resize((180, 180), Image.Resampling.LANCZOS)
            icon180.save(SITE_DIR / "favicon.png", optimize=True)
            icon180.save(SITE_DIR / "favicon.ico", format="ICO", sizes=[(16, 16), (32, 32), (48, 48), (64, 64)])
            print(f"  Updated {SITE_DIR / 'favicon.png'} & favicon.ico")

        print(f"Done: {len(ppms)} PNGs -> {SCREENS_DIR} ({total_bytes / 1024:.1f} KiB total)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
