## v16.34-dev — EE INTC status and VBLANK

- Implemented EE INTC_STAT (write-one-to-clear) and INTC_MASK (write-one-to-toggle) at 0x1000F000/0x1000F010 instead of the generic unmapped-MMIO shadow.
- GS VBLANK service raises INTC IRQ2; ResetEE clears EE INTC state.
- Added runtime regression coverage for VBLANK, INTC_STAT acknowledgement, INTC_MASK toggling, and zero unmapped accesses.
- Extended syscall traces with the guest return address to identify the caller of repeated SIF syscalls.

## v16.33-dev — trace IOP SIF readiness handshake

- Added bounded IOP-side SIF register read/write tracing, including the executing IOP PC and live SMFLAG/MSFLAG values.
- Added snapshots of the BIOS wait-loop variables at IOP RAM offsets 0x58 and 0x1CC0, plus the helper code around 0x600.
- Added the retail EE SifGetReg polling site at 0x00113274 to the disassembly report.
- This is diagnostic instrumentation only; it does not fabricate SIF readiness bits.

## v16.21-dev — VU0 ILWR/ISWR
- Added ILWR/ISWR SPECIAL-format decoding and selected-lane word transfers at the base VI quadword address.
- Loads preserve VF0 immutability; loads and stores validate each selected 32-bit access against the 4 KiB VU0 data memory.
- Added a dedicated regression covering both encodings, lane masks, loaded values and stored bytes.
- Full project regression suite passed with strict compiler diagnostics and ASan/UBSan on the VU0 harness.
- Pipeline timing remains an approximation: FMAC writeback, IALU interlocks, delayed flag visibility and structural hazard scheduling are not yet modeled cycle-accurately. BIOS boot and retail Vice City execution are not claimed.

## v16.20-dev — VU0 memory instruction expansion
- Added ILW/ISW with per-lane word transfers, 11-bit doubleword offsets, bounds checks, and VF0 load protection.
- Corrected LQI/SQI/LQD/SQD pointer updates to +/-8 bytes and added a synthetic pointer regression.
- Added sanitizer-backed tests for ILW/ISW and indexed memory updates.
- Remaining limitations: full memory pipeline/interlocks, ILWR/ISWR and other Lower operations, complete Upper forms, delayed flag visibility, and BIOS/kernel boot remain outstanding.

## v16.19-dev — VU0 Q arithmetic and flag/control subset
- Added Lower DIV, SQRT and RSQRT special-format operations with Q result, divide-by-zero/invalid status bits and signed saturation cases.
- Added WAITQ with basic 7-cycle DIV/SQRT and 13-cycle RSQRT ready-point waiting; added VU cycle/Q-ready bookkeeping.
- Added Lower FCSET/FCAND/FCOR/FCEQ/FCGET, FSSET/FSAND/FSOR/FSEQ and FMAND/FMOR/FMEQ opcode handlers.
- Added regression cases for Q arithmetic, scalar selectors, WAITQ, flag state and sanitizer-backed execution.
- This is not full pipeline timing: FMAC/IALU/FDIV hazards, delayed flag visibility, complete MAC/status flag generation and all Lower/Upper instructions remain incomplete. BIOS/kernel integration and verified Vice City boot remain outstanding.

# Changelog

## v16.23-dev — VU0 deferred pipeline and flags
- Added a 128-entry deferred write queue with FMAC (+4) VF lane writes, integer (+1) VI writes, and ordered retirement for WAW destinations.
- Added per-lane VF RAW hazard checks, selective stalls, and six-stage M/T/X/Y/Z/S in-flight bookkeeping.
- Added delayed Q publication for DIV/SQRT/RSQRT, WAITQ interlock, and producer serialization behind an outstanding FDIV result.
- Added per-lane Z/S/U/O MAC generation and delayed STATUS reduction/sticky-flag update for the implemented arithmetic Upper subset; CLIPw flag writes are queued, while FCSET/FSSET remain direct.
- Added tests for dependent/independent lane reads, same-lane WAW issue order, Q visibility before and after WAITQ, and MAC/STATUS flags. Full regression suite passed under strict diagnostics and ASan/UBSan.
- Limitations remain: this is not full cycle-accurate VU0. Same-pair dual-pipe register conflicts, complete opcode hazard metadata, all ACC/scalar flag cases, and exact FP edge behavior still require cross-validation. BIOS/kernel boot and verified Vice City execution remain outstanding.

