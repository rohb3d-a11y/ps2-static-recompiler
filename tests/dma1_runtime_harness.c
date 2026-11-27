#include "ps2_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern const uint8_t* ps2_runtime_vu1_data_memory(void);
extern uint32_t ps2_runtime_dma1_register(uint32_t offset);
extern uint32_t ps2_runtime_vif1_register(uint32_t offset);

int main(void) {
    /* One VIF1 UNPACK V4_32 packet: command plus one four-lane vector. */
    const uint32_t words[5] = {
        0x6C010000u,
        0x3F800000u, 0x40000000u, 0x40400000u, 0x40800000u
    };
    for (unsigned i = 0; i < 5; ++i) wr32(0x2000u + i * 4u, words[i]);

    hw_write(0x10009010u, 0x2000u, 4); /* DMA1 MADR */
    hw_write(0x10009020u, 2u, 4);      /* QWC */
    hw_write(0x10009000u, 0x100u, 4);  /* CHCR STR */

    const uint8_t* vu = ps2_runtime_vu1_data_memory();
    const uint32_t expected[4] = {
        0x3F800000u, 0x40000000u, 0x40400000u, 0x40800000u
    };
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t got = 0;
        memcpy(&got, vu + i * 4u, 4);
        if (got != expected[i]) {
            fprintf(stderr, "VU1 lane %u mismatch: %08X != %08X\n", i, got, expected[i]);
            return 10 + (int)i;
        }
    }
    if ((ps2_runtime_dma1_register(0) & 0x100u) != 0u) return 20;
    if (ps2_runtime_dma1_register(0x10u) != 0x2020u) return 21;
    if (ps2_runtime_dma1_register(0x20u) != 0u) return 22;
    puts("Runtime DMA1 MMIO -> VIF1 stream -> VU1 UNPACK: PASS");
    return 0;
}
