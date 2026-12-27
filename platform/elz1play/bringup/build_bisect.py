#!/usr/bin/env python3
"""
Assemble bisect.asm with TI cl6x (--no_compress, pure 32-bit C674x ops) and inject
the raw machine code at stock entry 0xC28B0500 inside a system-only copy of stock
ELZ_1 play V3.1.149 mmtd -> build/bisect/ELZ_1 play.bin.
"""

import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CGT_BIN = ROOT / "toolchains" / "ti-cgt-c6000" / "ti-cgt-c6000_8.5.0.LTS" / "bin"
CL6X = CGT_BIN / "cl6x.exe"
DIS6X = CGT_BIN / "dis6x.exe"

sys.path.insert(0, str(ROOT / "tools" / "packer"))
import pack_firmware as pf


def extract_text_from_obj(obj_bytes: bytes) -> bytes:
    e_shoff = struct.unpack_from("<I", obj_bytes, 32)[0]
    e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", obj_bytes, 46)
    shstr_off = struct.unpack_from("<I", obj_bytes, e_shoff + e_shstrndx * e_shentsize + 16)[0]
    for i in range(e_shnum):
        sh = struct.unpack_from("<10I", obj_bytes, e_shoff + i * e_shentsize)
        end = obj_bytes.find(b"\x00", shstr_off + sh[0])
        name = obj_bytes[shstr_off + sh[0] : end].decode("ascii", "replace")
        if name == ".text":
            return obj_bytes[sh[4] : sh[4] + sh[5]]
    raise RuntimeError(".text section not found in bisect.obj")


def main() -> int:
    out_dir = ROOT / "build" / "bisect"
    out_dir.mkdir(parents=True, exist_ok=True)
    asm_src = ROOT / "platform" / "elz1play" / "bringup" / "bisect.asm"

    subprocess.run(
        [str(CL6X), "-mv6740", "--abi=eabi", "--no_compress", str(asm_src), f"--obj_directory={out_dir}"],
        check=True,
    )
    obj_path = out_dir / "bisect.obj"
    stub = extract_text_from_obj(obj_path.read_bytes())
    print(f"Assembled bisect stub: {len(stub)} bytes")
    p = subprocess.run([str(DIS6X), "-d", str(obj_path)], capture_output=True, text=True, check=True)
    print(p.stdout)

    # Inject at 0xC28B0500 inside stock mmtd
    raw = pf.read_bin_or_zip(ROOT / "ELZ_1_play_V3_1_149.zip")
    count = struct.unpack_from("<I", raw, 0x14)[0]
    mmtd_bytes = None
    for i in range(count):
        etype, maj, min_, bld, off, sz = struct.unpack_from("<6I", raw, 0x18 + 24 * i)
        if etype == 3:
            mmtd_bytes = bytearray(raw[off : off + sz])
            break
    if mmtd_bytes is None:
        raise RuntimeError("No mmtd in stock zip")

    # Locate sect containing 0xC28B0500
    entry_va, nsect = struct.unpack_from("<2I", mmtd_bytes, 0x1C)
    assert entry_va == 0xC28B0500, f"Unexpected entry {hex(entry_va)}"
    pos = 0x24
    injected = False
    for i in range(nsect):
        va, sz = struct.unpack_from("<2I", mmtd_bytes, pos + 4)
        if va <= entry_va < va + sz:
            file_off = pos + 12 + (entry_va - va)
            mmtd_bytes[file_off : file_off + len(stub)] = stub
            injected = True
            print(f"Injected {len(stub)} bytes at mmtd+0x{file_off:x} (VA 0x{entry_va:08x}, sect[{i}])")
            break
        pos += 12 + sz
    assert injected

    # Seal as v9.0.4 system-only cmtd
    struct.pack_into("<3I", mmtd_bytes, 0x10, 9, 0, 4)
    sealed_mmtd = pf.seal_image(mmtd_bytes)
    sealed_cmtd = pf.build_cmtd_system_only(sealed_mmtd, version=(9, 0, 4))
    out_bin = out_dir / "ELZ_1 play.bin"
    out_bin.write_bytes(sealed_cmtd)
    print(f"Wrote {out_bin} ({len(sealed_cmtd)} bytes)")
    assert pf.verify_container(sealed_cmtd)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
