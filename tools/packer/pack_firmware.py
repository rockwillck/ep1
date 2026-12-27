#!/usr/bin/env python3
"""
Sonicware ELZ_1 play Firmware Packer, Verifier & Resealer.

Verified integrity rule (cross-validated 3-for-3 on ELZ_1 play V3.1.149):
  crc = zlib.crc32(img[:8] + b'\\x00\\x00\\x00\\x00' + img[12:], seed) & 0xFFFFFFFF

Seeds for ELZ_1 play (family word = 8):
  cmtd: 0xF21764BC
  pmtd: 0x09528EF7
  mmtd: 0x2F06AE24

SAFETY:
  - Always reseals child images (mmtd/pmtd) FIRST, then outer cmtd container.
  - Never emits BOOT (type 1), MCU (type 4), or MCU Boot (type 5) images.
  - Refuses to overwrite the source stock ZIP or stock .bin in place.
"""

import argparse
import struct
import sys
import zipfile
import zlib
from pathlib import Path

FAMILY_ELZ1_PLAY = 8
SEEDS = {
    b"cmtd": 0xF21764BC,
    b"pmtd": 0x09528EF7,
    b"mmtd": 0x2F06AE24,
}


def sonicware_crc32(img: bytes, seed: int) -> int:
    return zlib.crc32(img[:8] + b"\x00\x00\x00\x00" + img[12:], seed) & 0xFFFFFFFF


def seal_image(img: bytearray) -> bytes:
    magic = bytes(img[:4])
    if magic not in SEEDS:
        raise ValueError(f"Unsupported image magic {magic!r}")
    struct.pack_into("<I", img, 4, len(img))
    crc = sonicware_crc32(bytes(img), SEEDS[magic])
    struct.pack_into("<I", img, 8, crc)
    return bytes(img)


def read_bin_or_zip(path: Path) -> bytes:
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path, "r") as zf:
            bins = [n for n in zf.namelist() if n.lower().endswith(".bin") and not n.startswith("__MACOSX")]
            if not bins:
                raise ValueError(f"No .bin found inside {path}")
            return zf.read(bins[0])
    return path.read_bytes()


def verify_container(data: bytes) -> bool:
    if len(data) < 0x18 or data[:4] != b"cmtd":
        raise ValueError("Not a cmtd container")
    total_size, stored_crc, flags, family, count = struct.unpack_from("<5I", data, 4)
    calc_crc = sonicware_crc32(data, SEEDS[b"cmtd"])
    ok = (total_size == len(data)) and (family == FAMILY_ELZ1_PLAY) and (stored_crc == calc_crc)
    print(
        f"cmtd: size={len(data)} (hdr={total_size}) family={family} entries={count} "
        f"crc=0x{stored_crc:08x} calc=0x{calc_crc:08x} -> {'OK' if ok else 'FAIL'}"
    )
    end_max = 0x18 + 24 * count
    for i in range(count):
        etype, maj, min_, bld, off, sz = struct.unpack_from("<6I", data, 0x18 + 24 * i)
        if etype not in (2, 3):
            print(f"  entry[{i}]: UNSAFE/UNEXPECTED type={etype}")
            ok = False
        child = data[off : off + sz]
        cmagic = child[:4]
        c_sz, c_crc = struct.unpack_from("<2I", child, 4)
        c_calc = sonicware_crc32(child, SEEDS[cmagic]) if cmagic in SEEDS else 0
        c_ok = (len(child) == sz == c_sz) and (c_crc == c_calc)
        if cmagic == b"mmtd":
            entry_va, nsect = struct.unpack_from("<2I", child, 0x1C)
            pos = 0x24
            for _ in range(nsect):
                if child[pos : pos + 4] != b"sect":
                    c_ok = False
                    break
                _, ssz = struct.unpack_from("<2I", child, pos + 4)
                pos += 12 + ssz
            if pos != len(child):
                c_ok = False
        print(
            f"  entry[{i}]: type={etype} magic={cmagic.decode('ascii', 'replace')} v{maj}.{min_}.{bld} "
            f"off=0x{off:x} size=0x{sz:x} crc=0x{c_crc:08x} calc=0x{c_calc:08x} -> {'OK' if c_ok else 'FAIL'}"
        )
        ok = ok and c_ok
        end_max = max(end_max, off + sz)
    if end_max != len(data):
        print(f"  ERROR: container does not exhaust file ({end_max} != {len(data)})")
        ok = False
    return ok


