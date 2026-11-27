#include "../vu0_micro/vu1_core.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void put32(uint8_t *p, uint32_t v) {
  p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static uint32_t fbits(float f) { uint32_t u; memcpy(&u,&f,sizeof(u)); return u; }
static uint32_t lower_sp(unsigned sp) {
  return 0x80000000u | 0x3cu | (sp & 3u) | ((sp & 0x7cu) << 4);
}
static void words(VU1State *s, const uint32_t *lo, const uint32_t *up, size_t n, uint32_t off) {
  uint8_t data[128]; assert(n*8u<=sizeof(data));
  for(size_t i=0;i<n;i++){put32(data+i*8u,lo[i]);put32(data+i*8u+4u,up[i]);}
  assert(vu1_load_micro(s,off,data,(uint32_t)(n*8u))==VU1_OK);
}
static unsigned kicked;
static VU1Result xgkick(void *opaque,const uint8_t *data,size_t bytes,uint16_t qw) {
  (void)opaque; assert(data); assert(bytes==VU1_DATA_MEM_BYTES-(size_t)qw*16u);
  assert(qw==3u); ++kicked; return VU1_OK;
}
int main(void) {
  VU1State s; vu1_reset(&s);
  assert(s.vf[0].lane[3]==0x3f800000u && s.q_bits==0x3f800000u);
  assert(sizeof(s.micro_mem)==16384u && sizeof(s.data_mem)==16384u);
  uint8_t mpg[16]={0}; size_t used=0;
  assert(vu1_vif_mpg(&s,2046,2,mpg,sizeof(mpg),&used)==VU1_OK);
  assert(used==16u && s.micro_valid[2047u]);
  assert(vu1_vif_mpg(&s,0,2,mpg,8,&used)==VU1_ERR_VIF_TRUNCATED && used==0u);

  /* Upper ADD really executes while both lower instructions are NOPs. */
  vu1_reset(&s);
  for(unsigned i=0;i<4;i++){s.vf[1].lane[i]=fbits((float)(i+1u));s.vf[2].lane[i]=fbits(10.0f);}
  uint32_t lo[8]={0x8000033cu,0x8000033cu,0x8000033cu};
  uint32_t up[8]={ (15u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x28u, 0x40000000u, 0u };
  words(&s,lo,up,3,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK && s.ended && s.steps==3u);
  assert(s.vf[3].lane[0]==fbits(11.0f) && s.vf[3].lane[3]==fbits(14.0f));

  /* I-bit issues Upper but treats Lower as the 32-bit immediate I. */
  vu1_reset(&s); s.vf[1].lane[0]=fbits(2.0f); s.vf[2].lane[0]=fbits(5.0f);
  lo[0]=0x12345678u; lo[1]=0x8000033cu; lo[2]=0x8000033cu;
  up[0]=0x80000000u|(8u<<21)|(2u<<16)|(1u<<11)|(4u<<6)|0x28u;
  up[1]=0x40000000u; up[2]=0u; words(&s,lo,up,3,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK);
  assert(s.i_bits==0x12345678u && s.vf[4].lane[0]==fbits(7.0f));

  /* The final 16-byte VU1 data-memory slot is addressable. */
  vu1_reset(&s); s.vi[1]=1023u;
  for(unsigned i=0;i<4;i++) put32(s.data_mem+16368u+i*4u,0xabc00000u+i);
  lo[0]=(1u<<16)|(1u<<11); lo[1]=0x8000033cu; lo[2]=0x8000033cu;
  up[0]=0u; up[1]=0x40000000u; up[2]=0u; words(&s,lo,up,3,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK);
  for(unsigned i=0;i<4;i++) assert(s.vf[1].lane[i]==0xabc00000u+i);

  /* VU1-only XGKICK captures the VI address and delivers the data window. */
  vu1_reset(&s); s.vi[2]=3u; vu1_set_xgkick_sink(&s,xgkick,NULL);
  lo[0]=0x800006fcu|(2u<<11); lo[1]=0x8000033cu; lo[2]=0x8000033cu;
  up[0]=0u; up[1]=0x40000000u; up[2]=0u; words(&s,lo,up,3,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK && s.xgkick_requests==1u && kicked==1u);
  assert(!s.xgkick_pending && s.last_xgkick_qword==3u);

  /* EFU writes P after its latency; WAITP synchronizes MFP writeback. */
  vu1_reset(&s);
  s.vf[1].lane[0]=fbits(1.0f); s.vf[1].lane[1]=fbits(2.0f);
  s.vf[1].lane[2]=fbits(3.0f); s.vf[1].lane[3]=fbits(4.0f);
  lo[0]=lower_sp(0x76u)|(1u<<11); /* ESUM P,vf1 */
  lo[1]=lower_sp(0x7bu);           /* WAITP */
  lo[2]=lower_sp(0x64u)|(5u<<16)|(8u<<21); /* MFP.x vf5 */
  lo[3]=0x8000033cu; lo[4]=0x8000033cu;
  up[0]=0u; up[1]=0u; up[2]=0u; up[3]=0x40000000u; up[4]=0u;
  words(&s,lo,up,5,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK);
  assert(s.p_bits==fbits(10.0f) && s.vf[5].lane[0]==fbits(10.0f));
  assert(s.cycles>=12u && !s.p_pending);

  /* VU1 R register: RINIT, RGET, RNEXT, RXOR. */
  vu1_reset(&s); s.vf[1].lane[2]=0x00123456u;
  lo[0]=lower_sp(0x40u)|(1u<<11)|(2u<<21); /* RINIT vf1.z */
  lo[1]=lower_sp(0x41u)|(6u<<16)|(11u<<21); /* RGET x/z/w vf6 */
  lo[2]=lower_sp(0x42u)|(7u<<16)|(12u<<21); /* RNEXT x/y vf7 */
  lo[3]=lower_sp(0x43u)|(1u<<11)|(2u<<21); /* RXOR vf1.z */
  lo[4]=0x8000033cu; lo[5]=0x8000033cu;
  for(unsigned i=0;i<5;i++) up[i]=0u;
  up[4]=0x40000000u;
  words(&s,lo,up,6,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK);
  assert(s.vf[6].lane[0]==(0x3f800000u|0x00123456u));
  assert(s.vf[6].lane[2]==s.vf[6].lane[0] && s.vf[6].lane[3]==s.vf[6].lane[0]);
  assert(s.vf[7].lane[0]==s.vf[7].lane[1]);
  assert((s.r_bits&0xff800000u)==0x3f800000u);

  /* XTOP/XITOP expose the VIF1-provided TOP/ITOP values to VI. */
  vu1_reset(&s); s.top=0x123u; s.itop=0x234u;
  lo[0]=lower_sp(0x68u)|(3u<<16);
  lo[1]=lower_sp(0x69u)|(4u<<16);
  lo[2]=0x8000033cu; lo[3]=0x8000033cu;
  up[0]=0u;up[1]=0u;up[2]=0x40000000u;up[3]=0u;
  words(&s,lo,up,4,0);
  assert(vu1_exec_program(&s,0,8)==VU1_OK);
  assert(s.vi[3]==0x123u && s.vi[4]==0x234u);

  /* Unknown encodings trap instead of silently becoming NOPs. */
  vu1_reset(&s); lo[0]=0x8000033cu; up[0]=0x1234567fu; words(&s,lo,up,1,0);
  assert(vu1_exec_program(&s,0,4)==VU1_ERR_UNSUPPORTED);
  puts("VU1 micro interpreter: Upper arithmetic, EFU/P/WAITP/MFP, R-LFSR, XTOP/XITOP, I-bit, XGKICK, strict trap PASS");
  return 0;
}
