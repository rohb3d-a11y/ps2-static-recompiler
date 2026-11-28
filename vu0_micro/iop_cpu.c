#include "iop_cpu.h"

#include <limits.h>
#include <string.h>

enum {
    IOP_EXC_INT = 0,
    IOP_EXC_ADEL = 4,
    IOP_EXC_ADES = 5,
    IOP_EXC_SYS = 8,
    IOP_EXC_BP = 9,
    IOP_EXC_RI = 10,
    IOP_EXC_OV = 12,
    IOP_EXC_DBE = 7,
    IOP_EXC_IBE = 6
};

#define IOP_STATUS_BEV (1u << 22)
#define IOP_CAUSE_BD   (1u << 31)

static uint32_t sign_extend16(uint32_t value) {
    return (uint32_t)(int32_t)(int16_t)(uint16_t)value;
}

static uint32_t reg_read(const IOPCPU *cpu, unsigned index) {
    return index == 0u ? 0u : cpu->r[index & 31u];
}

static void reg_write(IOPCPU *cpu, unsigned index, uint32_t value) {
    if (index != 0u) {
        cpu->r[index & 31u] = value;
        cpu->instruction_write_reg = (uint8_t)(index & 31u);
    }
}

static void schedule_load(IOPCPU *cpu, unsigned index, uint32_t value) {
    if (index == 0u) return;
    cpu->load_delay_reg = (uint8_t)(index & 31u);
    cpu->load_delay_value = value;
    cpu->load_delay_pending = 1u;
}

static int iop_physical(const IOPCPU *cpu, uint32_t address, uint32_t *physical) {
    if (!cpu || !physical) return 0;
    if (address >= 0x80000000u && address < 0xC0000000u)
        address &= 0x1FFFFFFFu;

    /* Retail IOP RAM is mirrored through the first 8 MiB physical
       aperture. A 2 MiB device therefore repeats at 0x00000000,
       0x00200000, 0x00400000 and 0x00600000. Normalize these RAM
       mirrors before device decoding; 0x00800000 remains unmapped.
       The separate 0x1C000000 EE-side IOP window is handled by the SIF bus. */
    if (cpu->ram && cpu->ram_size != 0u &&
        (cpu->ram_size & (cpu->ram_size - 1u)) == 0u &&
        address < 0x00800000u) {
        *physical = address & (uint32_t)(cpu->ram_size - 1u);
        return 1;
    }
    if (address < 0x20000000u) {
        *physical = address;
        return 1;
    }
    return 0;
}


#define IOP_I_STAT 0x1F801070u
#define IOP_I_MASK 0x1F801074u
#define IOP_I_CTRL 0x1F801078u
#define IOP_CAUSE_IP2 (1u << 10)
#define IOP_STATUS_IE (1u << 0)
#define IOP_STATUS_IM2 (1u << 10)

static uint32_t width_mask(unsigned width) {
    return width == 1u ? 0xFFu : width == 2u ? 0xFFFFu : UINT32_MAX;
}

static uint32_t lane_read(uint32_t reg, uint32_t address, unsigned width) {
    return (reg >> ((address & 3u) * 8u)) & width_mask(width);
}

static uint32_t lane_write(uint32_t old, uint32_t address,
                           unsigned width, uint32_t value) {
    unsigned shift = (address & 3u) * 8u;
    uint32_t mask = width_mask(width) << shift;
    return (old & ~mask) | ((value << shift) & mask);
}

static void iop_update_irq(IOPCPU *cpu) {
    if (!cpu) return;
    if ((cpu->i_ctrl & 1u) && (cpu->i_stat & cpu->i_mask))
        cpu->cp0[13] |= IOP_CAUSE_IP2;
    else
        cpu->cp0[13] &= ~IOP_CAUSE_IP2;
}

void iop_cpu_set_irq(IOPCPU *cpu, uint32_t sources) {
    if (!cpu) return;
    cpu->i_stat |= sources;
    iop_update_irq(cpu);
}

static int iop_timer_location(uint32_t address, unsigned *timer, unsigned *reg) {
    uint32_t base = 0u;
    unsigned index = 0u;
    if (address >= 0x1F801100u && address < 0x1F801130u) {
        uint32_t relative = address - 0x1F801100u;
        index = relative / 0x10u;
        base = 0x1F801100u + index * 0x10u;
    } else if (address >= 0x1F801480u && address < 0x1F8014B0u) {
        uint32_t relative = address - 0x1F801480u;
        index = 3u + relative / 0x10u;
        base = 0x1F801480u + (index - 3u) * 0x10u;
    } else return 0;

    uint32_t offset = (address - base) & ~3u;
    if (offset != 0u && offset != 4u && offset != 8u) return 0;
    if (timer) *timer = index;
    if (reg) *reg = offset / 4u;
    return 1;
}

