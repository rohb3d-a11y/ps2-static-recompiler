#!/usr/bin/env python3
"""Validate locally supplied PS2 retail ELF, optional BIOS, and split disc-image parts.

This tool never uploads or modifies the supplied assets. It emits hashes and
structural diagnostics so a local test run can be reproduced without committing
copyrighted game data or console firmware to the repository.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

U32_LIMIT = 1 << 32
PT_LOAD = 1
PF_X = 1


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def validate_elf(path: Path) -> dict[str, Any]:
    data = path.read_bytes()
    errors: list[str] = []
    warnings: list[str] = []
    if len(data) < 52:
        raise ValueError(f"ELF is too small ({len(data)} bytes; minimum 52)")
    if data[:4] != b"\x7fELF":
        raise ValueError("missing ELF magic")
    if data[4] != 1:
        raise ValueError(f"expected ELFCLASS32 (1), got {data[4]}")
    if data[5] != 1:
        raise ValueError(f"expected little-endian encoding (1), got {data[5]}")
    if data[6] != 1:
        raise ValueError(f"unsupported ELF identification version {data[6]}")

    import struct
    e_type, machine, version, entry, phoff, shoff, flags, ehsize, phentsize, phnum = (
        struct.unpack_from("<HHIIIIIHHH", data, 16)
    )
    if machine != 8:
        raise ValueError(f"expected MIPS machine (8), got {machine}")
    if version != 1:
        raise ValueError(f"unsupported ELF version {version}")
    if ehsize < 52:
        raise ValueError(f"invalid ELF header size {ehsize}")
    if phnum and phentsize < 32:
        raise ValueError(f"invalid program-header entry size {phentsize}")
    if phoff + phentsize * phnum > len(data):
        raise ValueError("program-header table extends beyond file")

    loads: list[dict[str, int]] = []
    entry_is_executable = False
    for index in range(phnum):
        off = phoff + index * phentsize
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = (
            struct.unpack_from("<IIIIIIII", data, off)
        )
        if p_type != PT_LOAD:
            continue
        if p_offset + p_filesz > len(data):
            errors.append(f"PT_LOAD[{index}] file range exceeds ELF size")
            continue
        if p_memsz < p_filesz:
            errors.append(f"PT_LOAD[{index}] memsz is smaller than filesz")
        if p_vaddr + p_memsz > U32_LIMIT:
            errors.append(f"PT_LOAD[{index}] virtual range wraps 32-bit address space")
        loads.append({
            "index": index, "offset": p_offset, "vaddr": p_vaddr,
            "filesz": p_filesz, "memsz": p_memsz, "flags": p_flags,
        })
        if (p_flags & PF_X) and p_vaddr <= entry < p_vaddr + p_memsz:
            entry_is_executable = True

    if not loads:
        errors.append("ELF has no PT_LOAD segments")
    if not entry_is_executable:
        errors.append(f"entry point 0x{entry:08X} is not inside an executable PT_LOAD segment")
    if errors:
        raise ValueError("; ".join(errors))
    if e_type not in (2, 3):
        warnings.append(f"unusual ELF type {e_type}; expected EXEC(2) or DYN(3)")

    return {
        "path": str(path),
        "size": len(data),
        "sha256": sha256_file(path),
        "class": "ELF32",
        "endianness": "little",
        "machine": "MIPS",
        "type": e_type,
        "entry": f"0x{entry:08X}",
        "program_load_segments": loads,
        "warnings": warnings,
    }


def validate_bios(path: Path) -> dict[str, Any]:
    size = path.stat().st_size
    if size == 0:
        raise ValueError("BIOS file is empty")
    warnings = []
    # A common PS2 ROM dump is 4 MiB; other dump layouts exist, so size is advisory.
    if size != 4 * 1024 * 1024:
        warnings.append(
            f"BIOS size is {size} bytes, not the common 4 MiB ROM size; verify dump format"
        )
    with path.open("rb") as stream:
        header = stream.read(16)
    if header == b"\0" * len(header):
        warnings.append("first 16 BIOS bytes are all zero; file may be blank or incorrectly dumped")
    return {
        "path": str(path),
        "size": size,
        "sha256": sha256_file(path),
        "warnings": warnings,
    }


def validate_parts(paths: list[Path]) -> dict[str, Any]:
    if not paths:
        return {"parts": [], "warnings": ["no split disc-image parts supplied"]}
    numbered: list[tuple[int, Path]] = []
    for path in paths:
        match = re.search(r"\.7z\.(\d{3})$", path.name, re.IGNORECASE)
        if not match:
            raise ValueError(f"not a numbered .7z split part: {path.name}")
        numbered.append((int(match.group(1)), path))
    numbered.sort()
    numbers = [number for number, _ in numbered]
    if len(numbers) != len(set(numbers)):
        raise ValueError("duplicate split archive part numbers")
    expected = list(range(numbers[0], numbers[-1] + 1))
    missing = sorted(set(expected) - set(numbers))
    if missing:
        raise ValueError("missing split archive part(s): " + ", ".join(f"{n:03d}" for n in missing))
    return {
        "parts": [
            {"number": number, "path": str(path), "size": path.stat().st_size,
             "sha256": sha256_file(path)}
            for number, path in numbered
        ],
        "total_size": sum(path.stat().st_size for _, path in numbered),
        "warnings": [],
    }


def test_archive(parts: list[Path]) -> dict[str, Any]:
    if not parts:
        return {"status": "skipped", "reason": "no archive parts supplied"}
    tool = shutil.which("7z") or shutil.which("7zz")
    if not tool:
        return {"status": "skipped", "reason": "7z/7zz executable not found"}
    first = next((p for p in parts if p.name.lower().endswith(".7z.001")), None)
    if first is None:
        return {"status": "skipped", "reason": "first .7z.001 part not supplied"}
    result = subprocess.run([tool, "t", str(first)], text=True, capture_output=True, check=False)
    return {
        "status": "passed" if result.returncode == 0 else "failed",
        "returncode": result.returncode,
        "output": (result.stdout + result.stderr)[-4000:],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--elf", type=Path, required=True, help="locally dumped PS2 game ELF")
    parser.add_argument("--bios", type=Path, help="optional locally dumped PS2 BIOS ROM (not needed for direct ELF execution)")
    parser.add_argument("--parts", nargs="*", type=Path, default=[], help="all .7z.001, .002, ... parts")
    parser.add_argument("--test-archive", action="store_true", help="run 7z test if 7z/7zz is installed")
    parser.add_argument("--json", type=Path, help="also write report JSON to this path")
    args = parser.parse_args()

    try:
        if not args.elf.is_file():
            raise ValueError(f"ELF file does not exist: {args.elf}")
        if args.bios is not None and not args.bios.is_file():
            raise ValueError(f"BIOS file does not exist: {args.bios}")
        elf = validate_elf(args.elf)
        bios = validate_bios(args.bios) if args.bios is not None else None
        archive = validate_parts(args.parts)
        report: dict[str, Any] = {
            "status": "validated",
            "elf": elf,
            "bios": bios,
            "disc_image": archive,
        }
        if args.test_archive:
            report["archive_test"] = test_archive(args.parts)
            if report["archive_test"]["status"] == "failed":
                report["status"] = "archive_test_failed"
        rendered = json.dumps(report, indent=2)
        print(rendered)
        if args.json:
            args.json.write_text(rendered + "\n", encoding="utf-8")
        return 1 if report["status"] == "archive_test_failed" else 0
    except (OSError, ValueError) as exc:
        print(f"input validation failed: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
