#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vu0_micro/iop_cpu.h"
#include "../vu0_micro/sif.h"

static int sif_bus_read(void *opaque, uint32_t address,
                        unsigned width, uint32_t *value) {
    SIFState *sif = (SIFState *)opaque;
    if (width != 4u || address < SIF_IOP_REG_BASE ||
        address > SIF_IOP_REG_BASE + SIF_REG_BD6) return 0;
    *value = sif_read_iop_reg(sif, address);
    return 1;
}

static int sif_bus_write(void *opaque, uint32_t address,
                         unsigned width, uint32_t value) {
    SIFState *sif = (SIFState *)opaque;
    if (width != 4u || address < SIF_IOP_REG_BASE ||
        address > SIF_IOP_REG_BASE + SIF_REG_BD6) return 0;
    return sif_write_iop_reg(sif, address, value) == SIF_OK;
}

static int load_file(const char *path, uint8_t **data, size_t *size) {
    FILE *file = fopen(path, "rb");
    long length;
    uint8_t *buffer;
    if (!file) { perror(path); return 0; }
    if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) <= 0 ||
        length > 16L * 1024L * 1024L || fseek(file, 0, SEEK_SET) != 0) {
        fprintf(stderr, "invalid BIOS file size or seek failure\n");
        fclose(file);
        return 0;
    }
    buffer = (uint8_t *)malloc((size_t)length);
    if (!buffer) { fclose(file); return 0; }
    if (fread(buffer, 1, (size_t)length, file) != (size_t)length) {
        fprintf(stderr, "short BIOS read\n");
        free(buffer);
        fclose(file);
        return 0;
    }
    fclose(file);
    *data = buffer;
    *size = (size_t)length;
    return 1;
}

int main(int argc, char **argv) {
    uint8_t *bios = NULL;
    size_t bios_size = 0u;
    uint64_t budget = 1000000u;
    char *end = NULL;
    SIFState *sif = NULL;
    IOPCPU cpu;
    IOPBus bus;
    uint64_t executed = 0u;
    uint32_t exceptions = 0u;
    int exit_code = 0;

    if (argc < 2 || argc > 3) {
        fprintf(stderr, "usage: iop_bios_probe <bios.bin> [instruction-budget]\n");
        return 2;
    }
    if (argc == 3) {
        errno = 0;
        unsigned long long parsed = strtoull(argv[2], &end, 0);
        if (errno || !end || *end || parsed == 0u) {
            fprintf(stderr, "invalid instruction budget\n");
            return 2;
        }
        budget = (uint64_t)parsed;
    }
    if (!load_file(argv[1], &bios, &bios_size)) return 1;
    sif = (SIFState *)calloc(1, sizeof(*sif));
    if (!sif) { free(bios); return 1; }
    sif_init(sif);
    bus.opaque = sif;
    bus.read = sif_bus_read;
    bus.write = sif_bus_write;
    iop_cpu_init(&cpu, sif->iop_ram, sizeof(sif->iop_ram), bios, bios_size, &bus);

    fprintf(stderr, "[iop-probe] BIOS bytes=%zu reset-pc=%08X budget=%" PRIu64 "\n",
            bios_size, cpu.pc, budget);
    while (executed < budget) {
        uint32_t pc = cpu.pc;
        IOPStepResult step = iop_cpu_step(&cpu);
        if (step == IOP_STEP_OK) {
            ++executed;
            if ((executed % 1000000u) == 0u)
                fprintf(stderr, "[iop-probe] progress steps=%" PRIu64 " pc=%08X\n",
                        executed, cpu.pc);
            continue;
        }
        if (step == IOP_STEP_EXCEPTION) {
            ++exceptions;
            fprintf(stderr,
                "[iop-probe] exception=%u at=%08X instr=%08X epc=%08X cause=%08X status=%08X badvaddr=%08X vector=%08X\n",
                cpu.last_exception, pc, cpu.last_instruction, cpu.cp0[14],
                cpu.cp0[13], cpu.cp0[12], cpu.last_bad_vaddr, cpu.pc);
            /* BIOS software exceptions can be serviced by its own vectors.
               Bus/address faults cannot progress until the missing device/map exists. */
            if (cpu.last_exception == 4u || cpu.last_exception == 5u ||
                cpu.last_exception == 6u || cpu.last_exception == 7u ||
                exceptions > 128u) {
                exit_code = 3;
                break;
            }
            ++executed;
            continue;
        }
        fprintf(stderr, "[iop-probe] step failed result=%u pc=%08X instr=%08X\n",
                (unsigned)step, pc, cpu.last_instruction);
        exit_code = 4;
        break;
    }

    fprintf(stderr,
        "[iop-probe] finished steps=%" PRIu64 " exceptions=%u pc=%08X next=%08X cycles=%u result=%d\n",
        executed, exceptions, cpu.pc, cpu.next_pc, cpu.cycles, exit_code);
    free(sif);
    free(bios);
    return exit_code;
}
