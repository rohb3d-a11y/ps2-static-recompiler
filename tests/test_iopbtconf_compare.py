#!/usr/bin/env python3
"""Regression tests for byte-exact IOPBTCONF ROM-to-RAM inspection."""
from __future__ import annotations

import pathlib
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from dump_iop_boot_config import (  # noqa: E402
    compare_runtime_payload,
    describe_payload,
    format_raw_payload,
    module_payload,
    parse_bios,
)


def rom_entry(name: bytes, size: int) -> bytes:
    return name.ljust(10, b"\x00")[:10] + bytes(2) + size.to_bytes(4, "little")


class IopBootConfigComparisonTests(unittest.TestCase):
    def make_bios(self, payload: bytes) -> bytes:
        bios = bytearray(0x10000)
        reset_size = 0x100
        romdir_size = 0x40
        romdir = (
            rom_entry(b"RESET", reset_size)
            + rom_entry(b"ROMDIR", romdir_size)
            + rom_entry(b"IOPBTCONF", len(payload))
            + bytes(16)
        )
        bios[reset_size:reset_size + len(romdir)] = romdir
        payload_offset = reset_size + romdir_size
        bios[payload_offset:payload_offset + len(payload)] = payload
        return bytes(bios)

    def test_extracts_raw_config_payload_without_normalizing_newlines(self) -> None:
        payload = b"LOADCORE\r\nModule_Manager\nSIFMAN\x00"
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "bios.bin"
            path.write_bytes(self.make_bios(payload))
            entries, bios = parse_bios(path)
        offset, extracted = module_payload(entries, bios, "IOPBTCONF")
        self.assertEqual(offset, 0x140)
        self.assertEqual(extracted, payload)
        self.assertEqual(extracted.count(b"\r"), 1)
        self.assertEqual(extracted.count(b"\n"), 2)
        self.assertEqual(extracted[-1], 0)

    def test_missing_romdir_module_is_not_confused_with_corrupt_payload(self) -> None:
        with self.assertRaises(KeyError):
            module_payload([], b"", "IOPBTCONF")

    def test_scpH77001_iopbtconf_payload_is_234_bytes_without_nul(self) -> None:
        payload = (
            b"@800\\nSYSMEM\\nLOADCORE\\nEXCEPMAN\\nINTRMANP\\nINTRMANI\\n"
            b"SSBUSC\\nDMACMAN\\nTIMEMANP\\nTIMEMANI\\nSYSCLIB\\nHEAPLIB\\n"
            b"EECONF\\nTHREADMAN\\nVBLANK\\nIOMAN\\nMODLOAD\\nROMDRV\\n"
            b"STDIO\\nSIFMAN\\nIGREETING\\nSIFCMD\\nREBOOT\\nLOADFILE\\n"
            b"CDVDMAN\\nCDVDFSV\\nSIFINIT\\nFILEIO\\nSECRMAN\\nEESYNC\\n"
        )
        # Exact payload reconstructed from the SCPH-77001 ROMDIR dump.\n        self.assertEqual(len(payload), 234)
        self.assertEqual(payload[-1:], b"\\n")\n        self.assertEqual(payload.count(b"\\n"), 30)
        self.assertNotIn(b"\\x00", payload)
        self.assertEqual(len(payload.splitlines()), 30)
        self.assertEqual(sum(line[:1].isupper() for line in payload.splitlines()), 29)
        ram = bytearray(0x40000)
        destination = 0x20020
        ram[destination:destination + len(payload)] = payload
        actual, mismatch = compare_runtime_payload(payload, bytes(ram), destination)
        self.assertEqual(actual, payload)
        self.assertIsNone(mismatch)

    def test_exact_runtime_match_includes_final_nul(self) -> None:
        payload = b"Module_Manager\r\nSIFMAN\x00"
        ram = bytearray(0x40000)
        destination = 0x20020
        ram[destination:destination + len(payload)] = payload
        actual, mismatch = compare_runtime_payload(payload, bytes(ram), destination)
        self.assertEqual(actual, payload)
        self.assertIsNone(mismatch)

    def test_reports_first_mismatch_offset(self) -> None:
        payload = b"Module_Manager\r\nSIFMAN\x00"
        ram = bytearray(0x40000)
        destination = 0x20020
        ram[destination:destination + len(payload)] = payload
        ram[destination + 4] ^= 0x20
        _, mismatch = compare_runtime_payload(payload, bytes(ram), destination)
        self.assertEqual(mismatch, 4)

    def test_rejects_runtime_range_past_dump_end(self) -> None:
        with self.assertRaisesRegex(ValueError, "exceeds RAM dump"):
            compare_runtime_payload(b"1234", bytes(16), 14)

    def test_raw_hex_dump_preserves_every_byte_and_ascii_view(self) -> None:
        rendered = format_raw_payload(b"AB\r\n\x00Z")
        self.assertIn("0000: 41 42 0D 0A 00 5A", rendered)
        self.assertIn("|AB...Z|", rendered)

    def test_reports_missing_nul_without_stripping_payload(self) -> None:
        self.assertIn("first_nul=absent", describe_payload(b"ABC\r\nDEF"))
        self.assertIn("first_nul=0x3", describe_payload(b"ABC\x00DEF"))


if __name__ == "__main__":
    unittest.main()