static int iop_internal_read(IOPCPU *cpu, uint32_t address,
                             unsigned width, uint32_t *value) {
    uint32_t base = address & ~3u;
    if (address >= 0x1F800000u && address < 0x1F800800u &&
        (uint64_t)(address - 0x1F800000u) + width <= sizeof(cpu->scratchpad)) {
        *value = 0u;
        memcpy(value, cpu->scratchpad + (address - 0x1F800000u), width);
        return 1;
    }
    if (base >= 0xFFFE0000u && base < 0xFFFE1000u) {
        uint32_t reg = 0u;
        memcpy(&reg, cpu->sys_shadow + (base - 0xFFFE0000u), sizeof(reg));
        *value = lane_read(reg, address, width);
        return 1;
    }
    if (base == IOP_I_STAT || base == IOP_I_MASK || base == IOP_I_CTRL) {
        uint32_t reg = base == IOP_I_STAT ? cpu->i_stat :
                       base == IOP_I_MASK ? cpu->i_mask : cpu->i_ctrl;
        *value = lane_read(reg, address, width);
        if (base == IOP_I_CTRL) {
            cpu->i_ctrl &= ~1u; /* Reading I_CTRL disables global IOP IRQs. */
            iop_update_irq(cpu);
        }
        return 1;
    }

    unsigned timer = 0u, reg = 0u;
    if (!iop_timer_location(address, &timer, &reg)) return 0;
    uint32_t stored = reg == 0u ? cpu->timer_count[timer] :
                      reg == 1u ? cpu->timer_mode[timer] :
                                  cpu->timer_target[timer];
    *value = lane_read(stored, address, width);
    if (reg == 1u) cpu->timer_mode[timer] &= ~((1u << 11) | (1u << 12));
    if (timer < 3u && width == 4u) *value &= 0xFFFFu;
    return 1;
}

static int iop_internal_write(IOPCPU *cpu, uint32_t address,
                              unsigned width, uint32_t value) {
    uint32_t base = address & ~3u;
    unsigned shift = (address & 3u) * 8u;
    uint32_t lane = (value & width_mask(width)) << shift;

    if (address >= 0x1F800000u && address < 0x1F800800u &&
        (uint64_t)(address - 0x1F800000u) + width <= sizeof(cpu->scratchpad)) {
        memcpy(cpu->scratchpad + (address - 0x1F800000u), &value, width);
        return 1;
    }
    if (base >= 0xFFFE0000u && base < 0xFFFE1000u) {
        uint32_t old = 0u;
        uint32_t merged = 0u;
        size_t offset = (size_t)(base - 0xFFFE0000u);
        memcpy(&old, cpu->sys_shadow + offset, sizeof(old));
        merged = lane_write(old, address, width, value);
        memcpy(cpu->sys_shadow + offset, &merged, sizeof(merged));
        return 1;
    }
    if (base == IOP_I_STAT) {
        uint32_t mask = width_mask(width) << shift;
        cpu->i_stat &= ~(mask & ~lane); /* 0 acknowledges; 1 leaves unchanged. */
        iop_update_irq(cpu);
        return 1;
    }
    if (base == IOP_I_MASK) {
        cpu->i_mask = lane_write(cpu->i_mask, address, width, value);
        iop_update_irq(cpu);
        return 1;
    }
    if (base == IOP_I_CTRL) {
        cpu->i_ctrl = lane_write(cpu->i_ctrl, address, width, value) & 1u;
        iop_update_irq(cpu);
        return 1;
    }

    unsigned timer = 0u, reg = 0u;
    if (!iop_timer_location(address, &timer, &reg)) return 0;
    uint32_t old = reg == 0u ? cpu->timer_count[timer] :
                   reg == 1u ? cpu->timer_mode[timer] :
                               cpu->timer_target[timer];
    uint32_t merged = lane_write(old, address, width, value);
    uint32_t timer_mask = timer < 3u ? 0xFFFFu : UINT32_MAX;
    if (reg == 0u) {
        cpu->timer_count[timer] = merged & timer_mask;
    } else if (reg == 1u) {
        /* Mode writes reset the counter and set the readable IRQ-enable bit. */
        cpu->timer_count[timer] = 0u;
        cpu->timer_mode[timer] = (merged & 0x000067FFu) | (1u << 10);
    } else {
        cpu->timer_target[timer] = merged & timer_mask;
        if ((cpu->timer_mode[timer] & (1u << 7)) == 0u)
            cpu->timer_mode[timer] |= 1u << 10;
    }
    return 1;
}