## v16.2 — diagnostic update

- Added a parser for unsupported instruction records in recompiler reports.
- Collapsed repeated function-span references into unique instruction sites while retaining occurrence counts.
- Fresh Vice City ELF translation confirms 32 unsupported COP2 report entries across 17 unique instruction sites.
- No COP2/VU0 execution semantics were changed in this release.

## v16.3-dev — VU0 call-site analysis

- Extended the COP2 context decoder to identify VCALLMS and VCALLMSR explicitly.
- Decoded direct VCALLMS microprogram entry points from the instruction field.
- Added a regression test for VCALLMS targets 0x0020, 0x0068, 0x03A0 and VCALLMSR/CMSAR0.
- Regenerated the Vice City COP2 report: 16 direct VCALLMS sites and one VCALLMSR site.
- No VU microprogram execution semantics are claimed or implemented by this diagnostic update.

## v16.4-dev — isolated VU0 micro-mode foundation

- Added C-compatible `vu0_micro/vu0_micro.h` and `.c` with 4 KiB micro/data memories, VF/VI/ACC/Q/I state, VF0 reset semantics, loaded-instruction validity tracking, checked micro-memory writes, and bounded execution state.
- Added a VIF MPG payload loader with 8-byte instruction units, `NUM=0` meaning 256 instructions, and strict bounds/truncation checks.
- Added a fail-closed micro-step skeleton: it recognizes the E-bit termination delay slot for NOP-only programs and rejects non-NOP lower/upper instructions as unsupported rather than silently treating them as NOP.
- Added ASan/UBSan regression coverage for reset, MPG copy, empty-call detection, alignment/range checks, truncation, E-bit delay-slot count, and unsupported-opcode trapping.
- This is a standalone foundation, not yet wired into EE Ctx, VIF0 DMA channel 0, VU instruction semantics, or the game runtime.

## v16.5-dev — VU0 Lower execution foundation
- Added tested VU0 Lower integer operations: IADD, ISUB, IADDI, IAND, IOR, IADDIU, ISUBIU.
- Added checked LQ/SQ quadword data-memory path and VU0 data-memory range traps.
- Added B/BAL/JR/JALR and integer conditional branch handling with one executed delay-slot instruction.
- Enforced VI0 read-as-zero/write-discard behavior and VF0 write protection on implemented vector loads.
- Added isolated ASan/UBSan tests for the implemented Lower subset, VI0, memory bounds, branch delay, E delay, MPG loading, and unsupported-opcode traps.
- Not yet implemented: full VIF0 command stream/UNPACK/DIRECT, DMA channel 0 register and chain-tag engine, VU0 Upper pipeline, remaining Lower opcodes, EE synchronization, VCALLMS/VCALLMSR runtime integration, BIOS boot, and game execution.

## v16.7-dev — DMA0 channel foundation + VIF UNPACK mask
- Added `vu0_micro/dma0.h/.c`: standalone channel-0 MMIO register model at `0x10008000`, normal QWC transfers, chain tags (REFE/CNT/NEXT/REF/REFS/CALL/RET/END), TTE tag-data feed, TIE/IRQ handling, bounded transfer execution, and checked EE-memory/VIF sink callbacks.
- Added ASan/UBSan DMA0 harness for normal transfers, CNT+REF+END, MMIO state, and invalid RET.
- Extended VIF0 UNPACK to apply per-lane STMASK actions (data/ROW/COL/preserve), use bit-packed 5-bit extraction for V4-5, and apply signed/unsigned scalar expansion paths. Added mask regression coverage.
- Important: DMA0/VIF0/VU0 remain standalone modules. They are not yet wired into generated EE runtime or PS2 EE MMIO dispatch. DMA tag edge semantics and hardware timing still need cross-validation against PCSX2/hardware.
- Still not complete: full VIF compression variants/edge semantics, VU Upper, EE/VU synchronization, VCALLMS/VCALLMSR execution, real microprogram capture, and Vice City boot.

