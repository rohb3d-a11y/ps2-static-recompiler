#ifndef PS2_IOP_DMA_H
#define PS2_IOP_DMA_H

#include <stddef.h>
#include <stdint.h>
#include "sif.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IOP_DMA_D9_BASE 0x1F801520u
#define IOP_DMA_D10_BASE 0x1F801530u
#define IOP_DMA_DPCR2 0x1F801570u
#define IOP_DMA_DICR 0x1F8010F4u
#define IOP_DMA_DICR2 0x1F801574u
#define IOP_DMA_DMACEN 0x1F801578u

#define IOP_DMA_CHCR_DIR (1u << 0)
#define IOP_DMA_CHCR_TTE (1u << 8)
#define IOP_DMA_CHCR_CO (1u << 9)
#define IOP_DMA_CHCR_LI (1u << 10)
#define IOP_DMA_CHCR_STR (1u << 24)
#define IOP_DMA_CHCR_DIR (1u << 0)

typedef int (*IOPDmaReadMemory)(void *opaque, uint32_t address,
                                void *destination, size_t bytes);
typedef int (*IOPDmaWriteMemory)(void *opaque, uint32_t address,
                                 const void *source, size_t bytes);
typedef void (*IOPDmaRaiseIRQ)(void *opaque, uint32_t source_mask);

typedef struct {
    void *opaque;
    IOPDmaReadMemory read_memory;
    IOPDmaWriteMemory write_memory;
    IOPDmaRaiseIRQ raise_irq;
} IOPDmaBus;

typedef struct {
    uint32_t madr, bcr, chcr, tadr;
    uint32_t busy, error;
    uint32_t tag_active;
    uint32_t remaining_words;
    uint32_t tag_source, tag_irq, tag_end, tag_extra_pending;
    uint8_t tag_extra[8];
} IOPDmaChannel;

typedef struct {
    SIFState *sif;
    IOPDmaBus bus;
    IOPDmaChannel sif0;
    IOPDmaChannel sif1;
    uint32_t dpcr2;
    uint32_t dicr, dicr2;
    uint32_t dmacen;
    uint32_t transfer_count;
    uint32_t error_count;
} IOPDMAState;

void iop_dma_init(IOPDMAState *dma, SIFState *sif, const IOPDmaBus *bus);
int iop_dma_read_register(IOPDMAState *dma, uint32_t address,
                          unsigned width, uint32_t *value);
int iop_dma_write_register(IOPDMAState *dma, uint32_t address,
                           unsigned width, uint32_t value);
void iop_dma_service(IOPDMAState *dma);
const char *iop_dma_last_error(const IOPDMAState *dma, unsigned channel);

#ifdef __cplusplus
}
#endif

#endif