static void iop_tick_timers(IOPCPU *cpu) {
    for (unsigned timer = 0; timer < 6u; ++timer) {
        uint32_t mode = cpu->timer_mode[timer];
        if (mode & (1u << 8)) continue; /* External pixel/HBLANK clock not modeled. */
        unsigned divider = 1u;
        if (timer == 2u && (mode & (1u << 9))) divider = 8u;
        if (timer >= 4u) {
            unsigned prescale = (mode >> 13) & 3u;
            static const unsigned divisors[4] = {1u, 8u, 16u, 256u};
            divider = divisors[prescale];
        }
        if (divider > 1u && (cpu->cycles % divider) != 0u) continue;

        const uint32_t mask = timer < 3u ? 0xFFFFu : UINT32_MAX;
        const uint32_t old = cpu->timer_count[timer] & mask;
        const uint32_t next = (old + 1u) & mask;
        const int overflow = next == 0u;
        const int compare = next == (cpu->timer_target[timer] & mask);
        cpu->timer_count[timer] = next;

        uint32_t raised = 0u;
        if (compare) {
            mode |= 1u << 11;
            raised |= 1u << 4;
            if (mode & (1u << 3)) cpu->timer_count[timer] = 0u;
        }
        if (overflow) {
            mode |= 1u << 12;
            raised |= 1u << 5;
        }
        if (raised && (mode & (1u << 10)) &&
            ((compare && (mode & (1u << 4))) ||
             (overflow && (mode & (1u << 5))))) {
            uint32_t irq = timer < 3u ? (1u << (4u + timer)) :
                                      (1u << (14u + timer - 3u));
            iop_cpu_set_irq(cpu, irq);
            if ((mode & (1u << 6)) == 0u) mode &= ~(1u << 10);
        }
        cpu->timer_mode[timer] = mode;
    }
}

static int bus_read(IOPCPU *cpu, uint32_t address, unsigned width, uint32_t *value) {
    uint32_t physical = 0;
    if (!cpu || !value || (width != 1u && width != 2u && width != 4u)) return 0;
    /* KSEG2 cache-control addresses are a distinct uncached control window. */
    if (address >= 0xFFFE0000u && address < 0xFFFE1000u)
        return iop_internal_read(cpu, address, width, value);
    /* Device buses are decoded with physical addresses. Passing a KSEG0/KSEG1
       virtual alias to (for example) the SIF callback silently misses MMIO. */
    if (!iop_physical(cpu, address, &physical)) return 0;
    if (cpu->bus.read && cpu->bus.read(cpu->bus.opaque, physical, width, value)) {
        if (width == 1u) *value &= 0xFFu;
        else if (width == 2u) *value &= 0xFFFFu;
        return 1;
    }
    if (iop_internal_read(cpu, physical, width, value)) return 1;

    /* Fallback for unimplemented registers in the IOP hardware window. */
    if (physical >= 0x1F801000u && physical < 0x1F803000u &&
        (uint64_t)(physical - 0x1F801000u) + width <= sizeof(cpu->io_shadow)) {
        *value = 0u;
        memcpy(value, cpu->io_shadow + (physical - 0x1F801000u), width);
        return 1;
    }

    if (cpu->ram && (uint64_t)physical + width <= cpu->ram_size) {
        *value = 0;
        memcpy(value, cpu->ram + physical, width);
        return 1;
    }
    if (cpu->bios && physical >= 0x1FC00000u &&
        (uint64_t)(physical - 0x1FC00000u) + width <= cpu->bios_size) {
        *value = 0;
        memcpy(value, cpu->bios + (physical - 0x1FC00000u), width);
        return 1;
    }
    return 0;
}

static int bus_write(IOPCPU *cpu, uint32_t address, unsigned width, uint32_t value) {
    uint32_t physical = 0;
    if (!cpu || (width != 1u && width != 2u && width != 4u)) return 0;
    /* KSEG2 cache-control writes must not be mistaken for physical MMIO. */
    if (address >= 0xFFFE0000u && address < 0xFFFE1000u)
        return iop_internal_write(cpu, address, width, value);
    /* Normalize virtual aliases before handing accesses to attached devices. */
    if (!iop_physical(cpu, address, &physical)) return 0;
    if (cpu->bus.write && cpu->bus.write(cpu->bus.opaque, physical, width, value)) return 1;
    if (iop_internal_write(cpu, physical, width, value)) return 1;

    /* Keep unimplemented IOP register writes observable on subsequent reads. */
    if (physical >= 0x1F801000u && physical < 0x1F803000u &&
        (uint64_t)(physical - 0x1F801000u) + width <= sizeof(cpu->io_shadow)) {
        memcpy(cpu->io_shadow + (physical - 0x1F801000u), &value, width);
        return 1;
    }

    if (cpu->ram && (uint64_t)physical + width <= cpu->ram_size) {
        memcpy(cpu->ram + physical, &value, width);
        return 1;
    }
    /* BIOS and unmapped hardware are never writable through ordinary RAM stores. */
    return 0;
}

