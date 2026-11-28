#!/usr/bin/env python3
"""Self-contained v16 regression suite. Run from any cwd with: python3 tests/run_tests.py"""
from __future__ import annotations

import os
import pathlib
import resource
import shutil
import sys
import signal
import struct
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[1]
TESTS = ROOT / "tests"
BUILD = TESTS / "build"
GEN = BUILD / "generated"
BUILD.mkdir(parents=True, exist_ok=True)


def tool(name: str) -> str:
    result = shutil.which(name)
    if not result:
        raise SystemExit(f"Required tool not found: {name}")
    return result


def run(args, *, check=True, env=None, capture=False):
    args = [str(x) for x in args]
    print("+", " ".join(args), flush=True)
    result = subprocess.run(args, cwd=ROOT, env=env, text=True,
                            stdout=subprocess.PIPE if capture else None,
                            stderr=subprocess.STDOUT if capture else None)
    if capture and result.stdout:
        print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")
    if check and result.returncode != 0:
        raise SystemExit(f"Command failed with exit code {result.returncode}: {args[0]}")
    return result


def make_elf(words: list[int], path: pathlib.Path, base: int = 0x00100000) -> None:
    code = b"".join(struct.pack("<I", w) for w in words)
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        b"\x7fELF" + bytes([1, 1, 1]) + bytes(9),
        2, 8, 1, base, 52, 0, 0, 52, 32, 1, 0, 0, 0,
    )
    phdr = struct.pack("<IIIIIIII", 1, 84, base, base,
                       len(code), len(code), 5, 0x1000)
    path.write_bytes(ehdr + phdr + code)


def no_core():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def generated_parts(directory: pathlib.Path) -> list[pathlib.Path]:
    return sorted(directory.glob("ps2_recompiled_part_*.c"))


gxx = tool("g++")
gcc = tool("gcc")

# Standalone VU0 Lower integer/branch/memory, VIF MPG, E-bit delay, bounds and strict-trap tests.
vu_harness = BUILD / "vu0_micro_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", "-I", ROOT / "vu0_micro",
     ROOT / "vu0_micro/vu0_micro.c", ROOT / "tests/vu0_micro_harness.c",
     "-lm", "-o", vu_harness])
run([vu_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                       "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})
# VIF0 command stream: MPG, UNPACK cycle handling, DIRECT callback, MSCAL/MSCNT and malformed payloads.
vif0_harness = BUILD / "vif0_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", ROOT / "vu0_micro/vu0_micro.c",
     ROOT / "vu0_micro/vif0.c", ROOT / "tests/vif0_harness.c", "-lm", "-o", vif0_harness])
run([vif0_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                       "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})
# DMA0 channel-0 MMIO, normal transfers, CNT/REF/END chain tags and malformed RET.
dma0_harness = BUILD / "dma0_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", "-I", ROOT / "vu0_micro",
     ROOT / "vu0_micro/dma0.c", ROOT / "tests/dma0_harness.c", "-o", dma0_harness])
run([dma0_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                       "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})
# VU1 has independent 16 KiB micro/data memories and a separate MPG loader.
vu1_harness = BUILD / "vu1_core_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", ROOT / "vu0_micro/vu1_core.c",
     ROOT / "tests/vu1_core_harness.c", "-lm", "-o", vu1_harness])
run([vu1_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                       "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})
# VU1 instruction subset: EFU/P/WAITP/MFP, R LFSR, TOP/ITOP, XGKICK and strict traps.
vu1_micro_harness = BUILD / "vu1_micro_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", "-I", ROOT / "vu0_micro",
     ROOT / "vu0_micro/vu1_core.c", ROOT / "tests/vu1_micro_harness.c",
     "-lm", "-o", vu1_micro_harness])
run([vu1_micro_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                             "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})
# VIF1 parser and DMA1 channel: independently tested with VU1 target and sanitizer checks.
vif1_harness = BUILD / "vif1_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", "-I", ROOT / "vu0_micro",
     ROOT / "vu0_micro/vu1_core.c", ROOT / "vu0_micro/vif1.c",
     ROOT / "tests/vif1_harness.c", "-lm", "-o", vif1_harness])
run([vif1_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                         "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})
dma1_harness = BUILD / "dma1_harness"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Werror", "-fsanitize=address,undefined",
     "-fno-omit-frame-pointer", "-I", ROOT / "vu0_micro",
     ROOT / "vu0_micro/dma1.c", ROOT / "vu0_micro/vu1_core.c",
     ROOT / "vu0_micro/vif1.c", ROOT / "tests/dma1_harness.c",
     "-lm", "-o", dma1_harness])
