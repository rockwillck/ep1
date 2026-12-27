#!/usr/bin/env python3
"""
Build the zero-dependency Windows Desktop Simulator (build/desktop/elz_sim.exe)
using MSYS2 UCRT64 g++ (C++14 + Win32 GDI + winmm 48 kHz audio).
"""

import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GPP = Path(r"C:\msys64\ucrt64\bin\g++.exe")
OUT_DIR = ROOT / "build" / "desktop"
OUT_EXE = OUT_DIR / "elz_sim.exe"

SRCS = [
    ROOT / "core" / "audio" / "dsp_math.cpp",
    ROOT / "core" / "audio" / "synth_engine.cpp",
    ROOT / "core" / "audio" / "fx_eq.cpp",
    ROOT / "core" / "audio" / "sequencer.cpp",
    ROOT / "core" / "tape" / "tape_engine.cpp",
    ROOT / "core" / "app" / "groovebox_app.cpp",
    ROOT / "ui" / "gfx.cpp",
    ROOT / "ui" / "ui_views.cpp",
    ROOT / "platform" / "desktop" / "sd_storage_win32.cpp",
    ROOT / "platform" / "desktop" / "main_win32.cpp",
]


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    cmd = [
        str(GPP),
        "-std=c++14",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Wno-unused-parameter",
        "-static",
        "-mwindows",
        *[str(s) for s in SRCS],
        "-lgdi32",
        "-lwinmm",
        "-o",
        str(OUT_EXE),
    ]
    print("Compiling Windows Desktop Simulator...")
    subprocess.run(cmd, check=True)
    print(f"Built {OUT_EXE} ({OUT_EXE.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
