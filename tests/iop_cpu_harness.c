#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../vu0_micro/iop_cpu.h"
#include "../vu0_micro/sif.h"

static void put32(uint8_t *memory, uint32_t address, uint32_t value) {
    memcpy(memory + address, &value, sizeof(value));
}

static int sif_bus_read(void *opaque, uint32_t address,
                        unsigned width, uint32_t *value) {
    SIFState *sif = (SIFState *)opaque;
    if (!value || (width != 1u && width != 2u && width != 4u) ||
        address < SIF_IOP_REG_BASE ||
        address > SIF_IOP_REG_BASE + SIF_REG_BD6) return 0;
    uint32_t base = address & ~3u;
    uint32_t reg = sif_read_iop_reg(sif, base);
    unsigned shift = (address & 3u) * 8u;
    uint32_t mask = width == 4u ? UINT32_MAX :
        width == 2u ? 0xFFFFu : 0xFFu;
    *value = (reg >> shift) & mask;
    return 1;
}

static int sif_bus_write(void *opaque, uint32_t address,
                         unsigned width, uint32_t value) {
    SIFState *sif = (SIFState *)opaque;
    if ((width != 1u && width != 2u && width != 4u) ||
        address < SIF_IOP_REG_BASE ||
        address > SIF_IOP_REG_BASE + SIF_REG_BD6) return 0;
    uint32_t base = address & ~3u;
    uint32_t offset = base - SIF_IOP_REG_BASE;
    uint32_t old = sif_read_iop_reg(sif, base);
    unsigned shift = (address & 3u) * 8u;
    uint32_t lane_mask = width == 4u ? UINT32_MAX :
        width == 2u ? 0xFFFFu : 0xFFu;
    uint32_t written = (offset == SIF_REG_MSFLAG || offset == SIF_REG_SMFLAG)
        ? ((value & lane_mask) << shift)
        : ((old & ~(lane_mask << shift)) | ((value & lane_mask) << shift));
    return sif_write_iop_reg(sif, base, written) == SIF_OK;
}

static void test_arithmetic_memory_and_delay_slots(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x24080005u, /* addiu t0,zero,5 */
        0x24090007u, /* addiu t1,zero,7 */
        0x01095021u, /* addu t2,t0,t1 */
        0xAC0A0100u, /* sw t2,0x100(zero) */
        0x8C0B0100u, /* lw t3,0x100(zero) */
        0x00000000u, /* load delay slot */
        0x114B0002u, /* beq t2,t3,+2 */
        0x240C0009u, /* delay slot: addiu t4,zero,9 */
        0x240D0001u, /* skipped sequential instruction */
        0x240E0055u, /* branch target */
        0x3C188000u, /* lui t8,0x8000 */
        0x8F190100u, /* lw t9,0x100(t8), KSEG0 alias */
        0x00000000u  /* retire final load */
    };
    memcpy(ram, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0u);
    IOPRunResult run = iop_cpu_run(&cpu, 13u);
    assert(run.result == IOP_STEP_OK);
    assert(run.executed == 13u);
    assert(cpu.r[10] == 12u && cpu.r[11] == 12u);
    assert(cpu.r[12] == 9u);
    assert(cpu.r[13] == 0u);
    assert(cpu.r[14] == 0x55u);
    assert(cpu.r[25] == 12u);
    uint32_t stored = 0u;
    memcpy(&stored, ram + 0x100u, sizeof(stored));
    assert(stored == 12u);
    assert(cpu.r[0] == 0u);
}

static void test_r3000a_load_delay(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x24081234u, /* addiu t0,zero,0x1234 */
        0xAC080100u, /* sw t0,0x100(zero) */
        0x8C090100u, /* lw t1,0x100(zero) */
        0x01205021u, /* addu t2,t1,zero: must see old t1 */
        0x01205821u, /* addu t3,t1,zero: delayed value is now visible */
        0x8C090100u, /* lw t1,0x100(zero) */
        0x24090007u, /* addiu t1,zero,7: same-register write wins */
        0x01206021u  /* addu t4,t1,zero */
    };
    memcpy(ram + 0x0800u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x0800u);
    IOPRunResult run = iop_cpu_run(&cpu, sizeof(program) / sizeof(program[0]));
    assert(run.result == IOP_STEP_OK);
    assert(cpu.r[10] == 0u);
    assert(cpu.r[11] == 0x1234u);
    assert(cpu.r[12] == 7u);
}

