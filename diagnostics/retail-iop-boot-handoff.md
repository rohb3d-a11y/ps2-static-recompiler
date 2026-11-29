# Retail Vice City IOPBOOT / EE–IOP handoff investigation

**Date:** 2026-11-28  
**Target:** retail ELF `SLUS_205.52` and SCPH-77001 BIOS  
**Branch:** `work/ps2-retail-input-validation`

> **Current interpretation supersedes the earlier scan-loop interpretation.** The latest reported trace places the IOP at runtime PC `0x00000568`, where the loop waits on the low-memory handoff word at `IOP RAM[0x04]`. The instruction at `0x00000594` reads that word; the loop repeats while it remains nonzero. Do not describe this as an IOPBTCONF character scan.

## Confirmed BIOS and module-loading facts

The raw SCPH-77001 ROMDIR dump identifies:

- `IOPBTCONF`: ROM offset `0x1EC90`, size `0xEA` (234 bytes).
- `IOPBTCON2`: ROM offset `0x1ED80`, size `0xC3` (195 bytes).
- `IOPBTCONF` begins with `@800\n`, contains 29 module names and 30 LF bytes, has no CR bytes, and has **no NUL terminator**. Its final byte is LF.

The captured module-loading progress reported:

- `SYSMEM` loaded at `0x00000800..0x00001490`.
- The next 256-byte-aligned module address is `0x00001500`.
- The next module image has an export magic value `0x41C00000`.
- The string `Module_Manager` appears at IOP RAM address `0x00001C60`.
- The low-memory word at `IOP RAM[0x04]` was observed as `0x00001C60`.

The string at `0x1C60` is not itself the loop condition. The loop condition is the value read from `IOP RAM[0x04]`. The current evidence identifies the value as an address/pointer, but the precise handoff-object layout and the meaning of each field still require the raw word dump.

## Latest observed blocking state

The most recent reported retail trace showed:

- IOP stopped progressing at runtime PC `0x00000568`.
- The instruction at `0x00000594` reads `IOP RAM[0x04]`; the loop repeats while that value is nonzero.
- The pointer value was `0x00001C60`, associated with the `Module_Manager` text/object.
- EE-side code repeatedly polled `SMFLAG` for `0x00020000` (`SIF_STAT_CMDINIT`).
- One reported run counted 193,594 `SifGetReg` calls, with zero SIF DMA transfers and inactive EE/IOP SIF DMA channels/FIFOs.

These are observations from the reported run, not proof that the hardware register model is wrong. Do not clear `IOP RAM[0x04]`, force `SMFLAG`, set `CMDINIT`/ `BOOTEND` by hand, or fabricate a DMA completion to escape the wait.

## Why the old PC-to-ROM assumption was wrong

The saved `IOPBOOT` disassembly is rendered at its BIOS ROM mapping (`0xBFC4A000`). At ROM-mapped address `0xBFC4A568` it contains a short zero-return stub, not the runtime wait loop. Therefore runtime PC `0x00000568` must not be treated as the same offset in the ROM-mapped IOPBOOT image.

The BIOS `RESET` module is loaded at RAM base zero and is a candidate for the runtime code mapping, but this must be confirmed with the `RESET --load-base 0` disassembly and the live instruction/register trace. The default-branch retail workflow already contains a step to preserve this RESET disassembly.

## Correct protocol context

The documented boot sequence is:

1. EE and IOP start from the BIOS reset vectors.
2. IOPBOOT parses IOPBTCONF, loads SYSMEM and LOADCORE, then transfers control to LOADCORE.
3. LOADCORE loads and starts the remaining IOP boot modules.
4. SIF is initialized during the EE/IOP boot sequence.
5. The EE SIFCMD initialization path waits for `SIF_STAT_CMDINIT` (`0x00020000`) before sending the SIFCMD INIT command. The IOP SIFCMD module owns the corresponding IOP-side initialization.

The headless recompiler path currently HLEs the EE-side ROM-to-IOP configuration copy; it does **not** execute the complete EE BIOS startup/kernel path. That is a plausible reason the real EE-side handoff/acknowledgement has not occurred, but it is not yet proven which handoff fields or transfer operation must be processed. Do not implement a guessed acknowledgement until the object and reset-code evidence identify it.