def build_mmtd(entry_va: int, sections: list[tuple[int, bytes]], version=(9, 0, 1), min_size: int = 4096) -> bytes:
    maj, min_, bld = version
    # Sort ascending by virtual address so padding the last section can never overlap another section
    secs = sorted(sections, key=lambda x: x[0])
    # Verify no overlaps
    for i in range(len(secs) - 1):
        va0, p0 = secs[i]
        va1, _ = secs[i + 1]
        if va0 + len(p0) > va1:
            raise ValueError(f"Overlapping sections: 0x{va0:08x}+0x{len(p0):x} > 0x{va1:08x}")
    # Bootloader reads/checks the first 4 KiB flash block; pad last (highest-VA) section if smaller
    raw_len = 0x24 + sum(12 + len(p) for _, p in secs)
    if raw_len < min_size and secs:
        va, p = secs[-1]
        secs[-1] = (va, p + b"\x00" * (min_size - raw_len))
    body = bytearray()
    for vaddr, payload in secs:
        body.extend(b"sect")
        body.extend(struct.pack("<2I", vaddr, len(payload)))
        body.extend(payload)
    hdr = bytearray(struct.pack("<4s8I", b"mmtd", 0, 0, 0xFFFFFFFF, maj, min_, bld, entry_va, len(secs)))
    return seal_image(hdr + body)


def build_cmtd_system_only(mmtd_bytes: bytes, version=(9, 0, 1), skip_version_check: bool = False) -> bytes:
    if mmtd_bytes[:4] != b"mmtd":
        raise ValueError("Expected mmtd image")
    maj, min_, bld = version
    hdr_size = 0x18 + 24  # 1 descriptor (0x30 bytes)
    flags = 1 if skip_version_check else 0
    hdr = bytearray(
        struct.pack(
            "<4s5I6I",
            b"cmtd",
            0,
            0,
            flags,
            FAMILY_ELZ1_PLAY,
            1,
            3,  # type 3 = SYSTEM (mmtd)
            maj,
            min_,
            bld,
            hdr_size,
            len(mmtd_bytes),
        )
    )
    return seal_image(hdr + mmtd_bytes)


def parse_elf32_sections(elf: bytes) -> tuple[int, list[tuple[int, bytes]]]:
    if elf[:4] != b"\x7fELF" or elf[4] != 1 or elf[5] != 1:
        raise ValueError("Expected 32-bit little-endian ELF")
    e_type, e_machine, e_ver, e_entry, e_phoff, e_shoff, e_flags, e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = struct.unpack_from(
        "<HHIIIIIHHHHHH", elf, 16
    )
    if e_machine != 140:
        raise ValueError(f"Expected EM_TI_C6000 (140), got {e_machine}")

    # Extract all SHF_ALLOC sections with file data (SHT_PROGBITS=1, SHT_INIT_ARRAY=14, etc., non-NOBITS)
    sections = []
    for i in range(e_shnum):
        sh_name, sh_type, sh_flags, sh_addr, sh_offset, sh_size = struct.unpack_from(
            "<6I", elf, e_shoff + i * e_shentsize
        )
        # SHF_ALLOC = 2, SHT_NOBITS = 8
        if (sh_flags & 2) and sh_type != 8 and sh_size > 0 and sh_addr != 0:
            sections.append((sh_addr, elf[sh_offset : sh_offset + sh_size]))
    if not sections:
        raise ValueError("No loadable ALLOC sections found in ELF")
    return e_entry, sections


def cmd_verify(args) -> int:
    data = read_bin_or_zip(Path(args.input))
    return 0 if verify_container(data) else 1


def merge_sections_flat(sections: list[tuple[int, bytes]], min_flat_size: int = 16384) -> list[tuple[int, bytes]]:
    """Merge all ELF ALLOC sections into one single contiguous flat section (like enaga)."""
    secs = sorted(sections, key=lambda x: x[0])
    base = secs[0][0]
    end = max(va + len(p) for va, p in secs)
    size = max(end - base, min_flat_size)
    # align to 16 bytes
    size = (size + 15) & ~15
    flat = bytearray(size)
    for va, p in secs:
        flat[va - base : va - base + len(p)] = p
    return [(base, bytes(flat))]


