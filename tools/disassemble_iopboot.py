#!/usr/bin/env python3
"""Disassemble raw MIPS modules directly from a PS2 BIOS ROMDIR.

RESET is inspected at a candidate RAM load base (normally zero), while IOPBOOT
is inspected at its BIOS ROM mapping (normally 0xBFC00000 + ROM file offset).
The tool never assumes that a runtime PC belongs to IOPBOOT: callers choose
the module and load base explicitly.
"""
from __future__ import annotations

import argparse
import struct
from pathlib import Path

REGS = (
    "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
    "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
    "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
    "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra",
)


def sign_extend(value: int, bits: int) -> int:
    sign = 1 << (bits - 1)
    return (value ^ sign) - sign


def decode_instruction(word: int, pc: int) -> str:
    op = word >> 26
    rs = (word >> 21) & 31
    rt = (word >> 16) & 31
    rd = (word >> 11) & 31
    sa = (word >> 6) & 31
    fn = word & 63
    imm = word & 0xFFFF
    simm = sign_extend(imm, 16)
    if op == 0:
        table = {
            0x00: ("sll", f"{REGS[rd]}, {REGS[rt]}, {sa}"),
            0x02: ("srl", f"{REGS[rd]}, {REGS[rt]}, {sa}"),
            0x03: ("sra", f"{REGS[rd]}, {REGS[rt]}, {sa}"),
            0x04: ("sllv", f"{REGS[rd]}, {REGS[rt]}, {REGS[rs]}"),
            0x06: ("srlv", f"{REGS[rd]}, {REGS[rt]}, {REGS[rs]}"),
            0x07: ("srav", f"{REGS[rd]}, {REGS[rt]}, {REGS[rs]}"),
            0x08: ("jr", REGS[rs]),
            0x09: ("jalr", f"{REGS[rd]}, {REGS[rs]}"),
            0x0C: ("syscall", ""),
            0x0D: ("break", ""),
            0x10: ("mfhi", REGS[rd]),
            0x11: ("mthi", REGS[rs]),
            0x12: ("mflo", REGS[rd]),
            0x13: ("mtlo", REGS[rs]),
            0x18: ("mult", f"{REGS[rs]}, {REGS[rt]}"),
            0x19: ("multu", f"{REGS[rs]}, {REGS[rt]}"),
            0x1A: ("div", f"{REGS[rs]}, {REGS[rt]}"),
            0x1B: ("divu", f"{REGS[rs]}, {REGS[rt]}"),
            0x20: ("add", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x21: ("addu", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x22: ("sub", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x23: ("subu", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x24: ("and", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x25: ("or", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x26: ("xor", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x27: ("nor", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x2A: ("slt", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
            0x2B: ("sltu", f"{REGS[rd]}, {REGS[rs]}, {REGS[rt]}"),
        }
        name, args = table.get(fn, (".word", f"0x{word:08X}"))
    elif op in (0x02, 0x03):
        target = ((pc + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)
        name, args = ("j" if op == 2 else "jal", f"0x{target:08X}")
    elif op in (0x04, 0x05, 0x06, 0x07):
        target = (pc + 4 + (simm << 2)) & 0xFFFFFFFF
        name = {0x04: "beq", 0x05: "bne", 0x06: "blez", 0x07: "bgtz"}[op]
        if op in (0x04, 0x05):
            args = f"{REGS[rs]}, {REGS[rt]}, 0x{target:08X}"
        else:
            args = f"{REGS[rs]}, 0x{target:08X}"
    elif op == 0x01:
        target = (pc + 4 + (simm << 2)) & 0xFFFFFFFF
        name = {0: "bltz", 1: "bgez", 16: "bltzal", 17: "bgezal"}.get(rt)
        args = f"{REGS[rs]}, 0x{target:08X}" if name else f"0x{word:08X}"
        if name is None:
            name = ".word"
    elif op in (0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E):
        name = {0x08: "addi", 0x09: "addiu", 0x0A: "slti",
                0x0B: "sltiu", 0x0C: "andi", 0x0D: "ori", 0x0E: "xori"}[op]
        value = f"0x{imm:04X}" if op in (0x0C, 0x0D, 0x0E) else str(simm)
        args = f"{REGS[rt]}, {REGS[rs]}, {value}"
    elif op == 0x0F:
        name, args = "lui", f"{REGS[rt]}, 0x{imm:04X}"
    elif op in (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x28, 0x29, 0x2A, 0x2B, 0x2E):
        name = {0x20: "lb", 0x21: "lh", 0x22: "lwl", 0x23: "lw",
                0x24: "lbu", 0x25: "lhu", 0x26: "lwr", 0x28: "sb",
                0x29: "sh", 0x2A: "swl", 0x2B: "sw", 0x2E: "swr"}[op]
        args = f"{REGS[rt]}, {simm}({REGS[rs]})"
    elif op == 0x10:
        cop_rs = (word >> 21) & 31
        if cop_rs == 0:
            name, args = "mfc0", f"{REGS[rt]}, C0R{rd}"
        elif cop_rs == 4:
            name, args = "mtc0", f"{REGS[rt]}, C0R{rd}"
        elif cop_rs == 16 and fn == 0x10:
            name, args = "rfe", ""
        else:
            name, args = ".word", f"0x{word:08X}"
    else:
        name, args = ".word", f"0x{word:08X}"
    return f"{name} {args}".rstrip()


def parse_bios_bytes(data: bytes):
    if len(data) < 0x10000:
        raise ValueError(f"BIOS image is unexpectedly small: {len(data)} bytes")
    romdir = data.find(b"RESET\x00")
    if romdir < 0:
        raise ValueError("ROMDIR start not found")
    entries = []
    file_offset = 0
    cursor = romdir
    for _ in range(4096):
        if cursor + 16 > len(data):
            raise ValueError("truncated ROMDIR")
        raw_name = data[cursor:cursor + 10]
        if raw_name[0] == 0:
            break
        name = raw_name.split(b"\x00", 1)[0].decode("ascii", "replace")
        ext_size, file_size = struct.unpack_from("<HI", data, cursor + 10)
        if file_offset + file_size > len(data):
            raise ValueError(f"{name}: file extends past BIOS image")
        entries.append((name, file_offset, file_size, ext_size, cursor))
        file_offset = (file_offset + file_size + 15) & ~15
        cursor += 16
    else:
        raise ValueError("ROMDIR table has no terminator")
    return entries, data


def disassemble_module(data: bytes, module_name: str, load_base: int) -> str:
    entries, bios = parse_bios_bytes(data)
    module = next((entry for entry in entries if entry[0] == module_name), None)
    if module is None:
        raise ValueError(f"{module_name} is absent from BIOS ROMDIR")
    _, offset, size, _, _ = module
    payload = bios[offset:offset + size]
    if len(payload) < 4 or size % 4:
        raise ValueError(f"{module_name} has invalid code size: {size}")
    rows = [
        f"BIOS bytes: {len(bios)}",
        f"module: {module_name}",
        f"ROM offset: 0x{offset:08X}",
        f"module bytes: 0x{size:X}",
        f"candidate load base: 0x{load_base:08X}",
        "",
    ]
    for file_offset in range(0, size - 3, 4):
        word = struct.unpack_from("<I", payload, file_offset)[0]
        pc = (load_base + file_offset) & 0xFFFFFFFF
        marker = "  <== runtime PC 0x00000558 comparison point" if pc == 0x558 else ""
        rows.append(f"{pc:08X}  {word:08X}  {decode_instruction(word, pc):<38}{marker}")
    return "\n".join(rows) + "\n"


def default_load_base(module_name: str, rom_offset: int) -> int:
    if module_name.upper() == "RESET":
        return 0x00000000
    return (0xBFC00000 + rom_offset) & 0xFFFFFFFF


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("bios", nargs="?", default="scph77001-us.bin")
    parser.add_argument("--module", default="RESET", help="ROMDIR module name (e.g. RESET or IOPBOOT)")
    parser.add_argument("--load-base", type=lambda value: int(value, 0), default=None,
                        help="candidate address where this module is mapped/copied")
    args = parser.parse_args()
    entries, data = parse_bios_bytes(Path(args.bios).read_bytes())
    selected = next((e for e in entries if e[0] == args.module), None)
    if selected is None:
        raise SystemExit(f"module {args.module} not found")
    base = args.load_base if args.load_base is not None else default_load_base(args.module, selected[1])
    print(disassemble_module(data, args.module, base), end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
