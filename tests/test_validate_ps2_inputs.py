#!/usr/bin/env python3
"""Focused tests for tools/validate_ps2_inputs.py; run with python3 tests/test_validate_ps2_inputs.py."""
from __future__ import annotations

import importlib.util
import struct
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "validate_ps2_inputs", ROOT / "tools" / "validate_ps2_inputs.py"
)
assert SPEC and SPEC.loader
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)


def make_mips_elf(path: Path) -> None:
    code = struct.pack("<I", 0x03E00008)  # jr ra
    ident = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH", ident, 2, 8, 1, 0x00100000,
        52, 0, 0, 52, 32, 1, 0, 0, 0
    )
    phdr = struct.pack(
        "<IIIIIIII", 1, 84, 0x00100000, 0x00100000,
        len(code), len(code), 5, 0x1000
    )
    path.write_bytes(ehdr + phdr + code)


class InputValidationTests(unittest.TestCase):
    def test_valid_mips_elf(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "SLUS.ELF"
            make_mips_elf(path)
            report = MODULE.validate_elf(path)
            self.assertEqual(report["machine"], "MIPS")
            self.assertEqual(report["entry"], "0x00100000")
            self.assertEqual(len(report["program_load_segments"]), 1)

    def test_rejects_wrong_machine(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wrong.elf"
            make_mips_elf(path)
            data = bytearray(path.read_bytes())
            struct.pack_into("<H", data, 18, 3)
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "MIPS"):
                MODULE.validate_elf(path)

    def test_rejects_entry_outside_executable_segment(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad-entry.elf"
            make_mips_elf(path)
            data = bytearray(path.read_bytes())
            struct.pack_into("<I", data, 24, 0x00200000)
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "entry point"):
                MODULE.validate_elf(path)

    def test_bios_hash_and_size(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bios.bin"
            path.write_bytes(b"PS2BIOS" + bytes(4 * 1024 * 1024 - 7))
            report = MODULE.validate_bios(path)
            self.assertEqual(report["size"], 4 * 1024 * 1024)
            self.assertEqual(len(report["sha256"]), 64)
            self.assertEqual(report["warnings"], [])

    def test_split_archive_detects_missing_part(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / "game.7z.001"
            third = root / "game.7z.003"
            first.write_bytes(b"part1")
            third.write_bytes(b"part3")
            with self.assertRaisesRegex(ValueError, "missing split archive"):
                MODULE.validate_parts([first, third])

    def test_split_archive_orders_parts(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            first = root / "game.7z.001"
            second = root / "game.7z.002"
            first.write_bytes(b"one")
            second.write_bytes(b"two")
            report = MODULE.validate_parts([second, first])
            self.assertEqual([p["number"] for p in report["parts"]], [1, 2])
            self.assertEqual(report["total_size"], 6)


if __name__ == "__main__":
    unittest.main(verbosity=2)
