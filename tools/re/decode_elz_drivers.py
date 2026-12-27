#!/usr/bin/env python3
"""
Decode ELZ_1 play 3.1.149:
  1) Exact TI RLE24 .cinit output sizes -> proves total DDR2 RAM bounds
  2) MAR / L1 / L2 cache settings
  3) All SYSCFG0 PINMUX writes (0x01C14120..0x01C1416C)
  4) Power-hold & shutdown GPIO pins
  5) eHRPWM1 backlight register writes
"""

import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "build" / "re"))
import ref_packets as pk  # C674x packet decoder

BASE = 0xC25C95E8
FLAT = (ROOT / "build" / "re" / "mmtd_flat_0xc25c95e8.bin").read_bytes()


def r32(va: int) -> int:
    return struct.unpack_from("<I", FLAT, va - BASE)[0]


def decode_rle24_len(load_va: int) -> int:
    """Decode TI __TI_decompress_rle24 stream length in output bytes."""
    off = load_va - BASE
    # Format: byte 0 = handler_idx (0 = rle24), byte 1 = escape byte
    handler = FLAT[off]
    if handler != 0:
        return -1
    esc = FLAT[off + 1]
    pos = off + 2
    out_len = 0
    while pos < len(FLAT):
        b = FLAT[pos]
        pos += 1
        if b != esc:
            out_len += 1
        else:
            cnt = FLAT[pos]
            pos += 1
            if cnt == 0:
                # 24-bit little-endian run length!
                cnt = FLAT[pos] | (FLAT[pos + 1] << 8) | (FLAT[pos + 2] << 16)
                pos += 3
                if cnt == 0:
                    break  # end of stream!
                val = FLAT[pos]
                pos += 1
                out_len += cnt
            elif cnt == 1 or cnt == 2 or cnt == 3:
                # 1, 2, or 3 literal escape bytes (TI rle24 spec: 1..3 = literal esc)
                if cnt == 1:
                    out_len += 1
                elif cnt == 2:
                    out_len += 2
                else:
                    out_len += 3
            else:
                # repeat next byte `cnt` times
                val = FLAT[pos]
                pos += 1
                out_len += cnt
    return out_len


def dis_range(start_va: int, end_va: int, title: str) -> None:
    print(f"\n--- {title} (0x{start_va:08x}..0x{end_va:08x}) ---")
    code = FLAT[start_va - BASE : end_va - BASE]
    for pkt_va, insns in pk.decode_packets(code, start_va):
        lines = []
        for idx, (va, word, text) in enumerate(insns):
            prefix = "|| " if idx > 0 else "   "
            lines.append(f"  0x{va:08x}: {word:08x} {prefix}{text}")
        print("\n".join(lines))


def main() -> int:
    print("=== 1. Exact .cinit Decoded Memory Regions ===")
    for va in range(0xC29DCB80, 0xC29DCC08, 8):
        load_va, run_va = r32(va), r32(va + 4)
        sz = decode_rle24_len(load_va)
        print(f"  0x{run_va:08x} .. 0x{run_va + sz:08x}  size=0x{sz:08x} ({sz / 1048576:.2f} MiB)")

    # Check how ref_packets exports disassembly functions
    print("\n=== ref_packets symbols ===")
    print([k for k in dir(pk) if not k.startswith("_")])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
