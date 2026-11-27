#!/usr/bin/env python3
"""Summarize unique unsupported instruction sites from a recompiler report."""
from __future__ import annotations
import argparse
import collections
import pathlib
import re

PATTERN = re.compile(
    r"\[UNIMPL\].*?at (0x[0-9A-Fa-f]+) word=(0x[0-9A-Fa-f]+) \(op=0x([0-9A-Fa-f]+)\)"
)

def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("report", type=pathlib.Path)
    ap.add_argument("-o", "--output", type=pathlib.Path)
    args = ap.parse_args()
    if not args.report.is_file():
        ap.error(f"report does not exist: {args.report}")

    rows: list[tuple[int, int, int]] = []
    for line in args.report.read_text(errors="replace").splitlines():
        match = PATTERN.search(line)
        if match:
            rows.append(tuple(int(value, 16) for value in match.groups()))

    unique = collections.Counter((pc, word, opcode) for pc, word, opcode in rows)
    by_opcode = collections.Counter(opcode for _, _, opcode in rows)
    lines = [
        "# Unsupported instruction-site analysis",
        "",
        f"- Report: `{args.report.name}`",
        f"- Unsupported report entries: **{len(rows)}**",
        f"- Unique (PC, word, opcode) sites: **{len(unique)}**",
        "",
        "| PC | Instruction word | Primary opcode | Report entries | rs | rt | rd | sa | funct |",
        "|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
    ]
    for (pc, word, opcode), count in sorted(unique.items()):
        rs, rt, rd = (word >> 21) & 31, (word >> 16) & 31, (word >> 11) & 31
        sa, funct = (word >> 6) & 31, word & 63
        lines.append(
            f"| `0x{pc:08X}` | `0x{word:08X}` | `0x{opcode:02X}` | {count} | "
            f"{rs} | {rt} | {rd} | {sa} | {funct} |"
        )
    lines += ["", "## Opcode totals", ""]
    for opcode, count in sorted(by_opcode.items()):
        lines.append(f"- Opcode `0x{opcode:02X}`: {count} report entries")
    lines += [
        "",
        "## Interpretation",
        "",
        "This script reports raw fields only. It does not claim that an unsupported "
        "instruction is safe to emulate, nor does it infer microprogram semantics. "
        "Repeated report entries at one PC can arise because the same instruction "
        "is included in multiple discovered function spans.",
        "",
    ]
    output = "\n".join(lines)
    if args.output:
        args.output.write_text(output)
    else:
        print(output, end="")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
