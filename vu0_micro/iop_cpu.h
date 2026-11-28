#ifndef PS2_IOP_CPU_H
#define PS2_IOP_CPU_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IOP_RAM_DEFAULT_SIZE (2u * 1024u * 1024u)
#define IOP_RESET_VECTOR 0xBFC00000u
#define IOP_EXCEPTION_VECTOR 0x80000080u
#define IOP_BEV_EXCEPTION_VECTOR 0xBFC00180u

typedef int (*IOPBusRead)(void *opaque, uint32_t address,
                          unsigned width, uint32_t *value);
typedef int (*IOPBusWrite)(void *opaque, uint32_t address,
                           unsigned width, uint32_t value);

/* Optional bounded trace for guest data-load instructions. The register
   snapshot is the pre-retirement GPR state, preserving R3000A load delay. */
typedef void (*IOPMemoryReadTrace)(void *opaque, uint32_t pc,
                                   uint32_t virtual_address,
                                   uint32_t physical_address, unsigned width,
                                   uint32_t value, const uint32_t *gpr);
typedef void (*IOPMemoryWriteTrace)(void *opaque, uint32_t pc,
                                    uint32_t virtual_address,
                                    uint32_t physical_address, unsigned width,
                                    uint32_t value, const uint32_t *gpr);

typedef struct {
    void *opaque;
    IOPBusRead read;
    IOPBusWrite write;
} IOPBus;

typedef enum {
    IOP_STEP_OK = 0,
    IOP_STEP_EXCEPTION = 1,
    IOP_STEP_BUS_ERROR = 2,
    IOP_STEP_UNIMPLEMENTED = 3
} IOPStepResult;

typedef struct {
    uint32_t r[32];
    uint32_t hi, lo;
    uint32_t pc, next_pc;
    uint32_t cp0[16];
    uint32_t i_stat, i_mask, i_ctrl;
    uint32_t timer_count[6], timer_mode[6], timer_target[6];
    uint32_t cycles;
    /* R3000A one-instruction load delay. Register writes by the following
       instruction take precedence over the delayed load to the same GPR. */
    uint32_t load_delay_value;
    uint8_t load_delay_reg;
    uint8_t load_delay_pending;
    uint8_t instruction_write_reg;
    uint8_t load_delay_reserved;
    uint32_t last_instruction;
    uint32_t last_exception;
    uint32_t last_bad_vaddr;
    uint32_t branch_pc;
    uint8_t delay_slot;
    uint8_t halted;
    uint8_t reserved[2];
    /* Read/write shadows for unmodeled IOP hardware and cache-control windows. */
    uint8_t io_shadow[0x2000];
    uint8_t sys_shadow[0x1000];
    /* Two 1 KiB IOP scratchpad/cache banks mapped at 1F800000-1F8007FF. */
    uint8_t scratchpad[0x800];

    uint8_t *ram;
    size_t ram_size;
    const uint8_t *bios;
    size_t bios_size;
    IOPBus bus;
    IOPMemoryReadTrace memory_read_trace;
    void *memory_read_trace_opaque;
    uint32_t memory_read_trace_start;
    uint32_t memory_read_trace_end;
    uint32_t memory_read_trace_limit;
    uint32_t memory_read_trace_count;
    IOPMemoryWriteTrace memory_write_trace;
    void *memory_write_trace_opaque;
    uint32_t memory_write_trace_start;
    uint32_t memory_write_trace_end;
    uint32_t memory_write_trace_limit;
    uint32_t memory_write_trace_count;
} IOPCPU;

typedef struct {
    IOPStepResult result;
    uint64_t executed;
    uint32_t pc;
    uint32_t instruction;
    uint32_t exception;
} IOPRunResult;

void iop_cpu_init(IOPCPU *cpu, uint8_t *ram, size_t ram_size,
                  const uint8_t *bios, size_t bios_size,
                  const IOPBus *bus);
void iop_cpu_reset(IOPCPU *cpu);
void iop_cpu_set_pc(IOPCPU *cpu, uint32_t pc);
void iop_cpu_set_irq(IOPCPU *cpu, uint32_t sources);
void iop_cpu_set_memory_read_trace(IOPCPU *cpu,
                                    IOPMemoryReadTrace callback, void *opaque,
                                    uint32_t physical_start, uint32_t physical_end,
                                    uint32_t max_events);
void iop_cpu_set_memory_write_trace(IOPCPU *cpu,
                                     IOPMemoryWriteTrace callback, void *opaque,
                                     uint32_t physical_start, uint32_t physical_end,
                                     uint32_t max_events);
IOPStepResult iop_cpu_step(IOPCPU *cpu);
IOPRunResult iop_cpu_run(IOPCPU *cpu, uint64_t instruction_budget);

#ifdef __cplusplus
}
#endif

#endif
