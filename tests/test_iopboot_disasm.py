#!/usr/bin/env python3
"""Unit tests for the raw PS2 BIOS module disassembler."""
from __future__ import annotations

import pathlib
import struct
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from disassemble_iopboot import decode_instruction, disassemble_module  # noqa: E402


class BiosModuleDisassemblerTests(unittest.TestCase):
    def test_r3000a_decode(self) -> None:
        self.assertEqual(decode_instruction(0x8E060000, 0x558), "lw a2, 0(s0)")
        self.assertEqual(decode_instruction(0x8FC20058, 0x55C), "lw v0, 88(fp)")
        self.assertEqual(decode_instruction(0x1462000A, 0x564), "bne v1, v0, 0x00000590")
        self.assertEqual(decode_instruction(0x8E020000, 0x594), "lw v0, 0(s0)")
        self.assertEqual(decode_instruction(0x1440FFEE, 0x59C), "bne v0, zero, 0x00000558")

    def test_reset_candidate_ram_mapping(self) -> None:
        bios = bytearray(0x10000)
        reset_size = 0x600
        reset = bytearray(reset_size)
        struct.pack_into("<I", reset, 0x558, 0x8E060000)
        bios[:reset_size] = reset

        def entry(name: bytes, size: int) -> bytes:
            return name.ljust(10, b"\x00")[:10] + bytes(2) + size.to_bytes(4, "little")

        romdir = reset_size
        table = (
            entry(b"RESET", reset_size)
            + entry(b"ROMDIR", 0x40)
            + entry(b"IOPBOOT", 8)
            + bytes(16)
        )
        bios[romdir:romdir + len(table)] = table
        iopboot_offset = reset_size + 0x40
        bios[iopboot_offset:iopboot_offset + 8] = struct.pack("<II", 0, 0x03E00008)
        listing = disassemble_module(bytes(bios), "RESET", 0)
        self.assertIn("00000558  8E060000  lw a2, 0(s0)", listing)

    def test_iopboot_is_kept_at_rom_mapping(self) -> None:
        bios = bytearray(0x10000)
        reset_size = 0x600

        def entry(name: bytes, size: int) -> bytes:
            return name.ljust(10, b"\x00")[:10] + bytes(2) + size.to_bytes(4, "little")

        romdir = reset_size
        table = (
            entry(b"RESET", reset_size)
            + entry(b"ROMDIR", 0x40)
            + entry(b"IOPBOOT", 8)
            + bytes(16)
        )
        bios[romdir:romdir + len(table)] = table
        iopboot_offset = reset_size + 0x40
        bios[iopboot_offset:iopboot_offset + 8] = struct.pack("<II", 0x8E060000, 0)
        listing = disassemble_module(bytes(bios), "IOPBOOT", 0xBFC00000 + iopboot_offset)
        self.assertIn("BFC00640  8E060000  lw a2, 0(s0)", listing)

    def test_ee_kernel_disassembled_at_ee_ram_mapping(self) -> None:
        bios = bytearray(0x10000)
        reset_size = 0x600

        def entry(name: bytes, size: int) -> bytes:
            return name.ljust(10, b"\\x00")[:10] + bytes(2) + size.to_bytes(4, "little")

        romdir = reset_size
        table = (
            entry(b"RESET", reset_size)
            + entry(b"ROMDIR", 0x40)
            + entry(b"KERNEL", 8)
            + bytes(16)
        )
        bios[romdir:romdir + len(table)] = table
        kernel_offset = reset_size + 0x40
        # LUI/ADDIU pair constructs the EE-visible IOP-RAM word-4 address.
        bios[kernel_offset:kernel_offset + 8] = struct.pack("<II", 0x3C041C00, 0x24840004)
        listing = disassemble_module(bytes(bios), "KERNEL", 0x80000000)
        self.assertIn("module: KERNEL", listing)
        self.assertIn("80000000  3C041C00  lui a0, 0x1C00", listing)
        self.assertIn("80000004  24840004  addiu a0, a0, 4", listing)


if __name__ == "__main__":
    unittest.main()
