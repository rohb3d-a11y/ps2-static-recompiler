# Retail Vice City IOPBOOT / IOPBTCONF scan investigation

**Date:** 2026-11-28  
**Target:** private retail ELF `SLUS_205.52` and the user's SCPH-77001 BIOS image  
**Branch:** `work/ps2-retail-input-validation`

> **Supersedes the earlier boot-handoff interpretation.** The IOP loop around runtime PC `0x00000568` is a scan of the `IOPBTCONF` text, not a wait for IOP RAM word `0x04` to be cleared. Do not use the earlier interpretation in this file's history as a basis for code changes.

## Verified progress retained

The SYSMEM staging path aligns the next BIOS module to a 256-byte boundary. For the captured SYSMEM image, the loaded range is `0x00000800..0x00001490`, so the next aligned address is `0x00001500`. The ELF/IRX harness covers aligned and unaligned addresses, null output and 32-bit overflow.

The branch's regression suite includes:

- IOP R3000A/SIF CPU harness and sanitizer checks.
- Raw BIOS ROMDIR/module disassembly tests.
- IOP ELF/IRX loader and relocation tests.
- Shared EE/IOP memory regression, including the EE-visible IOP RAM window.

## Corrected interpretation of the 0x568 loop

The raw `IOPBOOT` module has now been inspected directly from the BIOS. The instructions around `0x00000568` form a character-scanning loop over the boot-configuration text:

1. A current text/read pointer is compared against the end boundary for the text.
2. The loop reads the next character from the text.
3. The scan continues while the pointer has not reached the end boundary.

Therefore:

- `RAM[0x04]` must not be treated as a flag that the EE must clear to release this loop.
- The observed value `0x00001C60` is an address-like value associated with the configuration text; earlier inspection resolved it to the `Module_Manager` text, not a SIF/DMA status value.
- The old explanation that this loop was waiting on a SIF handoff flag was incorrect.
- The absence of SIF DMA activity in the earlier snapshot is an observation about that snapshot only. It does not establish that SIF is the cause of the current IOPBOOT scan state.

## BIOS payload facts established from the raw dump

The SCPH-77001 ROMDIR dump identifies `IOPBTCONF` at ROM offset `0x1EC90`, size `0xEA` (234 bytes), and `IOPBTCON2` at `0x1ED80`, size `0xC3` (195 bytes). The complete `IOPBTCONF` payload is a newline-delimited list beginning with `@800`, followed by 29 module names. It has 30 LF bytes, no CR bytes, and **no NUL terminator**; the final byte is LF. `IOPBTCON2` also has no NUL terminator.

This rules out a required final-NUL condition for this BIOS. The parser must stop at the actual end pointer/size, while preserving the final LF byte. The new synthetic fixture mirrors the exact 234-byte `IOPBTCONF` payload and verifies byte-exact ROM-to-RAM comparison without a NUL. Separate fixtures retain CR/LF, embedded-NUL, and final-NUL edge cases for robustness.

### Runtime PC-to-ROM mapping caveat

The saved `IOPBOOT` disassembly is currently rendered at its BIOS ROM mapping (`0xBFC4A000`). At module offset `0x568` (`0xBFC4A568`) it contains a short zero-return stub, not the scan loop described by the runtime trace. Therefore the runtime PC `0x00000568` must not be assumed to be the same file offset in the ROM-mapped `IOPBOOT` image. The BIOS `RESET` module is loaded at RAM base zero and is the other candidate mapping; the retail workflow now preserves its disassembly as `diagnostics/retail-reset-ram-disasm.txt`. The live PC/register/effective-address trace remains the authority for identifying the executed routine.

## What remains to be proven

The immediate question is whether the guest-visible text pointer, end boundary, and bytes in IOP RAM agree with the actual `IOPBTCONF` payload extracted from this BIOS.

Capture these values at the scan loop, using the actual register assignments from the raw disassembly (do not assume register names from the old RESET-module test):

- PC and instruction word for every instruction in the loop.
- Register holding the current character pointer before and after its increment.
- Register holding the exclusive end pointer (or the exact comparison limit used by the code).
- Effective address and access width for every character load.
- The loaded byte value, including whether it is NUL, CR, LF, or a printable character.
- The exact IOP RAM byte range covering the configuration text, with a hex dump and ASCII view.
- The BIOS ROMDIR entry offset/size for `IOPBTCONF`, and the exact destination address/size used when it is copied into IOP RAM.

Compare the runtime buffer byte-for-byte with the ROM payload. Check the following failure modes explicitly:

1. Wrong source ROMDIR offset or file size.
2. Wrong destination base or an off-by-one end pointer.
3. Missing or extra NUL terminator.
4. CR/LF handling or unexpected embedded NUL bytes.
5. A pointer increment that advances past the final byte before the end comparison.
6. A stale register value caused by load-delay or branch-delay handling.
7. Buffer overlap or a later module copy overwriting the configuration text.

## ROM-to-RAM comparison tool