static IOPStepResult raise_exception(IOPCPU *cpu, uint32_t code,
                                     uint32_t current_pc, int in_delay_slot,
                                     uint32_t bad_vaddr) {
    uint32_t cause;
    if (!cpu) return IOP_STEP_EXCEPTION;
    cpu->last_exception = code;
    cpu->last_bad_vaddr = bad_vaddr;
    cpu->cp0[14] = in_delay_slot ? cpu->branch_pc : current_pc;
    cause = cpu->cp0[13] & 0x0000FF00u;
    cause |= (code & 31u) << 2;
    if (in_delay_slot) cause |= IOP_CAUSE_BD;
    cpu->cp0[13] = cause;
    cpu->cp0[12] = (cpu->cp0[12] & ~0x3Fu) |
                   ((cpu->cp0[12] << 2) & 0x3Cu);
    cpu->pc = (cpu->cp0[12] & IOP_STATUS_BEV)
        ? IOP_BEV_EXCEPTION_VECTOR : IOP_EXCEPTION_VECTOR;
    cpu->next_pc = cpu->pc + 4u;
    cpu->delay_slot = 0u;
    cpu->r[0] = 0u;
    return IOP_STEP_EXCEPTION;
}

static IOPStepResult read_aligned(IOPCPU *cpu, uint32_t address,
                                  unsigned width, uint32_t current_pc,
                                  int in_delay_slot, uint32_t bus_exception,
                                  uint32_t *value) {
    if ((address & (width - 1u)) != 0u)
        return raise_exception(cpu, IOP_EXC_ADEL, current_pc, in_delay_slot, address);
    if (!bus_read(cpu, address, width, value))
        return raise_exception(cpu, bus_exception, current_pc, in_delay_slot, address);
    return IOP_STEP_OK;
}

static void trace_data_write(IOPCPU *cpu, uint32_t pc, uint32_t address,
                             unsigned width, uint32_t value);

static IOPStepResult write_aligned(IOPCPU *cpu, uint32_t address,
                                   unsigned width, uint32_t value,
                                   uint32_t current_pc, int in_delay_slot) {
    if ((address & (width - 1u)) != 0u)
        return raise_exception(cpu, IOP_EXC_ADES, current_pc, in_delay_slot, address);
    if (!bus_write(cpu, address, width, value))
        return raise_exception(cpu, IOP_EXC_DBE, current_pc, in_delay_slot, address);
    trace_data_write(cpu, current_pc, address, width, value);
    return IOP_STEP_OK;
}

static IOPStepResult branch_to(IOPCPU *cpu, uint32_t target,
                               uint32_t current_pc, int in_delay_slot) {
    if (in_delay_slot)
        return raise_exception(cpu, IOP_EXC_RI, current_pc, 1, 0u);
    cpu->next_pc = target;
    cpu->delay_slot = 1u;
    cpu->branch_pc = current_pc;
    return IOP_STEP_OK;
}

static uint32_t effective_address(const IOPCPU *cpu, unsigned base, uint32_t imm) {
    uint32_t offset = imm & 0xFFFFu;
    if (offset & 0x8000u) offset |= 0xFFFF0000u;
    return reg_read(cpu, base) + offset;
}