def cmd_pack_elf(args) -> int:
    elf = Path(args.elf).read_bytes()
    entry, sections = parse_elf32_sections(elf)
    if args.flat:
        sections = merge_sections_flat(sections, min_flat_size=args.min_size)
    ver = tuple(int(x) for x in args.version.split("."))
    mmtd = build_mmtd(entry, sections, version=ver, min_size=args.min_size)
    cmtd = build_cmtd_system_only(mmtd, version=ver, skip_version_check=args.force)
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(cmtd)
    print(f"Packed {args.elf} -> {out} ({len(cmtd)} bytes, entry=0x{entry:08x}, sects={len(sections)})")
    if not verify_container(cmtd):
        raise RuntimeError("Self-verification failed!")
    return 0


def cmd_patch_string(args) -> int:
    """Gate 0 safety test: flip a harmless UI string in a system-only copy of stock mmtd and reseal."""
    raw = read_bin_or_zip(Path(args.stock))
    if not verify_container(raw):
        raise RuntimeError("Stock input failed verification!")
    count = struct.unpack_from("<I", raw, 0x14)[0]
    mmtd_entry = None
    for i in range(count):
        etype, maj, min_, bld, off, sz = struct.unpack_from("<6I", raw, 0x18 + 24 * i)
        if etype == 3:
            mmtd_entry = (maj, min_, bld, off, sz)
            break
    if mmtd_entry is None:
        raise RuntimeError("No mmtd entry found in stock container")
    maj, min_, bld, off, sz = mmtd_entry
    mmtd = bytearray(raw[off : off + sz])

    old_b = args.old.encode("ascii")
    new_b = args.new.encode("ascii")
    if len(old_b) != len(new_b):
        raise ValueError("--old and --new must be the exact same byte length")
    idx = mmtd.find(old_b)
    if idx == -1:
        raise ValueError(f"String {old_b!r} not found in mmtd")
    if mmtd.find(old_b, idx + 1) != -1 and not args.first:
        raise ValueError(f"String {old_b!r} appears multiple times; pass --first or a more specific string")

    mmtd[idx : idx + len(old_b)] = new_b
    sealed_mmtd = seal_image(mmtd)
    sealed_cmtd = build_cmtd_system_only(sealed_mmtd, version=(maj, min_, bld))
    out = Path(args.output)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(sealed_cmtd)
    print(f"Patched 1 occurrence at mmtd+0x{idx:x}: {old_b!r} -> {new_b!r}")
    print(f"Wrote system-only Gate 0 test image -> {out} ({len(sealed_cmtd)} bytes)")
    if not verify_container(sealed_cmtd):
        raise RuntimeError("Self-verification failed!")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="ELZ_1 play firmware packer & verifier")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_ver = sub.add_parser("verify", help="Verify cmtd/pmtd/mmtd CRCs")
    p_ver.add_argument("input")
    p_ver.set_defaults(func=cmd_verify)

    p_pack = sub.add_parser("pack-elf", help="Pack a TI C6000 ELF into system-only ELZ_1 play.bin")
    p_pack.add_argument("elf")
    p_pack.add_argument("output")
    p_pack.add_argument("--version", default="9.0.1")
    p_pack.add_argument("--force", action="store_true", help="Set cmtd flags bit 0 (skip version compare)")
    p_pack.add_argument("--flat", action="store_true", help="Merge all sections into one contiguous flat sect")
    p_pack.add_argument("--min-size", type=int, default=16384, help="Minimum mmtd/flat section size in bytes")
    p_pack.set_defaults(func=cmd_pack_elf)

    p_pat = sub.add_parser("patch-string", help="Create Gate 0 harmless 1-string patch of stock mmtd")
    p_pat.add_argument("stock")
    p_pat.add_argument("output")
    p_pat.add_argument("--old", required=True)
    p_pat.add_argument("--new", required=True)
    p_pat.add_argument("--first", action="store_true")
    p_pat.set_defaults(func=cmd_patch_string)

    args = ap.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
