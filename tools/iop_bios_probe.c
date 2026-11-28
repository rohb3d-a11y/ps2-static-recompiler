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
            if (executed <= 256u)
                fprintf(stderr,
                    "[iop-probe:step] n=%" PRIu64 " pc=%08X instr=%08X next=%08X "
                    "v0=%08X a0=%08X a1=%08X sp=%08X ra=%08X prid=%08X status=%08X cause=%08X\n",
                    executed, pc, cpu.last_instruction, cpu.next_pc,
                    cpu.r[2], cpu.r[4], cpu.r[5], cpu.r[29], cpu.r[31],
                    cpu.cp0[15], cpu.cp0[12], cpu.cp0[13]);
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

    uint32_t icfg = 0u;
    uint32_t low04 = 0u, low58 = 0u, low1CC0 = 0u;
    memcpy(&icfg, cpu.io_shadow + (0x1F801450u - 0x1F801000u), sizeof(icfg));
    const char *boot_module = cpu.cp0[15] < 16u ? "TBIN" :
                              ((icfg & 8u) == 0u ? "IOPBOOT" : "TBIN");
    fprintf(stderr, "[iop-probe:config] PRID=%08X ICFG=%08X bit3=%u selected=%s\n",
            cpu.cp0[15], icfg, (unsigned)((icfg >> 3) & 1u), boot_module);
    memcpy(&low04, sif->iop_ram + 0x04u, sizeof(low04));
    memcpy(&low58, sif->iop_ram + 0x58u, sizeof(low58));
    memcpy(&low1CC0, sif->iop_ram + 0x1CC0u, sizeof(low1CC0));
    fprintf(stderr,
        "[iop-probe] finished steps=%" PRIu64 " exceptions=%u pc=%08X next=%08X cycles=%u result=%d\n",
        executed, exceptions, cpu.pc, cpu.next_pc, cpu.cycles, exit_code);
    fprintf(stderr, "[iop-probe:lowmem] RAM04=%08X RAM58=%08X RAM1CC0=%08X\n",
            low04, low58, low1CC0);
    free(sif);
    free(bios);
    return exit_code;
}
