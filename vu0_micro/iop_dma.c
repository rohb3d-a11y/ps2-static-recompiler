#include "iop_dma.h"

#include <string.h>
#include <stdio.h>

#define IOP_IRQ_DMA (1u << 3)
#define IOP_DICR_MASTER_ENABLE (1u << 23)
#define IOP_CHCR_TR (1u << 24)
#define IOP_CHCR_LI (1u << 10)
#define IOP_CHCR_CO (1u << 9)
#define IOP_CHCR_TTE (1u << 8)
#define IOP_CHCR_DR (1u << 0)
#define IOP_DMA_MAX_CHAIN_TAGS 4096u
#define IOP_DMA_CHUNK_BYTES 4096u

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
    return dma->bus.read_memory &&
        dma->bus.read_memory(dma->bus.opaque, address, destination, bytes);
}
static int memory_write(IOPDMAState *dma, uint32_t address,
                        const void *source, size_t bytes) {
    return dma->bus.write_memory &&
        dma->bus.write_memory(dma->bus.opaque, address, source, bytes);
}

static int channel_enabled(const IOPDMAState *dma, unsigned channel) {
    unsigned shift = channel == 9u ? 8u : 12u;
    return (dma->dmacen & 1u) != 0u &&
           (dma->dpcr2 & (1u << (shift + 3u))) != 0u;
}

static void update_master_irq(IOPDMAState *dma) {
    uint32_t completion_flags = dma->dicr2 & (0x3Fu << 24);
    uint32_t tag_flags = dma->dicr2 & 0x1FFFu;
    if (((completion_flags != 0u) &&
         (dma->dicr & IOP_DICR_MASTER_ENABLE) != 0u) || tag_flags != 0u) {
        if (dma->bus.raise_irq) dma->bus.raise_irq(dma->bus.opaque, IOP_IRQ_DMA);
    }
}

static void dma_tag_irq(IOPDMAState *dma, unsigned channel_number) {
    dma->dicr2 |= channel_number == 9u ? (1u << 9) : (1u << 10);
    update_master_irq(dma);
}

static void dma_complete(IOPDMAState *dma, IOPDmaChannel *channel,
                         unsigned channel_number, int tag_irq) {
    uint32_t mask = channel_number == 9u ? (1u << 18) : (1u << 19);
    uint32_t flag = channel_number == 9u ? (1u << 26) : (1u << 27);
    if ((dma->dicr2 & mask) != 0u &&
        (dma->dicr & IOP_DICR_MASTER_ENABLE) != 0u)
        dma->dicr2 |= flag;
    if (tag_irq)
        dma->dicr2 |= channel_number == 9u ? (1u << 9) : (1u << 10);
    channel->busy = 0u;
    channel->remaining_words = 0u;
    channel->chcr &= ~IOP_CHCR_TR;
    ++dma->transfer_count;
    update_master_irq(dma);
}

static void fail_channel(IOPDMAState *dma, IOPDmaChannel *channel,
                         uint32_t error) {
    channel->error = error;
    channel->busy = 0u;
    channel->remaining_words = 0u;
    channel->chcr &= ~IOP_CHCR_TR;
    ++dma->error_count;
}

static uint32_t bcr_total_words(uint32_t bcr) {
    uint32_t block_words = bcr & 0xFFFFu;
    uint32_t blocks = (bcr >> 16) & 0xFFFFu;
    if (block_words == 0u) block_words = 0x10000u;
    if (blocks == 0u) blocks = 1u;
    uint64_t total = (uint64_t)block_words * blocks;
    return total > UINT32_MAX ? UINT32_MAX : (uint32_t)total;
}

static void service_sif0_burst(IOPDMAState *dma) {
    IOPDmaChannel *ch = &dma->sif0;
    uint8_t buffer[IOP_DMA_CHUNK_BYTES];
    if ((ch->chcr & IOP_CHCR_DR) == 0u) {
        fail_channel(dma, ch, 1u); /* SIF0 is IOP -> EE (from RAM). */
        return;
    }
    if (!ch->busy) {
        ch->remaining_words = bcr_total_words(ch->bcr);
        ch->busy = 1u;
    }
    while (ch->remaining_words != 0u) {
        uint32_t fifo_free = SIF_FIFO_CAPACITY -
            sif_fifo_available(dma->sif, 1);
        uint32_t available_words = fifo_free / 4u;
        if (available_words == 0u) return;
        uint32_t chunk = ch->remaining_words;
        if (chunk > (uint32_t)(sizeof(buffer) / 4u)) chunk = (uint32_t)(sizeof(buffer) / 4u);
        if (chunk > available_words) chunk = available_words;
        size_t bytes = (size_t)chunk * 4u;
        if (!memory_read(dma, ch->madr, buffer, bytes)) {
            fail_channel(dma, ch, 2u);
            return;
        }
        if (sif_iop_send(dma->sif, buffer, bytes) != SIF_OK) return;
        ch->madr += (uint32_t)bytes;
        ch->remaining_words -= chunk;
    }
    ch->bcr = 0u;
    dma_complete(dma, ch, 9u, 0);
}

