#!/usr/bin/env python3
"""Focused end-to-end tests for runtime syscall, exception and MMIO tracing."""
from __future__ import annotations

import os
import pathlib
import shutil
import struct
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]


def run(args: list[str], *, cwd: pathlib.Path, capture: bool = False,
        env: dict[str, str] | None = None) -> subprocess.CompletedProcess[str]:
    try:
        return subprocess.run(
            [str(x) for x in args], cwd=cwd, env=env, text=True,
            stdout=subprocess.PIPE if capture else None,
            stderr=subprocess.STDOUT if capture else None,
            check=True,
        )
    except subprocess.CalledProcessError as error:
        if capture and error.stdout:
            print(error.stdout, end="")
        raise


def make_elf(words: list[int], path: pathlib.Path, base: int = 0x00100000) -> None:
    code = b"".join(struct.pack("<I", word) for word in words)
    ident = b"\x7fELF" + bytes([1, 1, 1]) + bytes(9)
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH", ident, 2, 8, 1, base, 52, 0, 0,
        52, 32, 1, 0, 0, 0,
    )
    phdr = struct.pack(
        "<IIIIIIII", 1, 84, base, base, len(code), len(code), 5, 0x1000
    )
    path.write_bytes(ehdr + phdr + code)


def generated_sources(out: pathlib.Path) -> list[pathlib.Path]:
    return [out / "ps2_recompiled.c", *sorted(out.glob("ps2_recompiled_part_*.c")),
            out / "ps2_runtime.c"]