static IOPStepResult execute_special(IOPCPU *cpu, uint32_t ins,
                                     uint32_t pc, int delay) {
    const unsigned rs = (ins >> 21) & 31u;
    const unsigned rt = (ins >> 16) & 31u;
    const unsigned rd = (ins >> 11) & 31u;
    const unsigned sa = (ins >> 6) & 31u;
    const unsigned fn = ins & 63u;
    const uint32_t a = reg_read(cpu, rs), b = reg_read(cpu, rt);
    int64_t signed_result;

    switch (fn) {
    case 0x00: reg_write(cpu, rd, b << sa); break;                       /* SLL */
    case 0x02: reg_write(cpu, rd, b >> sa); break;                       /* SRL */
    case 0x03: reg_write(cpu, rd, (uint32_t)((int32_t)b >> sa)); break;  /* SRA */
    case 0x04: reg_write(cpu, rd, b << (a & 31u)); break;                /* SLLV */
    case 0x06: reg_write(cpu, rd, b >> (a & 31u)); break;                /* SRLV */
    case 0x07: reg_write(cpu, rd, (uint32_t)((int32_t)b >> (a & 31u))); break;
    case 0x08:                                                               /* JR */
        return branch_to(cpu, a, pc, delay);
    case 0x09:                                                               /* JALR */
        if (delay) return raise_exception(cpu, IOP_EXC_RI, pc, delay, 0u);
        reg_write(cpu, rd, pc + 8u);
        return branch_to(cpu, a, pc, delay);
    case 0x0C: return raise_exception(cpu, IOP_EXC_SYS, pc, delay, 0u);
    case 0x0D: return raise_exception(cpu, IOP_EXC_BP, pc, delay, 0u);
    case 0x10: reg_write(cpu, rd, cpu->hi); break;                         /* MFHI */
    case 0x11: cpu->hi = a; break;                                         /* MTHI */
    case 0x12: reg_write(cpu, rd, cpu->lo); break;                         /* MFLO */
    case 0x13: cpu->lo = a; break;                                         /* MTLO */
    case 0x18: {                                                           /* MULT */
        int64_t product = (int64_t)(int32_t)a * (int64_t)(int32_t)b;
        cpu->lo = (uint32_t)product;
        cpu->hi = (uint32_t)((uint64_t)product >> 32);
        break;
    }
    case 0x19: {                                                           /* MULTU */
        uint64_t product = (uint64_t)a * (uint64_t)b;
        cpu->lo = (uint32_t)product;
        cpu->hi = (uint32_t)(product >> 32);
        break;
    }
    case 0x1A: {                                                           /* DIV */
        int32_t x = (int32_t)a, y = (int32_t)b;
        if (y == 0) { cpu->lo = x < 0 ? 1u : UINT32_MAX; cpu->hi = a; }
        else if (x == INT32_MIN && y == -1) { cpu->lo = (uint32_t)INT32_MIN; cpu->hi = 0u; }
        else { cpu->lo = (uint32_t)(x / y); cpu->hi = (uint32_t)(x % y); }
        break;
    }
    case 0x1B:                                                           /* DIVU */
        if (b == 0u) { cpu->lo = UINT32_MAX; cpu->hi = a; }
        else { cpu->lo = a / b; cpu->hi = a % b; }
        break;
    case 0x20:                                                           /* ADD */
        signed_result = (int64_t)(int32_t)a + (int64_t)(int32_t)b;
        if (signed_result > INT32_MAX || signed_result < INT32_MIN)
            return raise_exception(cpu, IOP_EXC_OV, pc, delay, 0u);
        reg_write(cpu, rd, (uint32_t)signed_result); break;
    case 0x21: reg_write(cpu, rd, a + b); break;                         /* ADDU */
    case 0x22:                                                           /* SUB */
        signed_result = (int64_t)(int32_t)a - (int64_t)(int32_t)b;
        if (signed_result > INT32_MAX || signed_result < INT32_MIN)
            return raise_exception(cpu, IOP_EXC_OV, pc, delay, 0u);
        reg_write(cpu, rd, (uint32_t)signed_result); break;
    case 0x23: reg_write(cpu, rd, a - b); break;                         /* SUBU */
    case 0x24: reg_write(cpu, rd, a & b); break;
    case 0x25: reg_write(cpu, rd, a | b); break;
    case 0x26: reg_write(cpu, rd, a ^ b); break;
    case 0x27: reg_write(cpu, rd, ~(a | b)); break;
    case 0x2A: reg_write(cpu, rd, (int32_t)a < (int32_t)b); break;
    case 0x2B: reg_write(cpu, rd, a < b); break;
    default: return raise_exception(cpu, IOP_EXC_RI, pc, delay, 0u);
    }
    return IOP_STEP_OK;
}

static IOPStepResult execute_cop0(IOPCPU *cpu, uint32_t ins,
                                  uint32_t pc, int delay) {
    const unsigned rs = (ins >> 21) & 31u;
    const unsigned rt = (ins >> 16) & 31u;
    const unsigned rd = (ins >> 11) & 31u;
    if (rs == 0u) { reg_write(cpu, rt, cpu->cp0[rd & 15u]); return IOP_STEP_OK; } /* MFC0 */
    if (rs == 4u) {                                                        /* MTC0 */
        const uint32_t value = reg_read(cpu, rt);
        if (rd == 12u) cpu->cp0[12] = value;
        else if (rd == 13u) cpu->cp0[13] = (cpu->cp0[13] & 0x0000FC00u) | (value & 0x00000300u);
        else if (rd == 14u) cpu->cp0[14] = value;
        else if (rd == 3u || rd == 5u || rd == 6u || rd == 7u)
            cpu->cp0[rd] = value;
        return IOP_STEP_OK;
    }
    if (rs == 16u && (ins & 63u) == 0x10u) {                               /* RFE */
        const uint32_t status = cpu->cp0[12];
        cpu->cp0[12] = (status & ~0x0Fu) | ((status >> 2) & 0x0Fu);
        return IOP_STEP_OK;
    }
    return raise_exception(cpu, IOP_EXC_RI, pc, delay, 0u);
}

void iop_cpu_init(IOPCPU *cpu, uint8_t *ram, size_t ram_size,
                  const uint8_t *bios, size_t bios_size, const IOPBus *bus) {
    if (!cpu) return;
    memset(cpu, 0, sizeof(*cpu));
    cpu->ram = ram;
    cpu->ram_size = ram_size;
    cpu->bios = bios;
    cpu->bios_size = bios_size;
    if (bus) cpu->bus = *bus;
    iop_cpu_reset(cpu);
}

