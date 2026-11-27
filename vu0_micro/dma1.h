#ifndef PS2_DMA1_H
#define PS2_DMA1_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define DMA1_MMIO_BASE 0x10009000u
#define DMA1_CHCR_STR (1u<<8)
#define DMA1_CHCR_TTE (1u<<6)
#define DMA1_CHCR_TIE (1u<<7)
typedef enum { DMA1_OK=0, DMA1_ERR_ARGUMENT, DMA1_ERR_MEMORY, DMA1_ERR_TAG, DMA1_ERR_MODE, DMA1_ERR_LIMIT, DMA1_ERR_SINK } DMA1Result;
typedef enum { DMA1_TAG_REFE=0, DMA1_TAG_CNT=1, DMA1_TAG_NEXT=2, DMA1_TAG_REF=3, DMA1_TAG_REFS=4, DMA1_TAG_CALL=5, DMA1_TAG_RET=6, DMA1_TAG_END=7 } DMA1TagId;
typedef struct {
 uint32_t chcr, madr, qwc, tadr, asr0, asr1, sadr;
 uint64_t transferred_qwc, tag_count;
 bool active, done, irq, strict;
 DMA1Result last_error;
 /* Memory reads are EE physical addresses. Feed receives bytes in transfer order. */
 bool (*read_memory)(void *opaque, uint32_t address, void *dst, size_t bytes);
 void *memory_opaque;
 DMA1Result (*feed_vif1)(void *opaque, const uint8_t *data, size_t bytes);
 void *vif_opaque;
 void (*irq_sink)(void *opaque);
 void *irq_opaque;
} DMA1State;
void dma1_reset(DMA1State *d);
void dma1_set_memory(DMA1State *d, bool (*read_memory)(void*,uint32_t,void*,size_t), void *opaque);
void dma1_set_vif_sink(DMA1State *d, DMA1Result (*feed)(void*,const uint8_t*,size_t), void *opaque);
void dma1_set_irq_sink(DMA1State *d, void (*irq)(void*), void *opaque);
/* Register offsets from 0x10009000: CHCR=0, MADR=0x10, QWC=0x20, TADR=0x30, ASR0=0x40, ASR1=0x50, SADR=0x80. */
uint32_t dma1_read_reg(const DMA1State *d, uint32_t offset);
DMA1Result dma1_write_reg(DMA1State *d, uint32_t offset, uint32_t value);
DMA1Result dma1_start(DMA1State *d, uint64_t max_qwc);
#ifdef __cplusplus
}
#endif
#endif
