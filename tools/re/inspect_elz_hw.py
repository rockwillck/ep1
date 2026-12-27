#!/usr/bin/env python3
"""
Analyze ELZ_1 play 3.1.149 flat DDR2 image:
  - .cinit copy table & DDR2 RAM layout
  - MAR / L1 / L2 cache setup
  - SYSCFG0 pinmux writes
  - RTTI vtable discovery for input/hardware/power/test classes
"""

import re
import struct
import sys
from pathlib import Path

BASE = 0xC25C95E8


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    flat = (root / "build" / "re" / "mmtd_flat_0xc25c95e8.bin").read_bytes()

    def r32(va: int) -> int:
        return struct.unpack_from("<I", flat, va - BASE)[0]

    def rbytes(va: int, n: int) -> bytes:
        return flat[va - BASE : va - BASE + n]

    # 1. Decode .cinit copy table at 0xC29DCB80..0xC29DCC08
    # Note: TI EABI copy table handler 0 = zero_init (uleb128 count), 1 = rle24, 2 = lzss
    print("=== 1. TI EABI .cinit Copy Table (0xC29DCB80..0xC29DCC08) ===")
    for va in range(0xC29DCB80, 0xC29DCC08, 8):
        load_va, run_va = r32(va), r32(va + 4)
        raw = rbytes(load_va, 20)
        handler = raw[0]
        # Decode TI __TI_zero_init / __TI_decompress_rle24 size if recognizable
        info = f"handler={handler} bytes={raw[:16].hex(' ')}"
        if handler == 0:
            # __TI_zero_init: count is 4-byte or uleb128? Let's print both!
            u32_len = struct.unpack_from("<I", raw, 4)[0] if len(raw) >= 8 else 0
            info += f" | u32@+4=0x{u32_len:x}"
        print(f"  run=0x{run_va:08x} load=0x{load_va:08x} | {info}")

    # 2. Check .const/.rodata for MAR configuration table or DDR2 upper bound
    # Search for 0xC4000000..0xC8000000 constants in code and const
    print("\n=== 2. High DDR2 addresses (>0xC2D00000) referenced in code ===")
    last_mvkl = {}
    high_ddr = {}
    for va in range(0xC25C9800, 0xC28CD300, 4):
        w = r32(va)
        op = (w >> 2) & 0x1F
        side = (w >> 1) & 1
        dst = (w >> 23) & 0x1F
        cst = (w >> 7) & 0xFFFF
        k = (side, dst)
        if op == 0x0A:
            last_mvkl[k] = (va, cst)
        elif op == 0x1A and k in last_mvkl and va - last_mvkl[k][0] <= 48:
            val = (cst << 16) | last_mvkl[k][1]
            if 0xC2D00000 <= val <= 0xC8000000:
                high_ddr.setdefault(val, []).append(va)
    for val, sites in sorted(high_ddr.items()):
        print(f"  0x{val:08x}: {len(sites)} refs -> {[hex(s) for s in sites[:4]]}")

    # 3. Find RTTI typeinfo & vtables for key hardware/input/power classes!
    # In Itanium ABI:
    #   typeinfo name string @ str_va
    #   typeinfo object has pointer to str_va at +4
    #   vtable has pointer to typeinfo object at offset -4 (so vtable[0] is at ti_ref + 4)
    print("\n=== 3. Key Hardware/Input/Power RTTI Vtables ===")
    targets = [
        b"11ControlScan",
        b"N10Foundation11DynamicScanE",
        b"23MusicalKeyboardDelegate",
        b"21RotaryEncoderDelegate",
        b"21ControlSwitchDelegate",
        b"20PowerManagerDelegate",
        b"12TestKeyboard",
        b"17TestControlSwitch",
        b"17TestRotaryEncoder",
        b"7TestLCD",
        b"7TestLED",
        b"12TestLEDColor",
        b"15TestPowerSupply",
        b"9TestAudio",
        b"N8Graphics9LCDDriverE",
        b"N3HAL8IODriverE",
        b"N3HAL8SDDriverE",
        b"N3HAL9I2CDriverE",
        b"N3HAL9SPIDriverE",
        b"N3HAL17FlashMemoryDriverE",
    ]
    # Build pointer index of .const (0xC28CD300..0xC29697E9)
    ptr_map: dict[int, list[int]] = {}
    for va in range(0xC28CD300, 0xC29697E4, 4):
        p = r32(va)
        if 0xC25C95E8 <= p <= 0xC29DCC08:
            ptr_map.setdefault(p, []).append(va)

    for sym in targets:
        # Match exact null-terminated string
        idx = flat.find(sym + b"\x00")
        if idx == -1:
            print(f"  {sym.decode():30s}: NOT FOUND")
            continue
        str_va = BASE + idx
        ti_refs = [a - 4 for a in ptr_map.get(str_va, [])]
        vts = []
        for ti_va in ti_refs:
            for vt_ti_slot in ptr_map.get(ti_va, []):
                vt_va = vt_ti_slot + 4
                # read first 8 virtual function pointers
                slots = [r32(vt_va + 4 * i) for i in range(8)]
                slots = [s for s in slots if 0xC25C9800 <= s < 0xC28CD300]
                if slots:
                    vts.append((vt_va, slots))
        print(f"  {sym.decode():30s}: str=0x{str_va:08x} ti={[hex(x) for x in ti_refs]}")
        for vt_va, slots in vts:
            print(f"    vtable @ 0x{vt_va:08x}: {[hex(s) for s in slots[:6]]}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