## v16.8-dev — persistent VIF0 streaming input
- Added `vif0_feed()` to accept arbitrary DMA-sized chunks, retain incomplete command headers/payloads, and execute complete commands as more bytes arrive.
- Fixed truncated-command accounting in `vif0_process()` so the parser reports the exact start offset of the incomplete command (including a header split across chunks).
- Added ASan/UBSan coverage splitting a VIF UNPACK header and its payload across three independent feeds; verifies all four vector lanes and that the pending buffer drains only after completion.
- The VIF streaming parser is still a standalone module. DMA0 has not yet been connected to the generated EE runtime/MMIO dispatch, and VU0 calls/Upper/synchronization remain outstanding.

## v16.9-dev — DMA0/VIF0/VU0 runtime bridge
- Embedded the tested DMA0, VIF0, and VU0 micro modules into each generated runtime build; the translator now copies their source/header files alongside generated outputs.
- Added DMA0 channel-0 MMIO dispatch for CHCR/MADR/QWC/TADR/ASR0/ASR1/SADR at 0x10008000, including partial-width register writes and STR-triggered transfer execution.
- Connected DMA0 memory reads to EE RAM and DMA payload chunks to the persistent `vif0_feed()` parser.
- Connected VIF MSCAL-family callbacks to the current bounded VU0 Lower interpreter (8-byte microinstruction address units).
- Added an end-to-end generated-runtime regression: EE RAM payload -> DMA0 MMIO -> VIF0 UNPACK -> VU0 data memory, including post-transfer register checks.
- BIOS supplied directly in this conversation was inspected as a 4 MiB binary; SHA-256: `c7628a01da23d7d38851aec8403e535581d0f2a781fee5b86b1c648b13a9970d`. It was not copied into the release archive.
- Still incomplete: full VIF command semantics and compression, DIRECT-to-GIF bridge, VU Upper pipeline and most Lower operations, exact VU timing/synchronization, EE COP2 VCALLMS/VCALLMSR execution, BIOS/kernel boot integration, and actual Vice City boot.


## v16.10-dev — VCALLMS/VCALLMSR runtime dispatch + Lower-pipe expansion
- Added COP2 VCALLMS decode (fn=56) and VCALLMSR decode (fn=57) in the EE translator; both now emit a bounded VU0 runtime call instead of being counted as unsupported EE instructions.
- Added `vu0_call_micro()` using the encoded 8-byte instruction address units and `vu0_call_micro_reg()` using CMSAR0/VI15.
- Routed EE COP2 micro-calls through the same persistent VU0 state used by VIF MSCAL callbacks; failures are reported instead of silently ignored.
- Expanded VU0 Lower immediate integer operations with IANDI and IORI; retained checked arithmetic, memory, branch-delay and E-bit behavior.
- Added ASan/UBSan tests for direct VCALLMS, VCALLMSR/CMSAR0, address bounds, IANDI/IORI, plus a generated-ELF translator regression for both call encodings.
- Re-translated the supplied Vice City ELF: 3,891 function spans, 18 callback roots, 8,000 strings, 93,294,027 generated code bytes across 68 units, and 0 unsupported static instructions (translation only; no retail executable boot claim).
- Full regression suite passes. This is not a complete VU0 Upper implementation and does not establish compatibility with every Vice City microprogram. BIOS/kernel boot and actual Vice City title-screen validation remain outstanding.