typedef struct {
    unsigned count;
    uint32_t pc[4];
    uint32_t virtual_address[4];
    uint32_t physical_address[4];
    uint32_t value[4];
    uint32_t pointer[4];
    uint32_t end[4];
    unsigned width[4];
} IOPReadTraceCapture;

static void capture_iop_read(void *opaque, uint32_t pc,
                             uint32_t virtual_address,
                             uint32_t physical_address, unsigned width,
                             uint32_t value, const uint32_t *gpr) {
    IOPReadTraceCapture *capture = (IOPReadTraceCapture *)opaque;
    unsigned index = capture->count;
    assert(index < 4u);
    capture->pc[index] = pc;
    capture->virtual_address[index] = virtual_address;
    capture->physical_address[index] = physical_address;
    capture->width[index] = width;
    capture->value[index] = value;
    capture->pointer[index] = gpr[8];
    capture->end[index] = gpr[10];
    ++capture->count;
}

typedef struct {
    uint32_t count;
    uint32_t pc[4];
    uint32_t virtual_address[4];
    uint32_t physical_address[4];
    unsigned width[4];
    uint32_t value[4];
    uint32_t base[4];
    uint32_t t2[4];
} IOPWriteTraceCapture;

static void capture_iop_write(void *opaque, uint32_t pc,
                              uint32_t virtual_address,
                              uint32_t physical_address, unsigned width,
                              uint32_t value, const uint32_t *gpr) {
    IOPWriteTraceCapture *capture = (IOPWriteTraceCapture *)opaque;
    if (capture->count >= 4u) return;
    uint32_t index = capture->count;
    capture->pc[index] = pc;
    capture->virtual_address[index] = virtual_address;
    capture->physical_address[index] = physical_address;
    capture->width[index] = width;
    capture->value[index] = value;
    capture->base[index] = gpr[8];
    capture->t2[index] = gpr[10];
    ++capture->count;
}

