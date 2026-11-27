  Repeated (PC, address, direction, width) combinations are summarized as
  `[trace:mmio-hot]` at exit, which helps identify polling loops without flooding
  the log. This only identifies repeated unmapped accesses, not their hardware meaning.
# PS2 Static Recompiler v16.24-dev — VU1 execution subset + VIF1/DMA1 bridge

This development build extends the partial VU0 micro-interpreter with DIV/SQRT/RSQRT Q operations, WAITQ latency waiting, a first set of clip/status/MAC flag instructions, VCLIP clip-history updates, Lower MOVE/MR32/MFIR/MTIR transfers, OPMSUB, OPMULA, fixed-point conversions, ACC-destination operations, and additional Upper-pipeline coverage. It continues the v16 translator/runtime line with DMA0/VIF0 integration and bounded VU0 micro-calls. It is not a complete PS2 emulator or a claim of full Vice City compatibility.

## v16.23-dev changes
- Added a separate VU1 architectural-state/memory module (16 KiB micro/data memory) and MPG loader.
- Added VU1 bounds/truncation regression tests.

## v16.23-dev changes

- Replaced immediate VU0 vector/integer register updates with a deferred write queue (128 entries). VF lane writes retire at the FMAC-visible +4-cycle boundary; VI writes use the one-cycle integer bypass boundary.
- Added per-component VF RAW dependency detection. A consumer stalls only on the source lane that overlaps an in-flight write; unrelated lanes in the same VF register do not stall.
- Added ordered WAW retirement. Writes to the same architectural destination/lane retain issue order, so a younger write cannot be overwritten by an older delayed write.
- Added M/T/X/Y/Z/S stage bookkeeping for issued FMAC pairs, while keeping the writeback point aligned with the +4-cycle interpreter timing used by PCSX2.
- Added FDIV Q pending state: DIV/SQRT are visible after 7 cycles, RSQRT after 13; WAITQ waits for the pending result, and a subsequent Q producer serializes behind the outstanding producer.
- Added delayed MAC/STATUS writeback for the implemented arithmetic Upper subset. MAC flags are generated per active destination lane (Z/S/U/O), STATUS reduction and sticky bits are updated at retirement, and the result path flushes denormals/clamps exponent-255 values.
- CLIPw flag writes use the delayed flag queue. FCSET and FSSET remain direct control-register writes.
- Added sanitizer-backed tests for dependent RAW stalls, independent-lane non-stalls, same-lane WAW ordering, old-Q visibility before WAITQ, WAITQ publication, and per-lane MAC/STATUS flags.
- This is a substantially more realistic interpreter scheduler, but not yet a complete cycle-accurate VU0: dual-pipe same-destination conflict rules, every Lower/Upper opcode's read/write masks, full IALU/FDIV structural interactions, and all FP corner cases still need cross-validation.

## v16.21-dev changes

- Added Lower ILWR/ISWR SPECIAL-format handlers for selected VF lanes at the base-VI quadword address.
- Added bounds checking and VF0 load protection, with a dedicated encoding/lane/store regression.

## v16.20-dev changes

- Added Lower ILW/ISW handlers with 11-bit doubleword offsets, four-lane word transfers, destination masks, VF0 load protection, and checked data-memory bounds.
- Corrected the LQI/SQI/LQD/SQD pointer update amount from 16 bytes to the documented 8 bytes; added a regression that checks the net pointer after increment/decrement pairs.
- Added ASan/UBSan synthetic coverage for ILW/ISW lane selection, memory contents, and pointer update behavior.

## v16.19-dev changes

- Added Lower DIV, SQRT and RSQRT special-format decoding and Q result handling, including divide-by-zero / invalid status cases and signed saturation for zero divisors.
- Added WAITQ stalling against the modeled Q-ready cycle. DIV/SQRT use a 7-cycle ready point and RSQRT uses 13 cycles.
- Added FCSET, FCAND, FCOR, FCEQ, FCGET, FSSET, FSAND, FSOR, FSEQ, FMAND, FMOR and FMEQ Lower opcode handlers.
- Added cycle counters and Q-ready bookkeeping to the VU0 state; these are an initial timing model, not a full FMAC/IALU/FDIV hazard pipeline.
- Added regression coverage for Q operations, WAITQ, and the flag/control opcode subset; test harness links libm explicitly.

## v16.17-dev changes

- Added special-format OPMULA, accumulating the partial outer product into ACC.xyz while preserving ACC.w.
- Added ASan/UBSan regression coverage for OPMULA component mapping and W preservation.

