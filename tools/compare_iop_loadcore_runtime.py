#!/usr/bin/env python3
"""Compare live IOP LOADCORE code words with the ROM ELF PT_LOAD image."""
from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path

PC_CODE_RE = re.compile(
    r"\[iop:pc-code\]\s+([0-9A-Fa-f]{8}):\s+([0-9A-Fa-f]{8})"
)


def parse_load_segments(blob: bytes) -> list[tuple[int, int, int, int]]:
    if len(blob) < 52 or blob[:4] != b"\x7fELF":
        raise ValueError("LOADCORE payload is not an ELF file")
    if blob[4] != 1 or blob[5] != 1:
        raise ValueError("expected ELF32 little-endian LOADCORE")
    phoff = struct.unpack_from("<I", blob, 28)[0]
    phentsize = struct.unpack_from("<H", blob, 42)[0]
    phnum = struct.unpack_from("<H", blob, 44)[0]
    if phentsize < 32:
        raise ValueError(f"invalid ELF program-header size: {phentsize}")
    segments = []
    for index in range(phnum):
        at = phoff + index * phentsize
        if at + 32 > len(blob):
            raise ValueError("truncated ELF program-header table")
        p_type, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, _flags, _align = (
            struct.unpack_from("<8I", blob, at)
        )
        if p_type == 1:
            segments.append((p_offset, p_vaddr, p_filesz, p_memsz))
    if not segments:
        raise ValueError("LOADCORE ELF has no PT_LOAD segments")
    return segments


def expected_word(
    blob: bytes,
    segments: list[tuple[int, int, int, int]],
    runtime_address: int,
    load_bias: int,
) -> int | None:
    if runtime_address < load_bias:
        return None
    vaddr = runtime_address - load_bias
    for p_offset, p_vaddr, p_filesz, p_memsz in segments:
        relative = vaddr - p_vaddr
        if 0 <= relative < p_filesz:
            file_offset = p_offset + relative
            if file_offset + 4 > len(blob):
                return None
            return struct.unpack_from("<I", blob, file_offset)[0]
        if 0 <= relative < p_memsz:
            return 0
    return None


def read_live_words(path: Path) -> dict[int, int]:
    live: dict[int, int] = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = PC_CODE_RE.search(line)
        if match:
            live[int(match.group(1), 16)] = int(match.group(2), 16)
    return live


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("loadcore_elf", type=Path)
    parser.add_argument("trace_log", type=Path)
    parser.add_argument("--load-bias", type=lambda value: int(value, 0), default=0x30)
    parser.add_argument("--start", type=lambda value: int(value, 0), default=0x520)
    parser.add_argument("--end", type=lambda value: int(value, 0), default=0x5A4)
    args = parser.parse_args()

    blob = args.loadcore_elf.read_bytes()
    segments = parse_load_segments(blob)
    live = read_live_words(args.trace_log)
    print(f"LOADCORE PT_LOAD segments: {len(segments)}; load bias=0x{args.load_bias:X}")
    print(f"Live PC-code words found: {len(live)}")
    if not live:
        print("No [iop:pc-code] dump found in runtime trace")
        return 1

    compared = mismatches = missing = 0
    for address in range(args.start & ~3, args.end, 4):
        expected = expected_word(blob, segments, address, args.load_bias)
        if expected is None:
            continue
        if address not in live:
            missing += 1
            print(f"MISSING 0x{address:08X}: expected=0x{expected:08X}")
            continue
        actual = live[address]
        compared += 1
        if actual != expected:
            mismatches += 1
            print(f"MISMATCH 0x{address:08X}: ROM=0x{expected:08X} RAM=0x{actual:08X}")
    print(f"SUMMARY compared={compared} mismatches={mismatches} missing={missing}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
