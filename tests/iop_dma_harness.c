#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vu0_micro/iop_dma.h"

typedef struct {
    uint8_t *ram;
    size_t ram_size;
    uint32_t irq_sources;
} TestBus;

static uint32_t phys(uint32_t address) {
    if (address >= 0x80000000u && address < 0xC0000000u)
        return address & 0x1FFFFFFFu;
    return address;
}
static int mem_read(void *opaque, uint32_t address, void *destination, size_t bytes) {
    TestBus *bus = (TestBus *)opaque;
    uint32_t offset = phys(address);
    if (!bus || !destination || (uint64_t)offset + bytes > bus->ram_size) return 0;
    memcpy(destination, bus->ram + offset, bytes);
    return 1;
}
static int mem_write(void *opaque, uint32_t address, const void *source, size_t bytes) {
    TestBus *bus = (TestBus *)opaque;
    uint32_t offset = phys(address);
    if (!bus || !source || (uint64_t)offset + bytes > bus->ram_size) return 0;
    memcpy(bus->ram + offset, source, bytes);
    return 1;
}
static void raise_irq(void *opaque, uint32_t source_mask) {
    TestBus *bus = (TestBus *)opaque;
    bus->irq_sources |= source_mask;
}
static void w32(uint8_t *ram, uint32_t address, uint32_t value) {
    memcpy(ram + address, &value, sizeof(value));
}
static uint32_t r32(const uint8_t *ram, uint32_t address) {
    uint32_t value;
    memcpy(&value, ram + address, sizeof(value));
    return value;
}
static void write_reg(IOPDMAState *dma, uint32_t address, uint32_t value) {
    assert(iop_dma_write_register(dma, address, 4u, value));
}
static uint32_t read_reg(IOPDMAState *dma, uint32_t address) {
    uint32_t value = 0u;
    assert(iop_dma_read_register(dma, address, 4u, &value));
    return value;
}

static void test_sif1_receive_normal_and_resume(void) {
    SIFState *sif = (SIFState *)calloc(1, sizeof(*sif));
    uint8_t *ram = (uint8_t *)calloc(1, SIF_IOP_RAM_SIZE);
    assert(sif && ram);
    TestBus context = {ram, SIF_IOP_RAM_SIZE, 0u};
    IOPDmaBus bus = {&context, mem_read, mem_write, raise_irq};
    IOPDMAState dma;
    sif_init(sif);
    iop_dma_init(&dma, sif, &bus);

    write_reg(&dma, IOP_DMA_DPCR2, 0x0000FF00u); /* Enable SIF0 and SIF1. */
    write_reg(&dma, IOP_DMA_DICR, 1u << 23);     /* Master completion IRQ gate. */
    write_reg(&dma, IOP_DMA_DICR2, (1u << 19));  /* SIF1 completion interrupt mask. */

    uint32_t words[4] = {0x11112222u, 0x33334444u, 0x55556666u, 0x77778888u};
    assert(sif_ee_send(sif, words, 2u * sizeof(uint32_t)) == SIF_OK);
    write_reg(&dma, IOP_DMA_D10_BASE, 0x00001000u);
    write_reg(&dma, IOP_DMA_D10_BASE + 4u, 4u); /* Four 32-bit words. */
    write_reg(&dma, IOP_DMA_D10_BASE + 8u, IOP_DMA_CHCR_STR); /* EE -> IOP. */
    assert(read_reg(&dma, IOP_DMA_D10_BASE + 8u) & IOP_DMA_CHCR_STR);
    assert(dma.sif1.remaining_words == 2u);
    assert(sif_ee_send(sif, words + 2, 2u * sizeof(uint32_t)) == SIF_OK);
    iop_dma_service(&dma);
    assert((read_reg(&dma, IOP_DMA_D10_BASE + 8u) & IOP_DMA_CHCR_STR) == 0u);
    for (unsigned i = 0; i < 4u; ++i)
        assert(r32(ram, 0x1000u + i * 4u) == words[i]);
    assert((dma.dicr2 & (1u << 27)) != 0u);
    assert((context.irq_sources & (1u << 3)) != 0u);
    free(sif);
    free(ram);
}

