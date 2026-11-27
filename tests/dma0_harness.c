#include "dma0.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t ram[4096],got[4096];static size_t got_n;
static bool rd(void*o,uint32_t a,void*p,size_t n){(void)o;if((uint64_t)a+n>sizeof(ram))return false;memcpy(p,ram+a,n);return true;}
static DMA0Result sink(void*o,const uint8_t*p,size_t n){(void)o;if(got_n+n>sizeof(got))return DMA0_ERR_SINK;memcpy(got+got_n,p,n);got_n+=n;return DMA0_OK;}
static void w32(uint8_t*p,uint32_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);p[2]=(uint8_t)(x>>16);p[3]=(uint8_t)(x>>24);}
static void tag(uint32_t a,uint16_t q,unsigned id,uint32_t addr){w32(ram+a,(uint32_t)q|((uint32_t)id<<28));w32(ram+a+4,addr);w32(ram+a+8,0xAABBCCDDu);w32(ram+a+12,0x11223344u);}
int main(void){DMA0State d;dma0_reset(&d);dma0_set_memory(&d,rd,NULL);dma0_set_vif_sink(&d,sink,NULL);
 for(unsigned i=0;i<64;i++)ram[0x100+i]=(uint8_t)i;
 assert(dma0_write_reg(&d,0x10,0x100)==DMA0_OK);assert(dma0_write_reg(&d,0x20,2)==DMA0_OK);assert(dma0_write_reg(&d,0,DMA0_CHCR_STR)==DMA0_OK);assert(dma0_start(&d,32)==DMA0_OK);assert(got_n==32&&memcmp(got,ram+0x100,32)==0);assert(d.madr==0x120&&d.done&&!d.active);
 memset(got,0,sizeof(got));got_n=0;dma0_reset(&d);dma0_set_memory(&d,rd,NULL);dma0_set_vif_sink(&d,sink,NULL);
 /* CNT: tag at 0x200, payload follows; REF: tag at 0x220 points to 0x300; END at 0x230. */
 tag(0x200,1,DMA0_TAG_CNT,0);for(unsigned i=0;i<16;i++)ram[0x210+i]=(uint8_t)(0x40+i);
 tag(0x220,1,DMA0_TAG_REF,0x300);for(unsigned i=0;i<16;i++)ram[0x300+i]=(uint8_t)(0x80+i);
 tag(0x230,0,DMA0_TAG_END,0);
 d.tadr=0x200;d.chcr=(1u<<2)|DMA0_CHCR_STR;assert(dma0_start(&d,8)==DMA0_OK);assert(got_n==32);assert(memcmp(got,ram+0x210,16)==0);assert(memcmp(got+16,ram+0x300,16)==0);assert(d.tag_count==3&&d.done);
 /* Invalid RET with an empty call stack is trapped. */
 dma0_reset(&d);dma0_set_memory(&d,rd,NULL);dma0_set_vif_sink(&d,sink,NULL);tag(0x400,0,DMA0_TAG_RET,0);d.tadr=0x400;d.chcr=(1u<<2)|DMA0_CHCR_STR;assert(dma0_start(&d,8)==DMA0_ERR_TAG);assert(!d.done);
 puts("DMA0 MMIO/normal/chain harness: PASS");return 0;}