def main() -> int:
    gxx, gcc = shutil.which("g++"), shutil.which("gcc")
    if not gxx or not gcc:
        raise SystemExit("g++ and gcc are required")
    with tempfile.TemporaryDirectory(prefix="ps2-trace-") as tmp:
        work = pathlib.Path(tmp)
        translator = work / "ps2_recomp"
        run([gxx, "-O0", "-std=c++17", ROOT / "projectv16.cpp", "-o", translator], cwd=ROOT)

        # A raw EE syscall at 0x00100000 should retain the guest PC and syscall ID.
        syscall_elf = work / "syscall.elf"
        make_elf([0x0000000C, 0x03E00008, 0], syscall_elf)
        syscall_out = work / "syscall_out"
        run([translator, syscall_elf, "-o", syscall_out], cwd=ROOT)
        syscall_runner = work / "syscall_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", syscall_out,
             *generated_sources(syscall_out), "-lm", "-o", syscall_runner], cwd=ROOT)
        syscall_run = run([syscall_runner, syscall_elf, "--trace-syscalls"],
                          cwd=ROOT, capture=True)
        if "[trace:syscall] #1 enter pc=00100000 nr=0 id=0" not in syscall_run.stdout:
            raise SystemExit("syscall trace omitted the correct guest PC or syscall number")
        if "syscalls=1" not in syscall_run.stdout:
            raise SystemExit("runtime summary did not count the syscall")
        if "ra=00000000" not in syscall_run.stdout:
            raise SystemExit("syscall trace omitted the guest return address")

        # FindAddress scans through virtual memory aliases but compares the stored
        # 32-bit word exactly. The table at 0x00100040 contains 0x0011BC90;
        # scanning the 0x20100040 alias must return that virtual alias address.
        alias_elf = work / "find_address_alias.elf"
        alias_words = [
            0x3C042010,  # lui a0,0x2010: KSEG mirror of table start
            0x34840040,  # ori a0,a0,0x0040: table start
            0x3C052010,  # lui a1,0x2010: KSEG mirror of table end
            0x34A50044,  # ori a1,a1,0x0044: table end
            0x3C060011,  # lui a2,0x0011
            0x34C6BC90,  # ori a2,a2,0xBC90: target
            0x24030083,  # addiu v1,zero,131: FindAddress
            0x0000000C,  # syscall
            0x03E00008,  # jr ra
            0x00000000,
        ] + [0] * 6 + [0x0011BC90]
        make_elf(alias_words, alias_elf)
        alias_out = work / "find_address_alias_out"
        run([translator, alias_elf, "-o", alias_out], cwd=ROOT)
        alias_runner = work / "find_address_alias_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", alias_out,
             *generated_sources(alias_out), "-lm", "-o", alias_runner], cwd=ROOT)
        alias_run = run([alias_runner, alias_elf, "--trace-syscalls"],
                        cwd=ROOT, capture=True)
        if "[trace:syscall] #1 exit pc=0010001C nr=131 id=131" not in alias_run.stdout or "v0=20100040" not in alias_run.stdout:
            print("FindAddress alias trace output:\\n" + alias_run.stdout)
            raise SystemExit("FindAddress did not scan the aliased virtual range with exact word matching")
        find_trace = "[trace:findaddress] #1 pc=0010001C caller=00000000 ra=00000000 start=20100040 end=20100044 target=0011BC90"
        if find_trace not in alias_run.stdout or "result=20100040" not in alias_run.stdout:
            print("FindAddress focused trace output:\\n" + alias_run.stdout)
            raise SystemExit("FindAddress focused trace omitted its input arguments or result")

        # SifSetDma writes into IOP RAM, so its cache-generation update must
        # target the IOP destination (not the numerically overlapping EE RAM).
        # Prime FindAddress with a miss, copy a word into the watched LOADCORE
        # range via syscall 119, then require the rebuilt index to find it.
        sif_dma_elf = work / "sifsetdma_iop_invalidation.elf"
        sif_dma_words = [
            0x3C041C00,  # FindAddress start: IOP RAM window
            0x3C051C20,  # FindAddress end: 2 MiB later
            0x3C06DEAD,
            0x34C6BEEF,  # target word DEADBEEF
            0x24030083, 0x0000000C,  # FindAddress miss; prime empty index
            0x3C040010,  # a0 = descriptor at 0x00100080
            0x34840080,
            0x24050001,  # a1 = one transfer
            0x24030077, 0x0000000C,  # SifSetDma syscall 119
            0x3C041C00, 0x3C051C20,
            0x3C06DEAD, 0x34C6BEEF,
            0x24030083, 0x0000000C,  # FindAddress must now find the copied word
            0x03E00008, 0,
        ]
        sif_dma_words += [0] * ((0x80 - len(sif_dma_words) * 4) // 4)
        sif_dma_words += [0x00100090, 0x00000550, 4, 0]  # EE src, IOP dst, size, attr
        sif_dma_words += [0xDEADBEEF]
        make_elf(sif_dma_words, sif_dma_elf)
        sif_dma_out = work / "sifsetdma_iop_invalidation_out"
        run([translator, sif_dma_elf, "-o", sif_dma_out], cwd=ROOT)
        sif_dma_runner = work / "sifsetdma_iop_invalidation_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", sif_dma_out,
             *generated_sources(sif_dma_out), "-lm", "-o", sif_dma_runner], cwd=ROOT)
        sif_dma_run = run([sif_dma_runner, sif_dma_elf, "--trace-syscalls", "--iop-trace"],
                          cwd=ROOT, capture=True)
        for expected in ("result=1C000550", "[iop:sifsetdma-memory-write]",
                         "[iop:sifsetdma-loadcore-word] 00000550: DEADBEEF",
                         "EE writes into IOP RAM=1"):
            if expected not in sif_dma_run.stdout:
                print("SifSetDma IOP invalidation output:\\n" + sif_dma_run.stdout)
                raise SystemExit(f"SifSetDma IOP destination/cache-generation check missed {expected}")

        # SifSetDChain (syscall 120) must arm the real EE SIF0 CHCR,
        # and SifStopDma (107) must clear STR rather than only toggling an
        # unused SIFState flag.
        dchain_elf = work / "sif_dchain_syscalls.elf"
        dchain_words = [
            0x24030078, 0x0000000C,  # SifSetDChain: syscall 120
            0x2403006B, 0x0000000C,  # SifStopDma: syscall 107
            0x03E00008, 0,
        ]
        make_elf(dchain_words, dchain_elf)
        dchain_out = work / "sif_dchain_syscalls_out"
        run([translator, dchain_elf, "-o", dchain_out], cwd=ROOT)
        dchain_runner = work / "sif_dchain_syscalls_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", dchain_out,
             *generated_sources(dchain_out), "-lm", "-o", dchain_runner], cwd=ROOT)
        dchain_run = run([dchain_runner, dchain_elf, "--trace-syscalls", "--iop-trace"],
                         cwd=ROOT, capture=True)
        for expected in ("[ee:sif-dma-start] channel=SIF0 chcr=00000184",
                         "[ee:sif-dma-stop] channel=SIF0 chcr=00000000",
                         "nr=120", "nr=107"):
            if expected not in dchain_run.stdout:
                print("SifSetDChain/SifStopDma syscall output:\\n" + dchain_run.stdout)
                raise SystemExit(f"SIF0 chain syscall dispatch missed {expected}")

        # SifSetDma must serialize EE->IOP descriptors onto the SIF1 FIFO
        # and leave SifDmaStat pending until IOP DMA10 consumes the END tag.
        sifsetdma_elf = work / "sifsetdma_sif1_chain.elf"
        sifsetdma_words = [
            0x3C040010, 0x34840040,  # a0 = descriptor at 0x00100040
            0x24050001,              # a1 = one transfer
            0x24030077, 0x0000000C,  # SifSetDma syscall 119
            0x03E00008, 0,
        ]
        sifsetdma_words += [0] * (16 - len(sifsetdma_words))
        sifsetdma_words += [
            0x00100060, 0x00003000, 16, 0,  # src, IOP dest, byte size, attr
            0x44332211, 0x88776655, 0xCCBBAA99, 0x00FFEEDD,
        ]
        make_elf(sifsetdma_words, sifsetdma_elf)
        sifsetdma_out = work / "sifsetdma_sif1_chain_out"
        run([translator, sifsetdma_elf, "-o", sifsetdma_out], cwd=ROOT)
        sifsetdma_runner = work / "sifsetdma_sif1_chain_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", sifsetdma_out,
             *generated_sources(sifsetdma_out), "-lm", "-o", sifsetdma_runner], cwd=ROOT)
        sifsetdma_run = run([sifsetdma_runner, sifsetdma_elf, "--trace-syscalls", "--iop-trace"],
                            cwd=ROOT, capture=True)
        for expected in ("nr=119", "[ee:sifsetdma-chain] id=1 descriptors=1 bytes=16",
                         "fifo=24 status=0"):
            if expected not in sifsetdma_run.stdout:
                print("SifSetDma SIF1 chain output:\\n" + sifsetdma_run.stdout)
                raise SystemExit(f"SifSetDma did not queue the expected SIF1 chain: {expected}")

        # FindAddress is an enumerator: repeated calls advance through virtual aliases.
        # Its target index must be reused until an EE RAM write changes the contents.
        indexed_elf = work / "find_address_index.elf"
        indexed_words = [
            0x24040004,       # addiu a0,zero,4
            0x3C058008,       # lui a1,0x8008
            0x3C060010,       # lui a2,0x0010
            0x34C60100,       # ori a2,a2,0x0100
            0x24030083, 0x0000000C,
            0x3C080010,       # unrelated RAM write must not flush the pointer index
            0x35080180,
            0x24090007,
            0xAD090000,
            0x24440004,       # addiu a0,v0,4 -> next virtual occurrence
            0x3C058008, 0x3C060010, 0x34C60100,
            0x24030083, 0x0000000C,
            0x24440004,
            0x3C058008, 0x3C060010, 0x34C60100,
            0x24030083, 0x0000000C,
            0x3C080010,       # mutate first physical occurrence at 0x00100100
            0x35080100,
            0x3C09DEAD,
            0x3529BEEF,
            0xAD090000,       # sw t1,0(t0) -> invalidates cached target index
            0x24440004,       # continue after 0x30100100
            0x3C058008, 0x3C060010, 0x34C60100,
            0x24030083, 0x0000000C,
            0x24440004,
            0x3C058008, 0x3C060010, 0x34C60100,
            0x24030083, 0x0000000C,
            # FindAddress must also see words stored in IOP RAM.
            0x3C081C00, 0x35080100, 0x3C090010, 0x35290100, 0xAD090000,
            0x3C041C00, 0x3C051C20, 0x24030083, 0x0000000C,
            # The same 2 MiB IOP RAM is mirrored through the 8 MiB EE window.
            0x3C041C20, 0x3C051C40, 0x24030083, 0x0000000C,
            0x3C041C40, 0x3C051C60, 0x24030083, 0x0000000C,
            0x3C041C60, 0x3C051C80, 0x24030083, 0x0000000C,
            # And in the EE scratchpad window.
            0x3C087000, 0x35080100, 0xAD090000,
            0x3C047000, 0x3C057000, 0x34A54000, 0x24030083, 0x0000000C,
            0x03E00008, 0,
        ]
        indexed_words += [0] * ((0x100 - len(indexed_words) * 4) // 4)
        indexed_words += [0x00100100]  # target occurrence 1
        indexed_words += [0] * ((0x140 - 0x104) // 4)
        indexed_words += [0x00100100]  # target occurrence 2
        make_elf(indexed_words, indexed_elf)
        indexed_out = work / "find_address_index_out"
        run([translator, indexed_elf, "-o", indexed_out], cwd=ROOT)
        indexed_runner = work / "find_address_index_runner"
        run([gcc, "-std=c11", "-O2", "-DPS2_NO_GS", "-I", indexed_out,
             *generated_sources(indexed_out), "-lm", "-o", indexed_runner], cwd=ROOT)
        indexed_run = run([indexed_runner, indexed_elf, "--trace-syscalls"],
                          cwd=ROOT, capture=True)
        for expected in ("result=00100118", "result=00100158",
                         "result=20100118", "result=20100158", "result=30100118",
                         "result=1C000100", "result=1C200100",
                         "result=1C400100", "result=1C600100",
                         "result=70000100"):
            if expected not in indexed_run.stdout:
                print("FindAddress index trace output:\\n" + indexed_run.stdout)
                raise SystemExit(f"FindAddress alias enumeration/cache invalidation missed {expected}")
        if "findaddress-index builds=3 hits=7" not in indexed_run.stdout:
            print("FindAddress index metrics:\\n" + indexed_run.stdout)
            raise SystemExit("FindAddress cache did not reuse its index or invalidate after an EE RAM write")

        # MTC0 EPC; ERET; the target returns. ERET must be traced with source and target PCs.
        eret_elf = work / "eret.elf"
        words = [
            0x3C080100,  # lui t0, 0x0100
            0x35080020,  # ori t0,t0,0x20
            0x40887000,  # mtc0 t0,EPC
            0x42000018,  # eret
            0x0C400008, 0,  # dead-after-ERET JAL roots target 0x01000020 for the recompiler
            0, 0,
            0x2402002A,  # target: v0=42
            0x03E00008, 0,
        ]
        make_elf(words, eret_elf, base=0x01000000)
        eret_out = work / "eret_out"
        run([translator, eret_elf, "-o", eret_out], cwd=ROOT)
        eret_runner = work / "eret_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", eret_out,
             *generated_sources(eret_out), "-lm", "-o", eret_runner], cwd=ROOT)
        eret_run = run([eret_runner, eret_elf, "--trace-exceptions"],
                       cwd=ROOT, capture=True)
        if "[trace:exception] #1 ERET pc=0100000C" not in eret_run.stdout:
            raise SystemExit("ERET trace omitted the correct source PC")
        if "target=01000020" not in eret_run.stdout or "final-v0=000000000000002A" not in eret_run.stdout:
            raise SystemExit("ERET trace or dynamic transfer target is incorrect")
        if "exceptions=1" not in eret_run.stdout:
            raise SystemExit("runtime summary did not count ERET")

        # An unmapped load must report the exact address and width, not just a count.
        mmio_elf = work / "mmio.elf"
        make_elf([
            0x3C081001,  # lui t0,0x1001
            0x2508B000,  # addiu t0,t0,-0x5000 => 0x1000B000
            0x240A0003,  # addiu t2,zero,3
            0x8D090000,  # polling read t1,0(t0)
            0x254AFFFF,  # addiu t2,t2,-1
            0x1540FFFD,  # bne t2,zero,-3 => repeat the MMIO read
            0,
            0x03E00008, 0,
        ], mmio_elf)
        mmio_out = work / "mmio_out"
        run([translator, mmio_elf, "-o", mmio_out], cwd=ROOT)
        mmio_runner = work / "mmio_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", mmio_out,
             *generated_sources(mmio_out), "-lm", "-o", mmio_runner], cwd=ROOT)
        mmio_run = run([mmio_runner, mmio_elf, "--trace-mmio"],
                       cwd=ROOT, capture=True)
        if "[trace:mmio] #1 read pc=0010000C addr=1000B000 width=32" not in mmio_run.stdout:
            print("MMIO TRACE TEST OUTPUT:\\n" + mmio_run.stdout)
            raise SystemExit("unmapped MMIO trace omitted the correct address or width")
        if "traced-mmio=3" not in mmio_run.stdout:
            raise SystemExit("runtime summary did not count all unmapped MMIO polls")
        if "[trace:mmio-hot] pc=0010000C addr=1000B000 op=read width=32 repeats=3" not in mmio_run.stdout:
            raise SystemExit("MMIO poll hotspot summary did not identify the repeated read")

        # Backward branches must consume the optional EE loop budget so a
        # guest busy-wait cannot pin the retail probe forever.
        loop_budget_run = run(
            [mmio_runner, mmio_elf, "--trace-mmio"], cwd=ROOT, capture=True,
            env={**os.environ, "PS2_EE_LOOP_BUDGET": "1"},
        )
        if "[ps2] EE loop budget exhausted at pc=0010000C loops=1" not in loop_budget_run.stdout:
            print("EE loop budget output:\\n" + loop_budget_run.stdout)
            raise SystemExit("EE backward-branch loop budget did not stop the guest loop")

        instruction_budget_run = run(
            [mmio_runner, mmio_elf, "--trace-mmio"], cwd=ROOT, capture=True,
            env={**os.environ, "PS2_EE_INSTRUCTION_BUDGET": "3"},
        )
        if "[ps2] EE instruction budget exhausted at pc=0010000C instructions=3" not in instruction_budget_run.stdout:
            print("EE instruction budget output:\\n" + instruction_budget_run.stdout)
            raise SystemExit("EE instruction budget did not stop straight-line guest execution")

        # Direct calls to known functions are emitted as C calls. They must
        # share the same depth guard as indirect ps2_call dispatches.
        recursive_elf = work / "recursive_call.elf"
        make_elf([0x0C040000, 0, 0x03E00008, 0], recursive_elf)
        recursive_out = work / "recursive_call_out"
        run([translator, recursive_elf, "-o", recursive_out], cwd=ROOT)
        recursive_runner = work / "recursive_call_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-I", recursive_out,
             *generated_sources(recursive_out), "-lm", "-o", recursive_runner], cwd=ROOT)
        recursive_run = run([recursive_runner, recursive_elf], cwd=ROOT, capture=True)
        if "[ps2] EE call-depth limit reached at pc=00100000 target=00100000" not in recursive_run.stdout:
            print("EE call-depth output:\\n" + recursive_run.stdout)
            raise SystemExit("direct recursive guest calls bypassed the EE call-depth guard")

        # End-to-end EE <-> IOP SIF DMA over the shared FIFO and runtime MMIO path.
        sif_dma_runner = work / "sif_dma_runtime_runner"
        run([gcc, "-std=c11", "-O0", "-DPS2_NO_GS", "-DPS2_RUNTIME_NO_MAIN",
             "-I", mmio_out, *generated_sources(mmio_out),
             ROOT / "tests/sif_dma_runtime_harness.c", "-lm", "-o", sif_dma_runner],
            cwd=ROOT)
        sif_dma_run = run([sif_dma_runner], cwd=ROOT, capture=True)
        if "Runtime EE<->IOP SIF0/SIF1 linear FIFO and bus-error harness: PASS" not in sif_dma_run.stdout:
            print("SIF DMA integration output:\\n" + sif_dma_run.stdout)
            raise SystemExit("EE/IOP SIF DMA integration did not transfer both payloads")

        # The translator CLI must pass a private BIOS path and bounded IOP
        # instruction budget through to the generated runtime executable.
        boot_elf = work / "iop_boot_ee.elf"
        make_elf([0x03E00008, 0], boot_elf)
        bios = work / "bios.bin"
        bios.write_bytes(struct.pack("<III",
            0x2408002A,  # addiu t0,zero,42 at BFC00000
            0x1000FFFF,  # beq zero,zero,-1: bounded loop at BFC00004
            0,           # branch delay-slot NOP
        ))
        boot_out = work / "iop_boot_out"
        boot_run = run([
            translator, boot_elf, "-o", boot_out, "--run",
            "--iop-bios", bios, "--iop-steps", "4", "--iop-trace",
        ], cwd=ROOT, capture=True)
        if "[iop] BIOS loaded: 12 bytes, reset PC=BFC00000" not in boot_run.stdout:
            print("IOP BIOS CLI test output:\\n" + boot_run.stdout)
            raise SystemExit("translator CLI did not pass BIOS path to generated runtime")
        if "[iop] phase=pre-ee executed=4" not in boot_run.stdout:
            raise SystemExit("IOP BIOS pre-EE bounded execution did not run")
        if "[iop] phase=post-ee executed=4" not in boot_run.stdout:
            raise SystemExit("IOP BIOS post-EE bounded execution did not run")

    print("Runtime syscall/ERET/MMIO trace tests: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
