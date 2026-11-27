#!/usr/bin/env python3
"""Regression checks for VU0 VCALLMS/VCALLMSR static decoding."""
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('cop2_context', ROOT / 'tools' / 'analyze_cop2_context.py')
mod = importlib.util.module_from_spec(spec)
assert spec.loader is not None
spec.loader.exec_module(mod)

assert mod.decode(0x4A000138, 0x0013D774).startswith('VCALLMS microprogram_start=0x0020')
assert mod.decode(0x4A001D38, 0x0013DA0C).startswith('VCALLMS microprogram_start=0x03A0')
assert mod.decode(0x4A000378, 0x0013F2F0).startswith('VCALLMS microprogram_start=0x0068')
assert mod.decode(0x4A00D839, 0x0010FEA4) == 'VCALLMSR microprogram_start_from=CMSAR0'
print('VU0 VCALLMS/VCALLMSR decode regression: PASS')