## v16.11-dev — VU0 Upper FMAC starter subset
- Added validated Upper-pipeline ADD, MUL, and SUB vector operations with per-lane destination masks and VF0 write protection.
- Upper operations use the documented 32-bit VU encoding fields and are executed alongside the implemented Lower instruction for each microinstruction pair.
- Added ASan/UBSan coverage for ADD/MUL/SUB, destination-mask preservation, and the E-bit delay slot.
- Floating-point emulation currently uses host IEEE-754 single precision; VU-specific denormal/overflow behavior, MAC/status flags, pipeline hazards, broadcast variants, and most Upper opcodes remain unimplemented.
- BIOS/kernel boot integration remains absent; no Vice City title-screen or gameplay validation is claimed.


## v16.12-dev — VU0 Upper MADD/MSUB
- Added standard Upper MADD (`0x29`) and MSUB (`0x2D`) operations. Both read the four-lane ACC vector and write the selected destination VF lanes.
- Retained ADD/MUL/SUB, lane masks, and VF0 protection.
- Added ASan/UBSan regression coverage for MADD/MSUB ACC-source arithmetic and destination lanes.
- This does not add ACC-destination/broadcast variants or hardware-accurate MAC flags, rounding, hazards, or timing. BIOS/kernel boot remains unimplemented.

## v16.13-dev — VU0 broadcast FMAC subset

- Added MADDx/MADDy/MADDz/MADDw (`0x08..0x0B`) and MSUBx/MSUBy/MSUBz/MSUBw (`0x0C..0x0F`) to the VU0 Upper interpreter.
- Broadcast selector comes from the low two opcode bits and selects the corresponding `ft` component for all active destination lanes.
- Added synthetic regression coverage for all eight broadcast variants, all four destination lanes, ACC input, and destination register separation.
- Full regression suite passed with ASan/UBSan on the VU0 micro harness.
- Does not add ACC-destination FMAC forms, the rest of the Upper instruction set, BIOS integration, or a verified Vice City boot.


## v16.14-dev — VU0 Upper MAX/MINI
- Added standard MAX (`0x2B`) and MINI (`0x2F`) vector operations.
- Added broadcast MAXx/y/z/w (`0x10..0x13`) and MINIx/y/z/w (`0x14..0x17`).
- Comparisons preserve the chosen source bit pattern and follow the signed-bit ordering used by PCSX2 for ordinary finite values.
- Added synthetic tests for positive/negative values, all destination lanes, broadcast selection, and VF0 immutability.
- Full regression suite passed, including ASan/UBSan for the VU0 micro harness. No BIOS boot or Vice City execution is claimed.


## v16.15-dev — VU0 Upper ABS
- Added the special-format VU0 Upper ABS instruction (`ABS.dest fs,ft`).
- Decodes the fixed low 11-bit pattern `0x1FD`, reads `ft`, writes selected lanes to `fs`, and clears only the sign bit to preserve source payload bits.
- Honors destination lane masks and VF0 immutability.
- Added ASan/UBSan tests for all lanes, partial masks, positive/negative inputs, and VF0 protection.
- Full V16 regression suite passed. BIOS/kernel integration and verified Vice City boot remain outstanding.


## v16.16-dev — VU0 OPMSUB, conversions and ACC destinations
- Added OPMSUB.xyz with ACC post-decrement outer-product semantics and XYZ-only writes.
- Added ITOF0/4/12/15 and FTOI0/4/12/15 special-format conversions; integer interpretation is signed, FTOI truncates toward zero and saturates at signed 32-bit limits.
- Added ACC-destination ADD.A/SUB.A/MUL.A/MADD.A/MSUB.A and selected broadcast/Q/I scalar forms.
- Added synthetic regression tests for OPMSUB lane math, conversion scales and ACC writes.
- VU0 remains partial: not all Upper/Lower instructions, flag timing, pipeline hazards or exact hardware floating-point corner cases are implemented. BIOS/kernel integration and a verified Vice City boot remain outstanding.


