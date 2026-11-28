#!/usr/bin/env python3
"""Inspect BIOS IOP boot-config ROMDIR entries and compare runtime IOP RAM.

ROMDIR entries are 16 bytes: name[10], extinfo_size[u16], file_size[u32].
The tool preserves raw bytes; it does not normalize CR/LF or strip NUL bytes
before an optional byte-for-byte comparison with an IOP RAM dump.
"""
from __future__ import annotations

import argparse
import re
import struct
from pathlib import Path

RomEntry = tuple[str, int, int, int, int]


def parse_bios(path: Path) -> tuple[list[RomEntry], bytes]:
    data = path.read_bytes()
    if len(data) < 0x10000:
        raise ValueError(f"BIOS image is unexpectedly small: {len(data)} bytes")

    romdir = data.find(b"RESET\x00")
    if romdir < 0:
        raise ValueError("ROMDIR start not found (missing RESET entry)")
    if romdir + 16 > len(data):
        raise ValueError("truncated first ROMDIR entry")

    entries: list[RomEntry] = []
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
        end = file_offset + file_size
        if end > len(data):
            raise ValueError(
                f"{name}: file range 0x{file_offset:X}..0x{end:X} "
                f"exceeds BIOS size 0x{len(data):X}"
            )
        entries.append((name, file_offset, file_size, ext_size, cursor))
        file_offset = (end + 15) & ~15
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


def module_payload(entries: list[RomEntry], bios: bytes, name: str) -> tuple[int, bytes]:
    entry = next((item for item in entries if item[0] == name), None)
    if entry is None:
        raise KeyError(name)
    _, offset, size, _, _ = entry
    end = offset + size
    if offset < 0 or end > len(bios):
        raise ValueError(f"{name} payload range 0x{offset:X}..0x{end:X} is outside BIOS")
    return offset, bios[offset:end]


def compare_runtime_payload(payload: bytes, ram: bytes, destination: int) -> tuple[bytes, int | None]:
    """Return runtime bytes and first differing offset; reject out-of-range reads."""
    if destination < 0:
        raise ValueError("runtime destination must not be negative")
    end = destination + len(payload)
    if end > len(ram):
        raise ValueError(
            f"runtime range 0x{destination:X}..0x{end:X} exceeds RAM dump "
            f"size 0x{len(ram):X}"
        )
    actual = ram[destination:end]
    mismatch = next((i for i, (expected, found) in enumerate(zip(payload, actual))
                     if expected != found), None)
    return actual, mismatch


def format_raw_payload(payload: bytes) -> str:
    """Render every source byte as offset, hex and printable ASCII."""
    rows: list[str] = []
    for offset in range(0, len(payload), 16):
        chunk = payload[offset:offset + 16]
        hex_bytes = " ".join(f"{byte:02X}" for byte in chunk)
        ascii_bytes = "".join(chr(byte) if 0x20 <= byte <= 0x7E else "." for byte in chunk)
        rows.append(f"{offset:04X}: {hex_bytes:<47} |{ascii_bytes}|")
    return "\n".join(rows)


