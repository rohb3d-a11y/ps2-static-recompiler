#include "iop_dma.h"

#include <string.h>

#define IOP_IRQ_DMA (1u << 3)
#define IOP_DICR_MASTER_ENABLE (1u << 23)
#define IOP_DICR2_TAG_SIF0 (1u << 9)
#define IOP_DICR2_TAG_SIF1 (1u << 10)
#define IOP_DMA_MAX_CHAIN_TAGS 4096u
#define IOP_DMA_MAX_WORDS_PER_TAG (1u << 20)

static uint32_t width_mask(unsigned width) {
    return width == 1u ? 0xFFu : width == 2u ? 0xFFFFu : UINT32_MAX;
}

static uint32_t read_lane(uint32_t value, uint32_t address, unsigned width) {
    return (value >> ((address & 3u) * 8u)) & width_mask(width);
}

static uint32_t write_lane(uint32_t old, uint32_t address,
                           unsigned width, uint32_t value) {
    unsigned shift = (address & 3u) * 8u;
    uint32_t mask = width_mask(width) << shift;
    return (old & ~mask) | ((value << shift) & mask);
}

static int memory_read(IOPDMAState *dma, uint32_t address,
                       void *destination, size_t bytes) {
    if (!dma->bus.read_memory) return 0;
    return dma->bus.read_memory(dma->bus.opaque, address, destination, bytes);
}

static int memory_write(IOPDMAState *dma, uint32_t address,
                        const void *source, size_t bytes) {
    if (!dma->bus.write_memory) return 0;
    return dma->bus.write_memory(dma->bus.opaque, address, source, bytes);
}

static int channel_enabled(const IOPDMAState *dma, unsigned channel) {
    const unsigned shift = channel == 9u ? 8u : 12u;
    return (dma->dmacen & 1u) != 0u &&
           (dma->dpcr2 & (1u << (shift + 3u))) != 0u;
}

static void dma_irq_update(IOPDMAState *dma, unsigned channel, int tag_irq) {
    uint32_t completion_flag = channel == 9u ? (1u << 26) : (1u << 27);
    uint32_t channel_mask = channel == 9u ? (1u << 18) : (1u << 19);
    if (tag_irq)
        dma->dicr2 |= channel == 9u ? IOP_DICR2_TAG_SIF0 : IOP_DICR2_TAG_SIF1;
    if ((dma->dicr2 & channel_mask) != 0u &&
        (dma->dicr2 & IOP_DICR_MASTER_ENABLE) != 0u)
        dma->dicr2 |= completion_flag;
    if ((dma->dicr2 & IOP_DICR_MASTER_ENABLE) != 0u &&
        (dma->dicr2 & (0x3Fu << 24)) != 0u && dma->bus.raise_irq)
        dma->bus.raise_irq(dma->bus.opaque, IOP_IRQ_DMA);
}

static void fail_channel(IOPDMAState *dma, IOPDmaChannel *channel,
                         unsigned channel_number, uint32_t error) {
    channel->error = error;
    channel->busy = 0u;
    channel->chcr &= ~IOP_DMA_CHCR_STR;
    ++dma->error_count;
    (void)channel_number;
}

static int sif0_send_bytes(IOPDMAState *dma, uint32_t address,
                           uint32_t words) {
    uint8_t buffer[4096];
    while (words != 0u) {
        uint32_t chunk = words > (uint32_t)(sizeof(buffer) / 4u)
            ? (uint32_t)(sizeof(buffer) / 4u) : words;
        size_t bytes = (size_t)chunk * 4u;
        if (!memory_read(dma, address, buffer, bytes)) return 0;
        if (sif_iop_send(dma->sif, buffer, bytes) != SIF_OK) return -1;
        address += (uint32_t)bytes;
        words -= chunk;
    }
    return 1;
}