References used for protocol interpretation:
- PS2TEK, BIOS boot process and IOPBOOT/LOADCORE descriptions: https://psi-rockin.github.io/ps2tek/index.html
- PS2SDK, SIF status bits and SIFCMD initialization implementation: https://ps2dev.github.io/ps2sdk/sifman_8h.html and https://github.com/ps2dev/ps2sdk/blob/master/ee/kernel/src/sifcmd.c

## Instrumentation already present in the branch

- `iop_cpu_set_memory_read_trace()` records bounded guest data-load events with PC, original effective address, normalized physical address, width, raw value, and a pre-retirement GPR snapshot.
- The retail runner arms this trace for runtime PCs `0x450..0x5A0`, which includes the reported `0x594` load. The callback records all 32 GPRs and nearby bytes/ASCII.
- `ps2_iop_dump_pc_state()` records PC/next-PC, key GPRs, `SMFLAG`, `MSFLAG`, `IOP RAM[0x04]`, `IOP RAM[0x58]`, the object around the pointer in `IOP RAM[0x04]`, IOP SIF DMA channels, EE SIF DMA channels, FIFOs, timers, and nearby code.
- The boot-config staging path compares the copied IOPBTCONF bytes against the BIOS ROM payload with `memcmp`; the 234-byte no-NUL payload is not terminated or normalized artificially.

These traces are designed to identify the real pointer/object and acknowledgement protocol. They are not a substitute for a successful current retail workflow run.

## Repository corrections made in this pass

1. Repaired `tests/test_iopbtconf_compare.py`: the SCPH-77001 fixture now contains actual LF bytes (not literal backslash-n text) and is exactly 234 bytes.
2. Added `test_iopbtconf_compare.py` to `tests/run_tests.py`, so the normal regression suite invokes it.
3. Corrected the default-branch retail workflow's BIOS secret from `PS2_BIOS_URL` to the configured `VICE_CITY_BIOS_URL`; otherwise the workflow could silently skip the BIOS and fail to produce the required RESET/IOP trace.
4. Updated the retail workflow to preserve RESET-at-zero disassembly and the bounded retail trace as artifacts.

The eight comparison-test cases passed in an isolated logic check. This does **not** prove that the committed test module, the complete C/C++ suite, the BIOS boot probe, or GTA Vice City itself has passed. The GitHub integration currently returns no workflow-run ID or check status for the latest branch head, so no current CI result is claimed.

## SIF DMA implementation gap identified during source review

The current EE-side SIF0/SIF1 runtime path is a linear-QWC FIFO bridge, not yet a hardware-faithful implementation of the SIF DMA protocol:

- ps2_ee_sif_dma_service() copies QWC * 16 bytes between EE memory and a shared FIFO. It does not decode EE CHCR.MOD or the SIF DMA tag stream.
- The SIF0 EE channel is initialized by the PS2SDK kernel with CHCR 0x184 (STR + chain mode + TTE), so treating it as an ordinary linear QWC transfer is insufficient.
- PS2TEK describes SIF0/SIF1 as tag-based FIFO transfers; SIF0 receives the IOP-provided DMA tag stream, and the SIF channels can remain active while their FIFO is empty.
- The current harness uses CHCR 0x100 for both EE directions and verifies payload movement plus EE D_STAT channel flags. It therefore proves only the simplified linear FIFO path. It does not prove SIF0 chain/tag behavior, SIF1 transfer-list semantics, empty-FIFO resume, DICR/DICR2 interrupt flags, or IOP interrupt delivery.

Relevant protocol facts:
- EE channel 5 is SIF0 and channel 6 is SIF1.
- EE D_STAT bits 5 and 6 are their channel-completion flags.
- IOP DMA channels 9 and 10 are SIF0 and SIF1. Their completion interrupt state is in DICR2, not EE D_STAT.
- PS2SDK sceSifSetDChain() sets EE SIF0 CHCR to 0x184.
- SIF1 SifSetDma queues transfer descriptors (src, dest, size, attr) through the EE kernel.

This is now a known functional gap, not a speculative boot flag issue. The next implementation should be split into independently testable parts: (1) EE SIF0 chain/tag receiver including TTE, (2) EE SIF1 transfer-descriptor/tag emission, (3) IOP SIF DMA FIFO backpressure and resume, and (4) IOP DICR2/tag IRQ propagation. Do not mark SIF DMA complete based solely on the current linear harness.

