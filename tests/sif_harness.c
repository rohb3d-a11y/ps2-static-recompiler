#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../vu0_micro/sif.h"


static void test_sif_fifo_bidirectional_and_wrap(void) {
    SIFState *state = (SIFState *)calloc(1, sizeof(*state));
    assert(state != NULL);
    sif_init(state);
    uint8_t input[50000], output[50000], extra[30000];
    for (size_t i = 0; i < sizeof(input); ++i) input[i] = (uint8_t)(i * 17u + 3u);

    /* EE -> IOP on SIF1, including wraparound after partial drain. */
    assert(sif_ee_send(state, input, 40000u) == SIF_OK);
    assert(sif_fifo_available(state, 0) == 40000u);
    assert(sif_iop_receive(state, output, 25000u) == SIF_OK);
    assert(memcmp(input, output, 25000u) == 0);
    assert(sif_ee_send(state, input, 30000u) == SIF_OK);
    assert(sif_iop_receive(state, output, 45000u) == SIF_OK);
    assert(memcmp(output, input + 25000u, 15000u) == 0);
    assert(memcmp(output + 15000u, input, 30000u) == 0);
    assert(sif_fifo_available(state, 0) == 0u);
    assert(sif_iop_receive(state, output, 1u) == SIF_ERR_CAPACITY);

    /* IOP -> EE on SIF0 uses an independent FIFO and read pointer. */
    assert(sif_iop_send(state, input, sizeof(input)) == SIF_OK);
    assert(sif_fifo_available(state, 1) == sizeof(input));
    assert(sif_ee_receive(state, output, sizeof(output)) == SIF_OK);
    assert(memcmp(input, output, sizeof(input)) == 0);
    assert(sif_fifo_available(state, 1) == 0u);
    memset(extra, 0xA5, sizeof(extra));
    assert(sif_iop_send(state, extra, sizeof(extra)) == SIF_OK);
    assert(sif_iop_send(state, extra, 40000u) == SIF_ERR_CAPACITY);
    assert(sif_fifo_available(state, 1) == sizeof(extra));
    assert(sif_ee_receive(state, output, 1u) == SIF_OK);
    assert(output[0] == 0xA5u);
    free(state);
}

int main(void) {
    SIFState state;
    uint8_t *ee = (uint8_t *)calloc(1, 32u * 1024u * 1024u);
    assert(ee != NULL);
    sif_init(&state);

    assert(sif_set_reg(&state, SIF_LEGACY_REG_MSFLAG, 0x12345678u) == SIF_OK);
    assert(sif_get_reg(&state, SIF_LEGACY_REG_MSFLAG) == 0x12345678u);
    assert(sif_set_reg(&state, SIF_LEGACY_REG_MSFLAG, 0u) == SIF_OK);
    assert(sif_set_reg(&state, SIF_SYSREG_RPCINIT, SIF_STAT_SIFINIT) == SIF_OK);
    assert(sif_get_reg(&state, SIF_SYSREG_RPCINIT) == SIF_STAT_SIFINIT);
    assert(sif_set_reg(&state, 99u, 0u) == SIF_ERR_ARGUMENT);

    assert(sif_write_ee_reg(&state, SIF_EE_REG_BASE + SIF_REG_MSFLAG, 0x00030000u) == SIF_OK);
    assert(sif_read_iop_reg(&state, SIF_IOP_REG_BASE + SIF_REG_MSFLAG) == 0x00030000u);
    assert(sif_get_reg(&state, SIF_LEGACY_REG_MSFLAG) == 0x00030000u);
    assert(sif_write_iop_reg(&state, SIF_IOP_REG_BASE + SIF_REG_MSFLAG, 0x00010000u) == SIF_OK);
    assert(sif_read_ee_reg(&state, SIF_EE_REG_BASE + SIF_REG_MSFLAG) == 0x00020000u);
    assert(sif_get_reg(&state, SIF_LEGACY_REG_MSFLAG) == 0x00020000u);
    assert(sif_write_iop_reg(&state, SIF_IOP_REG_BASE + SIF_REG_SMFLAG, 0x00040000u) == SIF_OK);
    assert(sif_read_ee_reg(&state, SIF_EE_REG_BASE + SIF_REG_SMFLAG) == 0x00040000u);
    assert(sif_get_reg(&state, SIF_LEGACY_REG_SMFLAG) == 0x00040000u);
    assert(sif_write_ee_reg(&state, SIF_EE_REG_BASE + SIF_REG_SMFLAG, 0x00040000u) == SIF_OK);
    assert(sif_read_iop_reg(&state, SIF_IOP_REG_BASE + SIF_REG_SMFLAG) == 0u);
    assert(sif_get_reg(&state, SIF_LEGACY_REG_SMFLAG) == 0u);

    for (uint32_t i = 0; i < 64u; ++i) ee[0x00100000u + i] = (uint8_t)(i ^ 0xA5u);
    SIFDmaTransfer transfer = {0x00100000u, 0x00001000u, 64u, 0u};
    uint32_t id = 0u;
    assert(sif_submit_dma(&state, ee, 32u * 1024u * 1024u, &transfer, 1u, &id) == SIF_OK);
    assert(id != 0u);
    assert(sif_dma_status(&state, id) < 0);
    const uint8_t *iop = sif_iop_memory_const(&state, 0x00001000u, 64u);
    assert(iop != NULL && memcmp(iop, ee + 0x00100000u, 64u) == 0);

    /* Cached/uncached EE aliases resolve to the same physical RAM. */
    transfer.src = 0x80100000u;
    transfer.dest = 0x00002000u;
    assert(sif_submit_dma(&state, ee, 32u * 1024u * 1024u, &transfer, 1u, &id) == SIF_OK);
    iop = sif_iop_memory_const(&state, 0x00002000u, 64u);
    assert(iop != NULL && memcmp(iop, ee + 0x00100000u, 64u) == 0);

    /* Validate all descriptors before mutation: a bad second transfer is atomic. */
    transfer.src = 0x00100000u;
    transfer.dest = 0x00003000u;
    SIFDmaTransfer bad[2] = {transfer, {0xFFFFFFFFu, 0x00004000u, 64u, 0u}};
    memset(sif_iop_memory(&state, 0x3000u, 64u), 0xCC, 64u);
    assert(sif_submit_dma(&state, ee, 32u * 1024u * 1024u, bad, 2u, &id) == SIF_ERR_RANGE);
    iop = sif_iop_memory_const(&state, 0x3000u, 64u);
    for (uint32_t i = 0; i < 64u; ++i) assert(iop[i] == 0xCCu);

    assert(sif_iop_memory(&state, SIF_IOP_RAM_SIZE - 4u, 8u) == NULL);
    assert(sif_iop_memory(&state, 0u, 0u) != NULL);
    assert(sif_iop_memory(&state, 0x1C001000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_iop_memory(&state, 0x00201000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_iop_memory(&state, 0x1C201000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_iop_memory(&state, 0x1C401000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_iop_memory(&state, 0x1C601000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_iop_memory(&state, 0x9C201000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_iop_memory(&state, 0xBC601000u, 64u) == sif_iop_memory(&state, 0x1000u, 64u));
    assert(sif_dma_status(&state, 0u) < 0);
    sif_set_dchain(&state, 1);
    assert(state.dchain_enabled == 1u);

    free(ee);
    test_sif_fifo_bidirectional_and_wrap();
    puts("SIF HLE TESTS PASS");
    return 0;
}