static void service_sif0_chain(IOPDMAState *dma) {
    IOPDmaChannel *ch = &dma->sif0;
    uint8_t buffer[IOP_DMA_CHUNK_BYTES];
    uint32_t tags_seen = 0u;
    if ((ch->chcr & IOP_CHCR_DR) == 0u) {
        fail_channel(dma, ch, 1u);
        return;
    }
    ch->busy = 1u;
    while ((ch->chcr & IOP_CHCR_TR) != 0u) {
        if (!ch->tag_active) {
            uint8_t tag_bytes[8];
            if (++tags_seen > IOP_DMA_MAX_CHAIN_TAGS ||
                !memory_read(dma, ch->tadr, tag_bytes, sizeof(tag_bytes))) {
                fail_channel(dma, ch, 3u);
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
            ch->tag_source = word0 & 0x00FFFFFFu;
            ch->remaining_words = word1 & 0x00FFFFFFu;
            ch->tag_irq = (word0 >> 30) & 1u;
            ch->tag_end = (word0 >> 31) & 1u;
            ch->tadr += 8u;
            ch->tag_active = 1u;
            ch->tag_extra_pending = (ch->chcr & IOP_CHCR_TTE) != 0u;
            if (ch->tag_extra_pending) {
                if (!memory_read(dma, ch->tadr, ch->tag_extra, sizeof(ch->tag_extra))) {
                    fail_channel(dma, ch, 3u);
                    return;
                }
                ch->tadr += 8u;
            }
        }

        if (ch->tag_extra_pending) {
            if (SIF_FIFO_CAPACITY - sif_fifo_available(dma->sif, 1) < 8u) return;
            if (sif_iop_send(dma->sif, ch->tag_extra, 8u) != SIF_OK) return;
            ch->tag_extra_pending = 0u;
        }
        if (ch->remaining_words == 0u) {
            int tag_irq = ch->tag_irq != 0u;
            int tag_end = ch->tag_end != 0u;
            ch->tag_source = 0u;
            ch->tag_active = 0u;
            ch->tag_irq = ch->tag_end = 0u;
            if (tag_irq) dma_tag_irq(dma, 9u);
            if (tag_end) { dma_complete(dma, ch, 9u, 0); return; }
            continue;
        }

        uint32_t fifo_free_words =
            (SIF_FIFO_CAPACITY - sif_fifo_available(dma->sif, 1)) / 4u;
        if (fifo_free_words == 0u) return;
        uint32_t chunk = ch->remaining_words;
        if (chunk > (uint32_t)(sizeof(buffer) / 4u)) chunk = (uint32_t)(sizeof(buffer) / 4u);
        if (chunk > fifo_free_words) chunk = fifo_free_words;
        size_t bytes = (size_t)chunk * 4u;
        if (!memory_read(dma, ch->tag_source, buffer, bytes)) {
            fail_channel(dma, ch, 2u);
            return;
        }
        if (sif_iop_send(dma->sif, buffer, bytes) != SIF_OK) return;
        ch->tag_source += (uint32_t)bytes;
        ch->madr = ch->tag_source;
        ch->remaining_words -= chunk;
        ch->bcr = ch->remaining_words;

        if (ch->remaining_words == 0u) {
            int tag_irq = ch->tag_irq != 0u;
            int tag_end = ch->tag_end != 0u;
            ch->tag_source = 0u;
            ch->tag_irq = 0u;
            ch->tag_end = 0u;
            ch->tag_active = 0u;
            if (tag_irq) dma_tag_irq(dma, 9u);
            if (tag_end) { dma_complete(dma, ch, 9u, 0); return; }
        }
    }
}

static void service_sif1_burst(IOPDMAState *dma) {
    IOPDmaChannel *ch = &dma->sif1;
    uint8_t buffer[IOP_DMA_CHUNK_BYTES];
    if ((ch->chcr & IOP_CHCR_DR) != 0u) {
        fail_channel(dma, ch, 1u); /* SIF1 is EE -> IOP (to RAM). */
        return;
    }
    if (!ch->busy) {
        ch->remaining_words = bcr_total_words(ch->bcr);
        ch->busy = 1u;
    }
    fprintf(stderr, "[iop-dma-debug] start rem=%u bcr=%08X fifo=%u chcr=%08X\\n",
            ch->remaining_words, ch->bcr, sif_fifo_available(dma->sif, 0), ch->chcr);
    while (ch->remaining_words != 0u) {
        uint32_t available_words = sif_fifo_available(dma->sif, 0) / 4u;
        fprintf(stderr, "[iop-dma-debug] loop rem=%u avail_words=%u\\n",
                ch->remaining_words, available_words);
        if (available_words == 0u) return;
        uint32_t chunk = ch->remaining_words;
        if (chunk > (uint32_t)(sizeof(buffer) / 4u)) chunk = (uint32_t)(sizeof(buffer) / 4u);
        if (chunk > available_words) chunk = available_words;
        size_t bytes = (size_t)chunk * 4u;
        if (sif_iop_receive(dma->sif, buffer, bytes) != SIF_OK) return;
        if (!memory_write(dma, ch->madr, buffer, bytes)) {
            fail_channel(dma, ch, 2u);
            return;
        }
        ch->madr += (uint32_t)bytes;
        ch->remaining_words -= chunk;
        fprintf(stderr, "[iop-dma-debug] copied=%u rem_after=%u fifo_after=%u\\n",
                chunk, ch->remaining_words, sif_fifo_available(dma->sif, 0));
    }
    fprintf(stderr, "[iop-dma-debug] complete rem=%u\\n", ch->remaining_words);
    ch->bcr = 0u;
    dma_complete(dma, ch, 10u, 0);
}

static void service_sif1_chain(IOPDMAState *dma) {
    IOPDmaChannel *ch = &dma->sif1;
    uint8_t tag[8];
    uint8_t buffer[IOP_DMA_CHUNK_BYTES];
    uint32_t tags_seen = 0u;
    if ((ch->chcr & IOP_CHCR_DR) != 0u) {
        fail_channel(dma, ch, 1u);
        return;
    }
    ch->busy = 1u;
    while ((ch->chcr & IOP_CHCR_TR) != 0u) {
        if (!ch->tag_active) {
            if (++tags_seen > IOP_DMA_MAX_CHAIN_TAGS ||
                sif_iop_receive(dma->sif, tag, sizeof(tag)) != SIF_OK)
                return; /* Destination-chain tag not yet available. */
            uint32_t address = (uint32_t)tag[0] |
                ((uint32_t)tag[1] << 8) |
                ((uint32_t)tag[2] << 16) |
                ((uint32_t)tag[3] << 24);
            uint32_t count = (uint32_t)tag[4] |
                ((uint32_t)tag[5] << 8) |
                ((uint32_t)tag[6] << 16) |
                ((uint32_t)tag[7] << 24);
            ch->tag_source = address & 0x00FFFFFFu;
            ch->remaining_words = count & 0x00FFFFFFu;
            ch->tag_end = (count & (1u << 31)) != 0u;
            ch->tag_active = 1u;
            if (ch->remaining_words == 0u && ch->tag_end) {
                ch->tag_source = 0u;
                ch->tag_active = 0u;
                dma_complete(dma, ch, 10u, 0);
                return;
            }
        }
        uint32_t available_words = sif_fifo_available(dma->sif, 0) / 4u;
        if (available_words == 0u) return;
        uint32_t chunk = ch->remaining_words;
        if (chunk > (uint32_t)(sizeof(buffer) / 4u)) chunk = (uint32_t)(sizeof(buffer) / 4u);
        if (chunk > available_words) chunk = available_words;
        size_t bytes = (size_t)chunk * 4u;
        if (sif_iop_receive(dma->sif, buffer, bytes) != SIF_OK) return;
        if (!memory_write(dma, ch->tag_source, buffer, bytes)) {
            fail_channel(dma, ch, 2u);
            return;
        }
        ch->tag_source += (uint32_t)bytes;
        ch->madr = ch->tag_source;
        ch->remaining_words -= chunk;
        if (ch->remaining_words == 0u) {
            int end = ch->tag_end != 0u;
            ch->tag_source = 0u;
            ch->tag_end = 0u;
            ch->tag_active = 0u;
            if (end) { dma_complete(dma, ch, 10u, 0); return; }
        }
    }
}

void iop_dma_init(IOPDMAState *dma, SIFState *sif, const IOPDmaBus *bus) {
    if (!dma) return;
    memset(dma, 0, sizeof(*dma));
    dma->sif = sif;
    if (bus) dma->bus = *bus;
    dma->dmacen = 1u;
    dma->dpcr2 = 0x07777777u; /* PS2 reset-like priority state; BIOS enables channels. */
}

void iop_dma_service(IOPDMAState *dma) {
    if (!dma || !dma->sif || (dma->dmacen & 1u) == 0u) return;
    if (channel_enabled(dma, 9u) && (dma->sif0.chcr & IOP_CHCR_TR)) {
        if (dma->sif0.chcr & IOP_CHCR_LI) service_sif0_chain(dma);
        else service_sif0_burst(dma);
    }
    if (channel_enabled(dma, 10u) && (dma->sif1.chcr & IOP_CHCR_TR)) {
        if (dma->sif1.chcr & IOP_CHCR_LI) service_sif1_chain(dma);
        else service_sif1_burst(dma);
    }
}

int iop_dma_read_register(IOPDMAState *dma, uint32_t address,
                          unsigned width, uint32_t *value) {
    if (!dma || !value || (width != 1u && width != 2u && width != 4u)) return 0;
    uint32_t base = address & ~3u;
    IOPDmaChannel *ch = NULL;
    uint32_t reg = 0u;
    if (base >= IOP_DMA_D9_BASE && base <= IOP_DMA_D9_BASE + 0xCu) {
        ch = &dma->sif0; reg = base - IOP_DMA_D9_BASE;
    } else if (base >= IOP_DMA_D10_BASE && base <= IOP_DMA_D10_BASE + 8u) {
        ch = &dma->sif1; reg = base - IOP_DMA_D10_BASE;
    } else if (base == IOP_DMA_DPCR2) reg = 0x100u;
    else if (base == IOP_DMA_DICR2) reg = 0x104u;
    else if (base == IOP_DMA_DICR) reg = 0x10Cu;
    else if (base == IOP_DMA_DMACEN) reg = 0x108u;
    else return 0;

    if (reg == 0x100u) *value = dma->dpcr2;
    else if (reg == 0x104u) *value = dma->dicr2;
    else if (reg == 0x108u) *value = dma->dmacen;
    else if (reg == 0x10Cu) {
        uint32_t master = ((dma->dicr & IOP_DICR_MASTER_ENABLE) &&
            ((dma->dicr2 & (0x3Fu << 24)) != 0u)) ? (1u << 31) : 0u;
        *value = (dma->dicr & ~(1u << 31)) | master;
    } else if (reg == 0u) *value = ch->madr;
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
    uint32_t *reg = NULL;
    if (base >= IOP_DMA_D9_BASE && base <= IOP_DMA_D9_BASE + 0xCu) {
        ch = &dma->sif0;
        if (base == IOP_DMA_D9_BASE) reg = &ch->madr;
        else if (base == IOP_DMA_D9_BASE + 4u) reg = &ch->bcr;
        else if (base == IOP_DMA_D9_BASE + 8u) reg = &ch->chcr;
        else reg = &ch->tadr;
    } else if (base >= IOP_DMA_D10_BASE && base <= IOP_DMA_D10_BASE + 8u) {
        ch = &dma->sif1;
        if (base == IOP_DMA_D10_BASE) reg = &ch->madr;
        else if (base == IOP_DMA_D10_BASE + 4u) reg = &ch->bcr;
        else reg = &ch->chcr;
    } else if (base == IOP_DMA_DPCR2) {
        dma->dpcr2 = write_lane(dma->dpcr2, address, width, value);
        iop_dma_service(dma);
        return 1;
    } else if (base == IOP_DMA_DICR2) {
        uint32_t merged = write_lane(dma->dicr2, address, width, value);
        dma->dicr2 &= ~(merged & (0x1FFFu | (0x3Fu << 24)));
        dma->dicr2 = (dma->dicr2 & ~(0x3Fu << 16)) | (merged & (0x3Fu << 16));
        update_master_irq(dma);
        return 1;
    } else if (base == IOP_DMA_DICR) {
        uint32_t merged = write_lane(dma->dicr, address, width, value);
        dma->dicr &= ~(merged & (0x7Fu << 24));
        dma->dicr = (dma->dicr & ~((0x7Fu << 16) | (1u << 23))) |
                    (merged & ((0x7Fu << 16) | (1u << 23)));
        update_master_irq(dma);
        return 1;
    } else if (base == IOP_DMA_DMACEN) {
        dma->dmacen = write_lane(dma->dmacen, address, width, value) & 1u;
        iop_dma_service(dma);
        return 1;
    } else return 0;

    *reg = write_lane(*reg, address, width, value);
    if ((base == IOP_DMA_D9_BASE + 8u || base == IOP_DMA_D10_BASE + 8u) &&
        (ch->chcr & IOP_CHCR_TR)) {
        ch->busy = 1u;
        ch->error = 0u;
        ch->remaining_words = 0u;
        ch->tag_source = 0u;
        ch->tag_active = 0u;
        ch->tag_irq = ch->tag_end = ch->tag_extra_pending = 0u;
        iop_dma_service(dma);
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
    case 1: return "invalid transfer direction";
    case 2: return "memory bounds violation";
    case 3: return "tag read or chain limit violation";
    case 4: return "unsupported transfer mode";
    default: return "unknown DMA error";
    }
}
