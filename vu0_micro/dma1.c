#include "dma1.h"
#include <string.h>
#define DMA1_MAX_QWC_DEFAULT 0x100000u
#define DMA1_TAG_BYTES 16u
static bool dma1_memread(DMA1State*d,uint32_t a,void*p,size_t n){return d->read_memory&&d->read_memory(d->memory_opaque,a,p,n);}
static uint32_t dma1_le32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static DMA1Result dma1_feed(DMA1State*d,uint32_t a,uint32_t q){uint8_t buf[16*256];while(q){uint32_t take=q>256u?256u:q;size_t n=(size_t)take*16u;if(!dma1_memread(d,a,buf,n))return DMA1_ERR_MEMORY;if(d->feed_vif1){DMA1Result r=d->feed_vif1(d->vif_opaque,buf,n);if(r!=DMA1_OK)return DMA1_ERR_SINK;}a+=take*16u;q-=take;d->transferred_qwc+=take;}return DMA1_OK;}
void dma1_reset(DMA1State*d){if(!d)return;memset(d,0,sizeof(*d));}
void dma1_set_memory(DMA1State*d,bool(*fn)(void*,uint32_t,void*,size_t),void*o){if(d){d->read_memory=fn;d->memory_opaque=o;}}
void dma1_set_vif_sink(DMA1State*d,DMA1Result(*fn)(void*,const uint8_t*,size_t),void*o){if(d){d->feed_vif1=fn;d->vif_opaque=o;}}
void dma1_set_irq_sink(DMA1State*d,void(*fn)(void*),void*o){if(d){d->irq_sink=fn;d->irq_opaque=o;}}
uint32_t dma1_read_reg(const DMA1State*d,uint32_t o){if(!d)return 0;switch(o){case 0:return d->chcr;case 0x10:return d->madr;case 0x20:return d->qwc;case 0x30:return d->tadr;case 0x40:return d->asr0;case 0x50:return d->asr1;case 0x80:return d->sadr;default:return 0;}}
DMA1Result dma1_write_reg(DMA1State*d,uint32_t o,uint32_t v){if(!d)return DMA1_ERR_ARGUMENT;switch(o){case 0:d->chcr=v;if(v&DMA1_CHCR_STR){d->active=true;d->done=false;}break;case 0x10:d->madr=v&0x7fffffffu;break;case 0x20:d->qwc=v&0xffffu;break;case 0x30:d->tadr=v&0x7fffffffu;break;case 0x40:d->asr0=v&0x7fffffffu;break;case 0x50:d->asr1=v&0x7fffffffu;break;case 0x80:d->sadr=v&0x3ff0u;break;default:return DMA1_ERR_ARGUMENT;}return DMA1_OK;}
DMA1Result dma1_start(DMA1State *d, uint64_t maxq) {
  if (!d || !d->read_memory) return DMA1_ERR_ARGUMENT;
  if (!maxq) maxq=DMA1_MAX_QWC_DEFAULT;
  if ((d->chcr&DMA1_CHCR_STR)==0u) return DMA1_ERR_ARGUMENT;
  d->active=true; d->done=false; d->irq=false; d->last_error=DMA1_OK;
  const uint64_t start_qwc=d->transferred_qwc;
  const uint64_t start_tags=d->tag_count;
  const unsigned mode=(d->chcr>>2)&3u;
  DMA1Result r=DMA1_OK;
  if (mode==0u) {
    if ((uint64_t)d->qwc>maxq) r=DMA1_ERR_LIMIT;
    else {
      r=dma1_feed(d,d->madr,d->qwc);
      if (r==DMA1_OK) { d->madr+=d->qwc*16u; d->qwc=0u; }
    }
  } else if (mode==1u) {
    uint32_t tadr=d->tadr, stack[2]={d->asr0,d->asr1};
    unsigned sp=(d->chcr>>4)&3u;
    bool ended=false;
    while (!ended) {
      if (d->tag_count-start_tags>=maxq) { r=DMA1_ERR_LIMIT; break; }
      uint8_t tag_bytes[16];
      if (!dma1_memread(d,tadr,tag_bytes,sizeof(tag_bytes))) { r=DMA1_ERR_MEMORY; break; }
      const uint32_t lo=dma1_le32(tag_bytes), hi=dma1_le32(tag_bytes+4u);
      const uint32_t addr=hi&0x7fffffffu, q=lo&0xffffu;
      const unsigned id=(lo>>28)&7u;
      const bool irq=(lo>>31)!=0u;
      uint32_t data_addr=0u, next=tadr+16u;
      ++d->tag_count;
      if ((d->chcr&DMA1_CHCR_TTE)!=0u) {
        if (d->feed_vif1) {
          r=d->feed_vif1(d->vif_opaque,tag_bytes+8u,8u);
          if (r!=DMA1_OK) { r=DMA1_ERR_SINK; break; }
        }
      }
      switch (id) {
        case DMA1_TAG_REFE: data_addr=addr; ended=true; break;
        case DMA1_TAG_CNT: data_addr=next; next+=q*16u; break;
        case DMA1_TAG_NEXT: data_addr=next; next=addr; break;
        case DMA1_TAG_REF: case DMA1_TAG_REFS: data_addr=addr; break;
        case DMA1_TAG_CALL:
          if (sp>=2u) { r=DMA1_ERR_TAG; break; }
          stack[sp++]=next; data_addr=next; next=addr; break;
        case DMA1_TAG_RET:
          if (sp==0u) { r=DMA1_ERR_TAG; break; }
          data_addr=next; next=stack[--sp]; break;
        case DMA1_TAG_END: data_addr=next; ended=true; break;
        default: r=DMA1_ERR_TAG; break;
      }
      if (r!=DMA1_OK) break;
      if ((uint64_t)q>maxq-(d->transferred_qwc-start_qwc)) { r=DMA1_ERR_LIMIT; break; }
      if (q!=0u) { r=dma1_feed(d,data_addr,q); if (r!=DMA1_OK) break; }
      tadr=next;
      if (irq && (d->chcr&DMA1_CHCR_TIE)!=0u) {
        d->irq=true;
        if (d->irq_sink) d->irq_sink(d->irq_opaque);
        break;
      }
    }
    d->tadr=tadr; d->asr0=stack[0]; d->asr1=stack[1];
  } else {
    r=DMA1_ERR_MODE;
  }
  d->active=false; d->done=(r==DMA1_OK); d->last_error=r;
  d->chcr&=~DMA1_CHCR_STR;
  return r;
}
