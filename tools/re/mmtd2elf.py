#!/usr/bin/env python3
"""
Convert an unpacked Sonicware mmtd.bin into a TI C6000 32-bit little-endian ELF
file so TI dis6x / ofd6x / Ghidra can inspect every section at exact virtual addresses.
"""

import struct
import sys
from pathlib import Path

EM_TI_C6000 = 140
SHT_NULL = 0
SHT_PROGBITS = 1
SHT_STRTAB = 3
SHT_C6000_ATTRIBUTES = 0x70000003
SHF_WRITE = 1
SHF_ALLOC = 2
SHF_EXECINSTR = 4

# .c6xabi.attributes for C6740 EABI (from TI cl6x -mv6740 --abi=eabi)
C6740_ATTRS = bytes.fromhex(
    "412f000000544900012800000005417373656d626c65720008090a060c01"
    "8002088202028402028e0202900203960201140000006336786162690001"
    "0900000004080601"
)


def mmtd_to_elf(mmtd: bytes) -> bytes:
    if mmtd[:4] != b"mmtd":
        raise ValueError("Not an mmtd image")
    size, crc, flags, maj, min_, bld, entry, nsect = struct.unpack_from("<8I", mmtd, 4)

    sections = []
    pos = 0x24
    for i in range(nsect):
        tag = mmtd[pos : pos + 4]
        if tag != b"sect":
            raise ValueError(f"Expected 'sect' at 0x{pos:x}, got {tag!r}")
        vaddr, ssize = struct.unpack_from("<2I", mmtd, pos + 4)
        sdata = mmtd[pos + 12 : pos + 12 + ssize]
        is_code = (vaddr <= entry < vaddr + ssize) or (ssize == 0x200)
        name = ".text" if (vaddr <= entry < vaddr + ssize) else (".vecs" if ssize == 0x200 else f".sect{i}")
        sh_flags = SHF_ALLOC | (SHF_EXECINSTR if is_code else SHF_WRITE)
        sections.append((name, vaddr, sh_flags, sdata))
        pos += 12 + ssize

    # Build .shstrtab
    shstrtab = bytearray(b"\x00")
    name_offs = []
    for name, _, _, _ in sections:
        name_offs.append(len(shstrtab))
        shstrtab.extend(name.encode("ascii") + b"\x00")
    attrs_name_off = len(shstrtab)
    shstrtab.extend(b".c6xabi.attributes\x00")
    shstrtab_name_off = len(shstrtab)
    shstrtab.extend(b".shstrtab\x00")

    # Layout: ELF header (52) + Phdrs (32 * nsect) + section payloads + attrs + shstrtab + Shdrs
    ehdr_size = 52
    phdr_size = 32
    shdr_size = 40
    phoff = ehdr_size
    data_off = phoff + phdr_size * len(sections)
    # align to 16
    data_off = (data_off + 15) & ~15

    out = bytearray(data_off)
    sec_foffs = []
    for _, _, _, sdata in sections:
        while len(out) % 16 != 0:
            out.append(0)
        sec_foffs.append(len(out))
        out.extend(sdata)

    attrs_foff = len(out)
    out.extend(C6740_ATTRS)

    shstr_foff = len(out)
    out.extend(shstrtab)
    while len(out) % 4 != 0:
        out.append(0)
    shoff = len(out)

    # Write ELF header
    e_ident = b"\x7fELF\x01\x01\x01\x00" + b"\x00" * 8
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        e_ident,
        2,              # ET_EXEC
        EM_TI_C6000,    # TI C6000
        1,              # EV_CURRENT
        entry,
        phoff,
        shoff,
        0,              # e_flags
        ehdr_size,
        phdr_size,
        len(sections),
        shdr_size,
        len(sections) + 3,
        len(sections) + 2,  # e_shstrndx
    )
    out[0:ehdr_size] = ehdr

    # Write Phdrs
    for i, (_, vaddr, sh_flags, sdata) in enumerate(sections):
        p_flags = 4 | (1 if (sh_flags & SHF_EXECINSTR) else 2)
        phdr = struct.pack(
            "<IIIIIIII",
            1,              # PT_LOAD
            sec_foffs[i],
            vaddr,
            vaddr,
            len(sdata),
            len(sdata),
            p_flags,
            4,
        )
        p = phoff + i * phdr_size
        out[p : p + phdr_size] = phdr

    # Write Shdrs: NULL + sections + .c6xabi.attributes + .shstrtab
    out.extend(b"\x00" * shdr_size)
    for i, (_, vaddr, sh_flags, sdata) in enumerate(sections):
        out.extend(
            struct.pack(
                "<IIIIIIIIII",
                name_offs[i],
                SHT_PROGBITS,
                sh_flags,
                vaddr,
                sec_foffs[i],
                len(sdata),
                0,
                0,
                4,
                0,
            )
        )
    out.extend(
        struct.pack(
            "<IIIIIIIIII",
            attrs_name_off,
            SHT_C6000_ATTRIBUTES,
            0,
            0,
            attrs_foff,
            len(C6740_ATTRS),
            0,
            0,
            1,
            0,
        )
    )
    out.extend(
        struct.pack(
            "<IIIIIIIIII",
            shstrtab_name_off,
            SHT_STRTAB,
            0,
            0,
            shstr_foff,
            len(shstrtab),
            0,
            0,
            1,
            0,
        )
    )
    return bytes(out)


def main() -> int:
    root = Path(__file__).resolve().parents[2]
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else root / "build" / "re" / "mmtd.bin"
    dst = Path(sys.argv[2]) if len(sys.argv) > 2 else root / "build" / "re" / "elz1_3_1_149.elf"
    elf = mmtd_to_elf(src.read_bytes())
    dst.write_bytes(elf)
    print(f"Wrote {dst} ({len(elf)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
