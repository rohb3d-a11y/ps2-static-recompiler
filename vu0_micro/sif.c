#include "sif.h"

#include <string.h>

static int sif_ee_physical(uint32_t address, size_t ee_ram_size,
                           uint32_t bytes, size_t *physical) {
    uint64_t offset;
    if (address >= 0x30100000u && address < 0x32000000u)
        offset = (uint64_t)address - 0x30000000u;
    else
        offset = (uint64_t)(address & 0x1FFFFFFFu);

    if (offset > ee_ram_size || (uint64_t)bytes > (uint64_t)ee_ram_size - offset)
        return 0;
    if (physical) *physical = (size_t)offset;
    return 1;
}

static int sif_iop_physical(uint32_t address, size_t bytes, size_t *physical) {
    const uint32_t bus_address = address & 0x1FFFFFFFu;
    uint64_t offset;
    if (bus_address >= 0x1C000000u && bus_address < 0x1C800000u) {
        offset = ((uint64_t)bus_address - 0x1C000000u) & (SIF_IOP_RAM_SIZE - 1u);
    } else {
        if (bus_address >= 0x00800000u) return 0;
        offset = (uint64_t)(bus_address & (SIF_IOP_RAM_SIZE - 1u));
    }
    if (offset > SIF_IOP_RAM_SIZE ||
        (uint64_t)bytes > (uint64_t)SIF_IOP_RAM_SIZE - offset)
        return 0;
    if (physical) *physical = (size_t)offset;
    return 1;
}

void sif_init(SIFState *state) {
    if (!state) return;
    memset(state, 0, sizeof(*state));
    state->next_dma_id = 1u;
}

static uint32_t sif_ctrl_read(const SIFState *state, int iop_side) {
    /* Documented SIF_CTRL fixed bits: bit 1 is set, bits 28-31 read as F,
       and bit 8 is set on EE but clear on IOP. Other bits remain stateful. */
    uint32_t value = state->regs[4] & 0x0FFFFEFDu;
    value |= 0xF0000002u;
    if (!iop_side) value |= 0x00000100u;
    return value;
}

static int sif_reg_index(uint32_t offset) {
    switch (offset) {
    case SIF_REG_MSCOM: return 0;
    case SIF_REG_SMCOM: return 1;
    case SIF_REG_MSFLAG: return 2;
    case SIF_REG_SMFLAG: return 3;
    case SIF_REG_CTRL: return 4;
    case SIF_REG_BD6: return 5;
    default: return -1;
    }
}

uint32_t sif_read_ee_reg(const SIFState *state, uint32_t address) {
    if (!state || address < SIF_EE_REG_BASE || address > SIF_EE_REG_BASE + SIF_REG_BD6)
        return 0u;
    int index = sif_reg_index(address - SIF_EE_REG_BASE);
    if (index < 0) return 0u;
    if (index == 4) return sif_ctrl_read(state, 0);
    return state->regs[index];
}

SIFResult sif_write_ee_reg(SIFState *state, uint32_t address, uint32_t value) {
    if (!state || address < SIF_EE_REG_BASE || address > SIF_EE_REG_BASE + SIF_REG_BD6)
        return SIF_ERR_ARGUMENT;
    int index = sif_reg_index(address - SIF_EE_REG_BASE);
    if (index < 0) return SIF_ERR_ARGUMENT;
    if (index == 3) state->regs[index] &= ~value; /* SMFLAG: write-one-to-clear */
    else if (index == 2) state->regs[index] |= value; /* MSFLAG: EE sets IOP flags */
    else state->regs[index] = value;
    if (index == 2) state->legacy_regs[SIF_LEGACY_REG_MSFLAG] = state->regs[index];
    if (index == 3) state->legacy_regs[SIF_LEGACY_REG_SMFLAG] = state->regs[index];
    return SIF_OK;
}

uint32_t sif_read_iop_reg(const SIFState *state, uint32_t address) {
    if (!state || address < SIF_IOP_REG_BASE || address > SIF_IOP_REG_BASE + SIF_REG_BD6)
        return 0u;
    int index = sif_reg_index(address - SIF_IOP_REG_BASE);
    if (index < 0) return 0u;
    if (index == 4) return sif_ctrl_read(state, 1);
    return state->regs[index];
}

SIFResult sif_write_iop_reg(SIFState *state, uint32_t address, uint32_t value) {
    if (!state || address < SIF_IOP_REG_BASE || address > SIF_IOP_REG_BASE + SIF_REG_BD6)
        return SIF_ERR_ARGUMENT;
    int index = sif_reg_index(address - SIF_IOP_REG_BASE);
    if (index < 0) return SIF_ERR_ARGUMENT;
    if (index == 2) state->regs[index] &= ~value; /* MSFLAG: IOP acknowledges EE flags */
    else if (index == 3) state->regs[index] |= value; /* SMFLAG: IOP sets EE flags */
    else state->regs[index] = value;
    if (index == 2) state->legacy_regs[SIF_LEGACY_REG_MSFLAG] = state->regs[index];
    if (index == 3) state->legacy_regs[SIF_LEGACY_REG_SMFLAG] = state->regs[index];
    return SIF_OK;
}