## EE SIF FIFO wakeup correction

Source review found two concrete scheduler gaps in the linear FIFO bridge:

1. If EE SIF0 had already started while its FIFO was empty, a later IOP DMA write could populate SIF0 without re-running the EE receive service. The IOP DMA register-write path now services the EE SIF DMA after the IOP DMA engine has had a chance to produce/consume FIFO data.
2. If an EE SIF channel was started while D_CTRL.DMAE was clear, setting DMAE later did not restart the pending channel. The D_CTRL write path now services pending EE SIF channels on the disabled-to-enabled transition.

The runtime harness was reordered to exercise both cases: SIF1 waits while global EE DMA is disabled and resumes when D_CTRL.DMAE becomes set; SIF0 starts before its IOP sender and resumes when IOP DMA writes the FIFO. The harness still explicitly labels itself a linear FIFO test; it does not claim chain/tag-mode or DICR2 fidelity.

These changes are committed, but no compile/test result is claimed until a workflow run or local test output is available.

## CI failure isolation: runtime test adapter bypassed the IOP MMIO callback

The first runtime-tracing CI run reached the SIF0 payload assertion and exited with code 8. The later review showed that this was a harness integration defect: tests/sif_dma_runtime_harness.c uses ps2_runtime_iop_dma_test_write(), which called iop_dma_write_register() directly. That test-only adapter bypassed ps2_iop_bus_write(), where the production path now re-services EE SIF DMA after IOP DMA writes. Thus the test did not exercise the actual wakeup path it was intended to cover.

The test adapter now performs the same post-write EE SIF service step as the real IOP MMIO bus path. This correction is separate from DMACEN: iop_dma_init() already initializes DMACEN to 1, so missing DMACEN was not the cause of the earlier failure. The latest workflow run must confirm whether the corrected harness passes.

An additional EE DMA fault-path test now verifies that an invalid EE source address clears CHCR.STR, sets D_STAT.BUSERR (bit 15), and that the BUSERR flag is write-one-to-clear.

## DICR2 acknowledgement test correction

The SIF0 DICR2 flag check initially failed after the harness acknowledged the earlier SIF1 completion by writing only bit 27. DICR2 mask bits 16-21 are ordinary read/write fields, while completion flags 24-29 are W1C. A full-width write of only bit 27 therefore also writes zeros to the mask fields and disables the SIF0/SIF1 completion masks. The harness now preserves mask bits 18 and 19 while acknowledging bits 27 and 26, matching the register's mixed-field semantics. This was a test setup issue, not evidence of a DICR2 implementation defect.

The IOP SIF DMA standalone harness is now included in tests/run_tests.py under ASan/UBSan, so SIF0 chain/TTE, FIFO-full resume, SIF1 receive/resume and DICR2 completion are part of the full regression gate.

## Verified CI checkpoints

- Full regression run `46193905316` completed successfully on commit `b1d71c177e6e69f696ab852aad7b0320b9618eb2`. Its log explicitly reports `IOP SIF DMA tests: PASS` and `ALL ENABLED V16.24 REGRESSION TESTS PASSED`.
- Runtime-tracing run `46194041266` completed successfully on commit `26baca2265365a9d2a6d19f753e9701637ab964a`. This is the first green end-to-end runtime SIF FIFO and BUSERR harness run after correcting the test adapter callback and preserving DICR2 mask bits while acknowledging completion flags.
- Runtime-tracing run `46194058976` also completed successfully on commit `91e087af008591408858e2c7f462eddc0492bbb3`.
- These runs verify the synthetic SIF runtime harness and the standalone IOP SIF DMA suite. They do not prove the retail Vice City ELF reaches gameplay.

## Newly verified BIOS RESET module disassembly

The retail-probe BIOS inspection succeeded and identified RESET at ROM offset 0x00000000, size 0x2780. Its first instructions are:

- `mfc0 k0, C0R15` followed by `slti at, k0, 89`.
- If PRID is below 89, execution jumps to BIOS ROM address `0xBFC02000`; otherwise it jumps to `0xBFC00800`.
- The RESET payload contains a CP0 exception-state save stub at offset 0x180, storing Cause, Status and EPC at the `0xBFC00000` scratch area, then entering an unconditional loop at 0x1AC.

