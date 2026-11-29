#include "ps2_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern uint8_t ps2_ram[];

static int iop_write(uint32_t address, uint32_t value) {
    return ps2_runtime_iop_dma_test_write(address, value);
}
static int iop_read(uint32_t address, uint32_t *value) {
    return ps2_runtime_iop_dma_test_read(address, value);
}
static int equal_bytes(const uint8_t *a, const uint8_t *b, size_t n) {
    return memcmp(a, b, n) == 0;
}

int main(void) {
    const uint32_t dpcr2 = 0x1F801570u;
    const uint32_t dicr = 0x1F8010F4u;
    const uint32_t dicr2 = 0x1F801574u;
    const uint32_t dmacen = 0x1F801578u;
    const uint32_t d9 = 0x1F801520u;
    const uint32_t d10 = 0x1F801530u;
    const uint32_t ee_sif0 = 0x1000C000u;
    const uint32_t ee_sif1 = 0x1000C400u;
    const uint8_t ee_to_iop[16] = {
        0x10,0x21,0x32,0x43,0x54,0x65,0x76,0x87,
        0x98,0xA9,0xBA,0xCB,0xDC,0xED,0xFE,0x0F
    };
    const uint8_t iop_to_ee[16] = {
        0xF0,0xE1,0xD2,0xC3,0xB4,0xA5,0x96,0x87,
        0x78,0x69,0x5A,0x4B,0x3C,0x2D,0x1E,0x0F
    };
    uint8_t *iop_ram;
    uint32_t reg = 0;

    ps2_runtime_sif_dma_test_init();
    iop_ram = ps2_runtime_iop_ram_test_ptr();
    if (!iop_ram) return 1;
    if (!iop_write(dpcr2, 0x0000FF00u) || !iop_write(dmacen, 1u) ||
        !iop_write(dicr2, (1u << 18) | (1u << 19)) ||
        !iop_write(dicr, 1u << 23)) return 2;

    /* EE -> SIF1 FIFO -> IOP DMA channel 10 -> IOP RAM.
       Start both endpoints while the global EE DMAC is disabled, then enable it. */
    memcpy(ps2_ram + 0x4000u, ee_to_iop, sizeof(ee_to_iop));
    hw_write(0x1000E000u, 0u, 4);
    if (!iop_write(d10 + 0x00u, 0x1000u) ||
        !iop_write(d10 + 0x04u, 4u) ||
        !iop_write(d10 + 0x08u, 1u << 24)) return 3;
    hw_write(ee_sif1 + 0x10u, 0x4000u, 4);
    hw_write(ee_sif1 + 0x20u, 1u, 4);
    hw_write(ee_sif1, 0x100u, 4);
    if ((hw_read(ee_sif1, 4) & 0x100u) == 0u ||
        (iop_read(d10 + 0x08u, &reg) == 0) || (reg & (1u << 24)) == 0u)
        return 15;
    if (memcmp(iop_ram + 0x1000u, (uint8_t[16]){0}, 16u) != 0) return 16;
    hw_write(0x1000E000u, 1u, 4);
    if (!equal_bytes(iop_ram + 0x1000u, ee_to_iop, sizeof(ee_to_iop))) {
        fputs("EE->IOP SIF1 payload mismatch\n", stderr);
        return 4;
    }
    /* D_STAT records channel 6 completion independently of CHCR. */
    if (((uint32_t)hw_read(0x1000E010u, 4) & (1u << 6)) == 0u) {
        fputs("EE SIF1 completion flag missing from D_STAT\n", stderr);
        return 11;
    }
    hw_write(0x1000E010u, 1u << 6, 4);
    if ((uint32_t)hw_read(0x1000E010u, 4) & (1u << 6)) return 12;
    if (!iop_read(d10 + 0x08u, &reg) || (reg & (1u << 24))) return 5;

    /* The IOP's 2 MiB RAM is mirrored in the 8 MiB physical aperture.
       Channel 10 must normalize MADR 0x00201000 to RAM offset 0x1000. */
    {
        const uint8_t mirror_payload[16] = {
            0xD1,0xC2,0xB3,0xA4,0x95,0x86,0x77,0x68,
            0x59,0x4A,0x3B,0x2C,0x1D,0x0E,0xF1,0xE2
        };
        memcpy(ps2_ram + 0x4200u, mirror_payload, sizeof(mirror_payload));
        if (!iop_write(d10 + 0x00u, 0x00201000u) ||
            !iop_write(d10 + 0x04u, 4u) ||
            !iop_write(d10 + 0x08u, 1u << 24)) return 25;
        hw_write(ee_sif1 + 0x10u, 0x4200u, 4);
        hw_write(ee_sif1 + 0x20u, 1u, 4);
        hw_write(ee_sif1, 0x100u, 4);
        if (!equal_bytes(iop_ram + 0x1000u, mirror_payload,
                         sizeof(mirror_payload))) {
            fputs("IOP 2 MiB RAM mirror payload mismatch\n", stderr);
            return 26;
        }
        if (!iop_read(d10 + 0x08u, &reg) || (reg & (1u << 24))) return 27;
    }

    if (!iop_read(dicr2, &reg) || (reg & (1u << 27)) == 0u) return 18;
    iop_write(dicr2, (1u << 27) | (1u << 18) | (1u << 19));
    if (!iop_read(dicr2, &reg) || (reg & (1u << 27)) != 0u) return 19;
    if (hw_read(ee_sif1, 4) & 0x100u) return 6;

    /* IOP DMA channel 9 -> SIF0 FIFO -> EE DMA channel 5 -> EE RAM.
       Start the EE receiver first: it must resume when IOP data reaches SIF0. */
    memcpy(iop_ram + 0x2000u, iop_to_ee, sizeof(iop_to_ee));
    memset(ps2_ram + 0x6000u, 0, sizeof(iop_to_ee));
    hw_write(ee_sif0 + 0x10u, 0x6000u, 4);
    hw_write(ee_sif0 + 0x20u, 1u, 4);
    hw_write(ee_sif0, 0x100u, 4);
    if ((hw_read(ee_sif0, 4) & 0x100u) == 0u ||
        ps2_ram[0x6000u] != 0u) return 17;
    /* Channel 9 must also read through the mirrored IOP RAM aperture. */
    if (!iop_write(d9 + 0x00u, 0x00202000u) ||
        !iop_write(d9 + 0x04u, 4u) ||
        !iop_write(d9 + 0x08u, (1u << 24) | 1u)) return 7;
    if (!equal_bytes(ps2_ram + 0x6000u, iop_to_ee, sizeof(iop_to_ee))) {
        fputs("IOP->EE SIF0 payload mismatch\n", stderr);
        return 8;
    }
    /* D_STAT records channel 5 completion and acknowledges it independently. */
    if (((uint32_t)hw_read(0x1000E010u, 4) & (1u << 5)) == 0u) {
        fputs("EE SIF0 completion flag missing from D_STAT\n", stderr);
        return 13;
    }
    hw_write(0x1000E010u, 1u << 5, 4);
    if ((uint32_t)hw_read(0x1000E010u, 4) & (1u << 5)) return 14;
    if (!iop_read(d9 + 0x08u, &reg) || (reg & (1u << 24))) return 9;
    if (!iop_read(dicr2, &reg) || (reg & (1u << 26)) == 0u) {
        uint32_t dicr_value = 0u, d9_chcr = 0u;
        (void)iop_read(dicr, &dicr_value);
        (void)iop_read(d9 + 0x08u, &d9_chcr);
        fprintf(stderr, "SIF0 DICR2 completion missing: DICR2=%08X DICR=%08X D9_CHCR=%08X\n",
                reg, dicr_value, d9_chcr);
        return 20;
    }
    iop_write(dicr2, (1u << 26) | (1u << 18) | (1u << 19));
    if (!iop_read(dicr2, &reg) || (reg & (1u << 26)) != 0u) return 21;
    if (hw_read(ee_sif0, 4) & 0x100u) return 10;

    /* EE SIF0 is a destination-chain receiver (SifSetDChain CHCR=0x184).
       It must wait with an empty FIFO, then consume the two IOP-provided
       64-bit destination tags and their payloads in order. */
    {
        const uint8_t chain_payload0[16] = {
            0xA0,0xA1,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,
            0xA8,0xA9,0xAA,0xAB,0xAC,0xAD,0xAE,0xAF
        };
        const uint8_t chain_payload1[16] = {
            0xB0,0xB1,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,
            0xB8,0xB9,0xBA,0xBB,0xBC,0xBD,0xBE,0xBF
        };
        memset(ps2_ram + 0x7000u, 0, 32u);
        memcpy(iop_ram + 0x4000u, chain_payload0, sizeof(chain_payload0));
        memcpy(iop_ram + 0x5000u, chain_payload1, sizeof(chain_payload1));

        /* IOP SIF0 chain descriptors: 32-bit source address/flags + word count.
           TTE bytes after each IOP tag are the EE's 64-bit destination DMAtag. */
        {
            const uint32_t iop_tags[8] = {
                0x00004000u, 4u, 0x00000001u, 0x00007000u,
                0xC0005000u, 4u, 0x70000001u, 0x00007010u
            };
            memcpy(iop_ram + 0x3000u, iop_tags, sizeof(iop_tags));
        }

        hw_write(ee_sif0 + 0x20u, 0u, 4);
        hw_write(ee_sif0, 0x184u, 4);
        if ((hw_read(ee_sif0, 4) & 0x100u) == 0u ||
            ((uint32_t)hw_read(0x1000E010u, 4) & (1u << 5)) != 0u) {
            fputs("EE SIF0 chain receiver did not remain active on an empty FIFO\\n", stderr);
            return 28;
        }

        if (!iop_write(d9 + 0x0Cu, 0x3000u) ||
            !iop_write(d9 + 0x08u,
                       (1u << 24) | (1u << 10) | (1u << 8) | 1u)) {
            fputs("IOP SIF0 chain sender failed to start\\n", stderr);
            return 29;
        }
        if (!equal_bytes(ps2_ram + 0x7000u, chain_payload0, sizeof(chain_payload0)) ||
            !equal_bytes(ps2_ram + 0x7010u, chain_payload1, sizeof(chain_payload1))) {
            fputs("EE SIF0 destination-chain payload mismatch\\n", stderr);
            return 30;
        }
        if ((hw_read(ee_sif0, 4) & 0x100u) != 0u ||
            ((uint32_t)hw_read(0x1000E010u, 4) & (1u << 5)) == 0u) {
            fputs("EE SIF0 destination-chain END did not complete the channel\\n", stderr);
            return 31;
        }
        hw_write(0x1000E010u, 1u << 5, 4);
        if (((uint32_t)hw_read(0x1000E010u, 4) & (1u << 5)) != 0u) return 32;
        if (!iop_read(d9 + 8u, &reg) || (reg & (1u << 24)) != 0u) return 33;
        if (!iop_read(dicr2, &reg) ||
            (reg & ((1u << 26) | (1u << 9))) != ((1u << 26) | (1u << 9))) {
            fputs("IOP SIF0 chain completion/tag IRQ missing\\n", stderr);
            return 34;
        }
        iop_write(dicr2, (1u << 26) | (1u << 9) | (1u << 18) | (1u << 19));
        if (!iop_read(dicr2, &reg) || (reg & ((1u << 26) | (1u << 9))) != 0u)
            return 35;
    }

    /* Invalid EE DMA memory must stop STR and raise the D_STAT BUSERR flag. */
    hw_write(ee_sif1 + 0x10u, 0xDEAD0000u, 4);
    hw_write(ee_sif1 + 0x20u, 1u, 4);
    hw_write(ee_sif1, 0x100u, 4);
    if ((hw_read(ee_sif1, 4) & 0x100u) != 0u) return 22;
    if (((uint32_t)hw_read(0x1000E010u, 4) & (1u << 15)) == 0u) return 23;
    hw_write(0x1000E010u, 1u << 15, 4);
    if (((uint32_t)hw_read(0x1000E010u, 4) & (1u << 15)) != 0u) return 24;

    puts("Runtime EE<->IOP SIF0 chain/linear FIFO and bus-error harness: PASS");
    return 0;
}
