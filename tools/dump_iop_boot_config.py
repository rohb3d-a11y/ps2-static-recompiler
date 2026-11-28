#!/usr/bin/env python3
"""Inspect the PS2 BIOS ROMDIR and print IOP boot configuration files.

The BIOS ROM is a concatenation of ROM files. ROMDIR entries are 16 bytes:
name[10], extinfo_size[u16], file_size[u32]. File data starts at offset zero
and follows the entry order, so each file's offset is the sum of earlier sizes.
"""
from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path


def parse_bios(path: Path) -> tuple[list[tuple[str, int, int, int, int]], bytes]:
    data = path.read_bytes()
    if len(data) < 0x10000:
        raise ValueError(f"BIOS image is unexpectedly small: {len(data)} bytes")

    romdir = data.find(b"RESET\x00")
    if romdir < 0:
        raise ValueError("ROMDIR start not found (missing RESET entry)")
    if romdir + 16 > len(data):
        raise ValueError("truncated first ROMDIR entry")

    entries: list[tuple[str, int, int, int, int]] = []
    file_offset = 0
    cursor = romdir
    for _ in range(4096):
        if cursor + 16 > len(data):
            raise ValueError("ROMDIR table extends past BIOS image")
        raw_name = data[cursor:cursor + 10]
        if raw_name[0] == 0:
            break
        name = raw_name.split(b"\x00", 1)[0].decode("ascii", "replace")
        ext_size, file_size = struct.unpack_from("<HI", data, cursor + 10)
        if file_offset + file_size > len(data):
            raise ValueError(
                f"{name}: file range 0x{file_offset:X}..0x{file_offset + file_size:X} "
                f"exceeds BIOS size 0x{len(data):X}"
            )
        entries.append((name, file_offset, file_size, ext_size, cursor))
        file_offset = (file_offset + file_size + 15) & ~15
        cursor += 16
    else:
        raise ValueError("ROMDIR table has no terminator within 4096 entries")

    if not entries or entries[0][0] != "RESET":
        raise ValueError("first ROMDIR entry is not RESET")
    if entries[0][2] != romdir:
        print(
            f"warning: RESET size 0x{entries[0][2]:X} differs from "
            f"ROMDIR offset 0x{romdir:X}"
        )
    return entries, data


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("bios", nargs="?", default="scph77001-us.bin")
    args = parser.parse_args()
    entries, data = parse_bios(Path(args.bios))

    print(f"BIOS bytes: {len(data)}")
    print(f"ROMDIR offset: 0x{entries[0][4]:08X}")
    print(f"ROMDIR entries: {len(entries)}")
    for name, offset, size, ext_size, _ in entries:
        print(f"{name:12s} offset=0x{offset:08X} size=0x{size:08X} ext=0x{ext_size:04X}")

    print("\\nKey IOP module signatures:")
    for target in ("SYSMEM", "LOADCORE", "EXCEPMAN", "SIFMAN", "SIFCMD", "IOPBOOT"):
        match = next((e for e in entries if e[0] == target), None)
        if match:
            _, offset, size, _, _ = match
            print(f"{target:10s} offset=0x{offset:08X} size=0x{size:08X} head={data[offset:offset + 8].hex(' ')}")

    for target in ("IOPBTCONF", "IOPBTCON2"):
        match = next((e for e in entries if e[0] == target), None)
        if not match:
            print(f"\n[{target}] not present")
            continue
        _, offset, size, _, _ = match
        payload = data[offset:offset + size]
        lines = [line.strip() for line in payload.decode("ascii", "replace").rstrip("\x00").splitlines()]
        lines = [line for line in lines if line and not line.startswith("#")]
        tokens = [token.decode("ascii") for token in re.findall(rb"[A-Z][A-Z0-9]{2,9}", payload)]
        modules = [line for line in lines if line and line[0].isalpha() and line.isascii()]
        directives = [line for line in lines if line.startswith(("@", "!"))]
        print(f"\n===== {target} ({size} bytes, offset 0x{offset:X}) =====")
        print("header bytes: " + payload[:8].hex(" "))
        print("trailer bytes: " + payload[-16:].hex(" "))
        print(f"module-like tokens ({len(tokens)}): " + ", ".join(tokens))
        print(f"clean module lines ({len(modules)}): " + ", ".join(modules))
        print("boot directives: " + ", ".join(directives))

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