void iop_cpu_reset(IOPCPU *cpu) {
    if (!cpu) return;
    memset(cpu->r, 0, sizeof(cpu->r));
    memset(cpu->cp0, 0, sizeof(cpu->cp0));
    /* PS2 IOP reset state: BEV selects the ROM bootstrap exception vectors,
       and PRId identifies the R3000A-compatible IOP to the shared BIOS ROM. */
    cpu->cp0[12] = 0x10D00000u; /* Status: BEV=1 plus the IOP reset/cache state. */
    cpu->cp0[15] = 0x0000001Fu; /* PRId: IOP R3000A revision. */
    cpu->hi = cpu->lo = 0u;
    cpu->pc = IOP_RESET_VECTOR;
    cpu->next_pc = IOP_RESET_VECTOR + 4u;
    cpu->cycles = 0u;
    cpu->load_delay_value = 0u;
    cpu->load_delay_reg = 0u;
    cpu->load_delay_pending = 0u;
    cpu->instruction_write_reg = 0xFFu;
    cpu->load_delay_reserved = 0u;
    cpu->memory_read_trace_count = 0u;
    cpu->memory_write_trace_count = 0u;
    cpu->last_instruction = 0u;
    cpu->last_exception = 0u;
    cpu->last_bad_vaddr = 0u;
    cpu->branch_pc = 0u;
    cpu->delay_slot = 0u;
    cpu->halted = 0u;
    cpu->i_stat = cpu->i_mask = cpu->i_ctrl = 0u;
    memset(cpu->timer_count, 0, sizeof(cpu->timer_count));
    memset(cpu->timer_mode, 0, sizeof(cpu->timer_mode));
    memset(cpu->timer_target, 0, sizeof(cpu->timer_target));
    memset(cpu->io_shadow, 0, sizeof(cpu->io_shadow));
    memset(cpu->sys_shadow, 0, sizeof(cpu->sys_shadow));
    memset(cpu->scratchpad, 0, sizeof(cpu->scratchpad));
    /* PRId: IOP R3000A revision (matches the PS2 BIOS CPU-detection path). */
    cpu->cp0[15] = 0x0000001Fu;
}

void iop_cpu_set_memory_read_trace(IOPCPU *cpu,
                                    IOPMemoryReadTrace callback, void *opaque,
                                    uint32_t physical_start, uint32_t physical_end,
                                    uint32_t max_events) {
    if (!cpu) return;
    cpu->memory_read_trace = callback;
    cpu->memory_read_trace_opaque = opaque;
    cpu->memory_read_trace_start = physical_start;
    cpu->memory_read_trace_end = physical_end;
    cpu->memory_read_trace_limit = max_events;
    cpu->memory_read_trace_count = 0u;
}

static void trace_data_read(IOPCPU *cpu, uint32_t pc, uint32_t address,
                            unsigned width, uint32_t value) {
    uint32_t physical = 0u;
    if (!cpu || !cpu->memory_read_trace ||
        cpu->memory_read_trace_count >= cpu->memory_read_trace_limit ||
        !iop_physical(cpu, address, &physical) ||
        physical < cpu->memory_read_trace_start ||
        physical >= cpu->memory_read_trace_end ||
        (uint64_t)physical + width > cpu->memory_read_trace_end)
        return;

    ++cpu->memory_read_trace_count;
    cpu->memory_read_trace(cpu->memory_read_trace_opaque, pc, address,
                           physical, width, value, cpu->r);
}

void iop_cpu_set_memory_write_trace(IOPCPU *cpu,
                                     IOPMemoryWriteTrace callback, void *opaque,
                                     uint32_t physical_start, uint32_t physical_end,
                                     uint32_t max_events) {
    if (!cpu) return;
    cpu->memory_write_trace = callback;
    cpu->memory_write_trace_opaque = opaque;
    cpu->memory_write_trace_start = physical_start;
    cpu->memory_write_trace_end = physical_end;
    cpu->memory_write_trace_limit = max_events;
    cpu->memory_write_trace_count = 0u;
}

static void trace_data_write(IOPCPU *cpu, uint32_t pc, uint32_t address,
                             unsigned width, uint32_t value) {
    uint32_t physical = 0u;
    if (!cpu || !cpu->memory_write_trace ||
        cpu->memory_write_trace_count >= cpu->memory_write_trace_limit ||
        !iop_physical(cpu, address, &physical) ||
        physical < cpu->memory_write_trace_start ||
        physical >= cpu->memory_write_trace_end ||
        (uint64_t)physical + width > cpu->memory_write_trace_end)
        return;

    ++cpu->memory_write_trace_count;
    cpu->memory_write_trace(cpu->memory_write_trace_opaque, pc, address,
                            physical, width, value, cpu->r);
}

void iop_cpu_set_pc(IOPCPU *cpu, uint32_t pc) {
    if (!cpu) return;
    cpu->pc = pc;
    cpu->next_pc = pc + 4u;
    cpu->delay_slot = 0u;
    cpu->branch_pc = 0u;
    cpu->load_delay_pending = 0u;
    cpu->instruction_write_reg = 0xFFu;
    cpu->halted = 0u;
}


