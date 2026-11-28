#!/usr/bin/env python3
"""Unit tests for the raw IOPBOOT R3000A disassembler."""
from __future__ import annotations

import pathlib
import sys
import struct
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from disassemble_iopboot import decode_instruction, disassemble_iopboot  # noqa: E402


class IOPBootDisassemblerTests(unittest.TestCase):
    def test_wait_loop_decode(self) -> None:
        self.assertEqual(decode_instruction(0x8E060000, 0x558), "lw a2, 0(s0)")
        self.assertEqual(decode_instruction(0x8FC20058, 0x55C), "lw v0, 88(sp)")
        self.assertEqual(decode_instruction(0x1462000A, 0x564), "bne v1, v0, 0x00000590")
        self.assertEqual(decode_instruction(0x8E020000, 0x594), "lw v0, 0(s0)")
        self.assertEqual(decode_instruction(0x1440FFEE, 0x59C), "bne v0, zero, 0x00000558")

    def test_romdir_extract(self) -> None:
        bios = bytearray(0x10000)
        payload = b"".join(struct.pack("<I", word) for word in (
            0x00000000, 0x8E060000, 0x8FC20058, 0x1462000A
        ))

        def entry(name: bytes, size: int) -> bytes:
            return name.ljust(10, b"\x00")[:10] + bytes(2) + size.to_bytes(4, "little")

        romdir = 0x100
        table = (
            entry(b"RESET", 0x100)
            + entry(b"ROMDIR", 0x40)
            + entry(b"IOPBOOT", len(payload))
            + bytes(16)
        )
        bios[romdir:romdir + len(table)] = table
        iopboot_offset = 0x140
        bios[iopboot_offset:iopboot_offset + len(payload)] = payload
        text = disassemble_iopboot(bytes(bios), load_base=0x400)
        self.assertIn("00000404  8E060000  lw a2, 0(s0)", text)


if __name__ == "__main__":
    unittest.main()