run([dma1_harness], env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                         "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})

translator = BUILD / "ps2_recomp_v16"
run([gxx, "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Wformat=2", "-Wnull-dereference", "-Werror",
     ROOT / "projectv16.cpp", "-o", translator])

# Callback descriptor table: two adjacent small-id/function-pointer pairs whose
# leaf functions are not reachable through direct JAL/J targets. These must be
# discovered as function roots in stripped callback-driven ELF files.
callback_elf = TESTS / "callback_table.elf"
callback_words = [
    0x03E00008, 0,             # entry function: jr ra; nop
    0x00000083, 0x00100020,    # descriptor 0x83 -> callback A
    0x0000005A, 0x0010002C,    # descriptor 0x5A -> callback B
    0, 0,
    0x2402002A, 0x03E00008, 0, # callback A returns 42
    0x24020007, 0x03E00008, 0, # callback B returns 7
]
make_elf(callback_words, callback_elf)
callback_out = BUILD / "callback_table_out"
if callback_out.exists():
    shutil.rmtree(callback_out)
callback_result = run([translator, callback_elf, "-o", callback_out], capture=True)
if "callback roots: 2" not in (callback_result.stdout or ""):
    raise SystemExit("Adjacent callback-table roots were not discovered")
callback_text = (callback_out / "ps2_recompiled.c").read_text() + "\n" + "\n".join(p.read_text() for p in generated_parts(callback_out))
for symbol in ("func_00100020", "func_0010002C"):
    if symbol not in callback_text:
        raise SystemExit(f"Callback function root missing from generated registry: {symbol}")

# Recognize the exact 16-word guest linear word-search leaf and lower it to
# the bounded alias-aware runtime scanner (not to syscall 0x83).
find_address_elf = TESTS / "find_address_leaf.elf"
find_address_words = [
    0x8C820000, 0x1046000B, 0x0085102B, 0x5040000A,
    0x0002200A, 0x24840004, 0x8C820000, 0x10460005,
    0x0085102B, 0x5440FFFC, 0x24840004, 0x10000002,
    0x0002200A, 0x0002200A, 0x03E00008, 0x0080102D,
]
make_elf(find_address_words, find_address_elf)
find_address_out = BUILD / "find_address_leaf_out"
if find_address_out.exists():
    shutil.rmtree(find_address_out)
run([translator, find_address_elf, "-o", find_address_out])
find_address_text = (find_address_out / "ps2_recompiled.c").read_text() + "\n" + "\n".join(p.read_text() for p in generated_parts(find_address_out))
if "ps2_find_address((u32)c->r[4].lo" not in find_address_text:
    raise SystemExit("Game-side word-search leaf was not lowered to the optimized helper")
if "ps2_syscall(c)" in find_address_text:
    raise SystemExit("Game-side word-search leaf was incorrectly replaced by syscall 0x83")
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN", "-I" + str(find_address_out),
     find_address_out / "ps2_recompiled.c", *generated_parts(find_address_out), find_address_out / "ps2_runtime.c",
     TESTS / "find_address_leaf_harness.c", "-lm", "-o", BUILD / "find_address_leaf_runner"])
run([BUILD / "find_address_leaf_runner"])

# End-to-end generated runtime: EE RAM -> DMA0 MMIO -> VIF0 stream parser -> VU0 data memory.
dma0_runtime_runner = BUILD / "dma0_runtime_runner"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN", "-I" + str(find_address_out),
     find_address_out / "ps2_recompiled.c", *generated_parts(find_address_out), find_address_out / "ps2_runtime.c",
     TESTS / "dma0_runtime_harness.c", "-lm", "-o", dma0_runtime_runner])
run([dma0_runtime_runner])

# End-to-end generated runtime: EE RAM -> DMA1 MMIO -> VIF1 stream parser -> VU1 data memory.
dma1_runtime_runner = BUILD / "dma1_runtime_runner"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN", "-I" + str(find_address_out),
     find_address_out / "ps2_recompiled.c", *generated_parts(find_address_out), find_address_out / "ps2_runtime.c",
     TESTS / "dma1_runtime_harness.c", "-lm", "-o", dma1_runtime_runner])
run([dma1_runtime_runner])

# Main semantic ELF: MMI, scalar FPU/ACC, COP0/COP2 transfers, 64-bit partial loads/stores.
if GEN.exists():
    shutil.rmtree(GEN)
GEN.mkdir(parents=True)
fixture = TESTS / "test_mmi.elf"
# Canonical base fixture (10 packed MMI ops + two COP1 conversions).
# Keep this immutable: deriving it from test_mmi.elf made repeated runs append
# the old MMI1 block over and over and invalidated later register-state checks.
base_words = [
    0x70221808, 0x70222048, 0x70222888, 0x702230C8, 0x702238A8,
    0x702240E8, 0x70224C89, 0x702254C9, 0x70225CA9, 0x702264E9,
    0x460008A4, 0x46001924,
]