static void test_sif1_chain_skips_zero_qwc_tag(void) {
    SIFState *sif = (SIFState *)calloc(1, sizeof(*sif));
    uint8_t *ram = (uint8_t *)calloc(1, SIF_IOP_RAM_SIZE);
    const uint32_t empty_tag[2] = {0x00001800u, 0u};
    const uint32_t data_tag[2] = {0x00002000u, 1u};
    const uint32_t end_tag[2] = {0u, 0x80000000u};
    const uint32_t payload = 0xDEC0AD42u;
    assert(sif && ram);
    TestBus context = {ram, SIF_IOP_RAM_SIZE, 0u};
    IOPDmaBus bus = {&context, mem_read, mem_write, raise_irq};
    IOPDMAState dma;
    sif_init(sif);
    iop_dma_init(&dma, sif, &bus);
    write_reg(&dma, IOP_DMA_DPCR2, 0x0000FF00u);
    write_reg(&dma, IOP_DMA_DICR, 1u << 23);
    write_reg(&dma, IOP_DMA_DICR2, 1u << 19);

    /* Empty non-END tag, one-word data tag, then an empty END tag. */
    assert(sif_ee_send(sif, empty_tag, sizeof(empty_tag)) == SIF_OK);
    assert(sif_ee_send(sif, data_tag, sizeof(data_tag)) == SIF_OK);
    assert(sif_ee_send(sif, &payload, sizeof(payload)) == SIF_OK);
    assert(sif_ee_send(sif, end_tag, sizeof(end_tag)) == SIF_OK);

    write_reg(&dma, IOP_DMA_D10_BASE, 0u);
    write_reg(&dma, IOP_DMA_D10_BASE + 4u, 0u);
    write_reg(&dma, IOP_DMA_D10_BASE + 8u,
              IOP_DMA_CHCR_STR | IOP_DMA_CHCR_LI);
    assert((read_reg(&dma, IOP_DMA_D10_BASE + 8u) & IOP_DMA_CHCR_STR) == 0u);
    assert(r32(ram, 0x2000u) == payload);
    assert((dma.dicr2 & (1u << 27)) != 0u);
    assert(sif_fifo_available(sif, 0) == 0u);
    free(sif);
    free(ram);
}

static void test_sif0_chain_tte_and_tag_irq(void) {
    SIFState *sif = (SIFState *)calloc(1, sizeof(*sif));
    uint8_t *ram = (uint8_t *)calloc(1, SIF_IOP_RAM_SIZE);
    uint8_t output[24];
    assert(sif && ram);
    TestBus context = {ram, SIF_IOP_RAM_SIZE, 0u};
    IOPDmaBus bus = {&context, mem_read, mem_write, raise_irq};
    IOPDMAState dma;
    sif_init(sif);
    iop_dma_init(&dma, sif, &bus);
    write_reg(&dma, IOP_DMA_DPCR2, 0x0000FF00u);
    write_reg(&dma, IOP_DMA_DICR, 1u << 23);
    write_reg(&dma, IOP_DMA_DICR2, 1u << 18); /* SIF0 completion mask. */

    /* IOP SIF0 chain tag: ADDR+IRQ+END, then word count. */
    w32(ram, 0x2000u, 0xC0003000u);
    w32(ram, 0x2004u, 4u);
    w32(ram, 0x2008u, 0xAABBCCDDu); /* TTE sends two tag words first. */
    w32(ram, 0x200Cu, 0x11223344u);
    w32(ram, 0x3000u, 0x01020304u);
    w32(ram, 0x3004u, 0x11121314u);
    w32(ram, 0x3008u, 0x21222324u);
    w32(ram, 0x300Cu, 0x31323334u);

    write_reg(&dma, IOP_DMA_D9_BASE + 0xCu, 0x2000u);
    write_reg(&dma, IOP_DMA_D9_BASE + 8u,
              IOP_DMA_CHCR_STR | IOP_DMA_CHCR_LI |
              IOP_DMA_CHCR_TTE | IOP_DMA_CHCR_DIR);
    assert((read_reg(&dma, IOP_DMA_D9_BASE + 8u) & IOP_DMA_CHCR_STR) == 0u);
    assert(sif_fifo_available(sif, 1) == sizeof(output));
    assert(sif_ee_receive(sif, output, sizeof(output)) == SIF_OK);
    assert(r32(output, 0u) == 0xAABBCCDDu);
    assert(r32(output, 4u) == 0x11223344u);
    assert(r32(output, 8u) == 0x01020304u);
    assert(r32(output, 12u) == 0x11121314u);
    assert(r32(output, 16u) == 0x21222324u);
    assert(r32(output, 20u) == 0x31323334u);
    assert((dma.dicr2 & (1u << 9)) != 0u);  /* Tag IRQ independent of channel mask. */
    assert((dma.dicr2 & (1u << 26)) != 0u); /* Completion interrupt flag. */
    free(sif);
    free(ram);
}