static void service_sif0_chain(IOPDMAState *dma) {
    IOPDmaChannel *ch = &dma->sif0;
    uint32_t tags = 0u;
    if ((ch->chcr & IOP_DMA_CHCR_DIR) == 0u) {
        fail_channel(dma, ch, 9u, 1u); /* SIF0 is IOP -> EE (from RAM). */
        return;
    }
    while ((ch->chcr & IOP_DMA_CHCR_STR) != 0u) {
        uint8_t tag_bytes[8];
        if (++tags > IOP_DMA_MAX_CHAIN_TAGS ||
            !memory_read(dma, ch->tadr, tag_bytes, sizeof(tag_bytes))) {
            fail_channel(dma, ch, 9u, 2u);
            return;
        }
        uint32_t word0 = (uint32_t)tag_bytes[0] |
            ((uint32_t)tag_bytes[1] << 8) |
            ((uint32_t)tag_bytes[2] << 16) |
            ((uint32_t)tag_bytes[3] << 24);
        uint32_t word1 = (uint32_t)tag_bytes[4] |
            ((uint32_t)tag_bytes[5] << 8) |
            ((uint32_t)tag_bytes[6] << 16) |
            ((uint32_t)tag_bytes[7] << 24);
        uint32_t source = word0 & 0x00FFFFFFu;
        uint32_t words = word1 & 0x00FFFFFFu;
        int tag_irq = (word0 & (1u << 30)) != 0u;
        int end = (word0 & (1u << 31)) != 0u;
        ch->tadr += 8u;

        if ((ch->chcr & IOP_DMA_CHCR_TTE) != 0u) {
            uint8_t extra[8];
            if (!memory_read(dma, ch->tadr, extra, sizeof(extra))) {
                fail_channel(dma, ch, 9u, 3u);
                return;
            }
            if (sif_iop_send(dma->sif, extra, sizeof(extra)) != SIF_OK) {
                ch->tadr -= 8u;
                return; /* FIFO full: leave the channel busy for the next pump. */
            }
            ch->tadr += 8u;
        }

        if (words > IOP_DMA_MAX_WORDS_PER_TAG) {
            fail_channel(dma, ch, 9u, 4u);
            return;
        }
        int copied = sif0_send_bytes(dma, source, words);
        if (copied == 0) {
            fail_channel(dma, ch, 9u, 5u);
            return;
        }
        if (copied < 0) {
            ch->tadr -= (ch->chcr & IOP_DMA_CHCR_TTE) ? 16u : 8u;
            return; /* FIFO full; the next service call resumes at this tag. */
        }
        ch->madr = source + words * 4u;
        ch->bcr = words;
        ++dma->transfer_count;
        if (tag_irq) dma_irq_update(dma, 9u, 1);
        if (end) {
            ch->busy = 0u;
            ch->chcr &= ~IOP_DMA_CHCR_STR;
            dma_irq_update(dma, 9u, 0);
            return;
        }
    }
}

static void service_sif1_burst(IOPDMAState *dma) {
    IOPDmaChannel *ch = &dma->sif1;
    if ((ch->chcr & IOP_DMA_CHCR_DIR) != 0u) {
        fail_channel(dma, ch, 10u, 1u); /* SIF1 is EE -> IOP (to RAM). */
        return;
    }
    uint32_t block_words = ch->bcr & 0xFFFFu;
    uint32_t blocks = (ch->bcr >> 16) & 0xFFFFu;
    if (block_words == 0u) block_words = 0x10000u;
    if (blocks == 0u) blocks = 1u;
    uint64_t total_words = (uint64_t)block_words * blocks;
    if (total_words > IOP_DMA_MAX_WORDS_PER_TAG) {
        fail_channel(dma, ch, 10u, 2u);
        return;
    }
    uint8_t buffer[4096];
    while (total_words != 0u) {
        uint32_t chunk = total_words > (uint32_t)(sizeof(buffer) / 4u)
            ? (uint32_t)(sizeof(buffer) / 4u) : (uint32_t)total_words;
        size_t bytes = (size_t)chunk * 4u;
        if (sif_iop_receive(dma->sif, buffer, bytes) != SIF_OK)
            return; /* FIFO empty: transfer stays active until more EE data arrives. */
        if (!memory_write(dma, ch->madr, buffer, bytes)) {
            fail_channel(dma, ch, 10u, 3u);
            return;
        }
        ch->madr += (uint32_t)bytes;
        total_words -= chunk;
    }
    ch->bcr = 0u;
    ch->busy = 0u;
    ch->chcr &= ~IOP_DMA_CHCR_STR;
    ++dma->transfer_count;
    dma_irq_update(dma, 10u, 0);
}

void iop_dma_init(IOPDMAState *dma, SIFState *sif, const IOPDmaBus *bus) {
    if (!dma) return;
    memset(dma, 0, sizeof(*dma));
    dma->sif = sif;
    if (bus) dma->bus = *bus;
    dma->dmacen = 1u;
    dma->dpcr2 = 0x0000F000u | 0x00000F00u; /* SIF0/SIF1 channel enables at reset default. */
}

void iop_dma_service(IOPDMAState *dma) {
    if (!dma || !dma->sif) return;
    if (!channel_enabled(dma, 9u) || !channel_enabled(dma, 10u)) {
        /* Only suppress channels whose own enable bit is off. */
    }
    if ((dma->sif0.chcr & IOP_DMA_CHCR_STR) != 0u && channel_enabled(dma, 9u))
        service_sif0_chain(dma);
    if ((dma->sif1.chcr & IOP_DMA_CHCR_STR) != 0u && channel_enabled(dma, 10u))
        service_sif1_burst(dma);
}