## v16.16-dev changes

- Added OPMSUB.xyz using ACC minus the rotated outer-product terms, writing XYZ only.
- Added ITOF0/4/12/15 and FTOI0/4/12/15 special-format conversions with signed integer interpretation, scaling, truncation and saturation.
- Added ACC-destination ADD.A, SUB.A, MUL.A, MADD.A and MSUB.A forms, including supported broadcast and Q/I scalar variants.
- Retained ABS, regular arithmetic, MADD/MSUB, MAX/MINI and the earlier broadcast subset.
- Added ASan/UBSan coverage for OPMSUB, conversion encodings, lane masks, and ACC destination results.

## Existing VU0 Upper subset

- ADD, MUL, SUB
- MADD, MSUB (ACC is read as an input; selected VF is written)
- Broadcast MADDx/y/z/w and MSUBx/y/z/w
- MAX, MINI and broadcast MAXx/y/z/w, MINIx/y/z/w
- ABS, OPMULA and OPMSUB
- ITOF0/4/12/15 and FTOI0/4/12/15
- ACC destination: ADD.A, SUB.A, MUL.A, MADD.A, MSUB.A and selected Q/I/broadcast variants

This remains a partial interpreter, not a complete or hardware-certified VU0 implementation. The scheduler covers lane-granular VF RAW stalls, ordered WAW retirement, +4 FMAC result visibility, one-cycle VI visibility, queued MAC/STATUS/CLIP results for the covered paths, and serialized Q/WAITQ timing. It does not yet model every dual-issue upper/lower conflict, all source/destination masks for unimplemented instructions, every IALU/FDIV structural interaction, full MAC behavior for every opcode (notably all ACC/scalar forms), or exact PS2 floating-point rounding/denormal/overflow behavior. The six FMAC stage tags describe the in-flight issue stream; they are not a complete transistor-level pipeline simulation. Synthetic tests validate only the instruction and hazard cases listed above, not every retail microprogram.

## Run tests

```sh
python3 tests/run_tests.py
```

The suite builds VU0/VU1/VIF0/VIF1/DMA0/DMA1 harnesses with AddressSanitizer and UndefinedBehaviorSanitizer, along with generated-runtime integration and translator/GS regression fixtures.

## VU1 / VIF1 / DMA1 progress (v16.24-dev)

- Added an independent VU1 runtime with 16 KiB micro/data memories, bounded MPG loading, Upper arithmetic subset, selected Lower operations, I/E bits, R-LFSR instructions, XTOP/XITOP, EFU/P operations (including WAITP/MFP), and strict traps for unsupported encodings.
- Added an XGKICK callback that converts the VU1 data-memory GIF packet into a checked qword transfer to the runtime GIF/GS entry point.
- Added an independent VIF1 stream parser with MPG/MSCAL-family commands, selected UNPACK formats (including V4-5), CL/WL cycle fill, ROW/COL masking, DIRECT/DIRECTHL streaming, selected MMIO registers, and explicit truncation handling.
- Added DMA1 normal and chain transfer modes for REFE/CNT/NEXT/REF/REFS/CALL/RET/END, with TTE/TIE handling, bounds checks, and VIF1 stream delivery.
- Wired generated runtime MMIO for VIF1 at `0x10003C00` and DMA1 at `0x10009000`; the end-to-end harness verifies EE RAM -> DMA1 -> VIF1 UNPACK -> VU1 data memory.
- Added ASan/UBSan harnesses for VU1 core/interpreter, VIF1 and DMA1, plus the generated-runtime DMA1/VIF1/VU1 integration.

This is a **real, tested execution subset**, not complete hardware emulation. VU1 does not yet implement every Upper/Lower opcode or cycle-exact dual-pipeline hazards, exact EFU rounding/exception behavior, or the full set of flags and branch edge cases. VIF1 stop/stall/interrupt and path arbitration behavior are incomplete. DMA1 is missing complete DMAC D_STAT/INTC integration, backpressure/arbitration and exact timing. The runtime integration test uses the `PS2_NO_GS` stub for the transfer harness; actual rendered XGKICK output on a real D3D11 device is not verified.

## SIF / IOP HLE groundwork

- Added a 2 MiB IOP RAM backing store with the EE-visible IOP RAM alias at
  `0x1C000000`.
- Added the EE/IOP SIF mailbox register model for MSCOM, SMCOM, MSFLAG,
  SMFLAG, CTRL and BD6, including the directional flag set/acknowledge behavior.