static void test_bounded_iop_guest_data_write_trace(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    IOPWriteTraceCapture capture = {0};
    const uint32_t program[] = {
        0x3C088000u, /* lui t0,0x8000: KSEG0 pointer */
        0x25080004u, /* addiu t0,t0,4: low-memory word 4 */
        0x24091C60u, /* addiu t1,zero,0x1c60 */
        0xAD090000u, /* sw t1,0(t0) */
        0x25080054u, /* addiu t0,t0,0x54: word 0x58 */
        0x240A001Du, /* addiu t2,zero,0x1d */
        0xAD0A0000u, /* sw t2,0(t0) */
        0x00000000u
    };
    memcpy(ram + 0x1000u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_memory_write_trace(&cpu, capture_iop_write, &capture,
                                   0u, 0x80u, 2u);
    iop_cpu_set_pc(&cpu, 0x1000u);
    IOPRunResult run = iop_cpu_run(&cpu, 8u);
    assert(run.result == IOP_STEP_OK && run.executed == 8u);
    assert(capture.count == 2u);
    assert(capture.pc[0] == 0x100Cu && capture.pc[1] == 0x1018u);
    assert(capture.virtual_address[0] == 0x80000004u);
    assert(capture.virtual_address[1] == 0x80000058u);
    assert(capture.physical_address[0] == 0x04u);
    assert(capture.physical_address[1] == 0x58u);
    assert(capture.width[0] == 4u && capture.width[1] == 4u);
    assert(capture.value[0] == 0x1C60u && capture.value[1] == 0x1Du);
    assert(capture.base[0] == 0x80000004u);
    assert(capture.base[1] == 0x80000058u);
    assert(capture.t2[0] == 0u);
    assert(capture.t2[1] == 0x1Du);

    /* The event budget is strict; reset clears the count but preserves the callback. */
    put32(ram, 0x1020u, 0xAD090000u);
    cpu.r[8] = 0x80000004u;
    cpu.r[9] = 0x55u;
    iop_cpu_set_pc(&cpu, 0x1020u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(capture.count == 2u);
    assert(cpu.memory_write_trace_count == 2u);
    iop_cpu_reset(&cpu);
    assert(cpu.memory_write_trace_count == 0u);
    assert(cpu.memory_write_trace == capture_iop_write);

    /* The retail LOADCORE watch uses a higher IOP RAM window (0x500..0x600). */
    {
        const uint32_t code_program[] = {
            0x3C088000u, /* lui t0,0x8000 */
            0x35080520u, /* ori t0,t0,0x0520: LOADCORE code window */
            0x24091234u, /* addiu t1,zero,0x1234 */
            0xAD090000u  /* sw t1,0(t0) */
        };
        memset(&capture, 0, sizeof(capture));
        memcpy(ram + 0x1100u, code_program, sizeof(code_program));
        iop_cpu_set_memory_write_trace(&cpu, capture_iop_write, &capture,
                                       0x500u, 0x600u, 1u);
        iop_cpu_set_pc(&cpu, 0x1100u);
        run = iop_cpu_run(&cpu, 4u);
        assert(run.result == IOP_STEP_OK && run.executed == 4u);
        assert(capture.count == 1u);
        assert(capture.pc[0] == 0x110Cu);
        assert(capture.virtual_address[0] == 0x80000520u);
        assert(capture.physical_address[0] == 0x520u);
        assert(capture.width[0] == 4u && capture.value[0] == 0x1234u);
        assert(cpu.memory_write_trace_count == 1u);
        uint32_t code_word = 0u;
        memcpy(&code_word, ram + 0x520u, sizeof(code_word));
        assert(code_word == 0x1234u);
    }
}

static void test_bounded_iop_guest_data_read_trace(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    IOPReadTraceCapture capture = {0};
    const uint32_t program[] = {
        0x3C088000u, /* lui t0,0x8000: pointer in KSEG0 */
        0x35080100u, /* ori t0,t0,0x0100 */
        0x3C0A8000u, /* lui t2,0x8000: exclusive end pointer */
        0x354A0104u, /* ori t2,t2,0x0104 */
        0x91090000u, /* lbu t1,0(t0) */
        0x25080001u, /* addiu t0,t0,1: load-delay slot */
        0x91090000u, /* lbu t1,0(t0) */
        0x25080001u, /* addiu t0,t0,1 */
        0x00000000u  /* retire final load */
    };
    memcpy(ram + 0x1000u, program, sizeof(program));
    ram[0x100u] = 0x41u;
    ram[0x101u] = 0x42u;
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_memory_read_trace(&cpu, capture_iop_read, &capture,
                                  0x100u, 0x104u, 2u);
    iop_cpu_set_pc(&cpu, 0x1000u);
    IOPRunResult run = iop_cpu_run(&cpu, 9u);
    assert(run.result == IOP_STEP_OK && run.executed == 9u);
    assert(capture.count == 2u);
    assert(capture.pc[0] == 0x1010u && capture.pc[1] == 0x1018u);
    assert(capture.virtual_address[0] == 0x80000100u);
    assert(capture.virtual_address[1] == 0x80000101u);
    assert(capture.physical_address[0] == 0x100u);
    assert(capture.physical_address[1] == 0x101u);
    assert(capture.width[0] == 1u && capture.width[1] == 1u);
    assert(capture.value[0] == 0x41u && capture.value[1] == 0x42u);
    assert(capture.pointer[0] == 0x80000100u);
    assert(capture.pointer[1] == 0x80000101u);
    assert(capture.end[0] == 0x80000104u && capture.end[1] == 0x80000104u);

    /* The event budget is strict: a third in-range read is not emitted. */
    put32(ram, 0x1024u, 0x91090000u);
    put32(ram, 0x1028u, 0x00000000u);
    cpu.r[8] = 0x80000102u;
    iop_cpu_set_pc(&cpu, 0x1024u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(capture.count == 2u);
    iop_cpu_reset(&cpu);
    assert(cpu.memory_read_trace_count == 0u);
    assert(cpu.memory_read_trace == capture_iop_read);
}

static void test_unmodeled_iop_mmio_shadow(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x3C08BF80u, /* lui t0,0xBF80: KSEG1 IOP MMIO base */
        0x8D091450u, /* lw t1,0x1450(t0): ICFG bit3=0 selects PS2 IOPBOOT path */
        0x3C0A1234u, /* lui t2,0x1234 */
        0x354A5678u, /* ori t2,t2,0x5678 */
        0xAD0A1450u, /* sw t2,0x1450(t0): shadow register write */
        0x8D0B1450u, /* lw t3,0x1450(t0): read back shadowed value */
        0x8D0C2070u, /* lw t4,0x2070(t0): second IOP hardware page */
        0xAD0A2070u, /* sw t2,0x2070(t0): shadow register write */
        0x8D0D2070u, /* lw t5,0x2070(t0): read back shadowed value */
        0x00000000u  /* retire final load */
    };
    memcpy(ram + 0x1000u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x1000u);
    for (unsigned i = 0; i < sizeof(program) / sizeof(program[0]); ++i)
        assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(cpu.r[9] == 0u);
    assert(cpu.r[11] == 0x12345678u);
    assert(cpu.r[12] == 0u);
    assert(cpu.r[13] == 0x12345678u);
}

static void test_iop_kseg2_cache_control_shadow(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x3C08FFFEu, /* lui t0,0xFFFE */
        0x35080140u, /* ori t0,t0,0x0140 */
        0x3C091234u, /* lui t1,0x1234 */
        0x35295678u, /* ori t1,t1,0x5678 */
        0xAD090000u, /* sw t1,0(t0): IOP cache-control/MMIO window */
        0x8D0A0000u, /* lw t2,0(t0): read back the shadowed value */
        0x00000000u  /* retire final load */
    };
    memcpy(ram + 0x1800u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x1800u);
    IOPRunResult run = iop_cpu_run(&cpu, 7u);
    assert(run.result == IOP_STEP_OK && run.executed == 7u);
    assert(cpu.r[10] == 0x12345678u);
    assert(cpu.last_exception == 0u);
}

static void test_iop_scratchpad_mapping(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x3C08FFFEu, /* lui t0,0xfffe */
        0x35080140u, /* ori t0,t0,0x0140 */
        0x3C091F80u, /* lui t1,0x1f80 */
        0x35290400u, /* ori t1,t1,0x0400 */
        0xAD090000u, /* sw t1,0(t0): scratchpad mapping register */
        0x8D0A0000u, /* lw t2,0(t0) */
        0x00000000u, /* load delay slot */
        0xAC0A0100u, /* sw t2,0x0100(zero) */

        0x3C08FFFEu, /* lui t0,0xfffe */
        0x35080144u, /* ori t0,t0,0x0144 */
        0x3C091F80u, /* lui t1,0x1f80 */
        0x35290000u, /* ori t1,t1,0 */
        0xAD090000u, /* sw t1,0(t0): second scratchpad mapping register */
        0x8D0A0000u, /* lw t2,0(t0) */
        0x00000000u, /* load delay slot */
        0xAC0A0114u, /* sw t2,0x0114(zero) */

        0x3C081F80u, /* lui t0,0x1f80 */
        0x35080000u, /* ori t0,t0,0 */
        0x3C091234u, /* lui t1,0x1234 */
        0x35295678u, /* ori t1,t1,0x5678 */
        0xAD090000u, /* sw t1,0(t0): scratchpad bank 0 */
        0x8D0A0000u, /* lw t2,0(t0) */
        0x00000000u, /* load delay slot */
        0xAC0A0104u, /* sw t2,0x0104(zero) */

        0x3C081F80u, /* lui t0,0x1f80 */
        0x35080400u, /* ori t0,t0,0x0400 */
        0x3C09CAFEu, /* lui t1,0xcafe */
        0x3529BABEu, /* ori t1,t1,0xbabe */
        0xAD090000u, /* sw t1,0(t0): scratchpad bank 1 */
        0x8D0A0000u, /* lw t2,0(t0) */
        0x00000000u, /* load delay slot */
        0xAC0A0108u, /* sw t2,0x0108(zero) */

        0x3C08BF80u, /* lui t0,0xbf80 */
        0x35080400u, /* ori t0,t0,0x0400 */
        0x8D0A0000u, /* lw t2,0(t0): KSEG1 alias */
        0x00000000u, /* load delay slot */
        0xAC0A010Cu, /* sw t2,0x010c(zero) */

        0x3C089F80u, /* lui t0,0x9f80 */
        0x35080400u, /* ori t0,t0,0x0400 */
        0x8D0A0000u, /* lw t2,0(t0): KSEG0 alias */
        0x00000000u, /* load delay slot */
        0xAC0A0110u  /* sw t2,0x0110(zero) */
    };
    memcpy(ram + 0x1C00u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x1C00u);
    IOPRunResult run = iop_cpu_run(&cpu, sizeof(program) / sizeof(program[0]));
    assert(run.result == IOP_STEP_OK);
    assert(run.executed == sizeof(program) / sizeof(program[0]));
    assert(cpu.last_exception == 0u);
    uint32_t value = 0u;
    memcpy(&value, ram + 0x100u, sizeof(value));
    assert(value == 0x1F800400u);
    memcpy(&value, ram + 0x104u, sizeof(value));
    assert(value == 0x12345678u);
    memcpy(&value, ram + 0x108u, sizeof(value));
    assert(value == 0xCAFEBABEu);
    memcpy(&value, ram + 0x10Cu, sizeof(value));
    assert(value == 0xCAFEBABEu);
    memcpy(&value, ram + 0x110u, sizeof(value));
    assert(value == 0xCAFEBABEu);
    memcpy(&value, ram + 0x114u, sizeof(value));
    assert(value == 0x1F800000u);
}

