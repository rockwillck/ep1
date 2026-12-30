#!/usr/bin/env python3
"""
Build Full ELZ_1 play Custom Groovebox Firmware (/ELZBOOT.BIN @ 0xC0100000)
using TI C6000 CGT 8.5.0.LTS (cl6x -mv6740 --abi=eabi --c++14).
Zero SPI Flash writes — boots straight from SD card via Gate 2 Chainloader!
"""

import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CGT_ROOT = ROOT / "toolchains" / "ti-cgt-c6000" / "ti-cgt-c6000_8.5.0.LTS"
CL6X = CGT_ROOT / "bin" / "cl6x.exe"
RTS_LIB = CGT_ROOT / "lib" / "rts6740_elf.lib"
INC_DIR = CGT_ROOT / "include"

FW_DIR = ROOT / "platform" / "elz1play" / "firmware"
G3_DIR = ROOT / "platform" / "elz1play" / "apps" / "gate3_audio"
CL_DIR = ROOT / "platform" / "elz1play" / "chainloader"
BRINGUP_DIR = ROOT / "platform" / "elz1play" / "bringup"
LINKER_CMD = G3_DIR / "c6748_ram_audio.cmd"
OUT_DIR = ROOT / "build" / "firmware"

sys.path.insert(0, str(ROOT / "tools" / "packer"))
import pack_firmware as pf

ELZ_BIN_MAGIC = 0x465A4C45
ELZ_BIN_VERSION = 1

# Audio DSP modules: FULL -O2 VLIW SPLOOP speed (never preempted mid-SPLOOP!)
DSP_CPP_SRCS = [
    ROOT / "core" / "audio" / "dsp_math.cpp",
    ROOT / "core" / "audio" / "macro_engine.cpp",
    ROOT / "core" / "audio" / "chord_engine.cpp",
    ROOT / "core" / "audio" / "synth_engine.cpp",
    ROOT / "core" / "audio" / "fx_eq.cpp",
    ROOT / "core" / "audio" / "sequencer.cpp",
    ROOT / "core" / "tape" / "tape_engine.cpp",
]

# Main-loop & UI modules: -O2 --disable_software_pipeline (-mu) -> ZERO DINT & ZERO SPLOOP,
# so INT5 (audio) and INT6 (6 kHz LEDs) preempt main() anywhere with 0 us blackout & 0 SPBUFFER clash!
UI_CPP_SRCS = [
    ROOT / "core" / "audio" / "wavetable_bank.cpp",
    ROOT / "core" / "audio" / "multisample_bank.cpp",
    ROOT / "core" / "app" / "groovebox_app.cpp",
    ROOT / "ui" / "gfx.cpp",
    ROOT / "ui" / "ui_views.cpp",
    FW_DIR / "main_elz.cpp",
]

CPP_SRCS = DSP_CPP_SRCS + UI_CPP_SRCS


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    elf_out = OUT_DIR / "elz_groovebox.out"
    map_out = OUT_DIR / "elz_groovebox.map"
    bin_out = OUT_DIR / "ELZBOOT.BIN"

    print("1/4 Assembling C674x startup & INT5/INT6 vector table...")
    for asm in [G3_DIR / "start_ram.asm", FW_DIR / "vectors_fw.asm"]:
        subprocess.run(
            [str(CL6X), "-mv6740", "--abi=eabi", "--no_compress", str(asm), f"--obj_directory={OUT_DIR}"],
            check=True,
        )

    print("2/4 Compiling verified 48 kHz Audio HAL (audio_hal.c -mu), SD FAT32 (sd_storage.c -mu), USB Audio/MIDI (usb_audio.c -mu), DIN MIDI (midi_din.c -mu) & SYNC I/O (sync_io.c -mu)...")
    subprocess.run(
        [
            str(CL6X),
            "-mv6740",
            "--abi=eabi",
            "--c11",
            "--no_compress",
            "-O2",
            "--disable_software_pipeline",
            f"--include_path={INC_DIR}",
            f"--include_path={G3_DIR}",
            f"--include_path={CL_DIR}",
            str(G3_DIR / "audio_hal.c"),
            f"--obj_directory={OUT_DIR}",
        ],
        check=True,
    )
    for c_mu in [FW_DIR / "sd_storage.c", FW_DIR / "usb_audio.c", FW_DIR / "midi_din.c", FW_DIR / "sync_io.c"]:
        subprocess.run(
            [
                str(CL6X),
                "-mv6740",
                "--abi=eabi",
                "--c11",
                "--no_compress",
                "-O2",
                "--disable_software_pipeline",
                f"--include_path={INC_DIR}",
                f"--include_path={FW_DIR}",
                f"--include_path={G3_DIR}",
                f"--include_path={CL_DIR}",
                str(c_mu),
                f"--obj_directory={OUT_DIR}",
            ],
            check=True,
        )

    print("3/4 Compiling C++14 Audio DSP (full -O2) + UI/Main (-O2 -mu zero-DINT/zero-SPLOOP)...")
    common_inc = [
        f"--include_path={INC_DIR}",
        f"--include_path={FW_DIR}",
        f"--include_path={G3_DIR}",
        f"--include_path={CL_DIR}",
        f"--include_path={BRINGUP_DIR}",
    ]
    subprocess.run(
        [str(CL6X), "-mv6740", "--abi=eabi", "--c++14", "--no_compress", "-O2", *common_inc,
         *[str(s) for s in DSP_CPP_SRCS], f"--obj_directory={OUT_DIR}"],
        check=True,
    )
    subprocess.run(
        [str(CL6X), "-mv6740", "--abi=eabi", "--c++14", "--no_compress", "-O2", "--disable_software_pipeline", *common_inc,
         *[str(s) for s in UI_CPP_SRCS], f"--obj_directory={OUT_DIR}"],
        check=True,
    )

    objs = [
        OUT_DIR / "start_ram.obj",
        OUT_DIR / "vectors_fw.obj",
        OUT_DIR / "audio_hal.obj",
        OUT_DIR / "sd_storage.obj",
        OUT_DIR / "usb_audio.obj",
        OUT_DIR / "midi_din.obj",
        OUT_DIR / "sync_io.obj",
        *[OUT_DIR / (s.stem + ".obj") for s in CPP_SRCS],
    ]

    print("4/4 Linking C6748 ELF & packing /ELZBOOT.BIN...")
    subprocess.run(
        [
            str(CL6X),
            "-z",
            "--ram_model",
            "--entry_point=_elz_ram_entry",
            *[str(o) for o in objs],
            str(LINKER_CMD),
            f"-i{CGT_ROOT / 'lib'}",
            f"-l{RTS_LIB}",
            f"-m{map_out}",
            f"-o{elf_out}",
        ],
        check=True,
    )

    entry, secs = pf.parse_elf32_sections(elf_out.read_bytes())
    assert entry == 0xC0100000, f"Expected entry 0xC0100000, got 0x{entry:08x}"
    flat_secs = pf.merge_sections_flat(secs, min_flat_size=0)
    load_addr, payload = flat_secs[0]
    assert load_addr == 0xC0100000

    crc = zlib.crc32(payload) & 0xFFFFFFFF
    hdr = struct.pack("<8I", ELZ_BIN_MAGIC, ELZ_BIN_VERSION, load_addr, entry, len(payload), crc, 0, 0)
    out_bytes = hdr + payload
    bin_out.write_bytes(out_bytes)
    print(f"SUCCESS: Built {bin_out}: {len(out_bytes)} bytes (payload={len(payload)} B, crc=0x{crc:08x})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