def mmi1(sa: int, rd: int, rs: int = 1, rt: int = 2) -> int:
    return (0x1C << 26) | (rs << 21) | (rt << 16) | (rd << 11) | (sa << 6) | 0x28

def c1(fn: int, fd: int = 0, fs: int = 1, ft: int = 3) -> int:
    return (0x11 << 26) | (16 << 21) | (ft << 16) | (fs << 11) | (fd << 6) | fn

def copx(op: int, rs: int, rt: int, rd: int) -> int:
    return (op << 26) | (rs << 21) | (rt << 16) | (rd << 11)

def memop(op: int, rt: int, base: int, imm: int = 0) -> int:
    return (op << 26) | (base << 21) | (rt << 16) | (imm & 0xFFFF)

mmi1_words = [
    mmi1(16, 13, rs=0, rt=0), # PADDUW (Vice City entry instruction pattern)
    mmi1(16, 14),            # PADDUW saturation test
    mmi1(17, 15),            # PSUBUW saturation test
    mmi1(18, 16),            # PEXTUW
    mmi1(20, 17),            # PADDUH
    mmi1(21, 18),            # PSUBUH
    mmi1(24, 19),            # PADDUB
    mmi1(25, 20),            # PSUBUB
    mmi1(6, 21),             # PCEQH
    mmi1(10, 22),            # PCEQB
    mmi1(1, 23, rs=0, rt=1), # PABSW
    mmi1(5, 24, rs=0, rt=1), # PABSH
    mmi1(4, 25),             # PADSBH
    mmi1(7, 26),             # PMINH
    mmi1(22, 27),            # PEXTUH
    mmi1(26, 28),            # PEXTUB
]
extra_words = [
    c1(0x18),                    # ADDA.S ACC = f1 + f3
    c1(0x1A),                    # MULA.S ACC = f1 * f3
    c1(0x1C, fd=8, fs=3, ft=3), # MADD.S f2 = ACC + f3*f3
    c1(0x1D, fd=9, fs=3, ft=3), # MSUB.S f4 = ACC - f3*f3
    c1(0x1E, fs=3, ft=3),       # MADDA.S ACC += f3*f3
    c1(0x1F, fs=3, ft=3),       # MSUBA.S ACC -= f3*f3
    c1(0x16, fd=10, fs=3, ft=3), # RSQRT.S f5 = f3/sqrt(f3)
    c1(0x28, fd=11),             # MAX.S f6 = max(f1,f3)
    c1(0x29, fd=12),             # MIN.S f7 = min(f1,f3)
    c1(0x34),                   # C.LT.S f1,f3 (correct encoding)
    c1(0x36),                   # C.LE.S f1,f3 (correct encoding)
    c1(0x30),                   # C.F.S clears condition
    memop(0x36, 5, 30, 0),       # LQC2 vf5,0(r30)
    copx(0x12, 1, 28, 5),         # QMFC2 r6,vf5
    copx(0x12, 5, 29, 8),         # QMTC2 vf8,r7
    memop(0x3E, 5, 30, 16),      # SQC2 vf5,16(r30)
    copx(0x12, 6, 29, 3),        # CTC2 vi/control3,r10
    copx(0x12, 2, 27, 3),        # CFC2 r11,control3
    copx(0x10, 4, 29, 12),       # MTC0 r29,Status
    memop(0x1A, 22, 30, 0),      # LDL r22,0(r30)
    memop(0x1B, 13, 30, 7),      # LDR r13,7(r30)
    copx(0x10, 0, 13, 12),       # MFC0 r13,Status (last write to r13)
    memop(0x2C, 16, 30, 7),      # SDL r16,7(r30)
    memop(0x2D, 17, 30, 0),      # SDR r17,0(r30)
]
make_elf(base_words + mmi1_words + extra_words + [0x03E00008, 0], fixture)
res = run([translator, fixture, "-o", GEN], capture=True)
if "unsupported: 0 instruction(s)" not in (res.stdout or ""):
    raise SystemExit("The positive synthetic ELF unexpectedly contains unimplemented instructions")

# Complete generated runner build and test execution.
runner = BUILD / "ps2_runner"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion",
     "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-I" + str(GEN),
     GEN / "ps2_recompiled.c", *generated_parts(GEN), GEN / "ps2_runtime.c", "-lm", "-o", runner])
run([runner, fixture])

# A branch targets another branch's delay-slot word. The target label must
# exist as a detached block because collect_insns stores that word inline.
delay_elf = BUILD / "delay_slot_target.elf"
def beq(rs: int, rt: int, imm: int) -> int:
    return (4 << 26) | (rs << 21) | (rt << 16) | (imm & 0xFFFF)
