#!/usr/bin/env python3
"""
Build Gate 2 SD-Card Chainloader linked at proven 0xC28B0500 entry address
and inject it into the proven 7-section ELZ_1 play mmtd carrier (v9.0.7).
"""

import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CGT_ROOT = ROOT / "toolchains" / "ti-cgt-c6000" / "ti-cgt-c6000_8.5.0.LTS"
CL6X = CGT_ROOT / "bin" / "cl6x.exe"
RTS_LIB = CGT_ROOT / "lib" / "rts6740_elf.lib"
INC_DIR = CGT_ROOT / "include"

CL_DIR = ROOT / "platform" / "elz1play" / "chainloader"
BRINGUP_DIR = ROOT / "platform" / "elz1play" / "bringup"
LINKER_CMD = ROOT / "platform" / "elz1play" / "linker" / "c6748_elz1_entry.cmd"
OUT_DIR = ROOT / "build" / "gate2"

sys.path.insert(0, str(ROOT / "tools" / "packer"))
import pack_firmware as pf


def main() -> int:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    elf_out = OUT_DIR / "chainloader.out"
    map_out = OUT_DIR / "chainloader.map"
    bin_out = OUT_DIR / "ELZ_1 play.bin"

    # Assemble start.asm
    subprocess.run(
        [str(CL6X), "-mv6740", "--abi=eabi", "--no_compress", str(CL_DIR / "start.asm"), f"--obj_directory={OUT_DIR}"],
        check=True,
    )

    # Compile sd_fat32.c and main.c
    for src in [CL_DIR / "sd_fat32.c", CL_DIR / "main.c"]:
        subprocess.run(
            [
                str(CL6X),
                "-mv6740",
                "--abi=eabi",
                "--c11",
                "--no_compress",
                "-O2",
                f"--include_path={INC_DIR}",
                f"--include_path={CL_DIR}",
                f"--include_path={BRINGUP_DIR}",
                str(src),
                f"--obj_directory={OUT_DIR}",
            ],
            check=True,
        )

    # Link with --ram_model so initialized globals live directly in the flat payload
    subprocess.run(
        [
            str(CL6X),
            "-z",
            "--ram_model",
            "--entry_point=_elz_entry",
            f"-i{CGT_ROOT / 'lib'}",
            f"-l{RTS_LIB}",
            str(OUT_DIR / "start.obj"),
            str(OUT_DIR / "sd_fat32.obj"),
            str(OUT_DIR / "main.obj"),
            str(LINKER_CMD),
            f"-m{map_out}",
            f"-o{elf_out}",
        ],
        check=True,
    )

    entry, secs = pf.parse_elf32_sections(elf_out.read_bytes())
    assert entry == 0xC28B0500, f"Expected entry 0xC28B0500, got 0x{entry:08x}"
    flat_secs = pf.merge_sections_flat(secs, min_flat_size=0)
    flat_base, flat_payload = flat_secs[0]
    assert flat_base == 0xC28B0500
    print(f"Built Gate 2 chainloader flat payload at 0x{flat_base:08x}: {len(flat_payload)} bytes")

    # Inject into proven-bootable stock mmtd at VA 0xC28B0500 (inside sect[3], max 115.5 KiB)
    raw = pf.read_bin_or_zip(ROOT / "ELZ_1_play_V3_1_149.zip")
    count = struct.unpack_from("<I", raw, 0x14)[0]
    mmtd_bytes = None
    for i in range(count):
        etype, maj, min_, bld, off, sz = struct.unpack_from("<6I", raw, 0x18 + 24 * i)
        if etype == 3:
            mmtd_bytes = bytearray(raw[off : off + sz])
            break
    assert mmtd_bytes is not None

    pos = 0x24
    entry_va, nsect = struct.unpack_from("<2I", mmtd_bytes, 0x1C)
    injected = False
    for i in range(nsect):
        va, sz = struct.unpack_from("<2I", mmtd_bytes, pos + 4)
        if va <= flat_base and flat_base + len(flat_payload) <= va + sz:
            file_off = pos + 12 + (flat_base - va)
            mmtd_bytes[file_off : file_off + len(flat_payload)] = flat_payload
            injected = True
            print(f"Injected {len(flat_payload)} bytes at mmtd+0x{file_off:x} (VA 0x{flat_base:08x}, sect[{i}])")
            break
        pos += 12 + sz
    assert injected, "Chainloader payload did not fit in sect[3]"

    struct.pack_into("<3I", mmtd_bytes, 0x10, 9, 0, 7)
    sealed_mmtd = pf.seal_image(mmtd_bytes)
    sealed_cmtd = pf.build_cmtd_system_only(sealed_mmtd, version=(9, 0, 7))
    bin_out.write_bytes(sealed_cmtd)
    print(f"Wrote {bin_out} ({len(sealed_cmtd)} bytes)")
    assert pf.verify_container(sealed_cmtd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