SIFResult sif_set_reg(SIFState *state, uint32_t reg, uint32_t value) {
    if (!state) return SIF_ERR_ARGUMENT;
    if (reg >= SIF_REG_ID_SYSTEM && reg <= SIF_REG_ID_SYSTEM + 2u) {
        state->sys_regs[reg - SIF_REG_ID_SYSTEM] = value;
        return SIF_OK;
    }
    if (reg >= SIF_LEGACY_REG_MAINADDR && reg <= SIF_LEGACY_REG_SMFLAG) {
        state->legacy_regs[reg] = value;
        if (reg == SIF_LEGACY_REG_MSFLAG) state->regs[2] = value;
        else if (reg == SIF_LEGACY_REG_SMFLAG) state->regs[3] = value;
        return SIF_OK;
    }
    return SIF_ERR_ARGUMENT;
}

uint32_t sif_get_reg(const SIFState *state, uint32_t reg) {
    if (!state) return 0u;
    if (reg >= SIF_REG_ID_SYSTEM && reg <= SIF_REG_ID_SYSTEM + 2u)
        return state->sys_regs[reg - SIF_REG_ID_SYSTEM];
    if (reg >= SIF_LEGACY_REG_MAINADDR && reg <= SIF_LEGACY_REG_SMFLAG)
        return state->legacy_regs[reg];
    return 0u;
}

uint8_t *sif_iop_memory(SIFState *state, uint32_t address, size_t bytes) {
    size_t physical = 0;
    if (!state || !sif_iop_physical(address, bytes, &physical)) return NULL;
    return state->iop_ram + physical;
}

const uint8_t *sif_iop_memory_const(const SIFState *state, uint32_t address, size_t bytes) {
    size_t physical = 0;
    if (!state || !sif_iop_physical(address, bytes, &physical)) return NULL;
    return state->iop_ram + physical;
}


static SIFResult sif_fifo_write(uint8_t *fifo, uint32_t *head,
                                uint32_t *used, const void *data, size_t bytes) {
    if (!fifo || !head || !used || (!data && bytes != 0u))
        return SIF_ERR_ARGUMENT;
    if (bytes > SIF_FIFO_CAPACITY - *used)
        return SIF_ERR_CAPACITY;
    const uint8_t *src = (const uint8_t *)data;
    size_t first = bytes;
    if (first > SIF_FIFO_CAPACITY - *head) first = SIF_FIFO_CAPACITY - *head;
    if (first) memcpy(fifo + *head, src, first);
    if (bytes > first) memcpy(fifo, src + first, bytes - first);
    *head = (uint32_t)((*head + bytes) % SIF_FIFO_CAPACITY);
    *used += (uint32_t)bytes;
    return SIF_OK;
}

static SIFResult sif_fifo_read(uint8_t *fifo, uint32_t *tail,
                               uint32_t *used, void *data, size_t bytes) {
    if (!fifo || !tail || !used || (!data && bytes != 0u))
        return SIF_ERR_ARGUMENT;
    if (bytes > *used)
        return SIF_ERR_CAPACITY;
    uint8_t *dst = (uint8_t *)data;
    size_t first = bytes;
    if (first > SIF_FIFO_CAPACITY - *tail) first = SIF_FIFO_CAPACITY - *tail;
    if (first) memcpy(dst, fifo + *tail, first);
    if (bytes > first) memcpy(dst + first, fifo, bytes - first);
    *tail = (uint32_t)((*tail + bytes) % SIF_FIFO_CAPACITY);
    *used -= (uint32_t)bytes;
    return SIF_OK;
}

/* SIF1 carries EE -> IOP. SIF0 carries IOP -> EE. */
SIFResult sif_ee_send(SIFState *state, const void *data, size_t bytes) {
    if (!state) return SIF_ERR_ARGUMENT;
    return sif_fifo_write(state->fifo_sif1, &state->sif1_head,
                          &state->sif1_used, data, bytes);
}
SIFResult sif_iop_receive(SIFState *state, void *data, size_t bytes) {
    if (!state) return SIF_ERR_ARGUMENT;
    return sif_fifo_read(state->fifo_sif1, &state->sif1_tail,
                         &state->sif1_used, data, bytes);
}
SIFResult sif_iop_send(SIFState *state, const void *data, size_t bytes) {
    if (!state) return SIF_ERR_ARGUMENT;
    return sif_fifo_write(state->fifo_sif0, &state->sif0_head,
                          &state->sif0_used, data, bytes);
}
SIFResult sif_ee_receive(SIFState *state, void *data, size_t bytes) {
    if (!state) return SIF_ERR_ARGUMENT;
    return sif_fifo_read(state->fifo_sif0, &state->sif0_tail,
                         &state->sif0_used, data, bytes);
}
uint32_t sif_fifo_available(const SIFState *state, int iop_to_ee) {
    if (!state) return 0u;
    return iop_to_ee ? state->sif0_used : state->sif1_used;
}