- Added a bounded synchronous SIF DMA descriptor-copy API. It validates every
  descriptor before mutating IOP RAM, supports EE cached/uncached RAM aliases,
  tracks completion IDs, and rejects out-of-range transfers.
- The SIF unit harness covers mailbox flag handshakes, IOP RAM aliases,
  successful DMA copies, transfer completion, and atomic rejection of malformed
  descriptor lists. Both the standalone SIF harness and generated-runtime
  compile/trace CI pass.

This is only the SIF memory/register and synchronous transfer foundation.
It does not yet emulate the EE/IOP DMA FIFOs, channel 5/6/7 tag scheduling,
DICR/DICR2 interrupt delivery, IOP CPU execution, SIFCMD/SIFRPC servers,
CDVD/DEV9/SIO2/SPU2 devices, or BIOS IRX module loading.

## Important limitations

- BIOS/kernel execution and a full PS2 boot path are not implemented.
- The Vice City title screen has not been reached in a verified run; no actual game boot or gameplay is claimed.
- Passing synthetic tests validates only the tested instruction/device subsets, not all retail microprograms or hardware behavior.
- The BIOS is not bundled. The game split archive has not been downloaded and extracted in this workspace.

## Local retail input validation

Keep console firmware and retail game files outside Git. Do not commit BIOS dumps,
ELF executables, disc images, or split archive parts to this repository.

Before attempting a retail boot, validate locally supplied inputs:

```bash
python3 tools/validate_ps2_inputs.py \
  --elf /path/to/SLUS_205.52 \
  --bios /path/to/scph77001-us.bin \
  --parts /path/to/game.7z.001 /path/to/game.7z.002 \
          /path/to/game.7z.003 /path/to/game.7z.004 /path/to/game.7z.005 \
  --test-archive \
  --json ps2-input-report.json

python3 tests/test_validate_ps2_inputs.py
```

The validator checks ELF32 little-endian MIPS headers, executable entry-point
coverage, PT_LOAD bounds, BIOS file size and SHA-256, split-part numbering and
missing parts. If 7-Zip is installed, `--test-archive` also checks archive
integrity. A structurally valid BIOS/ELF does not establish that the emulator
can boot the game; BIOS/kernel, IOP, CDVD, SIF, interrupts, VU, DMA, VIF, GS,
and audio integration still need end-to-end verification.

## Runtime syscall / exception / MMIO tracing

The generated runtime now records the guest instruction PC before each translated
instruction (including ordinary and detached delay-slot entries). Enable targeted
logs when investigating the retail boot path:

```sh
./ps2_recomp_v16 SLUS_205.52 -o vice_city_out --build --run \
  --trace-syscalls --trace-exceptions --trace-mmio \
  --iop-root /path/to/extracted-disc
```

- `--trace-syscalls` logs syscall entry/return, signed syscall number, guest PC,
  argument registers, return value, and current HLE thread ID.
- `--trace-exceptions` logs ERET, BREAK, and unsupported-instruction traps,
  including guest PC, instruction word, CP0 Status/EPC and selected ERET target.
- `--trace-mmio` logs unmapped MMIO reads/writes with guest PC, physical address,
  access width, and observed/shadowed value. Known mapped device registers are
  intentionally not reported as unmapped.
- Each log stream is capped at 512 printed events; total counters continue and
  appear in the final runtime summary. The same switches can be enabled with
  `PS2_TRACE_SYSCALLS=1`, `PS2_TRACE_EXCEPTIONS=1`, and `PS2_TRACE_MMIO=1`.

This is diagnostic instrumentation, not a claim that every MIPS exception vector
or hardware interrupt is emulated. The current HLE already includes selected
startup syscalls (`SetupThread`, `SetupHeap`, `EndOfHeap`), custom `SetSyscall`
callbacks, selected interrupt mask calls, a limited thread/semaphore table,
`FindAddress`, and a sandboxed host-file bridge for IOP-style paths. Thread
context switching and blocking `StartThread`/`WaitSema`/sleep/wakeup semantics
are not implemented; unsupported requests return `-ENOSYS` rather than
pretending a thread was scheduled. SIF/IOP boot readiness, IOP CPU execution, SIF DMA FIFO/interrupt semantics,
SIFCMD/SIFRPC, and CDVD module loading still need to be implemented from
observed retail traces.

A focused end-to-end CI test builds synthetic ELF fixtures and verifies syscall
PC/number logging, dynamic ERET target logging, and an unmapped MMIO load's
address/width/guest PC. It does not execute the retail game.