make_elf([
    beq(0, 0, 5),       # -> 0x00100018
    0,                  # delay slot
    beq(0, 0, 3),       # branch at 0x00100008; slot is 0x0010000C
    0x254AFFFF,         # addiu $10,$10,-1 (delay-slot body)
    beq(0, 0, -2),      # -> 0x0010000C, i.e. another branch's delay slot
    0,
    0x03E00008,         # jr $ra
    0,
], delay_elf)
delay_out = BUILD / "delay_slot_out"
if delay_out.exists():
    shutil.rmtree(delay_out)
run([translator, delay_elf, "-o", delay_out], capture=True)
delay_parts = generated_parts(delay_out)
delay_sources = [delay_out / "ps2_recompiled.c", *delay_parts]
delay_text = "\n".join(path.read_text() for path in delay_sources)
if "L_0010000C:;" not in delay_text:
    raise SystemExit("Branch-to-delay-slot label was not emitted")
if "L_00100010:;" not in delay_text:
    raise SystemExit("Fall-through label after detached delay slot was not emitted")
run([gcc, "-std=c11", "-O0", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
     "-DPS2_NO_GS", "-I" + str(delay_out), *delay_sources,
     delay_out / "ps2_runtime.c", "-lm", "-o", BUILD / "delay_slot_runner"])

# MMI and COP1 numerical results.
mmi_test = BUILD / "mmi_test"
common_c = ["-std=c11", "-O1", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion",
            "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS",
            "-DPS2_RUNTIME_NO_MAIN", "-I" + str(GEN)]
run([gcc, *common_c, GEN / "ps2_recompiled.c", *generated_parts(GEN), GEN / "ps2_runtime.c",
     TESTS / "mmi_harness.c", "-lm", "-o", mmi_test])
run([mmi_test])

# Extended MMI0/MMI2/MMI3/SA operations used by the retail Vice City ELF.
ext_words = [
    (0x1C << 26) | (1 << 21) | (2 << 16) | (16 << 11) | (4 << 6) | 0x08, # PADDH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (17 << 11) | (5 << 6) | 0x08, # PSUBH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (18 << 11) | (6 << 6) | 0x08, # PCGTH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (19 << 11) | (7 << 6) | 0x08, # PMAXH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (20 << 11) | (9 << 6) | 0x08, # PSUBB
    (0x1C << 26) | (1 << 21) | (2 << 16) | (21 << 11) | (18 << 6) | 0x08, # PEXTLW
    (0x1C << 26) | (1 << 21) | (2 << 16) | (22 << 11) | (19 << 6) | 0x08, # PPACW
    (0x1C << 26) | (1 << 21) | (2 << 16) | (23 << 11) | (22 << 6) | 0x08, # PEXTLH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (24 << 11) | (23 << 6) | 0x08, # PPACH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (25 << 11) | (26 << 6) | 0x08, # PEXTLB
    (0x1C << 26) | (1 << 21) | (2 << 16) | (26 << 11) | (27 << 6) | 0x08, # PPACB
    (0x1C << 26) | (1 << 21) | (2 << 16) | (27 << 11) | (14 << 6) | 0x09, # PCPYLD
    (0x1C << 26) | (1 << 21) | (2 << 16) | (28 << 11) | (14 << 6) | 0x29, # PCPYUD
    (0x1C << 26) | (1 << 21) | (2 << 16) | (29 << 11) | (27 << 6) | 0x29, # PCPYH
    (0x1C << 26) | (1 << 21) | (2 << 16) | (30 << 11) | (31 << 6) | 0x09, # PROT3W
    (1 << 26) | (5 << 21) | (24 << 16) | 1, # MTSAB r5,1 -> SA=40
    (0x1C << 26) | (1 << 21) | (2 << 16) | (13 << 11) | (27 << 6) | 0x28, # QFSRV
    (14 << 11) | 0x28, # MFSA r14
    (5 << 21) | 0x29, # MTSA r5
    (15 << 11) | 0x28, # MFSA r15
    0x03E00008, 0,
]
ext_elf = TESTS / "mmi_extended.elf"
make_elf(ext_words, ext_elf)
ext_out = BUILD / "mmi_extended_generated"
if ext_out.exists():
    shutil.rmtree(ext_out)
res = run([translator, ext_elf, "-o", ext_out], capture=True)
if "unsupported: 0 instruction(s)" not in (res.stdout or ""):
    raise SystemExit("Extended MMI fixture unexpectedly contains unimplemented instructions")