SIFResult sif_submit_dma(SIFState *state,
                         uint8_t *ee_ram,
                         size_t ee_ram_size,
                         const SIFDmaTransfer *transfers,
                         uint32_t count,
                         uint32_t *transfer_id) {
    size_t ee_offsets[SIF_MAX_DMA_TRANSFERS];
    size_t iop_offsets[SIF_MAX_DMA_TRANSFERS];
    uint8_t directions[SIF_MAX_DMA_TRANSFERS];

    if (!state || !ee_ram || !transfers || !transfer_id || count == 0u)
        return SIF_ERR_ARGUMENT;
    if (count > SIF_MAX_DMA_TRANSFERS)
        return SIF_ERR_CAPACITY;

    /* Validate the entire list before copying any bytes, so a bad later tag
       cannot leave a partially applied SIF transfer list. */
    for (uint32_t i = 0; i < count; ++i) {
        const SIFDmaTransfer *t = &transfers[i];
        size_t ee_offset = 0u, iop_offset = 0u;
        if (t->size == 0u) return SIF_ERR_RANGE;
        if (sif_ee_physical(t->src, ee_ram_size, t->size, &ee_offset) &&
            sif_iop_physical(t->dest, t->size, &iop_offset)) {
            directions[i] = 0u; /* EE -> IOP */
            ee_offsets[i] = ee_offset;
            iop_offsets[i] = iop_offset;
        } else if (sif_iop_physical(t->src, t->size, &iop_offset) &&
                   sif_ee_physical(t->dest, ee_ram_size, t->size, &ee_offset)) {
            directions[i] = 1u; /* IOP -> EE */
            ee_offsets[i] = ee_offset;
            iop_offsets[i] = iop_offset;
        } else {
            return SIF_ERR_RANGE;
        }
    }

    for (uint32_t i = 0; i < count; ++i) {
        if (directions[i] == 0u)
            memcpy(state->iop_ram + iop_offsets[i], ee_ram + ee_offsets[i], transfers[i].size);
        else
            memcpy(ee_ram + ee_offsets[i], state->iop_ram + iop_offsets[i], transfers[i].size);
    }

    uint32_t id = state->next_dma_id++;
    if (id == 0u) id = state->next_dma_id++;
    SIFDmaRecord *record = &state->dma_history[state->dma_cursor];
    record->id = id;
    record->status = -1; /* synchronous HLE transfer: negative means complete */
    record->used = 1u;
    state->dma_cursor = (state->dma_cursor + 1u) % SIF_DMA_HISTORY;
    ++state->dma_count;
    *transfer_id = id;
    return SIF_OK;
}

int32_t sif_dma_status(const SIFState *state, uint32_t transfer_id) {
    if (!state || transfer_id == 0u) return -1;
    for (uint32_t i = 0; i < SIF_DMA_HISTORY; ++i) {
        const SIFDmaRecord *record = &state->dma_history[i];
        if (record->used && record->id == transfer_id) return record->status;
    }
    /* An old, evicted transfer cannot still be pending in this synchronous model. */
    return -1;
}

SIFResult sif_dma_begin(SIFState *state, uint32_t *transfer_id) {
    if (!state || !transfer_id) return SIF_ERR_ARGUMENT;
    uint32_t id = state->next_dma_id++;
    if (id == 0u) id = state->next_dma_id++;
    SIFDmaRecord *record = &state->dma_history[state->dma_cursor];
    record->id = id;
    record->status = 1; /* Positive means queued; zero means in progress. */
    record->used = 1u;
    state->dma_cursor = (state->dma_cursor + 1u) % SIF_DMA_HISTORY;
    ++state->dma_count;
    *transfer_id = id;
    return SIF_OK;
}

void sif_dma_mark_in_progress(SIFState *state) {
    if (!state) return;
    for (uint32_t i = 0u; i < SIF_DMA_HISTORY; ++i) {
        SIFDmaRecord *record = &state->dma_history[i];
        if (record->used && record->status > 0) record->status = 0;
    }
}

void sif_dma_set_status(SIFState *state, uint32_t transfer_id, int32_t status) {
    if (!state || transfer_id == 0u) return;
    for (uint32_t i = 0u; i < SIF_DMA_HISTORY; ++i) {
        SIFDmaRecord *record = &state->dma_history[i];
        if (record->used && record->id == transfer_id) {
            record->status = status;
            return;
        }
    }
}

void sif_dma_complete_pending(SIFState *state) {
    if (!state) return;
    for (uint32_t i = 0u; i < SIF_DMA_HISTORY; ++i) {
        SIFDmaRecord *record = &state->dma_history[i];
        if (record->used && record->status >= 0) record->status = -1;
    }
}

void sif_dma_fail_pending(SIFState *state) {
    if (!state) return;
    for (uint32_t i = 0u; i < SIF_DMA_HISTORY; ++i) {
        SIFDmaRecord *record = &state->dma_history[i];
        if (record->used && record->status >= 0) record->status = -2;
    }
}

void sif_set_dchain(SIFState *state, int enabled) {
    if (state) state->dchain_enabled = enabled ? 1u : 0u;
}