static void test_iop_kseg1_internal_irq_register(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x3C08BF80u, /* lui t0,0xbf80 */
        0x35081070u, /* ori t0,t0,0x1070: I_STAT through KSEG1 */
        0x8D090000u, /* lw t1,0(t0) */
        0x00000000u, /* load delay slot */
        0xAC090100u  /* sw t1,0x0100(zero) */
    };
    memcpy(ram + 0x1E00u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_irq(&cpu, 0x10u);
    iop_cpu_set_pc(&cpu, 0x1E00u);
    IOPRunResult run = iop_cpu_run(&cpu, 5u);
    assert(run.result == IOP_STEP_OK && run.executed == 5u);
    uint32_t value = 0u;
    memcpy(&value, ram + 0x100u, sizeof(value));
    assert(value == 0x10u);
}

static void test_iop_instruction_vs_data_bus_errors(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t load_program[] = {
        0x3C088080u, /* lui t0,0x8080: physical 0x00800000, beyond mirror aperture */
        0x8D090000u  /* lw t1,0(t0): data bus error */
    };
    memcpy(ram + 0x1B00u, load_program, sizeof(load_program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x1B00u);
    IOPRunResult load_run = iop_cpu_run(&cpu, 2u);
    assert(load_run.result == IOP_STEP_EXCEPTION);
    assert(load_run.executed == 1u);
    assert(cpu.last_exception == 7u); /* DBE for a failed data load */
    assert(cpu.last_bad_vaddr == 0x80800000u);

    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x80800000u);
    IOPRunResult fetch_run = iop_cpu_run(&cpu, 1u);
    assert(fetch_run.result == IOP_STEP_EXCEPTION);
    assert(fetch_run.executed == 0u);
    assert(cpu.last_exception == 6u); /* IBE for a failed instruction fetch */
    assert(cpu.last_bad_vaddr == 0x80800000u);
}