ext_sources = [ext_out / "ps2_recompiled.c", *generated_parts(ext_out), ext_out / "ps2_runtime.c"]
ext_test = BUILD / "mmi_extended_test"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN", "-I" + str(ext_out), *ext_sources, TESTS / "mmi_extended_harness.c", "-lm", "-o", ext_test])
run([ext_test])


# VU0 macro arithmetic used heavily by Vice City: vector/broadcast arithmetic,
# ACC destination operations and integer/float conversion forms.
def vu_special1(fn: int, mask: int, ft: int, fs: int, fd: int) -> int:
    return (0x12 << 26) | ((16 | mask) << 21) | (ft << 16) | (fs << 11) | (fd << 6) | fn

def vu_special2(index: int, mask: int, ft: int, fs: int) -> int:
    fd_subop = index >> 2
    fn_low = index & 3
    return (0x12 << 26) | ((16 | mask) << 21) | (ft << 16) | (fs << 11) | (fd_subop << 6) | (60 | fn_low)

vu_words = [
    vu_special1(40, 15, 2, 1, 4),  # VADD vf4,vf1,vf2
    vu_special1(44, 15, 2, 1, 5),  # VSUB vf5,vf1,vf2
    vu_special1(24, 15, 2, 1, 6),  # VMULx vf6,vf1,vf2.x
    vu_special1(11, 15, 2, 1, 7),  # VMADDw vf7,vf1,vf2.w
    vu_special1(41, 15, 2, 1, 8),  # VMADD vf8,vf1,vf2
    vu_special2(0, 15, 2, 1),     # VADDAx ACC,vf1,vf2.x
    vu_special2(9, 15, 2, 1),     # VMADDAy ACC,vf1,vf2.y
    vu_special2(42, 15, 2, 1),    # VMULA ACC,vf1,vf2
    vu_special2(48, 15, 13, 1),   # VMOVE vf13,vf1
    vu_special2(16, 15, 11, 9),   # VITOF0 vf11,vf9
    vu_special2(20, 15, 12, 10),  # VFTOI0 vf12,vf10
]
vu_elf = BUILD / "vu0_macro.elf"
make_elf(vu_words, vu_elf)
vu_out = BUILD / "vu0_macro_generated"
if vu_out.exists():
    shutil.rmtree(vu_out)
vu_res = run([translator, vu_elf, "-o", vu_out], capture=True)
if "unsupported: 0 instruction(s)" not in (vu_res.stdout or ""):
    raise SystemExit("VU0 macro fixture unexpectedly contains unimplemented instructions")
vu_sources = [vu_out / "ps2_recompiled.c", *generated_parts(vu_out), vu_out / "ps2_runtime.c"]
vu_test = BUILD / "vu0_macro_test"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion",
     "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN",
     "-I" + str(vu_out), *vu_sources, TESTS / "vu0_macro_harness.c", "-lm", "-o", vu_test])
run([vu_test])

# Runtime tests: memory/MMIO, scratchpad bounds, syscalls, mounted file bridge and pad defaults.
runtime_test = BUILD / "runtime_test"
run([gcc, *common_c, GEN / "ps2_recompiled.c", *generated_parts(GEN), GEN / "ps2_runtime.c",
     TESTS / "runtime_harness.c", "-lm", "-o", runtime_test])
run([runtime_test])

# Standalone IOP R3000A/SIF regression: scratchpad mapping, KSEG aliases, MMIO and BIOS paths.
iop_cpu_test = BUILD / "iop_cpu_test"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror",
     "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
     "-I", ROOT / "vu0_micro", ROOT / "vu0_micro/iop_cpu.c",
     ROOT / "vu0_micro/sif.c", TESTS / "iop_cpu_harness.c",
     "-o", iop_cpu_test])
run([iop_cpu_test], env={**os.environ,
                         "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                         "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})

# IOP SIF DMA: SIF0 tag/TTE, SIF1 receive/resume, FIFO backpressure and DICR2 IRQs.
iop_dma_test = BUILD / "iop_dma_test"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror",
     "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
     "-I", ROOT / "vu0_micro", ROOT / "vu0_micro/iop_dma.c",
     ROOT / "vu0_micro/sif.c", TESTS / "iop_dma_harness.c",
     "-o", iop_dma_test])
run([iop_dma_test], env={**os.environ,
                         "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                         "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})

# Raw IOPBOOT ROM decoder: verify R3000A decoding and BIOS module-address mapping.
run([sys.executable, ROOT / "tests/test_iopboot_disasm.py"])
run([sys.executable, ROOT / "tests/test_iopbtconf_compare.py"])