## v16.17-dev — VU0 OPMULA
- Added the special-format OPMULA instruction. It writes the partial outer product to ACC.x/y/z using the documented rotated component pairs and leaves ACC.w unchanged.
- Added ASan/UBSan regression coverage for component mapping and W preservation.
- OPMULA is a partial outer-product step; OPMSUB remains the separate completion instruction. VU MAC/status flags and exact hardware floating-point behavior remain unmodeled.


## v16.18-dev — VU0 VCLIP and vector-transfer expansion
- Added Upper special-format VCLIPw: six signed clipping-plane comparisons are appended to the rolling 24-bit clip history using the documented CLIPw threshold and denormal handling.
- Added Lower MOVE.dest and MR32.dest vector transfers with per-lane masks and VF0 protection.
- Added Lower MFIR.dest (sign-extended VI to selected VF lanes) and MTIR (selected VF lane to VI).
- Added synthetic regression coverage for clip-history update, lane rotation, VI sign extension, lane masks and register writes.
- Full project regression suite passes with strict compiler diagnostics and ASan/UBSan on the VU0 micro harness.
- Still partial: most Lower operations (including FDIV/Q control, flag/control instructions and additional memory forms), several Upper scalar/broadcast forms, MAC/status flag generation, pipeline hazards/timing and exact VU floating-point corner cases remain incomplete. No BIOS/kernel boot or retail Vice City execution is claimed.

## v16.20-dev — retail static re-audit
- Re-translated the supplied Vice City `SLUS_205.52` ELF after the current translator changes.
- Result: 3,891 function spans, 18 callback roots, 8,000 strings, 93,294,027 generated C bytes in 68 translation units, and 0 unsupported static EE instruction entries in the generated report.
- This is static translation coverage only; it does not prove VU microprogram completeness, BIOS/kernel behavior, or successful game boot.


## v16.23-dev (work in progress)
- Added an independent VU1 architectural-state and memory module with 16 KiB micro/data memories.
- Added bounded VU1 microprogram loading and MPG payload loading, including `NUM=0` (256 quadwords) handling.
- Added ASan/UBSan VU1 loader regression coverage.
- VU1 instruction execution, pipeline, VIF1 command stream, DMA1 integration, and BIOS/kernel boot remain explicitly unimplemented.


## v16.24-dev — VU1 execution subset + VIF1/DMA1 runtime bridge
- Added a separate VU1 micro-interpreter subset on 16 KiB micro/data memories, including Upper arithmetic forms, selected Lower forms, EFU/P operations with WAITP/MFP, R-LFSR operations, XTOP/XITOP, I/E handling, XGKICK callback and strict unsupported-op traps.
- Added VIF1 stream parsing with MPG/MSCAL, selected UNPACK encodings (including V4-5), CL/WL, ROW/COL masking, DIRECT/DIRECTHL streaming, selected MMIO reads/writes and truncation checks.
- Added DMA1 normal and chain modes (REFE/CNT/NEXT/REF/REFS/CALL/RET/END), TTE/TIE support, checked memory access and VIF1 delivery.
- Integrated VIF1/DMA1 MMIO into generated runtime and added an end-to-end DMA1 -> VIF1 -> VU1 memory regression. Added VU1/VIF1/DMA1 ASan/UBSan harnesses.
- Verification is limited to the listed tested subsets. VU1 pipeline/timing and opcode coverage are incomplete; VIF1 stall/interrupt/path arbitration are incomplete; DMA1 DMAC D_STAT/INTC integration and timing/backpressure are incomplete. No full Vice City boot is claimed.


## v16.25-dev — guest-visible EE syscall table