static void test_iop_bios_stack_top_mirror(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t store_ra = 0xAFBF0078u; /* sw ra,0x78(sp), BIOS reset stack frame */
    memcpy(ram + 0x1000u, &store_ra, sizeof(store_ra));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    cpu.r[29] = 0x00200000u; /* BIOS stack top is the first RAM mirror boundary. */
    cpu.r[31] = 0xBFC4A454u;
    iop_cpu_set_pc(&cpu, 0x1000u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    uint32_t saved_ra = 0u;
    memcpy(&saved_ra, ram + 0x78u, sizeof(saved_ra));
    assert(saved_ra == 0xBFC4A454u);
    assert(cpu.last_exception == 0u);
}

static void test_iop_ram_mirrors(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    const uint32_t program[] = {
        0x3C080020u, /* lui t0,0x0020: mirror 1 */
        0x240955AAu, /* addiu t1,zero,0x55aa */
        0xAD090000u, /* sw t1,0(t0): writes RAM[0] */
        0x3C0A0040u, /* lui t2,0x0040: mirror 2 */
        0x8D4B0000u, /* lw t3,0(t2): reads RAM[0] */
        0x3C0C0060u, /* lui t4,0x0060: mirror 3 */
        0xAD890000u, /* sw t1,0(t4): writes RAM[0] */
        0x3C0E0080u, /* lui t6,0x0080: first address beyond mirrors */
        0x8DCD0000u  /* lw t5,0(t6): must raise DBE */
    };
    memcpy(ram + 0x1A00u, program, sizeof(program));
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x1A00u);
    IOPRunResult run = iop_cpu_run(&cpu, sizeof(program) / sizeof(program[0]));
    assert(run.result == IOP_STEP_EXCEPTION);
    assert(run.executed == 8u);
    assert(cpu.r[11] == 0x55AAu);
    assert(cpu.last_exception == 7u);
    assert(cpu.last_bad_vaddr == 0x00800000u);
    uint32_t value = 0u;
    memcpy(&value, ram, sizeof(value));
    assert(value == 0x55AAu);
}

