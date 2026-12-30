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
    ROOT / "platform" / "desktop" / "main_win32.cpp",
]


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    obj_dir = OUT_DIR / "sim_objs"
    obj_dir.mkdir(parents=True, exist_ok=True)
    print("Compiling Windows Desktop Simulator...")
    objs = []
    for s in SRCS:
        op = obj_dir / (s.stem + ".o")
        objs.append(str(op))
        opt = "-O1" if s.name == "groovebox_app.cpp" else "-O2"
        subprocess.run(
            [str(GPP), "-std=c++14", opt, "-Wall", "-Wextra", "-Wno-unused-parameter", "-c", str(s), "-o", str(op)],
            check=True,
        )
    cmd = [
        str(GPP),
        "-static",
        "-mwindows",
        *objs,
        "-lgdi32",
        "-lwinmm",
        "-o",
        str(OUT_EXE),
    ]
    subprocess.run(cmd, check=True)
    print(f"Built {OUT_EXE} ({OUT_EXE.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
