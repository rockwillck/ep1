#!/usr/bin/env python3
"""
Fast address-range slicer for TI dis6x disassembly (build/re/elz1_3_1_149.dis).
Usage:
  python tools/re/dis_slice.py 0xc27c3b00 0xc27c3de0
  python tools/re/dis_slice.py 0xc2897a00 +0x120
"""

import re
import sys
from pathlib import Path

ADDR_RE = re.compile(r"^\s*([0-9a-fA-F]{8})\s+")


def find_text_offset(dis_path: Path) -> int:
    idx_path = dis_path.with_suffix(".text_idx")
    if idx_path.exists():
        return int(idx_path.read_text().strip())
    with dis_path.open("rb") as f:
        while True:
            pos = f.tell()
            line = f.readline()
            if not line:
                return 0
            if b"TEXT Section .text" in line:
                idx_path.write_text(str(pos))
                return pos


def slice_dis(dis_path: Path, start: int, end: int) -> list[str]:
    out = []
    text_off = find_text_offset(dis_path)
    with dis_path.open("r", encoding="utf-8", errors="replace") as f:
        f.seek(text_off)
        f.readline()  # skip header line
        for line in f:
            if line.startswith("DATA Section") or line.startswith("TEXT Section"):
                if out:
                    break
                continue
            m = ADDR_RE.match(line)
            if m:
                va = int(m.group(1), 16)
                if va >= end:
                    if out:
                        break
                elif va >= start:
                    out.append(line.rstrip("\r\n"))
    return out


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    dis_path = root / "build" / "re" / "elz1_3_1_149_text.dis"
    if len(sys.argv) < 3:
        print("Usage: dis_slice.py <start_hex> <end_hex|+len_hex> [...]")
        return 1
    args = sys.argv[1:]
    i = 0
    while i + 1 < len(args):
        start = int(args[i], 16)
        end = start + int(args[i + 1][1:], 16) if args[i + 1].startswith("+") else int(args[i + 1], 16)
        print(f"=== 0x{start:08x} .. 0x{end:08x} ===")
        for ln in slice_dis(dis_path, start, end):
            print(ln)
        i += 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