Important mapping warning: the disassembly at RESET-relative offset 0x134 is printable Sony copyright/product text, not executable MIPS code. Therefore a runtime trace PC of 0x134 cannot be attributed to this exact RESET image loaded at base zero without evidence of a different relocation, overwrite, or another code image. Similarly, RESET-relative 0x558 is an unconditional branch/NOP loop in this BIOS payload; it does not itself perform the low-memory load seen in the separate runtime trace. Keep these mappings separate until the actual loaded bytes at the runtime PC are compared.

The BIOS ROMDIR also reports `IOPBOOT` at offset 0x4A000, size 0x1160, distinct from RESET. The ROM-mapped IOPBOOT stub and RESET module must not be conflated.

## RESET entry dispatch and first-stage call targets

Disassembly of the actual RESET payload shows a concrete early boot path:

- At RESET offset 0x000, the code reads CP0 register 15 (PRID), compares it with 89, and dispatches to `0xBFC02000` when PRID < 89 or `0xBFC00800` otherwise.
- The `0xBFC00800` path initializes CP0 configuration/status and sets the IOP stack to `0x70003FF0`. It calls `0x9FC41000`, which is the KSEG0 alias of BIOS ROM offset `0x00041000`; ROMDIR identifies that module as RDRAM (size 0x3044).
- After the RDRAM call, the code computes `0x9FC00C00` (KSEG0 alias of RESET offset 0xC00) and calls it. This gives a concrete next-stage target for the IOP BIOS probe.
- The alternative `0xBFC02000` path reads CP0 PRID again, examines `0xBF801450` bit 3 on one branch, applies two ROM-resident patch tables at RESET offsets 0x24E4 and 0x259C, writes a selector byte to `0xBF802070`, and then clears general/CP0 state.

The IOP BIOS probe should now be checked against these addresses: first whether the observed PRID selects the 0x800 or 0x2000 path, then whether the RDRAM call at 0x9FC41000 returns, and finally whether execution reaches 0x9FC00C00. This is more specific than treating PC 0x134/0x558 traces as if they were necessarily the reset entry path.

## ICFG mode selection resolved from the RESET module strings

The RESET module's second-stage code resolves the ICFG bit-3 direction unambiguously by the ROM-resident module names:

- With PRID >= 16 (the modeled PS2 IOP PRID is 0x1F), ICFG bit 3 clear branches to the scanner call whose name pointer resolves to the ASCII string `IOPBOOT`.
- With PRID >= 16 and ICFG bit 3 set, the code falls through to the scanner call whose name pointer resolves to `TBIN`.
- With PRID < 16, the code takes the TBIN path regardless of ICFG bit 3.

Therefore the current IOP CPU's default ICFG shadow value of zero is intentional for PS2 mode: it selects IOPBOOT, not TBIN. Do not set bit 3 to one as a generic PS2-mode fix. The IOP BIOS probe now prints PRID, ICFG, bit 3, and the module name implied by this exact branch logic so this decision is visible in its trace.

## ROM module search path from RESET

The tail of RESET disassembly identifies the actual module-selection mechanism:

- The ROM-resident scanner at RESET offset `0x2680` walks 16-byte records over the BIOS ROM range `[0xBFC00000, 0xBFC80000)`, validates the record magic/length/alignment, compares the record name against the requested string, and returns the module entry pointer.
- The requested name `IOPBOOT` is stored at RESET offset `0x24B4` (ASCII `IOPBOOT`). The requested name `TBIN` is stored at offset `0x24C4`.
- For the modeled PS2 IOP PRID `0x1F`, ICFG bit 3 clear takes the branch at RESET offset `0x2428` and passes the `IOPBOOT` string pointer to the scanner. ICFG bit 3 set takes the other branch and selects `TBIN`.
- The current IOP MMIO shadow defaults ICFG to zero, so the intended PS2 boot path is `IOPBOOT`; no forced ICFG bit should be added. The probe now prints this computed selection explicitly.

This establishes the next concrete check for the live probe: does execution reach the scanner at `0x2680`, does it return the entry corresponding to ROM offset `0x4A000`, and does the CPU jump to `0xBFC4A000`?

## IOPBOOT ROM error sentinel at offset 0x134