IOPStepResult iop_cpu_step(IOPCPU *cpu) {
    uint32_t ins = 0u, pc, imm, address, value;
    uint32_t delayed_value = 0u;
    uint8_t delayed_reg = 0u, had_delayed_load = 0u;
    unsigned op, rs, rt;
    int was_delay;
    IOPStepResult status;

    if (!cpu || cpu->halted) return IOP_STEP_BUS_ERROR;
    pc = cpu->pc;
    was_delay = cpu->delay_slot != 0u;
    iop_update_irq(cpu);
    if ((cpu->cp0[12] & IOP_STATUS_IE) &&
        (cpu->cp0[12] & IOP_STATUS_IM2) &&
        (cpu->cp0[13] & IOP_CAUSE_IP2)) {
        ++cpu->cycles;
        iop_tick_timers(cpu);
        return raise_exception(cpu, IOP_EXC_INT, pc, was_delay, 0u);
    }
    ++cpu->cycles;
    status = read_aligned(cpu, pc, 4u, pc, was_delay, IOP_EXC_IBE, &ins);
    if (status != IOP_STEP_OK) return status;

    /* Snapshot the previous load before this instruction executes. Its value
       is intentionally invisible to the current instruction's operands. */
    had_delayed_load = cpu->load_delay_pending;
    delayed_reg = cpu->load_delay_reg;
    delayed_value = cpu->load_delay_value;
    cpu->load_delay_pending = 0u;
    cpu->instruction_write_reg = 0xFFu;

    cpu->last_instruction = ins;
    cpu->pc = cpu->next_pc;
    cpu->next_pc += 4u;
    cpu->delay_slot = 0u;

    op = ins >> 26;
    rs = (ins >> 21) & 31u;
    rt = (ins >> 16) & 31u;
    imm = ins & 0xFFFFu;

    switch (op) {
    case 0x00:
        status = execute_special(cpu, ins, pc, was_delay);
        break;
    case 0x01: {                                                         /* REGIMM */
        int32_t a = (int32_t)reg_read(cpu, rs);
        unsigned kind = rt;
        int take = (kind == 0x00u || kind == 0x10u) ? a < 0 :
                   (kind == 0x01u || kind == 0x11u) ? a >= 0 : -1;
        if (take < 0) { status = raise_exception(cpu, IOP_EXC_RI, pc, was_delay, 0u); break; }
        if (take) {
            if (kind == 0x10u || kind == 0x11u) reg_write(cpu, 31u, pc + 8u);
            status = branch_to(cpu, cpu->pc + ((uint32_t)(int32_t)(int16_t)imm << 2), pc, was_delay);
        } else status = IOP_STEP_OK;
        break;
    }
    case 0x02: case 0x03: {                                               /* J / JAL */
        uint32_t target = (cpu->pc & 0xF0000000u) | ((ins & 0x03FFFFFFu) << 2);
        if (op == 0x03u) reg_write(cpu, 31u, pc + 8u);
        status = branch_to(cpu, target, pc, was_delay);
        break;
    }
    case 0x04: case 0x05: case 0x06: case 0x07: {                        /* branches */
        uint32_t a = reg_read(cpu, rs), b = reg_read(cpu, rt);
        int take = op == 0x04u ? a == b : op == 0x05u ? a != b :
                   op == 0x06u ? (int32_t)a <= 0 : (int32_t)a > 0;
        status = take ? branch_to(cpu, cpu->pc + ((uint32_t)(int32_t)(int16_t)imm << 2), pc, was_delay)
                      : IOP_STEP_OK;
        break;
    }
    case 0x08: {                                                         /* ADDI */
        int64_t sum = (int64_t)(int32_t)reg_read(cpu, rs) + (int64_t)(int16_t)imm;
        if (sum > INT32_MAX || sum < INT32_MIN)
            status = raise_exception(cpu, IOP_EXC_OV, pc, was_delay, 0u);
        else { reg_write(cpu, rt, (uint32_t)sum); status = IOP_STEP_OK; }
        break;
    }
    case 0x09: reg_write(cpu, rt, reg_read(cpu, rs) + sign_extend16(imm)); status = IOP_STEP_OK; break;
    case 0x0A: reg_write(cpu, rt, (int32_t)reg_read(cpu, rs) < (int16_t)imm); status = IOP_STEP_OK; break;
    case 0x0B: reg_write(cpu, rt, reg_read(cpu, rs) < sign_extend16(imm)); status = IOP_STEP_OK; break;
    case 0x0C: reg_write(cpu, rt, reg_read(cpu, rs) & imm); status = IOP_STEP_OK; break;
    case 0x0D: reg_write(cpu, rt, reg_read(cpu, rs) | imm); status = IOP_STEP_OK; break;
    case 0x0E: reg_write(cpu, rt, reg_read(cpu, rs) ^ imm); status = IOP_STEP_OK; break;
    case 0x0F: reg_write(cpu, rt, imm << 16); status = IOP_STEP_OK; break;
    case 0x10: status = execute_cop0(cpu, ins, pc, was_delay); break;
    case 0x20: case 0x24: case 0x21: case 0x25: case 0x23: {          /* loads */
        unsigned width = (op == 0x20u || op == 0x24u) ? 1u :
                         (op == 0x21u || op == 0x25u) ? 2u : 4u;
        address = effective_address(cpu, rs, imm);
        status = read_aligned(cpu, address, op == 0x23u ? 4u : width, pc, was_delay, IOP_EXC_DBE, &value);
        if (status == IOP_STEP_OK) {
            /* Trace the bus value before LB/LH sign extension and before the
               destination register enters its R3000A load-delay slot. */
            trace_data_read(cpu, pc, address, width, value);
            if (op == 0x20u) value = (uint32_t)(int32_t)(int8_t)value;
            else if (op == 0x21u) value = (uint32_t)(int32_t)(int16_t)value;
            schedule_load(cpu, rt, value);
        }
        break;
    }
    case 0x22: case 0x26: {                                               /* LWL / LWR */
        address = effective_address(cpu, rs, imm);
        uint32_t word = 0u;
        status = read_aligned(cpu, address & ~3u, 4u, pc, was_delay, IOP_EXC_DBE, &word);
        if (status == IOP_STEP_OK) {
            uint32_t old = reg_read(cpu, rt), k = address & 3u;
            if (op == 0x22u) {
                static const uint32_t masks[4] = {0x00FFFFFFu,0x0000FFFFu,0x000000FFu,0u};
                value = (old & masks[k]) | (word << ((3u-k)*8u));
            } else {
                static const uint32_t masks[4] = {0u,0xFF000000u,0xFFFF0000u,0xFFFFFF00u};
                value = (old & masks[k]) | (word >> (k*8u));
            }
            schedule_load(cpu, rt, value);
        }
        break;
    }
    case 0x28: case 0x29: case 0x2B: {                                   /* stores */
        unsigned width = op == 0x28u ? 1u : op == 0x29u ? 2u : 4u;
        address = effective_address(cpu, rs, imm);
        status = write_aligned(cpu, address, width, reg_read(cpu, rt), pc, was_delay);
        break;
    }
    case 0x2A: case 0x2E: {                                               /* SWL / SWR */
        address = effective_address(cpu, rs, imm);
        uint32_t aligned = address & ~3u, old = 0u, src = reg_read(cpu, rt);
        status = read_aligned(cpu, aligned, 4u, pc, was_delay, IOP_EXC_DBE, &old);
        if (status == IOP_STEP_OK) {
            uint32_t k = address & 3u;
            if (op == 0x2Au) {
                static const uint32_t masks[4] = {0xFFFFFF00u,0xFFFF0000u,0xFF000000u,0u};
                value = (old & masks[k]) | (src >> ((3u-k)*8u));
            } else {
                static const uint32_t masks[4] = {0u,0x000000FFu,0x0000FFFFu,0x00FFFFFFu};
                value = (old & masks[k]) | (src << (k*8u));
            }
            status = write_aligned(cpu, aligned, 4u, value, pc, was_delay);
        }
        break;
    }
    case 0x2F:                                                             /* CACHE */
        status = IOP_STEP_OK; break;
    default:
        status = raise_exception(cpu, IOP_EXC_RI, pc, was_delay, 0u);
        break;
    }

    /* The prior load retires after the immediately following instruction.
       If that instruction also wrote the same GPR, its newer result wins. */
    if (had_delayed_load && cpu->instruction_write_reg != delayed_reg)
        cpu->r[delayed_reg] = delayed_value;
    cpu->r[0] = 0u;
    iop_tick_timers(cpu);
    iop_update_irq(cpu);
    return status;
}

IOPRunResult iop_cpu_run(IOPCPU *cpu, uint64_t instruction_budget) {
    IOPRunResult result;
    memset(&result, 0, sizeof(result));
    result.result = IOP_STEP_OK;
    if (!cpu) { result.result = IOP_STEP_BUS_ERROR; return result; }

    while (result.executed < instruction_budget) {
        const uint32_t pc = cpu->pc;
        IOPStepResult step = iop_cpu_step(cpu);
        if (step != IOP_STEP_OK) {
            result.result = step;
            result.pc = pc;
            result.instruction = cpu->last_instruction;
            result.exception = cpu->last_exception;
            return result;
        }
        ++result.executed;
        if (cpu->halted) break;
    }
    result.pc = cpu->pc;
    result.instruction = cpu->last_instruction;
    result.exception = cpu->last_exception;
    return result;
}