- Replaced the host-only SetSyscall array with the PS2SDK EE kernel table at KSEG0 0x80011F80 (physical EE RAM offset 0x00011F80).
- Syscall dispatch reads the guest-visible entry each time; guest-side writes and SetSyscall updates therefore share one source of truth.
- SetSyscall writes invalidate cached FindAddress indexes when they create or remove a matching word.
- FindAddress excludes the kernel-reserved first MiB from KUSEG/uncached user scan windows while retaining KSEG0/KSEG1 visibility. Added regression coverage for the retail three-alias-plus-kernel-table lookup sequence and guest table patching.
- Synthetic regression/build coverage only; a complete Vice City title-screen boot is not yet verified.


## v16.26-dev — retail syscall and SIF bootstrap

- Made the EE syscall table use signed syscall indices and the real table bounds, including positive indices above 255 and negative kernel aliases.
- Added PS2SDK Copy/GetEntryAddress host implementations so copied OSD kernel stubs do not require a missing static function entry.
- Added SIF DMA status/submit/d-chain/register syscalls, bidirectional SIF DMA transfer support, OSD config accessors, and DMAC handler registration state.
- Expanded retail ELF disassembly diagnostics to include the dynamically copied kernel handlers, copy source blobs, and the next observed instruction-budget PC.
- The FindAddress kernel-table lookup now completes in the real Vice City trace; the next bootstrap services are being validated independently.


## v16.27-dev — emulate the retail OSD GetEntryAddress stub

- Corrected GetEntryAddress to search the six-entry OSD patch table copied to EE address 0x80076710, matching the retail MIPS routine at source address 0x00438F10.
- HLE syscall implementations now take precedence over guest-registered OSD stub pointers for Copy/GetEntryAddress, OSD config, SIF, and DMAC operations.
- Added regression coverage for copied OSD table lookup, negative syscall IDs, and HLE dispatch when the guest table contains copied stub addresses.


## v16.28-dev — IOP BIOS KSEG2 register window

- Added a read/write shadow for the IOP's 0xFFFE0000–0xFFFE0FFF KSEG2 hardware/cache-control window.
- The retail BIOS previously raised a DBE at 0xFFFE0140 during pre-EE initialization; the new IOP CPU regression test covers that exact address and verifies readback.


## v16.29-dev — concurrent EE/IOP execution

- The EE runtime now advances the IOP core concurrently at the PS2's 8:1 EE:IOP clock ratio (eight IOP instructions per 64 EE instructions).
- IOP DMA and EE-side SIF DMA service are processed during the interleaved steps, rather than only before and after the EE run.
- Added per-phase SMFLAG/MSFLAG diagnostics to verify the IOP readiness handshake.


## v16.30-dev — IOP RAM mirrors and SIF flag coherence

- Corrected the IOP physical map: the installed 2 MiB IOP RAM is mirrored through the 8 MiB physical window.
- Extended the EE IOP-RAM aperture and FindAddress indexing to all four 2 MiB mirror windows.
- Corrected SIF legacy MSFLAG/SMFLAG reads so they stay coherent with hardware register values written by EE and IOP.
- Added IOP CPU, SIF DMA, and FindAddress regression tests for mirror aliases and SIF flag synchronization.


## v16.31-dev — actual EE/IOP interleaving and IOP boot diagnostics

- Generated EE instructions now call the runtime tick when either the EE budget is active or IOP is initialized.
- The runtime tick advances eight IOP instructions per 64 EE instructions (8:1 clock ratio), including when the EE instruction budget is disabled.
- Interleaved IOP batches no longer emit per-batch summary logs. Pre/post phases report SMFLAG/MSFLAG and dump the IOP PC window plus key registers for boot-loop diagnosis.


## v16.32-dev — bounded interleaved DMA servicing

- Interleaved IOP execution now services IOP/EE SIF DMA once per eight-instruction IOP batch, matching the scheduler quantum while avoiding redundant per-instruction DMA scans.
- Added a one-time log confirming that the EE/IOP 8:1 scheduler is active.