static void test_bios_reset_vector_alias(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    uint8_t bios[4] = {0};
    IOPCPU cpu;
    const uint32_t instruction = 0x2408002Au; /* addiu t0,zero,42 */
    memcpy(bios, &instruction, sizeof(instruction));
    iop_cpu_init(&cpu, ram, sizeof(ram), bios, sizeof(bios), NULL);
    assert(cpu.pc == IOP_RESET_VECTOR);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(cpu.r[8] == 42u);
    iop_cpu_set_pc(&cpu, 0x9FC00000u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(cpu.r[8] == 42u);
}

static void test_iop_reset_cp0_and_boot_exception_vector(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    uint8_t bios[0x184] = {0};
    IOPCPU cpu;
    const uint32_t handler = 0x2408002Au; /* addiu t0,zero,42 */
    memcpy(bios + 0x180u, &handler, sizeof(handler));
    iop_cpu_init(&cpu, ram, sizeof(ram), bios, sizeof(bios), NULL);
    assert(cpu.cp0[12] == 0x10D00000u);
    assert(cpu.cp0[15] == 0x0000001Fu);
    put32(ram, 0x1000u, 0x0000000Cu); /* syscall */
    iop_cpu_set_pc(&cpu, 0x1000u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_EXCEPTION);
    assert(cpu.pc == IOP_BEV_EXCEPTION_VECTOR);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(cpu.r[8] == 42u);
}

static void test_exception_in_delay_slot(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    put32(ram, 0x1000u, 0x10000001u); /* beq zero,zero,+1 */
    put32(ram, 0x1004u, 0x0000000Cu); /* syscall in branch delay slot */
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    cpu.cp0[12] &= ~(1u << 22); /* Force the normal RAM exception vector. */
    iop_cpu_set_pc(&cpu, 0x1000u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(iop_cpu_step(&cpu) == IOP_STEP_EXCEPTION);
    assert(cpu.last_exception == 8u);
    assert(cpu.cp0[14] == 0x1000u);
    assert((cpu.cp0[13] & 0x80000000u) != 0u);
    assert(((cpu.cp0[13] >> 2) & 31u) == 8u);
    assert(cpu.pc == IOP_EXCEPTION_VECTOR);
}

static void test_signed_overflow_exception(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    put32(ram, 0x2000u, 0x3C087FFFu); /* lui t0,0x7fff */
    put32(ram, 0x2004u, 0x3508FFFFu); /* ori t0,t0,0xffff */
    put32(ram, 0x2008u, 0x21090001u); /* addi t1,t0,1 -> overflow */
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x2000u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(iop_cpu_step(&cpu) == IOP_STEP_EXCEPTION);
    assert(cpu.last_exception == 12u);
    assert(cpu.cp0[14] == 0x2008u);
}

static void test_sif_control_register_fixed_bits(void) {
    SIFState sif;
    sif_init(&sif);
    const uint32_t ee_ctrl = SIF_EE_REG_BASE + SIF_REG_CTRL;
    const uint32_t iop_ctrl = SIF_IOP_REG_BASE + SIF_REG_CTRL;
    const uint32_t known_mask = 0xF0000102u;

    assert(sif_read_iop_reg(&sif, iop_ctrl) == 0xF0000002u);
    assert(sif_read_ee_reg(&sif, ee_ctrl) == 0xF0000102u);

    assert(sif_write_iop_reg(&sif, iop_ctrl, 0x12345678u) == SIF_OK);
    assert((sif_read_iop_reg(&sif, iop_ctrl) & known_mask) == 0xF0000002u);
    assert((sif_read_ee_reg(&sif, ee_ctrl) & known_mask) == 0xF0000102u);

    assert(sif_write_ee_reg(&sif, ee_ctrl, 0x87654321u) == SIF_OK);
    assert((sif_read_iop_reg(&sif, iop_ctrl) & known_mask) == 0xF0000002u);
    assert((sif_read_ee_reg(&sif, ee_ctrl) & known_mask) == 0xF0000102u);

    /* Exercise the actual IOP load path, not only the SIF helper. */
    {
        uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
        IOPCPU cpu;
        IOPBus bus;
        sif_init(&sif);
        bus.opaque = &sif;
        bus.read = sif_bus_read;
        bus.write = sif_bus_write;
        const uint32_t program[] = {
            0x3C081D00u, /* lui t0,0x1d00 */
            0x35080040u, /* ori t0,t0,0x0040: SIF_CTRL */
            0x8D090000u, /* lw t1,0(t0) */
            0x00000000u, /* load delay slot */
            0xAC090100u  /* sw t1,0x0100(zero) */
        };
        memcpy(ram + 0x2000u, program, sizeof(program));
        iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, &bus);
        iop_cpu_set_pc(&cpu, 0x2000u);
        IOPRunResult run = iop_cpu_run(&cpu, 5u);
        assert(run.result == IOP_STEP_OK && run.executed == 5u);
        uint32_t observed = 0u;
        memcpy(&observed, ram + 0x100u, sizeof(observed));
        assert(observed == 0xF0000002u);
    }
}

static void test_iop_kseg1_sif_bus_aliases(void) {
    SIFState sif;
    IOPCPU cpu;
    IOPBus bus;
    sif_init(&sif);
    bus.opaque = &sif;
    bus.read = sif_bus_read;
    bus.write = sif_bus_write;

    /* KSEG1 aliases must be normalized before the attached SIF bus callback. */
    const uint32_t program[] = {
        0x3C08BD00u, /* lui t0,0xbd00 */
        0x35080040u, /* ori t0,t0,0x0040: SIF_CTRL through KSEG1 */
        0x8D090000u, /* lw t1,0(t0) */
        0x00000000u, /* load delay slot */
        0xAC090100u, /* sw t1,0x0100(zero) */
        0x2508FFF0u, /* addiu t0,t0,-16: SIF_SMFLAG at 0xBD000030 */
        0x24091234u, /* addiu t1,zero,0x1234 */
        0xAD090000u  /* sw t1,0(t0): write SIF_SMFLAG through KSEG1 */
    };
    memcpy(sif.iop_ram + 0x1300u, program, sizeof(program));
    iop_cpu_init(&cpu, sif.iop_ram, sizeof(sif.iop_ram), NULL, 0u, &bus);
    iop_cpu_set_pc(&cpu, 0x1300u);
    IOPRunResult run = iop_cpu_run(&cpu, sizeof(program) / sizeof(program[0]));
    assert(run.result == IOP_STEP_OK);
    assert(run.executed == sizeof(program) / sizeof(program[0]));

    uint32_t observed = 0u;
    memcpy(&observed, sif.iop_ram + 0x100u, sizeof(observed));
    assert(observed == 0xF0000002u);
    assert(sif_read_ee_reg(&sif, SIF_EE_REG_BASE + SIF_REG_SMFLAG) == 0x1234u);
}

static void test_iop_cpu_sif_mailbox(void) {
    SIFState sif;
    IOPCPU cpu;
    IOPBus bus;
    sif_init(&sif);
    bus.opaque = &sif;
    bus.read = sif_bus_read;
    bus.write = sif_bus_write;

    /* IOP program: t0=1D000030 (SMFLAG), t1=0x1234, sw t1,0(t0). */
    put32(sif.iop_ram, 0x1000u, 0x3C081D00u);
    put32(sif.iop_ram, 0x1004u, 0x35080030u);
    put32(sif.iop_ram, 0x1008u, 0x34091234u);
    put32(sif.iop_ram, 0x100Cu, 0xAD090000u);
    iop_cpu_init(&cpu, sif.iop_ram, sizeof(sif.iop_ram), NULL, 0u, &bus);
    iop_cpu_set_pc(&cpu, 0x1000u);
    IOPRunResult run = iop_cpu_run(&cpu, 4u);
    assert(run.result == IOP_STEP_OK && run.executed == 4u);
    assert(sif_read_ee_reg(&sif, SIF_EE_REG_BASE + SIF_REG_SMFLAG) == 0x1234u);

    /* Byte and halfword writes must only set their addressed flag lanes. */
    sif_init(&sif);
    put32(sif.iop_ram, 0x1100u, 0x3C081D00u);
    put32(sif.iop_ram, 0x1104u, 0x35080030u);
    put32(sif.iop_ram, 0x1108u, 0x2409007Bu);
    put32(sif.iop_ram, 0x110Cu, 0xA1090001u); /* sb t1,1(t0) */
    iop_cpu_init(&cpu, sif.iop_ram, sizeof(sif.iop_ram), NULL, 0u, &bus);
    iop_cpu_set_pc(&cpu, 0x1100u);
    run = iop_cpu_run(&cpu, 4u);
    assert(run.result == IOP_STEP_OK);
    assert(sif_read_ee_reg(&sif, SIF_EE_REG_BASE + SIF_REG_SMFLAG) == 0x00007B00u);

    sif_init(&sif);
    put32(sif.iop_ram, 0x1200u, 0x3C081D00u);
    put32(sif.iop_ram, 0x1204u, 0x35080030u);
    put32(sif.iop_ram, 0x1208u, 0x34091234u);
    put32(sif.iop_ram, 0x120Cu, 0xA5090002u); /* sh t1,2(t0) */
    iop_cpu_init(&cpu, sif.iop_ram, sizeof(sif.iop_ram), NULL, 0u, &bus);
    iop_cpu_set_pc(&cpu, 0x1200u);
    run = iop_cpu_run(&cpu, 4u);
    assert(run.result == IOP_STEP_OK);
    assert(sif_read_ee_reg(&sif, SIF_EE_REG_BASE + SIF_REG_SMFLAG) == 0x12340000u);
}


static void test_iop_interrupt_delivery_and_timer_compare(void) {
    uint8_t ram[IOP_RAM_DEFAULT_SIZE] = {0};
    IOPCPU cpu;
    put32(ram, 0x3000u, 0x00000000u);
    put32(ram, 0x3004u, 0x00000000u);
    iop_cpu_init(&cpu, ram, sizeof(ram), NULL, 0u, NULL);
    iop_cpu_set_pc(&cpu, 0x3000u);
    cpu.i_ctrl = 1u;
    cpu.i_mask = 1u << 4;
    cpu.cp0[12] = (1u << 0) | (1u << 10); /* IEc + IM2 */
    iop_cpu_set_irq(&cpu, 1u << 4);
    assert((cpu.cp0[13] & (1u << 10)) != 0u);
    assert(iop_cpu_step(&cpu) == IOP_STEP_EXCEPTION);
    assert(cpu.last_exception == 0u);
    assert(cpu.cp0[14] == 0x3000u);
    assert((cpu.cp0[13] & (1u << 10)) != 0u);
    assert(cpu.pc == IOP_EXCEPTION_VECTOR);

    /* Timer0 compare after two IOP instruction ticks raises IRQ4. */
    iop_cpu_reset(&cpu);
    iop_cpu_set_pc(&cpu, 0x3000u);
    cpu.timer_target[0] = 2u;
    cpu.timer_mode[0] = (1u << 4) | (1u << 10); /* compare IRQ + IRQ enable */
    cpu.i_ctrl = 1u;
    cpu.i_mask = 1u << 4;
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(iop_cpu_step(&cpu) == IOP_STEP_OK);
    assert(cpu.timer_count[0] == 2u);
    assert((cpu.timer_mode[0] & (1u << 11)) != 0u);
    assert((cpu.i_stat & (1u << 4)) != 0u);
    assert((cpu.cp0[13] & (1u << 10)) != 0u);
}

int main(void) {
    test_arithmetic_memory_and_delay_slots();
    test_r3000a_load_delay();
    test_bounded_iop_guest_data_read_trace();
    test_bounded_iop_guest_data_write_trace();
    test_unmodeled_iop_mmio_shadow();
    test_iop_scratchpad_mapping();
    test_iop_kseg1_internal_irq_register();
    test_iop_kseg2_cache_control_shadow();
    test_iop_instruction_vs_data_bus_errors();
    test_iop_bios_stack_top_mirror();
    test_iop_ram_mirrors();
    test_bios_reset_vector_alias();
    test_iop_reset_cp0_and_boot_exception_vector();
    test_exception_in_delay_slot();
    test_signed_overflow_exception();
    test_sif_control_register_fixed_bits();
    test_iop_kseg1_sif_bus_aliases();
    test_iop_cpu_sif_mailbox();
    test_iop_interrupt_delivery_and_timer_compare();
    puts("IOP R3000A + SIF integration tests: PASS");
    return 0;
}
