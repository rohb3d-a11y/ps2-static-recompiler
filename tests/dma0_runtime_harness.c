#include "ps2_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
extern const uint8_t* ps2_runtime_vu0_data_memory(void);
extern uint32_t ps2_runtime_dma0_register(uint32_t offset);

int main(void) {
    /* VIF UNPACK V4_32, one vector, destination address 0. */
    const uint32_t vif_words[5] = {
        0x6C010000u, /* UNPACK V4_32, NUM=1, ADDR=0 */
        0x3F800000u, 0x40000000u, 0x40400000u, 0x40800000u
    };
    for (unsigned i = 0; i < 5; ++i) wr32(0x1000u + i * 4u, vif_words[i]);

    hw_write(0x10008010u, 0x1000u, 4); /* DMA0 MADR */
    hw_write(0x10008020u, 5u, 4);      /* QWC: header + one vector */
    hw_write(0x10008000u, 0x100u, 4);  /* CHCR STR */

    const uint8_t* vu = ps2_runtime_vu0_data_memory();
    const uint32_t expected[4] = {0x3F800000u,0x40000000u,0x40400000u,0x40800000u};
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t got = 0; memcpy(&got, vu + i * 4u, 4);
        if (got != expected[i]) {
            fprintf(stderr, "VU0 lane %u mismatch: %08X != %08X\n", i, got, expected[i]);
            return 10 + (int)i;
        }
    }
    if ((ps2_runtime_dma0_register(0) & 0x100u) != 0u) return 20;
    if (ps2_runtime_dma0_register(0x10u) != 0x1050u) return 21;
    puts("Runtime DMA0 MMIO -> VIF0 streaming -> VU0 UNPACK: PASS");
    return 0;
}
