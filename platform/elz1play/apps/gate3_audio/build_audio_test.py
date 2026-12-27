#!/usr/bin/env python3
"""
Build Gate 3 Audio Bring-Up RAM payload (/ELZBOOT.BIN @ 0xC0100000)
for the Gate 2 SD-Card Chainloader. Zero SPI Flash writes!
"""

import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
CGT_ROOT = ROOT / "toolchains" / "ti-cgt-c6000" / "ti-cgt-c6000_8.5.0.LTS"
CL6X = CGT_ROOT / "bin" / "cl6x.exe"
RTS_LIB = CGT_ROOT / "lib" / "rts6740_elf.lib"
INC_DIR = CGT_ROOT / "include"

APP_DIR = ROOT / "platform" / "elz1play" / "apps" / "gate3_audio"
CL_DIR = ROOT / "platform" / "elz1play" / "chainloader"
BRINGUP_DIR = ROOT / "platform" / "elz1play" / "bringup"
LINKER_CMD = APP_DIR / "c6748_ram_audio.cmd"
OUT_DIR = ROOT / "build" / "gate3"

sys.path.insert(0, str(ROOT / "tools" / "packer"))
import pack_firmware as pf

ELZ_BIN_MAGIC = 0x465A4C45
ELZ_BIN_VERSION = 1


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    elf_out = OUT_DIR / "gate3_audio.out"
    map_out = OUT_DIR / "gate3_audio.map"
    bin_out = OUT_DIR / "ELZBOOT.BIN"

    for asm in [APP_DIR / "start_ram.asm", APP_DIR / "vectors.asm"]:
        subprocess.run(
            [str(CL6X), "-mv6740", "--abi=eabi", "--no_compress", str(asm), f"--obj_directory={OUT_DIR}"],
            check=True,
        )

    for src in [APP_DIR / "audio_hal.c", APP_DIR / "main.c"]:
        subprocess.run(
            [
                str(CL6X),
                "-mv6740",
                "--abi=eabi",
                "--c11",
                "--no_compress",
                "-O2",
                f"--include_path={INC_DIR}",
                f"--include_path={APP_DIR}",
                f"--include_path={CL_DIR}",
                f"--include_path={BRINGUP_DIR}",
                str(src),
                f"--obj_directory={OUT_DIR}",
            ],
            check=True,
        )

    subprocess.run(
        [
            str(CL6X),
            "-z",
            "--ram_model",
            "--entry_point=_elz_ram_entry",
            str(OUT_DIR / "start_ram.obj"),
            str(OUT_DIR / "vectors.obj"),
            str(OUT_DIR / "audio_hal.obj"),
            str(OUT_DIR / "main.obj"),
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
    print(f"Built {bin_out}: {len(out_bytes)} bytes (payload={len(payload)} B, load=0x{load_addr:08x}, entry=0x{entry:08x}, crc=0x{crc:08x})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
