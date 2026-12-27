#!/usr/bin/env python3
"""
Unpack Sonicware ELZ_1 play firmware container (cmtd -> pmtd + mmtd + sect blocks).
Read-only with respect to the source ZIP; writes unpacked artifacts to build/re/.
"""

import json
import os
import struct
import sys
import zipfile
from pathlib import Path


def parse_cmtd(data: bytes) -> dict:
    if data[:4] != b"cmtd":
        raise ValueError(f"Expected 'cmtd' magic, got {data[:4]!r}")
    total_size, checksum, flags, model_id, entry_count = struct.unpack_from("<5I", data, 4)
    entries = []
    pos = 0x18
    for i in range(entry_count):
        etype, ver_maj, ver_min, ver_bld, offset, size = struct.unpack_from("<6I", data, pos)
        pos += 24
        entries.append({
            "index": i,
            "type": etype,
            "version": f"{ver_maj}.{ver_min}.{ver_bld}",
            "ver_tuple": [ver_maj, ver_min, ver_bld],
            "offset": offset,
            "size": size,
            "magic": data[offset:offset + 4].decode("ascii", errors="replace"),
        })
    return {
        "magic": "cmtd",
        "total_size": total_size,
        "actual_size": len(data),
        "checksum": f"0x{checksum:08x}",
        "checksum_u32": checksum,
        "flags": f"0x{flags:08x}",
        "model_id": model_id,
        "header_end": pos,
        "entries": entries,
    }


def parse_pmtd(buf: bytes) -> dict:
    if buf[:4] != b"pmtd":
        raise ValueError(f"Expected 'pmtd' magic, got {buf[:4]!r}")
    size, checksum, reserved, ver_maj, ver_min, ver_bld, count = struct.unpack_from("<7I", buf, 4)
    chunks = []
    pos = 0x20
    for i in range(count):
        tag = buf[pos:pos + 4].decode("ascii", errors="replace")
        flash_addr, chunk_size = struct.unpack_from("<2I", buf, pos + 4)
        pos += 12
        chunks.append({
            "index": i,
            "tag": tag,
            "flash_addr": f"0x{flash_addr:08x}",
            "size": chunk_size,
        })
    return {
        "magic": "pmtd",
        "size": size,
        "actual_size": len(buf),
        "checksum": f"0x{checksum:08x}",
        "checksum_u32": checksum,
        "reserved": f"0x{reserved:08x}",
        "version": f"{ver_maj}.{ver_min}.{ver_bld}",
        "header_end": pos,
        "chunks": chunks,
    }


def parse_mmtd(buf: bytes) -> tuple[dict, list[tuple[int, int, bytes]]]:
    if buf[:4] != b"mmtd":
        raise ValueError(f"Expected 'mmtd' magic, got {buf[:4]!r}")
    size, checksum, reserved, ver_maj, ver_min, ver_bld, entry, nsect = struct.unpack_from("<8I", buf, 4)
    sections_meta = []
    sections_raw = []
    pos = 0x24
    for i in range(nsect):
        tag = buf[pos:pos + 4]
        if tag != b"sect":
            raise ValueError(f"Expected 'sect' at 0x{pos:x}, got {tag!r}")
        vaddr, ssize = struct.unpack_from("<2I", buf, pos + 4)
        sdata = buf[pos + 12:pos + 12 + ssize]
        sections_meta.append({
            "index": i,
            "file_offset": f"0x{pos:x}",
            "data_offset": f"0x{pos + 12:x}",
            "vaddr": f"0x{vaddr:08x}",
            "end_vaddr": f"0x{vaddr + ssize:08x}",
            "size": ssize,
        })
        sections_raw.append((vaddr, ssize, sdata))
        pos += 12 + ssize
    meta = {
        "magic": "mmtd",
        "size": size,
        "actual_size": len(buf),
        "checksum": f"0x{checksum:08x}",
        "checksum_u32": checksum,
        "reserved": f"0x{reserved:08x}",
        "version": f"{ver_maj}.{ver_min}.{ver_bld}",
        "entry": f"0x{entry:08x}",
        "section_count": nsect,
        "end_pos": pos,
        "sections": sections_meta,
    }
    return meta, sections_raw


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    zip_path = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "ELZ_1_play_V3_1_149.zip"
    out_dir = root / "build" / "re"
    out_dir.mkdir(parents=True, exist_ok=True)

    with zipfile.ZipFile(zip_path, "r") as zf:
        bin_names = [n for n in zf.namelist() if n.lower().endswith(".bin")]
        if not bin_names:
            raise RuntimeError("No .bin file found in zip")
        bin_name = bin_names[0]
        raw = zf.read(bin_name)

    (out_dir / "ELZ_1_play.bin").write_bytes(raw)
    cmtd = parse_cmtd(raw)

    pmtd_meta = None
    mmtd_meta = None
    for entry in cmtd["entries"]:
        chunk = raw[entry["offset"]:entry["offset"] + entry["size"]]
        if entry["magic"] == "pmtd":
            (out_dir / "pmtd.bin").write_bytes(chunk)
            pmtd_meta = parse_pmtd(chunk)
        elif entry["magic"] == "mmtd":
            (out_dir / "mmtd.bin").write_bytes(chunk)
            mmtd_meta, sections_raw = parse_mmtd(chunk)
            sec_dir = out_dir / "sections"
            sec_dir.mkdir(exist_ok=True)
            min_va = min(v for v, _, _ in sections_raw)
            max_va = max(v + s for v, s, _ in sections_raw)
            flat = bytearray(max_va - min_va)
            for idx, (vaddr, ssize, sdata) in enumerate(sections_raw):
                (sec_dir / f"sect_{idx}_0x{vaddr:08x}.bin").write_bytes(sdata)
                flat[vaddr - min_va:vaddr - min_va + ssize] = sdata
            (out_dir / f"mmtd_flat_0x{min_va:08x}.bin").write_bytes(flat)
            mmtd_meta["flat_base"] = f"0x{min_va:08x}"
            mmtd_meta["flat_size"] = len(flat)

    manifest = {"source_zip": str(zip_path), "bin_name": bin_name, "cmtd": cmtd, "pmtd": pmtd_meta, "mmtd": mmtd_meta}
    (out_dir / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")

    print(f"Unpacked {bin_name} ({len(raw)} bytes) -> {out_dir}")
    print(f"  cmtd checksum: {cmtd['checksum']} (entries={len(cmtd['entries'])})")
    if pmtd_meta:
        print(f"  pmtd checksum: {pmtd_meta['checksum']} (ver={pmtd_meta['version']}, chunks={len(pmtd_meta['chunks'])})")
    if mmtd_meta:
        print(f"  mmtd checksum: {mmtd_meta['checksum']} (ver={mmtd_meta['version']}, entry={mmtd_meta['entry']}, sects={mmtd_meta['section_count']})")
        print(f"  flat image:    {mmtd_meta['flat_base']}..0x{int(mmtd_meta['flat_base'], 16) + mmtd_meta['flat_size']:08x} ({mmtd_meta['flat_size']} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