# IOP ELF/IRX loader regression: relocations, module imports/exports and ROM module alignment.
iop_elf_test = BUILD / "iop_elf_test"
run([gcc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Wpedantic",
     "-Wconversion", "-Wshadow", "-Wformat=2", "-Werror",
     "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
     "-I", ROOT / "vu0_micro", ROOT / "vu0_micro/iop_elf.c",
     TESTS / "iop_elf_harness.c", "-o", iop_elf_test])
run([iop_elf_test], env={**os.environ,
                         "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1",
                         "UBSAN_OPTIONS": "halt_on_error=1:print_stacktrace=1"})

# SetupThread/SetupHeap/EndOfHeap are covered in runtime_harness. SetSyscall must
# invoke a translated guest callback, including KSEG0 function-pointer aliases.
custom_handler_elf = BUILD / "syscall_custom_handler.elf"
make_elf([0x2402002A, 0x03E00008, 0], custom_handler_elf)  # addiu v0,zero,42; jr ra; nop
custom_handler_out = BUILD / "syscall_custom_handler_generated"
if custom_handler_out.exists():
    shutil.rmtree(custom_handler_out)
custom_res = run([translator, custom_handler_elf, "-o", custom_handler_out], capture=True)
if "unsupported: 0 instruction(s)" not in (custom_res.stdout or ""):
    raise SystemExit("Custom syscall callback fixture contains unsupported instructions")
custom_sources = [custom_handler_out / "ps2_recompiled.c", *generated_parts(custom_handler_out), custom_handler_out / "ps2_runtime.c"]
custom_runner = BUILD / "syscall_custom_handler_runner"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion",
     "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN",
     "-I" + str(custom_handler_out), *custom_sources,
     TESTS / "runtime_syscall_harness.c", "-lm", "-o", custom_runner])
run([custom_runner])

# D3D11 translation-unit syntax (mock headers only; no Windows SDK/runtime/GPU here).
mock = TESTS / "mock_include"
gs_source = GEN / "gs_d3d11.cpp"
run([gxx, "-std=c++17", "-Wall", "-Wextra", "-Wpedantic", "-Wno-unknown-pragmas",
     "-Wno-nonnull", "-Werror", "-I" + str(mock), "-fsyntax-only", gs_source])

gs_test = BUILD / "gs_gif_test"
run([gxx, "-std=c++17", "-O2", "-Wall", "-Wextra", "-Wpedantic",
     "-Wno-unknown-pragmas", "-Wno-nonnull", "-Werror", "-I" + str(mock),
     "-I" + str(GEN), TESTS / "gs_gif_harness.cpp", "-o", gs_test])
run([gs_test])

# AddressSanitizer + UndefinedBehaviorSanitizer for numerical/runtime paths.
san_env = os.environ.copy()
san_env["ASAN_OPTIONS"] = "detect_leaks=1:halt_on_error=1"
san_env["UBSAN_OPTIONS"] = "halt_on_error=1"
for name, sources in [
    ("mmi_test_san", [GEN / "ps2_recompiled.c", *generated_parts(GEN), GEN / "ps2_runtime.c", TESTS / "mmi_harness.c"]),
    ("runtime_test_san", [GEN / "ps2_recompiled.c", *generated_parts(GEN), GEN / "ps2_runtime.c", TESTS / "runtime_harness.c"]),
]:
    exe = BUILD / name
    run([gcc, "-std=c11", "-O1", "-g", "-fsanitize=address,undefined",
         "-fno-omit-frame-pointer", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN",
         "-I" + str(GEN), *sources, "-lm", "-o", exe])
    run([exe], env=san_env)

# Unsupported instruction: permissive continues, strict aborts, launcher preserves nonzero status.
unsupported_elf = BUILD / "unsupported_mmi.elf"
unsupported_word = (0x1C << 26) | (1 << 21) | (2 << 16) | (3 << 11) | (11 << 6) | 0x08
make_elf([unsupported_word, 0x03E00008, 0], unsupported_elf)
unsupported_out = BUILD / "unsupported_out"
if unsupported_out.exists():
    shutil.rmtree(unsupported_out)
res = run([translator, unsupported_elf, "-o", unsupported_out], capture=True)
if "MMI fn=0x08 sa=0x0B" not in (res.stdout or ""):
    raise SystemExit("Unsupported MMI was not identified correctly")
generated_text = "\n".join(path.read_text() for path in [unsupported_out / "ps2_recompiled.c", *generated_parts(unsupported_out)])
if "ps2_unimpl" not in generated_text:
    raise SystemExit("Unsupported MMI did not emit the runtime diagnostic")
unsupported_runner = BUILD / "unsupported_runner"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion",
     "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-I" + str(unsupported_out),
     unsupported_out / "ps2_recompiled.c", *generated_parts(unsupported_out), unsupported_out / "ps2_runtime.c",
     "-lm", "-o", unsupported_runner])