static void test_sif0_chain_resumes_after_fifo_full(void) {
    SIFState *sif = (SIFState *)calloc(1, sizeof(*sif));
    uint8_t *ram = (uint8_t *)calloc(1, SIF_IOP_RAM_SIZE);
    uint8_t *prefill = (uint8_t *)malloc(SIF_FIFO_CAPACITY - 8u);
    uint8_t tail[24];
    assert(sif && ram && prefill);
    memset(prefill, 0x5Au, SIF_FIFO_CAPACITY - 8u);
    TestBus context = {ram, SIF_IOP_RAM_SIZE, 0u};
    IOPDmaBus bus = {&context, mem_read, mem_write, raise_irq};
    IOPDMAState dma;
    sif_init(sif);
    iop_dma_init(&dma, sif, &bus);
    write_reg(&dma, IOP_DMA_DPCR2, 0x0000FF00u);
    assert(sif_iop_send(sif, prefill, SIF_FIFO_CAPACITY - 8u) == SIF_OK);

    w32(ram, 0x2000u, 0x80003000u); /* END after payload, no IRQ. */
    w32(ram, 0x2004u, 4u);
    w32(ram, 0x2008u, 0xAABBCCDDu);
    w32(ram, 0x200Cu, 0x11223344u);
    w32(ram, 0x3000u, 0x01020304u);
    w32(ram, 0x3004u, 0x11121314u);
    w32(ram, 0x3008u, 0x21222324u);
    w32(ram, 0x300Cu, 0x31323334u);
    write_reg(&dma, IOP_DMA_D9_BASE + 0xCu, 0x2000u);
    write_reg(&dma, IOP_DMA_D9_BASE + 8u,
              IOP_DMA_CHCR_STR | IOP_DMA_CHCR_LI |
              IOP_DMA_CHCR_TTE | IOP_DMA_CHCR_DIR);
    assert(dma.sif0.busy != 0u);
    assert(dma.sif0.tag_extra_pending == 0u);
    assert(dma.sif0.remaining_words == 4u);
    assert(sif_fifo_available(sif, 1) == SIF_FIFO_CAPACITY);
    assert(sif_ee_receive(sif, prefill, SIF_FIFO_CAPACITY - 8u) == SIF_OK);
    assert(sif_fifo_available(sif, 1) == 8u); /* The optional tag words remain queued. */
    iop_dma_service(&dma);
    assert((read_reg(&dma, IOP_DMA_D9_BASE + 8u) & IOP_DMA_CHCR_STR) == 0u);
    assert(sif_fifo_available(sif, 1) == sizeof(tail));
    assert(sif_ee_receive(sif, tail, sizeof(tail)) == SIF_OK);
    assert(r32(tail, 0u) == 0xAABBCCDDu);
    assert(r32(tail, 4u) == 0x11223344u);
    assert(r32(tail, 8u) == 0x01020304u);
    free(prefill);
    free(sif);
    free(ram);
}

static void test_sif_dma_status_transitions(void) {
    SIFState *sif = (SIFState *)calloc(1, sizeof(*sif));
    uint32_t first = 0u, second = 0u;
    assert(sif);
    sif_init(sif);
    assert(sif_dma_begin(sif, &first) == SIF_OK && first != 0u);
    assert(sif_dma_status(sif, first) == 1); /* queued */
    sif_dma_mark_in_progress(sif);
    assert(sif_dma_status(sif, first) == 0); /* active */
    assert(sif_dma_begin(sif, &second) == SIF_OK && second != first);
    assert(sif_dma_status(sif, second) == 1);
    sif_dma_set_status(sif, second, -2); /* failed */
    assert(sif_dma_status(sif, second) == -2);
    sif_dma_complete_pending(sif);
    assert(sif_dma_status(sif, first) == -1); /* completed */
    assert(sif_dma_status(sif, second) == -2); /* failure is not overwritten */
    assert(sif_dma_begin(sif, &first) == SIF_OK);
    sif_dma_fail_pending(sif);
    assert(sif_dma_status(sif, first) == -2);
    free(sif);
}

int main(void) {
    test_sif_dma_status_transitions();
    test_sif1_receive_normal_and_resume();
    test_sif1_chain_skips_zero_qwc_tag();
    test_sif0_chain_tte_and_tag_irq();
    test_sif0_chain_resumes_after_fifo_full();
    puts("IOP SIF DMA tests: PASS");
    return 0;
}