The ROM disassembly of IOPBOOT (ROM offset 0x4A000, virtual base 0xBFC4A000) exposes a concrete fatal path at module-relative offset 0x134:

- At `0xBFC4A12C`, `lui v1,0x8000` forms address `0x80000000`.
- At `0xBFC4A130`, `addiu v0,zero,1` sets value 1.
- At `0xBFC4A134`, `sb v0,0(v1)` writes byte 1 to the first IOP RAM byte.
- At `0xBFC4A138`, `j 0xBFC4A134` loops forever.

The branch reaches this sentinel when both checks at `0xBFC4A108` and `0xBFC4A128` fall through (both return values are zero); otherwise execution branches to `0xBFC4A140` and continues. This is a useful exact marker for the live IOP BIOS trace. It is not the same instruction sequence as the separately reported runtime PC `0x00000134` / `AFC20058`, so keep the two addresses distinct unless the trace proves a relocation.

The success-side code beginning at `0xBFC4A140` loads pointers from the stack and scans a bounded byte range for control characters (`LB` + `SLTI 32`), which may be part of string/config processing. The called routines at `0xBFC4AD58` and `0xBFC4A578` need separate argument/return analysis before assigning them semantic names.

## Standalone probe versus retail bootstrap: the 0x58 loop is now explained

The 10,000,000-step standalone BIOS probe (run `46195690380`, early artifact) has no EE-side IOPBTCONF staging. Its RAM[0x58] therefore remains zero, and its final PC cycles through `0x124..0x148`; the dumped code contains `AFC20058` at `0x130`, `SLTI v0,v0,0x11` at `0x134`, and the backward branch at `0x148`. This is the expected module-count initialization loop when the standalone probe has not copied the IOPBTCONF module count.

The retail ELF path is different: `ps2_iop_stage_boot_config()` copies the real 234-byte IOPBTCONF and writes its parsed module count (29 / `0x1D`) to RAM[0x58]. The retail trace confirms this exact value and then advances beyond the 0x124/0x134 loop to the later wait at PC `0x568`. Thus the earlier PC 0x134 observation was the config/module-count stage, not the final deadlock.

The BIOS ROMDIR/IOPBTCONF artifact confirms the 29-module list: SYSMEM, LOADCORE, EXCEPMAN, INTRMANP, INTRMANI, SSBUSC, DMACMAN, TIMEMANP, TIMEMANI, SYSCLIB, HEAPLIB, EECONF, THREADMAN, VBLANK, IOMAN, MODLOAD, ROMDRV, STDIO, SIFMAN, IGREETING, SIFCMD, REBOOT, LOADFILE, CDVDMAN, CDVDFSV, SIFINIT, FILEIO, SECRMAN, and EESYNC. IOPBTCON2 separately lists 24 modules.

## LOADCORE callback-dispatch loop: RAM[0x04] is not a lock