`tools/dump_iop_boot_config.py` now preserves the raw `IOPBTCONF` payload and reports its exact ROMDIR offset, byte length, first NUL position, CR/LF counts, and leading/trailing bytes. It can compare the full ROM payload against a raw IOP RAM dump without stripping terminators or normalizing line endings:

```sh
python3 tools/dump_iop_boot_config.py scph77001-us.bin \
  --runtime-iop-ram iop-ram.bin \
  --config-address <captured-physical-iop-ram-offset>
```

The comparison reports an exact match or the first differing byte and its guest RAM address. The destination must be taken from the real runtime copy trace; do not assume an address from an earlier run.

Synthetic tests cover raw CR/LF/NUL preservation, exact-match comparison, first-mismatch reporting, and out-of-range RAM dump rejection. They are now part of `tests/run_tests.py`; execution on the current branch has not yet been confirmed.

## Bounded IOP data-read tracing now implemented

The IOP CPU exposes `iop_cpu_set_memory_read_trace()`. It filters successful guest data-loads by normalized physical IOP address, uses an exclusive end bound, and enforces a caller-supplied event cap. Each callback receives:

- guest PC and original virtual/effective address,
- normalized physical address,
- access width and raw bus value (before LB/LH sign extension),
- a pointer to the pre-retirement GPR snapshot.

The GPR snapshot is intentionally captured before the load destination retires, so it preserves the R3000A load-delay view. The caller can identify the current text pointer and end-boundary registers from the disassembly without hard-coding guessed register numbers into the CPU core. The trace count resets on CPU reset; tracing is disabled by default.

The IOP CPU harness now tests KSEG0 alias normalization, byte values, pointer/end GPR snapshots, the strict event cap, and trace-budget reset. This is a CPU-level instrumentation regression, not yet a captured retail BIOS trace. The retail runner has not yet been wired to configure this callback or emit a RAM dump.

## Runtime trace path wired into the retail probe

The repository's default-branch retail workflow now also runs on PR updates for this branch. It checks out the development branch, validates the real ELF/BIOS inputs, runs the full PS2 and runtime regression suites, saves RESET/IOPBOOT disassembly plus the raw BIOS config dump, and performs a bounded retail run with a 50-million EE instruction ceiling and 25-minute wall-clock timeout. Its diagnostics are uploaded as a workflow artifact; the workflow run is queried from the PR commit so the actual job outcome can be inspected rather than inferred from a local test.

The IOP CPU's bounded load callback is now armed only while the runtime PC is in `0x450..0x5A0`. It watches the physical IOP RAM range with a 256-event cap and records the guest PC, virtual/effective address, normalized physical address, access width, raw loaded value, all 32 GPRs, and nearby bytes/ASCII. This lets the pointer and end-boundary registers be identified from the actual executed instructions, without assuming their register numbers.

At the boot-config staging point, the runtime now verifies the copied `IOPBTCONF` bytes against the BIOS source with `memcmp` and reports source offset, size, destination, exclusive end, first NUL, CR/LF counts, and module count. The BIOS inspection tool accepts `--dump-raw` to emit the full payload as offset/hex/ASCII. The retail workflow now preserves the raw ROM payload, IOPBOOT disassembly, and a bounded filtered scan trace in `diagnostics/` after each run.

The synthetic Python comparison suite was executed in the assistant's isolated test environment: **8 tests passed**, including the exact 234-byte no-NUL SCPH-77001 fixture. This is not a result from the repository's GitHub Actions runner. The C/C++ build, sanitizer harness, and actual retail boot remain pending until the pushed workflow run produces its evidence.

## Required instrumentation and tests

Add a bounded IOP memory-read trace for the scan address range. It must report the guest PC, virtual/effective address, normalized physical address, width, returned byte and current pointer/end values. Keep it disabled by default and cap the number of emitted events.

Add a deterministic regression fixture containing a representative configuration string with:
- ordinary module-name characters,
- CR/LF line endings,
- a final NUL terminator,
- a final-byte boundary case,
- a deliberately truncated/no-NUL case.

The test must verify the pointer's exact termination condition and ensure no read occurs outside the declared buffer. Add separate tests for load-delay and branch-delay behavior if the trace shows either can affect the comparison.

## Do not apply these fake fixes

- Do not clear IOP RAM word `0x04` to escape the loop.
- Do not force `SMFLAG`, `MSFLAG`, `SIFINIT/CMDINIT/BOOTEND`, or DMA completion.
- Do not inject arbitrary bytes or jump directly to LOADCORE.
- Do not enlarge the buffer or change the end pointer until the ROM payload and runtime copy have been compared.

## Next milestone

First prove the `IOPBTCONF` source-to-destination copy and the exact scan bounds. Fix only the demonstrated pointer, copy, byte-content, or CPU-delay defect. Then rerun the IOP BIOS probe and verify that IOPBOOT exits configuration scanning and proceeds to the next real boot stage. A successful game boot or title-screen arrival remains unverified until observed in a bounded retail run.