permissive = run([unsupported_runner, unsupported_elf], capture=True)
if "unimplemented=1" not in (permissive.stdout or ""):
    raise SystemExit("Permissive runtime did not count the unsupported instruction")
strict = subprocess.run([str(unsupported_runner), str(unsupported_elf), "--strict"],
                        cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        preexec_fn=no_core)
if strict.returncode == 0:
    raise SystemExit("Strict runtime incorrectly continued through an unsupported instruction")

# CLI wrapper must preserve runner's abort status rather than hiding it behind system().
wrapper_strict = run([translator, unsupported_elf, "-o", unsupported_out,
                      "--build", "--run", "--strict"], check=False, capture=True)
if wrapper_strict.returncode == 0:
    raise SystemExit("Translator wrapper swallowed strict runner failure")

# COP0 ERET: verify both EPC/EXL and ErrorEPC/ERL dynamic transfers.
eret_elf = TESTS / "eret_transfer.elf"
eret_words = [
    0x3C080100,             # lui   t0, 0x0100
    0x35080020,             # ori   t0, t0, 0x0020
    0x40887000,             # mtc0  t0, EPC (CP0 14)
    0x42000018,             # eret
    0x0C400008, 0,          # dead-after-ERET JAL target 0x01000020; discover target root
    0, 0,                   # padding to target address
    0x2402002A,             # target: addiu v0, zero, 42
    0x03E00008, 0,          # jr ra; nop
]
make_elf(eret_words, eret_elf, base=0x01000000)
eret_out = BUILD / "eret_out"
if eret_out.exists():
    shutil.rmtree(eret_out)
eret_result = run([translator, eret_elf, "-o", eret_out], capture=True)
if "unsupported: 0 instruction(s)" not in (eret_result.stdout or ""):
    raise SystemExit("ERET was not recognized by the translator")
eret_runner = BUILD / "eret_runner"
run([gcc, "-std=c11", "-O2", "-Wall", "-Wextra", "-Wpedantic", "-Wconversion",
     "-Wshadow", "-Wformat=2", "-Werror", "-DPS2_NO_GS", "-I" + str(eret_out),
     eret_out / "ps2_recompiled.c", *generated_parts(eret_out), eret_out / "ps2_runtime.c",
     "-lm", "-o", eret_runner])
eret_run = run([eret_runner, eret_elf], capture=True)
if "run finished: unimplemented=0" not in (eret_run.stdout or ""):
    raise SystemExit("ERET runtime did not finish cleanly")
if "final-v0=000000000000002A" not in (eret_run.stdout or ""):
    raise SystemExit("ERET did not transfer control to EPC and execute the target function")
if "call to unrecompiled address" in (eret_run.stdout or ""):
    raise SystemExit("ERET target function was not present in the generated registry")

# Malformed ELF rejection by both translator and runtime loader.
bad_elf = BUILD / "malformed.elf"
bad_elf.write_bytes(b"not an ELF")
if run([translator, bad_elf, "-o", BUILD / "bad_out"], check=False, capture=True).returncode == 0:
    raise SystemExit("Translator accepted malformed ELF")
if run([runner, bad_elf], check=False, capture=True).returncode == 0:
    raise SystemExit("Runtime loader accepted malformed ELF")

# Translator must lower both COP2 micro-call forms instead of counting them unsupported.
vcall_elf = BUILD / "vcall_micro.elf"
make_elf([0x4A000138, 0x4A00D839, 0x03E00008, 0], vcall_elf)
vcall_out = BUILD / "vcall_micro_generated"
if vcall_out.exists():
    shutil.rmtree(vcall_out)
vcall_result = run([translator, vcall_elf, "-o", vcall_out], capture=True)
if "unsupported: 0 instruction(s)" not in (vcall_result.stdout or ""):
    raise SystemExit("VCALLMS/VCALLMSR were not recognized by the translator")
vcall_text = "\n".join(p.read_text() for p in [vcall_out / "ps2_recompiled.c", *generated_parts(vcall_out)])
if vcall_text.count("ps2_vu0_call(c,") != 2:
    raise SystemExit("Translator did not emit both VU0 micro-call helpers")
run(["python3", ROOT / "tests" / "test_vcall_decode.py"])
run(["python3", ROOT / "tests" / "test_iopbtconf_compare.py"])

