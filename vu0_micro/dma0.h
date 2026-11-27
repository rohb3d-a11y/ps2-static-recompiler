#ifndef PS2_DMA0_H
#define PS2_DMA0_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define DMA0_MMIO_BASE 0x10008000u
#define DMA0_CHCR_STR (1u<<8)
#define DMA0_CHCR_TTE (1u<<6)
#define DMA0_CHCR_TIE (1u<<7)
typedef enum { DMA0_OK=0, DMA0_ERR_ARGUMENT, DMA0_ERR_MEMORY, DMA0_ERR_TAG, DMA0_ERR_MODE, DMA0_ERR_LIMIT, DMA0_ERR_SINK } DMA0Result;
typedef enum { DMA0_TAG_REFE=0, DMA0_TAG_CNT=1, DMA0_TAG_NEXT=2, DMA0_TAG_REF=3, DMA0_TAG_REFS=4, DMA0_TAG_CALL=5, DMA0_TAG_RET=6, DMA0_TAG_END=7 } DMA0TagId;
typedef struct {
 uint32_t chcr, madr, qwc, tadr, asr0, asr1, sadr;
 uint64_t transferred_qwc, tag_count;
 bool active, done, irq, strict;
 DMA0Result last_error;
 /* Memory reads are EE physical addresses. Feed receives bytes in transfer order. */
 bool (*read_memory)(void *opaque, uint32_t address, void *dst, size_t bytes);
 void *memory_opaque;
 DMA0Result (*feed_vif0)(void *opaque, const uint8_t *data, size_t bytes);
 void *vif_opaque;
} DMA0State;
void dma0_reset(DMA0State *d);
void dma0_set_memory(DMA0State *d, bool (*read_memory)(void*,uint32_t,void*,size_t), void *opaque);
void dma0_set_vif_sink(DMA0State *d, DMA0Result (*feed)(void*,const uint8_t*,size_t), void *opaque);
/* Register offsets from 0x10008000: CHCR=0, MADR=0x10, QWC=0x20, TADR=0x30, ASR0=0x40, ASR1=0x50, SADR=0x80. */
uint32_t dma0_read_reg(const DMA0State *d, uint32_t offset);
DMA0Result dma0_write_reg(DMA0State *d, uint32_t offset, uint32_t value);
DMA0Result dma0_start(DMA0State *d, uint64_t max_qwc);
#ifdef __cplusplus
}
#endif
#endif
