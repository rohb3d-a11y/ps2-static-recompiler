# Retail Vice City IOP/EE boot-handoff diagnosis

**Date:** 2026-11-28  
**Target:** private retail ELF `SLUS_205.52` with the user's SCPH-77001 BIOS image  
**Branch:** `work/ps2-retail-input-validation`  
**Diagnostic commit:** `7f23c53fe697635326d240cfa46729a0bff01d7e`

## Verified progress

The SYSMEM staging path now aligns the next BIOS module to a 256-byte boundary. For the captured SYSMEM image, the loaded range is `0x00000800..0x00001490`, so the next aligned address is `0x00001500`. The ELF/IRX harness covers alignment, no-op aligned addresses, unaligned addresses, null output and 32-bit overflow. That harness is included in `tests/run_tests.py`.

The following CI checks passed on the diagnostic commit:

- PS2 regression suite.
- Runtime trace tests.
- Standalone IOP ELF input validation and sanitizer-backed loader tests (on the preceding alignment commit).

## Retail-run observations

The bounded retail run completed its diagnostic steps and was correctly rejected by the final EE safety-budget gate. It did **not** demonstrate a successful game boot.

At the IOP pre-EE snapshot:

- IOP PC is `0x00000568`; the loop reloads the word at IOP RAM address `0x00000004`.
- `RAM[0x04] = 0x00001C60`.
- The IOP boot-config module count at `RAM[0x58]` is `0x1D` (29).
- The IOP SIF MMIO trace has zero reads and zero writes.
- `SMFLAG = 0` and `MSFLAG = 0`.

The DMA snapshot is decisive about the state of the SIF transport at this point:

| State | Pre-EE | Post-EE |
|---|---:|---:|
| IOP DMA channel 9 / SIF0 CHCR | `0` | `0` |
| IOP DMA channel 10 / SIF1 CHCR | `0` | `0` |
| EE SIF0 active | `0` | `0` |
| EE SIF1 active | `0` | `0` |
| EE-to-IOP FIFO bytes | `0` | `0` |
| IOP-to-EE FIFO bytes | `0` | `0` |
| Completed SIF DMA transfers | `0` | `0` |
| SIF DMA errors | `0` | `0` |

The EE-side retail execution made 193,594 `SifGetReg` calls, 193,593 of them polling `SMFLAG`; the last observed value remained zero. The run recorded zero EE writes into IOP RAM and zero EE `SifSetReg` writes. It then exhausted the configured EE instruction budget.

## Interpretation

This is not evidence of a broken SIF FIFO transfer: no SIF DMA was ever started, no bytes entered either FIFO, and neither DMA channel reported a transfer error.

The strongest architectural explanation is that the current `--iop-bios` test path advances the IOP BIOS and then enters the retail ELF directly. It does not execute the EE BIOS startup path that normally establishes the EE/IOP boot handoff and SIF initialization before control reaches a retail game. The ELF therefore begins polling a boot flag while the IOP side is still parked in its BIOS bootstrap loop.

This diagnosis is supported by the captured state, but the exact EE BIOS handoff sequence still needs to be traced before implementing a compatible bootstrap.

## Do not apply these fake fixes

- Do not clear IOP RAM word `0x04` merely to escape the loop.
- Do not force `SMFLAG`, `MSFLAG`, or `SIFINIT/CMDINIT/BOOTEND` to a guessed value.
- Do not mark a DMA channel complete or inject arbitrary FIFO bytes.
- Do not manually jump to LOADCORE while the BIOS handoff protocol is unresolved.

Those actions could bypass the wait but would conceal the missing boot phase and leave later IOP services uninitialized.

## Next milestone

Trace and implement the real EE-side boot sequence (or a narrowly scoped, protocol-compatible HLE of it):

1. Determine what the IOP BIOS wait at `0x558..0x59C` expects from the EE side.
2. Identify the precise EE RAM/SIF DMA descriptors, channel direction, flags and completion order used for the handoff.
3. Reproduce that sequence with real register/FIFO transitions and bounded timeouts.
4. Verify that IOPBOOT advances into module loading, LOADCORE starts, and the expected boot-complete flag is raised.
5. Only then re-run `SLUS_205.52` and treat game startup as a pass/fail milestone.

The DMA state trace added in the diagnostic commit is intended to remain available while this work proceeds.
