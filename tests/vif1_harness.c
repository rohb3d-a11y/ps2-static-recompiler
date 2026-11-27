#include "../vu0_micro/vif1.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned direct_count; static size_t direct_size; static bool direct_hl;
static VIF1Result direct_cb(void *o,const uint8_t*p,size_t n,bool hl){(void)o;assert(p);++direct_count;direct_size+=n;direct_hl=hl;return VIF1_OK;}
static void put32(uint8_t*p,uint32_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);p[2]=(uint8_t)(x>>16);p[3]=(uint8_t)(x>>24);}
static uint32_t get32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static uint32_t lower_sp(unsigned sp){return 0x80000000u|0x3cu|(sp&3u)|((sp&0x7cu)<<4);}
int main(void){
  VU1State vu; VIF1State vif; vu1_reset(&vu); vif1_reset(&vif,&vu); vif.direct_sink=direct_cb;
  uint8_t stream[256]={0}; size_t n=0;
  /* VIF1 MPG loads a real two-pair program; MSCAL executes it on VU1. */
  put32(stream+n,0x4a020000u); n+=4;
  put32(stream+n,0x8000033cu); n+=4; put32(stream+n,0x40000000u); n+=4;
  put32(stream+n,0x8000033cu); n+=4; put32(stream+n,0u); n+=4;
  put32(stream+n,0x14000000u); n+=4;
  assert(vif1_process(&vif,stream,n,NULL)==VIF1_OK);
  assert(vu.ended && vu.steps==2u && vif.micro_instructions==2u && vif.mscal_count==1u);
  assert(vif.dbf==1u && vif.top==0u && vif.tops==0u);

  /* UNPACK V4-32 reaches the full 16 KiB VU1 data memory. */
  memset(stream,0,sizeof(stream)); put32(stream,0x6c010002u);
  put32(stream+4,0x3f800000u);put32(stream+8,0x40000000u);put32(stream+12,0x40400000u);put32(stream+16,0x40800000u);
  assert(vif1_process(&vif,stream,20,NULL)==VIF1_OK);
  { const uint32_t exp[4]={0x3f800000u,0x40000000u,0x40400000u,0x40800000u}; for(unsigned i=0;i<4;i++)assert(get32(vu.data_mem+32u+i*4u)==exp[i]); }
  assert(vif.unpacked_vectors==1u);

  /* DIRECT and DIRECTHL use a distinct GIF-path-2 sink. */
  memset(stream,0,sizeof(stream)); put32(stream,0x50000001u);
  assert(vif1_process(&vif,stream,20,NULL)==VIF1_OK);
  put32(stream,0x51000001u);
  assert(vif1_process(&vif,stream,20,NULL)==VIF1_OK);
  assert(direct_count==2u && direct_size==32u && direct_hl && vif.direct_bytes==32u);

  /* Streaming command input may arrive split at arbitrary byte boundaries. */
  memset(stream,0,sizeof(stream)); put32(stream,0x7c010004u);
  for(unsigned i=0;i<4;i++)put32(stream+4u+i*4u,0x10203040u+i);
  vif.mask=0; vif.mode=0;
  assert(vif1_feed(&vif,stream,3)==VIF1_OK && vif.stream_size==3u);
  assert(vif1_feed(&vif,stream+3,6)==VIF1_OK && vif.stream_size==9u);
  assert(vif1_feed(&vif,stream+9,11)==VIF1_OK && vif.stream_size==0u);
  assert(get32(vu.data_mem+64u)==0x10203040u && get32(vu.data_mem+76u)==0x10203043u);

  /* V4-5 is one packed 16-bit vector, with signed 5-bit XYZ lanes. */
  memset(stream,0,sizeof(stream)); put32(stream,0x6f010003u);
  { uint16_t packed=(uint16_t)(31u|(2u<<5)|(29u<<10)|(1u<<15));
    stream[4]=(uint8_t)packed; stream[5]=(uint8_t)(packed>>8); }
  assert(vif1_process(&vif,stream,8,NULL)==VIF1_OK);
  assert(get32(vu.data_mem+48u)==0xffffffffu);
  assert(get32(vu.data_mem+52u)==2u);
  assert(get32(vu.data_mem+56u)==0xfffffffdu);
  assert(get32(vu.data_mem+60u)==1u);

  /* STCYCL CL=1/WL=2 fills the skipped vector from ROW. */
  memset(stream,0,sizeof(stream)); n=0;
  put32(stream+n,0x01000201u); n+=4;
  put32(stream+n,0x30000000u); n+=4;
  put32(stream+n,0x11111111u); put32(stream+n+4,0x22222222u);
  put32(stream+n+8,0x33333333u); put32(stream+n+12,0x44444444u); n+=16;
  put32(stream+n,0x6c020000u); n+=4;
  put32(stream+n,0xaaaaaaaau); put32(stream+n+4,0xbbbbbbbbu);
  put32(stream+n+8,0xccccccccu); put32(stream+n+12,0xddddddddu); n+=16;
  assert(vif1_process(&vif,stream,n,NULL)==VIF1_OK);
  assert(get32(vu.data_mem)==0xaaaaaaaau);
  assert(get32(vu.data_mem+16u)==0x11111111u);
  assert(get32(vu.data_mem+28u)==0x44444444u);

  /* STMASK actions select ROW, COL, preserve, or write the payload. */
  memset(stream,0,sizeof(stream)); n=0;
  memset(vu.data_mem+64u,0,16u);
  put32(stream+n,0x30000000u); n+=4;
  put32(stream+n,0x10101010u); put32(stream+n+4,0x20202020u);
  put32(stream+n+8,0x30303030u); put32(stream+n+12,0x40404040u); n+=16;
  put32(stream+n,0x31000000u); n+=4;
  put32(stream+n,0xaaaaaaaa); put32(stream+n+4,0xbbbbbbbb);
  put32(stream+n+8,0xcccccccc); put32(stream+n+12,0xdddddddd); n+=16;
  put32(stream+n,0x20000000u); n+=4;
  put32(stream+n,0x00000039u); n+=4; /* X=ROW, Y=COL, Z=preserve, W=write */
  put32(stream+n,0x7c010004u); n+=4;
  put32(stream+n,1u); put32(stream+n+4,2u); put32(stream+n+8,3u); put32(stream+n+12,4u); n+=16;
  assert(vif1_process(&vif,stream,n,NULL)==VIF1_OK);
  assert(get32(vu.data_mem+64u)==0x10101010u);
  assert(get32(vu.data_mem+68u)==0xbbbbbbbb);
  assert(get32(vu.data_mem+72u)==0u);
  assert(get32(vu.data_mem+76u)==4u);

  /* Two MSCAL calls toggle DBF and expose BASE then BASE+OFFSET via XTOP. */
  vu1_reset(&vu); vif1_reset(&vif,&vu);
  memset(stream,0,sizeof(stream)); n=0;
  put32(stream+n,0x02000014u); n+=4; /* OFFSET=20 */
  put32(stream+n,0x03000005u); n+=4; /* BASE=5 */
  put32(stream+n,0x04000040u); n+=4; /* ITOP=0x40 */
  put32(stream+n,0x4a040000u); n+=4;
  put32(stream+n,lower_sp(0x68u)|(3u<<16)); put32(stream+n+4,0u); n+=8;
  put32(stream+n,lower_sp(0x69u)|(4u<<16)); put32(stream+n+4,0u); n+=8;
  put32(stream+n,0x8000033cu); put32(stream+n+4,0x40000000u); n+=8;
  put32(stream+n,0x8000033cu); put32(stream+n+4,0u); n+=8;
  put32(stream+n,0x14000000u); n+=4;
  assert(vif1_process(&vif,stream,n,NULL)==VIF1_OK);
  assert(vu.vi[3]==5u && vu.vi[4]==0x40u);
  n=0; put32(stream+n,0x14000000u); n+=4;
  assert(vif1_process(&vif,stream,n,NULL)==VIF1_OK);
  assert(vu.vi[3]==25u && vu.vi[4]==0x40u && vif.dbf==0u);

  /* VIF1 MMIO register interface is independent from DMA1's register bank. */
  assert(vif1_write_reg(&vif,0x40u,0x00000302u)==VIF1_OK);
  assert(vif1_read_reg(&vif,0x40u)==0x00000302u);
  assert(vif1_write_reg(&vif,0xa0u,0x123u)==VIF1_OK);
  assert(vif1_read_reg(&vif,0xa0u)==0x123u);

  put32(stream,0x22000000u);
  assert(vif1_process(&vif,stream,4,NULL)==VIF1_ERR_COMMAND);
  puts("VIF1 MPG/MSCAL/UNPACK V4-5/CYCLE/MASK/TOP/ITOP/DIRECT/streaming/MMIO harness: PASS"); return 0;
}
