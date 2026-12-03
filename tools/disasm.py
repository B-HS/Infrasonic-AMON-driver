#!/usr/bin/env python3
import argparse
import struct
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_32


def parse_macho(path):
    data = open(path, "rb").read()
    magic, cpu, subtype, filetype, ncmds, sizeofcmds, flags = struct.unpack_from(
        "<IiiIIII", data, 0
    )
    if magic != 0xFEEDFACE:
        raise SystemExit(f"not 32-bit little-endian Mach-O: {magic:08x}")
    offset = 28
    sections = []
    symtab = None
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", data, offset)
        if cmd == 0x1:  # LC_SEGMENT
            segname = data[offset + 8 : offset + 24].rstrip(b"\0").decode()
            nsects = struct.unpack_from("<I", data, offset + 48)[0]
            sect_off = offset + 56
            for _ in range(nsects):
                sectname = data[sect_off : sect_off + 16].rstrip(b"\0").decode()
                seg = data[sect_off + 16 : sect_off + 32].rstrip(b"\0").decode()
                addr, size, fileoff, align, reloff, nreloc, flags2, r1, r2 = (
                    struct.unpack_from("<IIIIIIIII", data, sect_off + 32)
                )
                sections.append(
                    dict(
                        sectname=sectname,
                        segname=seg,
                        addr=addr,
                        size=size,
                        offset=fileoff,
                    )
                )
                sect_off += 68
        elif cmd == 0x2:  # LC_SYMTAB
            symoff, nsyms, stroff, strsize = struct.unpack_from(
                "<IIII", data, offset + 8
            )
            symtab = (symoff, nsyms, stroff, strsize)
        offset += cmdsize
    symbols = []
    if symtab:
        symoff, nsyms, stroff, strsize = symtab
        strtab = data[stroff : stroff + strsize]
        for i in range(nsyms):
            n_strx, n_type, n_sect, n_desc, n_value = struct.unpack_from(
                "<IBBhI", data, symoff + 12 * i
            )
            name = strtab[n_strx:].split(b"\0")[0].decode(errors="replace")
            symbols.append((n_value, name))
    return data, sections, symbols


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary")
    ap.add_argument("--start", type=lambda s: int(s, 0))
    ap.add_argument("--stop", type=lambda s: int(s, 0))
    ap.add_argument("--symbol", default=None)
    args = ap.parse_args()

    data, sections, symbols = parse_macho(args.binary)
    text = next((s for s in sections if s["sectname"] == "__text"), None)
    if text is None:
        raise SystemExit("no __text section")

    start = args.start
    stop = args.stop
    if args.symbol:
        matches = [
            (a, n) for a, n in symbols if n == args.symbol or n == "_" + args.symbol
        ]
        if not matches:
            matches = [(a, n) for a, n in symbols if args.symbol in n]
        if not matches:
            raise SystemExit("symbol not found")
        start = matches[0][0]
        later = sorted(a for a, n in symbols if a > start)
        stop = later[0] if later else text["addr"] + text["size"]
    if start is None:
        start = text["addr"]
    if stop is None:
        stop = text["addr"] + text["size"]

    code = data[
        text["offset"] + (start - text["addr"]) : text["offset"] + (stop - text["addr"])
    ]
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = False
    labels = {a: n for a, n in symbols}
    for insn in md.disasm(code, start):
        label = labels.get(insn.address)
        if label:
            print(f"\n{label}:")
        print(f"{insn.address:08x}  {insn.mnemonic:8s} {insn.op_str}")


if __name__ == "__main__":
    main()