def describe_payload(payload: bytes) -> str:
    nul = payload.find(b"\x00")
    return (
        f"bytes={len(payload)} first_nul="
        + (f"0x{nul:X}" if nul >= 0 else "absent")
        + f" CR={payload.count(bytes([13]))} LF={payload.count(bytes([10]))}"
        + f" head={payload[:16].hex(' ')} tail={payload[-16:].hex(' ')}"
    )


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("bios", nargs="?", default="scph77001-us.bin")
    parser.add_argument("--dump-raw", action="store_true",
                        help="print the complete raw boot-config payload as hex and ASCII")
    parser.add_argument(
        "--runtime-iop-ram", type=Path,
        help="raw IOP RAM dump captured at the configuration scan",
    )
    parser.add_argument(
        "--config-address", type=lambda value: int(value, 0),
        help="IOP RAM destination address of the IOPBTCONF payload (e.g. 0x20020)",
    )
    parser.add_argument("--extract-module", help="write one ROMDIR module payload")
    parser.add_argument("--output", type=Path, help="destination for --extract-module")
    args = parser.parse_args()
    if (args.runtime_iop_ram is None) != (args.config_address is None):
        parser.error("--runtime-iop-ram and --config-address must be supplied together")

    entries, data = parse_bios(Path(args.bios))
    if args.extract_module:
        if args.output is None:
            parser.error("--extract-module requires --output")
        requested = args.extract_module.upper()
        match = next((entry for entry in entries if entry[0].upper() == requested), None)
        if match is None:
            parser.error(f"ROMDIR module not found: {requested}")
        _, module_offset, module_size, _, _ = match
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(data[module_offset:module_offset + module_size])
        print(f"Extracted {requested}: ROM=0x{module_offset:X} size=0x{module_size:X} -> {args.output}")
    print(f"BIOS bytes: {len(data)}")
    print(f"ROMDIR offset: 0x{entries[0][4]:08X}")
    print(f"ROMDIR entries: {len(entries)}")
    for name, offset, size, ext_size, _ in entries:
        print(f"{name:12s} offset=0x{offset:08X} size=0x{size:08X} ext=0x{ext_size:04X}")

    print("\nKey IOP module signatures:")
    for target in ("SYSMEM", "LOADCORE", "EXCEPMAN", "SIFMAN", "SIFCMD", "IOPBOOT"):
        match = next((entry for entry in entries if entry[0] == target), None)
        if match:
            _, offset, size, _, _ = match
            print(f"{target:10s} offset=0x{offset:08X} size=0x{size:08X} "
                  f"head={data[offset:offset + 8].hex(' ')}")

    print("\nModule_Manager ROM payload search:")
    manager_hits = 0
    for name, offset, size, _, _ in entries:
        payload = data[offset:offset + size]
        search_at = 0
        while True:
            found = payload.find(b"Module_Manager", search_at)
            if found < 0:
                break
            manager_hits += 1
            candidate = 0x1500 + found
            print(f"{name:12s} payload+0x{found:X} ROM=0x{offset + found:X} "
                  f"candidate-if-load-base-0x1500=0x{candidate:08X}")
            print(f"  bytes: {payload[found:found + 0x40].hex(' ')}")
            search_at = found + 1
    if manager_hits == 0:
        print("no literal Module_Manager string found in ROMDIR payloads")

    boot_loop_signature = struct.pack(
        "<6I", 0xAFC20058, 0x28420011, 0x3C010000,
        0x00000000, 0xAC201CC0, 0x1440FFF6)
    for name, offset, size, _, _ in entries:
        payload = data[offset:offset + size]
        found = payload.find(boot_loop_signature)
        if found >= 0:
            print(f"IOP RAM boot-loop signature: {name} payload+0x{found:X} "
                  f"ROM=0x{offset + found:X}; runtime PC candidate=0x130")

        if name != "LOADCORE" or payload[:4] != b"\x7fELF" or len(payload) < 52:
            continue
        elf_class, elf_data = payload[4], payload[5]
        if elf_class != 1 or elf_data != 1:
            print(f"LOADCORE ELF class/data unsupported: {elf_class}/{elf_data}")
            continue
        phoff = struct.unpack_from("<I", payload, 28)[0]
        phentsize = struct.unpack_from("<H", payload, 42)[0]
        phnum = struct.unpack_from("<H", payload, 44)[0]
        print(f"LOADCORE ELF program headers: offset=0x{phoff:X} "
              f"entry-size={phentsize} count={phnum}")
        load_segments = []
        for index in range(phnum):
            at = phoff + index * phentsize
            if at + 32 > len(payload):
                break
            p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from(
                "<8I", payload, at)
            if p_type != 1:
                continue
            load_segments.append((p_offset, p_vaddr, p_filesz, p_memsz))
            print(f"  PT_LOAD[{index}] file=0x{p_offset:X} vaddr=0x{p_vaddr:X} "
                  f"filesz=0x{p_filesz:X} memsz=0x{p_memsz:X} "
                  f"flags=0x{p_flags:X} align=0x{p_align:X}")
        for marker in (b"Module_Manager", boot_loop_signature):
            search_at = 0
            while True:
                marker_at = payload.find(marker, search_at)
                if marker_at < 0:
                    break
                for p_offset, p_vaddr, p_filesz, _ in load_segments:
                    if p_offset <= marker_at < p_offset + p_filesz:
                        mapped = p_vaddr + marker_at - p_offset
                        print(f"  marker at file+0x{marker_at:X} maps to ELF vaddr 0x{mapped:X}")
                search_at = marker_at + 1

    runtime_ram = args.runtime_iop_ram.read_bytes() if args.runtime_iop_ram else None
    for target in ("IOPBTCONF", "IOPBTCON2"):
        try:
            offset, payload = module_payload(entries, data, target)
        except KeyError:
            print(f"\n[{target}] not present")
            continue

        print(f"\n===== {target} (ROM offset 0x{offset:X}) =====")
        print(describe_payload(payload))
        if args.dump_raw:
            print("raw payload (offset: hex | ASCII):")
            print(format_raw_payload(payload))
        lines = [
            line.strip()
            for line in payload.decode("ascii", "replace").rstrip("\x00").splitlines()
        ]
        lines = [line for line in lines if line and not line.startswith("#")]
        tokens = [
            token.decode("ascii")
            for token in re.findall(rb"[A-Z][A-Z0-9]{2,9}", payload)
        ]
        modules = [line for line in lines if line and line[0].isalpha() and line.isascii()]
        directives = [line for line in lines if line.startswith(("@", "!"))]
        print(f"module-like tokens ({len(tokens)}): " + ", ".join(tokens))
        print(f"clean module lines ({len(modules)}): " + ", ".join(modules))
        print("boot directives: " + ", ".join(directives))

        if runtime_ram is not None and target == "IOPBTCONF":
            actual, mismatch = compare_runtime_payload(payload, runtime_ram, args.config_address)
            if mismatch is None:
                print(f"RUNTIME COMPARE: exact match at IOP RAM 0x{args.config_address:X} "
                      f"(0x{len(payload):X} bytes)")
            else:
                start = max(0, mismatch - 8)
                stop = min(len(payload), mismatch + 9)
                print(f"RUNTIME COMPARE: first mismatch at payload+0x{mismatch:X} "
                      f"(IOP RAM 0x{args.config_address + mismatch:X})")
                print(f"  ROM : {payload[start:stop].hex(' ')}")
                print(f"  RAM : {actual[start:stop].hex(' ')}")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