int iop_dma_read_register(IOPDMAState *dma, uint32_t address,
                          unsigned width, uint32_t *value) {
    if (!dma || !value || (width != 1u && width != 2u && width != 4u))
        return 0;
    uint32_t base = address & ~3u;
    uint32_t reg = 0u;
    IOPDmaChannel *ch = NULL;
    if (base >= IOP_DMA_D9_BASE && base <= IOP_DMA_D9_BASE + 0xCu) {
        ch = &dma->sif0;
        reg = base - IOP_DMA_D9_BASE;
    } else if (base >= IOP_DMA_D10_BASE && base <= IOP_DMA_D10_BASE + 8u) {
        ch = &dma->sif1;
        reg = base - IOP_DMA_D10_BASE;
    } else if (base == IOP_DMA_DPCR2) reg = 0x100u;
    else if (base == IOP_DMA_DICR2) reg = 0x104u;
    else if (base == IOP_DMA_DMACEN) reg = 0x108u;
    else return 0;

    if (reg == 0x100u) *value = dma->dpcr2;
    else if (reg == 0x104u) *value = dma->dicr2;
    else if (reg == 0x108u) *value = dma->dmacen;
    else if (reg == 0u) *value = ch->madr;
    else if (reg == 4u) *value = ch->bcr;
    else if (reg == 8u) *value = ch->chcr;
    else if (reg == 12u) *value = ch->tadr;
    *value = read_lane(*value, address, width);
    return 1;
}

int iop_dma_write_register(IOPDMAState *dma, uint32_t address,
                           unsigned width, uint32_t value) {
    if (!dma || (width != 1u && width != 2u && width != 4u)) return 0;
    uint32_t base = address & ~3u;
    IOPDmaChannel *ch = NULL;
    uint32_t *register_value = NULL;
    if (base >= IOP_DMA_D9_BASE && base <= IOP_DMA_D9_BASE + 0xCu) {
        ch = &dma->sif0;
        if (base == IOP_DMA_D9_BASE) register_value = &ch->madr;
        else if (base == IOP_DMA_D9_BASE + 4u) register_value = &ch->bcr;
        else if (base == IOP_DMA_D9_BASE + 8u) register_value = &ch->chcr;
        else register_value = &ch->tadr;
    } else if (base >= IOP_DMA_D10_BASE && base <= IOP_DMA_D10_BASE + 8u) {
        ch = &dma->sif1;
        if (base == IOP_DMA_D10_BASE) register_value = &ch->madr;
        else if (base == IOP_DMA_D10_BASE + 4u) register_value = &ch->bcr;
        else register_value = &ch->chcr;
    } else if (base == IOP_DMA_DPCR2) {
        dma->dpcr2 = write_lane(dma->dpcr2, address, width, value);
        iop_dma_service(dma);
        return 1;
    } else if (base == IOP_DMA_DICR2) {
        uint32_t merged = write_lane(dma->dicr2, address, width, value);
        dma->dicr2 &= ~(merged & (0x1FFFu | (0x3Fu << 24)));
        dma->dicr2 = (dma->dicr2 & ~ (0x3Fu << 16)) | (merged & (0x3Fu << 16));
        dma->dicr2 = (dma->dicr2 & ~(1u << 23)) | (merged & (1u << 23));
        return 1;
    } else if (base == IOP_DMA_DMACEN) {
        dma->dmacen = write_lane(dma->dmacen, address, width, value) & 1u;
        iop_dma_service(dma);
        return 1;
    } else return 0;

    *register_value = base == IOP_DMA_D9_BASE + 8u ||
                      base == IOP_DMA_D10_BASE + 8u
        ? write_lane(*register_value, address, width, value)
        : write_lane(*register_value, address, width, value);
    if ((base == IOP_DMA_D9_BASE + 8u || base == IOP_DMA_D10_BASE + 8u) &&
        (ch->chcr & IOP_DMA_CHCR_STR)) {
        ch->busy = 1u;
        if (base == IOP_DMA_D9_BASE + 8u &&
            (ch->chcr & IOP_DMA_CHCR_MODE_MASK) == IOP_DMA_CHCR_MODE_CHAIN)
            iop_dma_service(dma);
        else if (base == IOP_DMA_D10_BASE + 8u &&
                 (ch->chcr & IOP_DMA_CHCR_MODE_MASK) == IOP_DMA_CHCR_MODE_BURST)
            iop_dma_service(dma);
        else if ((ch->chcr & IOP_DMA_CHCR_MODE_MASK) != IOP_DMA_CHCR_MODE_BURST)
            fail_channel(dma, ch, base == IOP_DMA_D9_BASE + 8u ? 9u : 10u, 4u);
    }
    return 1;
}

const char *iop_dma_last_error(const IOPDMAState *dma, unsigned channel) {
    if (!dma) return "invalid DMA state";
    const IOPDmaChannel *ch = channel == 9u ? &dma->sif0 :
                              channel == 10u ? &dma->sif1 : NULL;
    if (!ch) return "unknown channel";
    switch (ch->error) {
    case 0: return "none";
    case 1: return "invalid direction";
    case 2: return "tag limit or transfer size exceeded";
    case 3: return "memory bounds or transfer destination failure";
    case 4: return "unsupported DMA mode";
    case 5: return "source memory read failure";
    default: return "unknown DMA error";
    }
}
