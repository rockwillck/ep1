#!/usr/bin/env python3
"""
Build Standalone Internal-Flash Firmware (`build/firmware/ELZ_1 play.bin`, v9.1.0)
for Sonicware ELZ_1 play (TI TMS320C6748).

Safety & Proven Boot Architecture:
  - Uses the EXACT hardware-verified 7-section stock `mmtd` carrier (entry = 0xC28B0500)
    proven by Gate 1 Bisect (v9.0.4) and Gate 2 Chainloader (v9.0.7).
  - System-only `cmtd` container (ONLY type 3 `mmtd`): NEVER touches `bmtd` bootloader
    or `pmtd` presets! `[SYNTH] + POWER` System Update Mode remains 100% intact.
  - Embeds the exact verified `build/firmware/ELZBOOT.BIN` inside `sect[3]` @ 0xC25C9800
    and places the tiny standalone Flash Loader stub at `0xC28B0500`, which copies the
    firmware to cached DDR2 (`0xC0100000`) in <3 ms with ZERO SD card required!
  - Holding `FN` at power-on still allows optional SD `/ELZBOOT.BIN` override or Diag.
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
CL_DIR = ROOT / "platform" / "elz1play" / "chainloader"
BRINGUP_DIR = ROOT / "platform" / "elz1play" / "bringup"
LINKER_CMD = ROOT / "platform" / "elz1play" / "linker" / "c6748_elz1_entry.cmd"

OUT_DIR = ROOT / "build" / "firmware"
FLASH_OBJ_DIR = OUT_DIR / "flash_stub"

sys.path.insert(0, str(ROOT / "tools" / "packer"))
import pack_firmware as pf

FW_VERSION = (9, 1, 14)
EMBEDDED_VA = 0xC25C9800
STUB_ENTRY_VA = 0xC28B0500
STACK_VA = 0xC2800000
ELZ_BIN_MAGIC = 0x465A4C45


def main() -> int:
    elzboot_path = OUT_DIR / "ELZBOOT.BIN"
    if not elzboot_path.exists():
        raise FileNotFoundError(f"Build {elzboot_path} first via build_firmware.py!")

    elzboot = elzboot_path.read_bytes()
    magic, ver, load_addr, entry_addr, payload_size, payload_crc, _, _ = struct.unpack_from("<8I", elzboot, 0)
    assert magic == ELZ_BIN_MAGIC and ver == 1, "Invalid ELZBOOT.BIN header!"
    assert load_addr == 0xC0100000 and entry_addr == 0xC0100000
    assert len(elzboot) == 32 + payload_size
    assert (zlib.crc32(elzboot[32:]) & 0xFFFFFFFF) == payload_crc, "ELZBOOT.BIN CRC mismatch!"
    assert EMBEDDED_VA + len(elzboot) < STACK_VA - 0x100000, "Embedded payload too close to stack!"
    print(f"1/4 Verified ELZBOOT.BIN ({len(elzboot)} bytes, payload={payload_size} B, crc=0x{payload_crc:08x})")

    FLASH_OBJ_DIR.mkdir(parents=True, exist_ok=True)
    elf_out = FLASH_OBJ_DIR / "flash_boot.out"
    map_out = FLASH_OBJ_DIR / "flash_boot.map"

    print("2/4 Compiling standalone Flash Boot Stub @ 0xC28B0500...")
    subprocess.run(
        [str(CL6X), "-mv6740", "--abi=eabi", "--no_compress", str(CL_DIR / "start.asm"), f"--obj_directory={FLASH_OBJ_DIR}"],
        check=True,
    )
    for src in [CL_DIR / "sd_fat32.c", FW_DIR / "flash_boot_main.c"]:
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
                f"--obj_directory={FLASH_OBJ_DIR}",
            ],
            check=True,
        )

    subprocess.run(
        [
            str(CL6X),
            "-z",
            "--ram_model",
            "--entry_point=_elz_entry",
            f"-i{CGT_ROOT / 'lib'}",
            f"-l{RTS_LIB}",
            str(FLASH_OBJ_DIR / "start.obj"),
            str(FLASH_OBJ_DIR / "sd_fat32.obj"),
            str(FLASH_OBJ_DIR / "flash_boot_main.obj"),
            str(LINKER_CMD),
            f"-m{map_out}",
            f"-o{elf_out}",
        ],
        check=True,
    )

    entry, secs = pf.parse_elf32_sections(elf_out.read_bytes())
    assert entry == STUB_ENTRY_VA, f"Expected stub entry 0x{STUB_ENTRY_VA:08x}, got 0x{entry:08x}"
    flat_base, stub_payload = pf.merge_sections_flat(secs, min_flat_size=0)[0]
    assert flat_base == STUB_ENTRY_VA
    print(f"    Built Flash Boot Stub @ 0x{flat_base:08x}: {len(stub_payload)} bytes")

    print("3/4 Injecting embedded firmware & stub into proven 7-section stock mmtd carrier...")
    raw = pf.read_bin_or_zip(ROOT / "ELZ_1_play_V3_1_149.zip")
    count = struct.unpack_from("<I", raw, 0x14)[0]
    mmtd_bytes = None
    for i in range(count):
        etype, maj, min_, bld, off, sz = struct.unpack_from("<6I", raw, 0x18 + 24 * i)
        if etype == 3:
            mmtd_bytes = bytearray(raw[off : off + sz])
            break
    assert mmtd_bytes is not None

    entry_va, nsect = struct.unpack_from("<2I", mmtd_bytes, 0x1C)
    assert entry_va == STUB_ENTRY_VA, f"Unexpected stock mmtd entry 0x{entry_va:08x}"

    pos = 0x24
    emb_ok = False
    stub_ok = False
    for i in range(nsect):
        va, sz = struct.unpack_from("<2I", mmtd_bytes, pos + 4)
        data_off = pos + 12
        if va <= EMBEDDED_VA and EMBEDDED_VA + len(elzboot) <= va + sz:
            o = data_off + (EMBEDDED_VA - va)
            mmtd_bytes[o : o + len(elzboot)] = elzboot
            emb_ok = True
            print(f"    Injected embedded ELZBOOT ({len(elzboot)} B) at sect[{i}] VA 0x{EMBEDDED_VA:08x}..0x{EMBEDDED_VA + len(elzboot):08x}")
        if va <= flat_base and flat_base + len(stub_payload) <= va + sz:
            o = data_off + (flat_base - va)
            mmtd_bytes[o : o + len(stub_payload)] = stub_payload
            stub_ok = True
            print(f"    Injected Flash Boot Stub ({len(stub_payload)} B) at sect[{i}] VA 0x{flat_base:08x}..0x{flat_base + len(stub_payload):08x}")
        pos += 12 + sz

    assert emb_ok and stub_ok, f"Injection failed: emb_ok={emb_ok}, stub_ok={stub_ok}"
    assert EMBEDDED_VA + len(elzboot) < STACK_VA < flat_base, "Address order sanity check failed!"

    print(f"4/4 Sealing system-only ELZ_1 play.bin (v{FW_VERSION[0]}.{FW_VERSION[1]}.{FW_VERSION[2]}) & verifying CRCs...")
    struct.pack_into("<3I", mmtd_bytes, 0x10, *FW_VERSION)
    sealed_mmtd = pf.seal_image(mmtd_bytes)
    sealed_cmtd = pf.build_cmtd_system_only(sealed_mmtd, version=FW_VERSION)

    bin_out = OUT_DIR / "ELZ_1 play.bin"
    bin_out.write_bytes(sealed_cmtd)

    assert pf.verify_container(sealed_cmtd), "Container verification FAILED!"

    # Double-check embedded payload inside the final written cmtd container!
    final_bytes = bin_out.read_bytes()
    cmtd_cnt = struct.unpack_from("<I", final_bytes, 0x14)[0]
    assert cmtd_cnt == 1
    etype, maj, min_, bld, m_off, m_sz = struct.unpack_from("<6I", final_bytes, 0x18)
    assert etype == 3 and (maj, min_, bld) == FW_VERSION
    mmtd_chk = final_bytes[m_off : m_off + m_sz]
    pos = 0x24
    verified_emb = False
    for i in range(struct.unpack_from("<I", mmtd_chk, 0x20)[0]):
        va, sz = struct.unpack_from("<2I", mmtd_chk, pos + 4)
        if va == EMBEDDED_VA:
            chunk = mmtd_chk[pos + 12 : pos + 12 + len(elzboot)]
            assert chunk == elzboot, "Embedded payload byte mismatch in final ELZ_1 play.bin!"
            verified_emb = True
            break
        pos += 12 + sz
    assert verified_emb, "Could not re-verify embedded payload in final container!"

    print(f"SUCCESS: Built & verified standalone internal-Flash {bin_out} ({len(sealed_cmtd)} bytes, v{FW_VERSION[0]}.{FW_VERSION[1]}.{FW_VERSION[2]})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
