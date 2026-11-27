#include "dma0.h"
#include <string.h>
#define DMA0_MAX_QWC_DEFAULT 0x100000u
#define DMA0_TAG_BYTES 16u
static bool memread(DMA0State*d,uint32_t a,void*p,size_t n){return d->read_memory&&d->read_memory(d->memory_opaque,a,p,n);}
static uint32_t le32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static DMA0Result feed(DMA0State*d,uint32_t a,uint32_t q){uint8_t buf[16*256];while(q){uint32_t take=q>256u?256u:q;size_t n=(size_t)take*16u;if(!memread(d,a,buf,n))return DMA0_ERR_MEMORY;if(d->feed_vif0){DMA0Result r=d->feed_vif0(d->vif_opaque,buf,n);if(r!=DMA0_OK)return DMA0_ERR_SINK;}a+=take*16u;q-=take;d->transferred_qwc+=take;}return DMA0_OK;}
void dma0_reset(DMA0State*d){if(!d)return;memset(d,0,sizeof(*d));}
void dma0_set_memory(DMA0State*d,bool(*fn)(void*,uint32_t,void*,size_t),void*o){if(d){d->read_memory=fn;d->memory_opaque=o;}}
void dma0_set_vif_sink(DMA0State*d,DMA0Result(*fn)(void*,const uint8_t*,size_t),void*o){if(d){d->feed_vif0=fn;d->vif_opaque=o;}}
uint32_t dma0_read_reg(const DMA0State*d,uint32_t o){if(!d)return 0;switch(o){case 0:return d->chcr;case 0x10:return d->madr;case 0x20:return d->qwc;case 0x30:return d->tadr;case 0x40:return d->asr0;case 0x50:return d->asr1;case 0x80:return d->sadr;default:return 0;}}
DMA0Result dma0_write_reg(DMA0State*d,uint32_t o,uint32_t v){if(!d)return DMA0_ERR_ARGUMENT;switch(o){case 0:d->chcr=v;if(v&DMA0_CHCR_STR){d->active=true;d->done=false;}break;case 0x10:d->madr=v&0x7fffffffu;break;case 0x20:d->qwc=v&0xffffu;break;case 0x30:d->tadr=v&0x7fffffffu;break;case 0x40:d->asr0=v&0x7fffffffu;break;case 0x50:d->asr1=v&0x7fffffffu;break;case 0x80:d->sadr=v&0x3ff0u;break;default:return DMA0_ERR_ARGUMENT;}return DMA0_OK;}
DMA0Result dma0_start(DMA0State*d,uint64_t maxq){if(!d||!d->read_memory)return DMA0_ERR_ARGUMENT;if(!maxq)maxq=DMA0_MAX_QWC_DEFAULT;if(!(d->chcr&DMA0_CHCR_STR))return DMA0_ERR_ARGUMENT;d->active=true;d->done=false;d->irq=false;d->last_error=DMA0_OK;uint32_t mode=(d->chcr>>2)&3u;DMA0Result r=DMA0_OK;
 if(mode==0){r=feed(d,d->madr,d->qwc);if(r==DMA0_OK)d->madr+=d->qwc*16u;}
 else if(mode==1){uint32_t tadr=d->tadr,stack[2]={d->asr0,d->asr1};unsigned sp=(d->chcr>>4)&3u;bool ended=false;while(!ended){if(d->tag_count>=maxq){r=DMA0_ERR_LIMIT;break;}uint8_t tag[16];if(!memread(d,tadr,tag,sizeof(tag))){r=DMA0_ERR_MEMORY;break;}uint32_t lo=le32(tag),hi=le32(tag+4),addr=hi&0x7fffffffu;uint32_t q=lo&0xffffu;unsigned id=(lo>>28)&7u;bool irq=(lo>>31)!=0;uint32_t data_addr=0;uint32_t next=tadr+16u;d->tag_count++;if(d->chcr&DMA0_CHCR_TTE){r=d->feed_vif0?d->feed_vif0(d->vif_opaque,tag+8,8):DMA0_OK;if(r!=DMA0_OK){r=DMA0_ERR_SINK;break;}}
 switch(id){case DMA0_TAG_REFE:data_addr=addr;ended=true;break;case DMA0_TAG_CNT:data_addr=next;next+=q*16u;break;case DMA0_TAG_NEXT:data_addr=next;next=addr;break;case DMA0_TAG_REF:case DMA0_TAG_REFS:data_addr=addr;break;case DMA0_TAG_CALL:if(sp>=2u){r=DMA0_ERR_TAG;break;}stack[sp++]=next;data_addr=next;next=addr;break;case DMA0_TAG_RET:if(!sp){r=DMA0_ERR_TAG;break;}data_addr=next;next=stack[--sp];break;case DMA0_TAG_END:data_addr=next;ended=true;break;default:r=DMA0_ERR_TAG;break;}if(r!=DMA0_OK)break;if(q){r=feed(d,data_addr,q);if(r!=DMA0_OK)break;}tadr=next;if(irq&&(d->chcr&DMA0_CHCR_TIE)){d->irq=true;break;}if(d->transferred_qwc>maxq){r=DMA0_ERR_LIMIT;break;}}
 d->tadr=tadr;d->asr0=stack[0];d->asr1=stack[1];}
 else r=DMA0_ERR_MODE;
 d->active=false;d->done=(r==DMA0_OK);d->last_error=r;d->chcr&=~DMA0_CHCR_STR;return r;}