The extracted LOADCORE ELF layout is now known: its PT_LOAD segment has file offset \`0xA0\`, VMA \`0x0\`, file size \`0x1C70\`, and memory size \`0x1CD4\`. Its \`.text\` section is VMA \`0x0\`/size \`0x1C30\`; \`.rodata\` is VMA \`0x1C30\`/size \`0x30\`; \`.data\` begins at VMA \`0x1C60\`. The \`Module_Manager\` export table at LOADCORE file offset \`0x1CD0\` maps to ELF VMA \`0x1C30\`; with the observed load bias \`+0x30\`, it lands exactly at IOP RAM \`0x1C60\`. Its function pointers are likewise relocated by \`+0x30\`. This identifies RAM[0x04] = \`0x1C60\` as a valid Module_Manager export-table pointer, not a flag that should be cleared. The CPU write trace independently confirms the BIOS construction sequence: PC \`BFC4AC78\` writes the \`Module_Manager\` name and initial function-pointer table at \`0x1C60..\`; PC \`BFC4AB78\` writes the relocated function pointers (\`0x189C\`, \`0x17D8\`, \`0x17F8\`, \`0x180C\`, \`0x1840\`) and self/name pointer \`0x1C60\`; PC \`BFC4A8B8\` stores \`0x1C60\` into RAM[0x04]. Thus the pointer is deliberately installed by BIOS IOPBOOT.

The live code at PC \`0x568\` is LOADCORE's callback-dispatch loop. It walks 8-byte entries, tests the low two bits of each callback pointer against a phase counter, and advances through the list until a null entry. The runtime memory dump reveals that several instructions present in the original LOADCORE \`.text\` are zero/NOP in live IOP RAM:
- \`0x520\`: expected \`sw zero,0x58(s8)\`; runtime \`nop\` (the phase counter remains \`0x1D\`)
- \`0x550\`: expected \`addu s0,s2,zero\`; runtime \`nop\` (the list cursor remains at \`0x04\`)
- \`0x560\`: expected \`andi v1,a2,3\`; runtime \`nop\`
- \`0x590\`: expected \`addiu s0,s0,8\`; runtime \`nop\` (the list cursor never advances)
- \`0x5A0\`: expected \`addiu s1,s1,8\`; runtime \`nop\`

Consequently, the live code repeatedly reads RAM[0x04] = \`0x1C60\` and RAM[0x58] = \`0x1D\`; this is not a wait for Module_Manager to clear its pointer. The missing instructions prevent the callback dispatcher from progressing. The original LOADCORE ELF contains the correct instructions at these offsets, so the immediate defect is a mismatch between the ROM module image and the live RAM image. The latest trace change watches writes to this code window and to the \`0x20000..0x200FF\` boot-config buffer to identify whether the words are skipped during load or overwritten later.

On the EE side, disassembly at \`0x1151D0\` confirms a tight loop that calls \`SifGetReg(4)\`, masks with \`0x00020000\`, and repeats while the result is zero. This is the CMDINIT wait; it remains blocked because the IOP bootstrap has not completed the LOADCORE callback-dispatch phase. No SIF DMA transfers are observed.

## Exact evidence required for the next fix

Use the next successful retail workflow artifact to capture:

- RESET-at-zero disassembly around runtime PCs `0x00000540..0x000005B0`.
- The exact instruction words and branch delay slots around `0x568` and `0x594`.
- All GPR values at the `0x594` read, including the effective address and loaded value.
- The complete aligned word dump of IOP RAM `0x1C40..0x1CE0`, plus a byte/ASCII view.
- The value and history of IOP RAM word `0x04` from before the handoff pointer is published until the wait loop repeats.
- `SMFLAG`, `MSFLAG`, `MSCOM`, `SMCOM`, EE/IOP SIF DMA channel state, and FIFO counts at the same point.
- Whether EE code actually reads the object through the EE-visible IOP RAM window, and whether it sends any SIF DMA or SIF register writes before polling `CMDINIT`.

Only after those facts are known should the EE-side handoff be implemented. The target is the real sequence that lets IOPBOOT/LOADCORE continue and lets the IOP SIFCMD module initialize; not an injected flag or a skipped wait.

## EE SIF1 / IOP DMA10 transfer path updated (verification pending)

The EE `SifSetDma` syscall (119) no longer calls the synchronous `sif_submit_dma()` memory-copy shortcut. It now:

- Validates the complete descriptor list before sending anything: EE source spans must be in EE RAM, IOP destinations must resolve through the canonical IOP RAM decoder, and byte sizes must be non-zero and divisible by four.
- Encodes each transfer as the 8-byte destination-chain header consumed by the existing IOP DMA10 SIF1 receiver: 32-bit IOP physical destination followed by a 32-bit word count; the final descriptor sets END.
- Sends the header and payload through the EE→IOP SIF1 FIFO and invokes the IOP DMA service. The IOP channel 10 chain receiver performs the actual IOP RAM writes through its memory callback.
- Returns a transfer ID; `SifDmaStat` reports a positive value while queued, `0` while DMA10 is active, `-1` after channel-10 completion, and `-2` after a DMA error. `SifSetDma` returns zero when it cannot enqueue a transfer, matching the SDK retry pattern. A second SIF transfer is rejected with return value `0` while one chain remains pending, avoiding interleaving END-terminated chains.
- Rejects a transfer list whose complete encoded payload cannot fit in the currently free 64 KiB FIFO capacity (return value `0`). The syscall uses a bounded HLE FIFO submission path rather than a full EE channel-6 source-chain engine; it is not yet the streaming/backpressure behavior needed for arbitrarily large retail transfers.
- The descriptor `attr` field is currently not interpreted. In particular, the PS2SDK SIF command path uses `SIF_DMA_ERT | SIF_DMA_INT_O` (`0x44`), so the corresponding interrupt/tag semantics still need explicit verification and implementation before calling this protocol complete.

The runtime-tracing suite now has a synthetic syscall-119 case that checks the descriptor is queued as a 24-byte SIF1 packet (8-byte tag + 16-byte payload) and remains pending when DMA10 is not armed. The IOP DMA harness separately exercises DMA10 chain parsing, payload reception, END completion, and status transitions.

**Verification limitation:** none of the latest GitHub Actions jobs acquired a runner (empty `runner_name`, zero executed steps). Therefore the new code has not yet passed compilation or runtime tests in CI, and no claim is made that GTA Vice City boots or reaches gameplay. In particular, SIF1 transfers larger than the free FIFO capacity still need a queued streaming pump and end-to-end testing against the retail BIOS/game.

## EE SIF0 destination-chain receiver implemented (verification pending)

The branch now has an EE channel-5 destination-chain receiver for the SIF0 path used by `sceSifSetDChain()`:

- CHCR.MOD=chain is distinguished from the previous linear-QWC test path.
- A started chain receiver with an empty SIF0 FIFO remains active; it does not falsely complete merely because the programmed QWC is zero.
- The receiver consumes the 64-bit EE destination DMAtag header from the SIF0 FIFO. It accepts CNT (ID 0), CNTS (ID 1), and END (ID 7), validates 16-byte alignment, handles RAM and scratchpad destinations, and copies each QWC payload.
- END terminates after its payload. An IRQ tag also terminates when CHCR.TIE is set. Completion updates EE D_STAT; malformed IDs, addresses, or out-of-range destinations stop the channel and set BUSERR.
- The service is retried when the IOP DMA MMIO path runs, so an EE receiver already waiting on an empty FIFO can resume as IOP SIF0 sends the tag and data.
- Syscall 120 (`SifSetDChain`) now performs the actual EE channel-5 register sequence: clear CHCR, reset QWC to zero, then write CHCR=0x184. Syscall 107 (`SifStopDma`) clears the channel start state instead of only changing the SIF model flag.
- A synthetic runtime-tracing test now dispatches syscalls 120 then 107 and checks the channel-start/stop trace markers.

The runtime SIF harness now includes a two-tag IOP chain (CNT followed by END), with 16-byte payloads to two EE RAM destinations. It starts EE SIF0 with CHCR=0x184 before starting the IOP sender, then checks empty-FIFO wait, both payloads, EE channel completion, IOP completion and tag-IRQ flags, and write-one-to-clear acknowledgements.

**Important limitation:** this is the first EE SIF0 destination-chain implementation, not a verified full DMAC implementation. It does not yet implement every destination tag/control detail, every EE source-chain mode for SIF1, or all possible interrupt/resume combinations. The full regression suite and retail ELF probe have not run on this commit because recent GitHub Actions jobs fail before acquiring any runner (empty runner name and zero executed steps). No retail boot or gameplay success is claimed.

## SIF1 zero-length chain-tag correction

The IOP DMA10 SIF1 receive-chain service previously handled a zero-QWC tag only when it also carried END. A zero-QWC non-END tag therefore fell through to the payload path with a zero-byte transfer, leaving the chain state active and risking a non-progressing loop. The service now clears that empty tag and immediately consumes the next tag; a zero-QWC END tag completes the channel. A focused IOP DMA harness case covers an empty non-END tag, a one-word payload tag, and an empty END tag, asserting payload placement, FIFO exhaustion, and channel completion.

The duplicate `IOP_DMA_CHCR_DIR` definition was also removed from `iop_dma.h`.

**Verification remains pending:** GitHub Actions created the regression and input-validator jobs for the new commits, but both ended before runner assignment (`runner_name=""`, zero steps). These are infrastructure failures, not test results. No claim of a passing build or retail game boot is made.

## Current milestone status

- ROMDIR/IOPBTCONF byte facts: verified.
- SYSMEM staging and next-module alignment: observed in the prior run.
- Runtime handoff object semantics: incomplete.
- EE-side BIOS handoff/acknowledgement: not implemented or verified.
- SIFCMD initialization and `SMFLAG & 0x20000`: not reached in the prior run.
- GTA Vice City title screen/gameplay: **not verified**.
