#include "../vu0_micro/dma1.h"
#include "../vu0_micro/vif1.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t ram[4096]; static size_t fed; static unsigned irq_count;
static bool rd(void*o,uint32_t a,void*p,size_t n){(void)o;if((uint64_t)a+n>sizeof(ram))return false;memcpy(p,ram+a,n);return true;}
static DMA1Result feed(void*o,const uint8_t*p,size_t n){VIF1State*v=(VIF1State*)o;VIF1Result r=vif1_feed(v,p,n);if(r!=VIF1_OK)return DMA1_ERR_SINK;fed+=n;return DMA1_OK;}
static void w32(uint8_t*p,uint32_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);p[2]=(uint8_t)(x>>16);p[3]=(uint8_t)(x>>24);}
static void irq_cb(void*o){(void)o;++irq_count;}
static void tag(uint32_t a,uint16_t q,unsigned id,uint32_t addr){w32(ram+a,(uint32_t)q|((uint32_t)id<<28));w32(ram+a+4,addr);w32(ram+a+8,0);w32(ram+a+12,0);}
int main(void){
  VU1State vu; VIF1State vif; DMA1State d; vu1_reset(&vu); vif1_reset(&vif,&vu); dma1_reset(&d);
  dma1_set_memory(&d,rd,NULL); dma1_set_vif_sink(&d,feed,&vif);
  /* Channel 1 normal-mode transfer streams into VIF1, in 16-byte QWC units. */
  w32(ram+0x100,0u); w32(ram+0x104,0u); w32(ram+0x108,0u); w32(ram+0x10c,0u);
  assert(dma1_write_reg(&d,0x10,0x100)==DMA1_OK); assert(dma1_write_reg(&d,0x20,1)==DMA1_OK);
  assert(dma1_write_reg(&d,0,DMA1_CHCR_STR)==DMA1_OK); assert(dma1_start(&d,32)==DMA1_OK);
  assert(fed==16u && vif.commands==4u && d.done && !d.active);

  /* Channel 1 chain mode follows CNT payload, REF payload and END. */
  fed=0; dma1_reset(&d); dma1_set_memory(&d,rd,NULL); dma1_set_vif_sink(&d,feed,&vif);
  tag(0x200,1,DMA1_TAG_CNT,0); memset(ram+0x210,0,16);
  tag(0x220,1,DMA1_TAG_REF,0x300); memset(ram+0x300,0,16);
  tag(0x230,0,DMA1_TAG_END,0);
  d.tadr=0x200; d.chcr=(1u<<2)|DMA1_CHCR_STR;
  assert(dma1_start(&d,8)==DMA1_OK); assert(fed==32u && d.tag_count==3u && d.done);

  dma1_reset(&d); dma1_set_memory(&d,rd,NULL); dma1_set_vif_sink(&d,feed,&vif);
  tag(0x400,0,DMA1_TAG_RET,0); d.tadr=0x400; d.chcr=(1u<<2)|DMA1_CHCR_STR;
  assert(dma1_start(&d,8)==DMA1_ERR_TAG && !d.done);

  /* TIE reports a tag interrupt and terminates the chain cleanly. */
  dma1_reset(&d); dma1_set_memory(&d,rd,NULL); dma1_set_vif_sink(&d,feed,&vif);
  dma1_set_irq_sink(&d,irq_cb,NULL); irq_count=0;
  tag(0x500,0,DMA1_TAG_END,0); w32(ram+0x500,0xf0000000u);
  d.tadr=0x500; d.chcr=(1u<<2)|DMA1_CHCR_STR|DMA1_CHCR_TIE;
  assert(dma1_start(&d,8)==DMA1_OK && d.done && d.irq && irq_count==1u);

  /* TTE sends the two tag-data words before the referenced QWC payload. */
  dma1_reset(&d); dma1_set_memory(&d,rd,NULL); dma1_set_vif_sink(&d,feed,&vif);
  memset(ram+0x610,0,8); tag(0x600,1,DMA1_TAG_END,0x700);
  memset(ram+0x700,0,16); d.tadr=0x600; d.chcr=(1u<<2)|DMA1_CHCR_STR|DMA1_CHCR_TTE;
  fed=0; assert(dma1_start(&d,8)==DMA1_OK && fed==24u && d.done);

  /* Per-start QWC budget is enforced independently from cumulative counters. */
  dma1_reset(&d); dma1_set_memory(&d,rd,NULL); dma1_set_vif_sink(&d,feed,&vif);
  d.madr=0x800; d.qwc=2; d.chcr=DMA1_CHCR_STR;
  assert(dma1_start(&d,1)==DMA1_ERR_LIMIT && !d.done);
  puts("DMA1 normal/chain/TTE/TIE/IRQ/budget/error harness: PASS"); return 0;
}