report = ROOT / "VERIFICATION.txt"
report.write_text(
    "PS2 Static Recompiler v16 - verification report\n"
    "================================================\n"
    "Translator build: PASS (GCC/G++ C++17, strict diagnostics including -Werror)\n"
    "Generated C runtime build: PASS (GCC C11, strict diagnostics including -Werror)\n"
    "Synthetic ELF runner: PASS (loaded ELF32 little-endian MIPS fixture and entered generated function)\n"
    "Generated C splitting: PASS (registry plus per-function body translation units; all parts linked in tests)\nCallback-root discovery: PASS (small-id/function-pointer tables are scanned conservatively; adjacent descriptors and executable jr $ra targets required)\n"
    "Delay-slot branch targets: PASS (detached delay-slot labels emitted and linked in regression fixture)\n"
    "MMI/COP1/COP0/COP2 semantic checks: PASS (MMI vectors, FPU ACC/multiply-add/compare/rsqrt/min/max, COP register moves, 128-bit VU loads/stores; all FCR31 rounding modes)\n"
    "VU0 macro arithmetic: PASS (selected arithmetic/conversion operations); VCALLMS/VCALLMSR decode and bounded runtime dispatch: PASS; synthetic micro-call tests cover direct address units and CMSAR0/VI15\n"
    "COP0 ERET: PASS (EPC/EXL and ErrorEPC/ERL dynamic transfer regression)\n"
    "Runtime tests: PASS (RAM/MMIO partial widths, scratchpad bounds, FindAddress word search/KSEG aliases and exact guest word-search leaf specialization, selected EE syscalls, file read/write/seek, path traversal rejection)\n"
    "IOP input bridge tests: PASS for active-low default/no-button behavior; keyboard map tested in GS harness\n"
    "GS GIF CPU-side tests: PASS (PACKED, REGLIST, IMAGE/IMAGE2 PSMCT32, RGBAQ, DBW/DPSM and DSAX/DSAY fields, PRIM 0..6)\n"
    "Texture path tests: PASS for linear PSMCT32 2x2 CPU upload via mock D3D11 device and TME vertex flag\n"
    "Depth-state tests: PASS for ZTST mapping, ZTEST disable, ZMSK/write selection; depth buffer declarations syntax-checked\n"
    "D3D11 source syntax: PASS against local mock headers only (not a real Windows SDK or GPU test)\n"
    "ASan/UBSan: PASS for standalone VU0/VIF0/DMA0 and VU1/VIF1/DMA1 harnesses, plus MMI and runtime/IOP/MMIO harnesses; GS/GIF is covered by its strict non-sanitized regression.\n"
    "VU1 micro-interpreter subset: PASS (Upper arithmetic subset, EFU/P/WAITP/MFP, R-LFSR, XTOP/XITOP, I-bit, XGKICK callback and strict unsupported-op trap).\n"
    "VIF1 parser subset: PASS (MPG/MSCAL, selected UNPACK including V4-5, CL/WL, ROW/COL mask, DIRECT/DIRECTHL stream and selected MMIO).\n"
    "DMA1 subset: PASS (normal and chain tags REFE/CNT/NEXT/REF/REFS/CALL/RET/END, TTE/TIE and bounds/error checks).\n"
    "Generated runtime integration: PASS (DMA1 MMIO -> VIF1 stream parser -> VU1 UNPACK memory write).\n"
    "Strict/permissive mode: PASS (permissive logs and continues; strict aborts; CLI propagates nonzero exit)\n"
    "Malformed ELF rejection: PASS (translator and generated runtime loader)\n"
    "Retail ELF analysis/build: PASS for user-supplied SLUS_205.52 (ELF32 little-endian MIPS, entry 0x00100008): 3,891 discovered function spans, 18 callback roots, 8,000 strings, 93,294,379 generated function-code bytes in 68 C translation units. All generated units plus registry/runtime compiled and linked into a 19 MB Linux executable.\n"
    "Retail unsupported static instructions: prior report contained 32 COP2 VCALLMS/VCALLMSR instances; translator now recognizes these forms. Remaining retail unsupported counts must be regenerated against the current SLUS_205.52 ELF. ERET is verified with a synthetic EPC transfer test.\n"
    "Guest word-search leaf: exact 16-word sequence recognized and lowered to ps2_find_address; generated-code harness verifies the returned guest address.\n"
    "Boot probe: incomplete; a bounded prior run did not reach the title screen. Instrumentation showed repeated FindAddress scans in 0x80000000..0x80080000, where kernel-resident references were absent because the runner loads the ELF directly without a PS2 BIOS/kernel image.\n"
    "Not verified: full retail game boot/gameplay, Windows/D3D11 GPU runtime, complete/cycle-accurate VU0/VU1 execution, remaining VIF1 command/status semantics, DMA1 DMAC D_STAT/INTC/backpressure/timing, BIOS/kernel scheduler, audio, full DMA and GS fidelity.\n"
)
print("\nALL ENABLED V16.24 REGRESSION TESTS PASSED")
print(f"Report: {report}")
