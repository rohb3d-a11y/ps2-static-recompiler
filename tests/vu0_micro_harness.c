#include "../vu0_micro/vu0_micro.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint32_t fbits(float f) { uint32_t v; memcpy(&v,&f,sizeof(v)); return v; }
static void put32(uint8_t *p, uint32_t v) { p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24); }
static uint32_t ireg(unsigned op,unsigned it,unsigned is,unsigned id) { return 0x80000000u|(it<<16)|(is<<11)|(id<<6)|op; }
static uint32_t branch(unsigned op,unsigned rs,unsigned rt,int imm) { return (op<<25)|(rt<<16)|(rs<<11)|((uint32_t)imm&0x7ffu); }
static void load_words(VU0State *s, uint32_t off, const uint32_t *lo, const uint32_t *up, size_t n) {
  uint8_t bytes[128]; assert(n*8u<=sizeof(bytes));
  for(size_t i=0;i<n;i++){put32(bytes+i*8u,lo[i]);put32(bytes+i*8u+4u,up[i]);}
  assert(vu0_load_micro(s,off,bytes,(uint32_t)(n*8u))==VU0_OK);
}
int main(void) {
  VU0State s; vu0_reset(&s);
  assert(s.vf[0].lane[3] == 0x3f800000u);
  uint8_t prog[16] = {0}; put32(prog,0x8000033cu); put32(prog+4,0x40000000u); put32(prog+8,0x8000033cu);
  size_t used=99; assert(vu0_vif_mpg(&s,4,2,prog,sizeof(prog),&used)==VU0_OK);
  assert(used==sizeof(prog)); assert(vu0_exec_program(&s,32,8)==VU0_OK);
  assert(s.ended&&s.steps==2&&s.pc==48);
  assert(vu0_exec_program(&s,0,8)==VU0_ERR_EMPTY_CALL);
  /* VCALLMS and VCALLMSR use 8-byte address units; CMSAR0 is VI15. */
  vu0_reset(&s); uint32_t call_lo[]={0x8000033cu,0x8000033cu};
  uint32_t call_up[]={0x40000000u,0}; load_words(&s,32,call_lo,call_up,2);
  assert(vu0_call_micro(&s,4,8)==VU0_OK && s.steps==2 && s.ended);
  s.vi[15]=4; assert(vu0_call_micro_reg(&s,8)==VU0_OK && s.steps==2 && s.ended);
  assert(vu0_call_micro(&s,0x7fffu,8)==VU0_ERR_RANGE);
  assert(vu0_load_micro(&s,4092,prog,8)==VU0_ERR_RANGE); assert(vu0_load_micro(&s,1,prog,8)==VU0_ERR_RANGE);
  used=99; assert(vu0_vif_mpg(&s,0,2,prog,8,&used)==VU0_ERR_VIF_TRUNCATED); assert(used==0);

  /* IADD, ISUB, IAND, IOR; VI0 reads as zero and discards writes. */
  vu0_reset(&s); s.vi[1]=7; s.vi[2]=5;
  uint32_t lo[]={ireg(0x30,2,1,3),ireg(0x31,2,1,4),ireg(0x34,2,1,5),ireg(0x35,2,1,6),ireg(0x30,1,0,0),0x8000033cu,0x8000033cu};
  uint32_t up[]={0,0,0,0,0,0x40000000u,0}; load_words(&s,0,lo,up,7);
  assert(vu0_exec_program(&s,0,16)==VU0_OK);
  assert(s.vi[3]==12&&s.vi[4]==2&&s.vi[5]==5&&s.vi[6]==7&&s.vi[0]==0);

  /* Signed IADDI and unsigned IADDIU/ISUBIU. */
  vu0_reset(&s); s.vi[1]=10;
  uint32_t immlo[]={0x80000032u|(1u<<11)|(2u<<16)|(31u<<6), (8u<<25)|(3u<<16)|(1u<<11)|5u, (9u<<25)|(4u<<16)|(3u<<11)|2u,0x8000033cu,0x8000033cu};
  uint32_t immup[]={0,0,0,0x40000000u,0}; load_words(&s,0,immlo,immup,5);
  assert(vu0_exec_program(&s,0,8)==VU0_OK); assert(s.vi[2]==9&&s.vi[3]==15&&s.vi[4]==13);
  /* Immediate bitwise operations IANDI/IORI. */
  vu0_reset(&s); s.vi[1]=0x5a5au;
  uint32_t bitimm[]={ (0x0au<<25)|(2u<<16)|(1u<<11)|0x00ffu,
                      (0x0bu<<25)|(1u<<21)|(3u<<16)|(2u<<11)|0x0700u,
                      0x8000033cu,0x8000033cu };
  uint32_t bitimmup[]={0,0,0x40000000u,0}; load_words(&s,0,bitimm,bitimmup,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vi[2]==0x005au && s.vi[3]==0x0f5au);

  /* LQ/SQ bounds: last valid quadword succeeds; an address beyond 4 KiB traps. */
  vu0_reset(&s); for(unsigned i=0;i<4;i++) put32(s.data_mem+4080u+i*4u,0x11110000u+i);
  s.vi[1]=255; uint32_t memlo[]={ (1u<<16)|(1u<<11), 0x8000033cu, 0x8000033cu,0x8000033cu };
  uint32_t memup[]={0,0x40000000u,0,0}; load_words(&s,0,memlo,memup,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK); assert(s.vf[1].lane[3]==0x11110003u);
  vu0_reset(&s); s.vi[1]=256; uint32_t badmem[]={ (0u<<25)|(2u<<16)|(1u<<11),0x8000033cu }; uint32_t badup[]={0,0x40000000u}; load_words(&s,0,badmem,badup,2);
  assert(vu0_exec_program(&s,0,8)==VU0_ERR_UNSUPPORTED);

  /* B branch executes exactly one delay-slot instruction before redirect. */
  vu0_reset(&s); uint32_t brlo[]={branch(0x20,0,0,1),ireg(0x30,1,1,2),0x8000033cu,0x8000033cu,0x8000033cu};
  uint32_t brup[]={0,0,0,0x40000000u,0}; load_words(&s,0,brlo,brup,5); s.vi[1]=4;
  assert(vu0_exec_program(&s,0,12)==VU0_OK); assert(s.vi[2]==8&&s.steps==5&&s.pc==40);

  /* Upper FMAC basic vector ADD/MUL/SUB with per-lane destination masks. */
  vu0_reset(&s);
  for (unsigned i=0;i<4;i++) { s.vf[1].lane[i]=fbits((float)(i+1)); s.vf[2].lane[i]=fbits(10.0f); }
  uint32_t upops[]={ (15u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x28u,
                     (10u<<21)|(2u<<16)|(1u<<11)|(4u<<6)|0x2au,
                     (15u<<21)|(2u<<16)|(1u<<11)|(5u<<6)|0x2cu,
                     0x40000000u, 0 };
  uint32_t uplow[]={0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,uplow,upops,5);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==fbits(11.0f) && s.vf[3].lane[3]==fbits(14.0f));
  assert(s.vf[4].lane[0]==fbits(10.0f) && s.vf[4].lane[1]==0u && s.vf[4].lane[2]==fbits(30.0f));
  assert(s.vf[5].lane[0]==fbits(-9.0f) && s.vf[5].lane[3]==fbits(-6.0f));

  /* Cycle scheduler: a dependent VF read stalls until FMAC writeback (+4). */
  vu0_reset(&s);
  for (unsigned i = 0; i < 4; ++i) { s.vf[1].lane[i]=fbits(2.0f); s.vf[2].lane[i]=fbits(3.0f); }
  uint32_t pipe_raw_up[]={
    (15u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x28u,
    (15u<<21)|(2u<<16)|(3u<<11)|(4u<<6)|0x28u,
    0x40000000u,0
  };
  uint32_t pipe_raw_lo[]={0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,pipe_raw_lo,pipe_raw_up,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.pipeline_raw_stalls >= 1u && s.pipeline_fmac_issues >= 2u);
  assert(s.vf[3].lane[0]==fbits(5.0f) && s.vf[4].lane[0]==fbits(8.0f));

  /* RAW checks are per component: x producer must not stall a y-only consumer. */
  vu0_reset(&s);
  s.vf[1].lane[0]=fbits(2.0f); s.vf[1].lane[1]=fbits(4.0f);
  s.vf[2].lane[0]=fbits(3.0f); s.vf[2].lane[1]=fbits(5.0f); s.vf[3].lane[1]=fbits(4.0f);
  uint32_t pipe_lane_up[]={
    (8u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x28u,
    (4u<<21)|(2u<<16)|(3u<<11)|(4u<<6)|0x28u,
    0x40000000u,0
  };
  load_words(&s,0,pipe_raw_lo,pipe_lane_up,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.pipeline_raw_stalls==0u && s.vf[3].lane[0]==fbits(5.0f));
  assert(s.vf[4].lane[1]==fbits(9.0f));

  /* WAW is not reordered: same-lane writes retire FIFO, so the younger wins. */
  vu0_reset(&s);
  for (unsigned i = 0; i < 4; ++i) {
    s.vf[1].lane[i]=fbits(2.0f); s.vf[2].lane[i]=fbits(3.0f);
    s.vf[5].lane[i]=fbits(10.0f);
  }
  uint32_t pipe_waw_up[]={
    (15u<<21)|(2u<<16)|(1u<<11)|(4u<<6)|0x28u,
    (15u<<21)|(5u<<16)|(1u<<11)|(4u<<6)|0x28u,
    0x40000000u,0
  };
  load_words(&s,0,pipe_raw_lo,pipe_waw_up,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.pipeline_waw_ordered >= 4u && s.vf[4].lane[0]==fbits(12.0f));

  /* FMAC MAC/STATUS writeback is delayed, then reduced per lane at S. */
  vu0_reset(&s);
  s.vf[1].lane[0]=0x00000000u;        /* +0 -> Zx */
  s.vf[1].lane[1]=0xc0000000u;        /* -2 -> Sy */
  s.vf[1].lane[2]=0x00000001u;        /* denormal -> Uz+Zz, flushed */
  s.vf[1].lane[3]=0x7f800000u;        /* +Inf -> Ow, clamped */
  for (unsigned i = 0; i < 4; ++i) s.vf[2].lane[i]=0u;
  uint32_t pipe_flags_up[]={(15u<<21)|(2u<<16)|(1u<<11)|(6u<<6)|0x28u,0,0,0x40000000u,0};
  uint32_t pipe_flags_lo[]={0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,pipe_flags_lo,pipe_flags_up,5);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[6].lane[2]==0u && s.vf[6].lane[3]==0x7f7fffffu);
  assert(s.mac_flags==0x124au && (s.status_flags&0x0fu)==0x0fu);

  /* MADD/MSUB read ACC and write the selected VF destination. */
  vu0_reset(&s);
  for (unsigned i=0;i<4;i++) { s.vf[1].lane[i]=fbits((float)(i+1)); s.vf[2].lane[i]=fbits(2.0f); s.acc.lane[i]=fbits(10.0f); }
  uint32_t macup[]={ (15u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x29u,
                     (15u<<21)|(2u<<16)|(1u<<11)|(4u<<6)|0x2du,
                     0x40000000u, 0 };
  uint32_t maclo[]={0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,maclo,macup,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==fbits(12.0f) && s.vf[3].lane[3]==fbits(18.0f));
  assert(s.vf[4].lane[0]==fbits(8.0f) && s.vf[4].lane[3]==fbits(2.0f));

  /* Broadcast MADDx..w and MSUBx..w select one ft lane for all active lanes. */
  vu0_reset(&s);
  for (unsigned i=0;i<4;i++) {
    s.vf[1].lane[i]=fbits((float)(i+1));
    s.vf[2].lane[i]=fbits((float)(10+i));
    s.acc.lane[i]=fbits(100.0f);
  }
  uint32_t bcastup[]={
    (15u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x08u, /* MADDx: ft.x=10 */
    (15u<<21)|(2u<<16)|(1u<<11)|(4u<<6)|0x09u, /* MADDy: ft.y=11 */
    (15u<<21)|(2u<<16)|(1u<<11)|(5u<<6)|0x0au, /* MADDz: ft.z=12 */
    (15u<<21)|(2u<<16)|(1u<<11)|(6u<<6)|0x0bu, /* MADDw: ft.w=13 */
    (15u<<21)|(2u<<16)|(1u<<11)|(7u<<6)|0x0cu, /* MSUBx */
    (15u<<21)|(2u<<16)|(1u<<11)|(8u<<6)|0x0du, /* MSUBy */
    (15u<<21)|(2u<<16)|(1u<<11)|(9u<<6)|0x0eu, /* MSUBz */
    (15u<<21)|(2u<<16)|(1u<<11)|(10u<<6)|0x0fu,/* MSUBw */
    0x40000000u, 0
  };
  uint32_t bcastlo[10]; for(unsigned i=0;i<10;i++) bcastlo[i]=0x8000033cu;
  load_words(&s,0,bcastlo,bcastup,10);
  assert(vu0_exec_program(&s,0,16)==VU0_OK);
  assert(s.vf[3].lane[0]==fbits(110.0f) && s.vf[3].lane[3]==fbits(140.0f));
  assert(s.vf[4].lane[0]==fbits(111.0f) && s.vf[4].lane[3]==fbits(144.0f));
  assert(s.vf[5].lane[0]==fbits(112.0f) && s.vf[5].lane[3]==fbits(148.0f));
  assert(s.vf[6].lane[0]==fbits(113.0f) && s.vf[6].lane[3]==fbits(152.0f));
  assert(s.vf[7].lane[0]==fbits(90.0f) && s.vf[7].lane[3]==fbits(60.0f));
  assert(s.vf[8].lane[0]==fbits(89.0f) && s.vf[8].lane[3]==fbits(56.0f));
  assert(s.vf[9].lane[0]==fbits(88.0f) && s.vf[9].lane[3]==fbits(52.0f));
  assert(s.vf[10].lane[0]==fbits(87.0f) && s.vf[10].lane[3]==fbits(48.0f));

  /* MAX/MINI standard and component-broadcast forms preserve exact bit patterns. */
  vu0_reset(&s);
  const uint32_t vals_a[4]={fbits(-4.0f),fbits(3.0f),fbits(-2.0f),fbits(8.0f)};
  const uint32_t vals_b[4]={fbits(-2.0f),fbits(5.0f),fbits(-7.0f),fbits(1.0f)};
  for(unsigned i=0;i<4;i++){s.vf[1].lane[i]=vals_a[i];s.vf[2].lane[i]=vals_b[i];}
  uint32_t minmaxup[]={
    (15u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x2bu, /* MAX */
    (15u<<21)|(2u<<16)|(1u<<11)|(4u<<6)|0x2fu, /* MINI */
    (15u<<21)|(2u<<16)|(1u<<11)|(5u<<6)|0x10u, /* MAXx */
    (15u<<21)|(2u<<16)|(1u<<11)|(6u<<6)|0x17u, /* MINIw */
    0x40000000u,0
  };
  uint32_t minmaxlo[6];for(unsigned i=0;i<6;i++)minmaxlo[i]=0x8000033cu;
  load_words(&s,0,minmaxlo,minmaxup,6);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==fbits(-2.0f)&&s.vf[3].lane[1]==fbits(5.0f)&&s.vf[3].lane[2]==fbits(-2.0f)&&s.vf[3].lane[3]==fbits(8.0f));
  assert(s.vf[4].lane[0]==fbits(-4.0f)&&s.vf[4].lane[1]==fbits(3.0f)&&s.vf[4].lane[2]==fbits(-7.0f)&&s.vf[4].lane[3]==fbits(1.0f));
  assert(s.vf[5].lane[0]==fbits(-2.0f)&&s.vf[5].lane[3]==fbits(8.0f));
  assert(s.vf[6].lane[0]==fbits(-4.0f)&&s.vf[6].lane[3]==fbits(1.0f));
  /* VF0 remains immutable even when selected as the destination. */
  vu0_reset(&s); s.vf[1].lane[0]=fbits(4.0f);s.vf[2].lane[0]=fbits(9.0f);
  uint32_t vfzero_up[]={ (15u<<21)|(2u<<16)|(1u<<11)|0x2bu, 0x40000000u, 0 };
  uint32_t vfzero_lo[]={0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,vfzero_lo,vfzero_up,3);assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[0].lane[0]==0u&&s.vf[0].lane[3]==0x3f800000u);

  /* ABS uses its special encoding, writes fs from ft, and preserves lane masks. */
  vu0_reset(&s);
  const uint32_t abs_src[4]={0xbf800000u,0x40000000u,0xc0800000u,0x40800000u};
  for(unsigned i=0;i<4;i++) s.vf[2].lane[i]=abs_src[i];
  uint32_t absup[]={ (15u<<21)|(2u<<16)|(3u<<11)|0x1fdu,
                     (10u<<21)|(2u<<16)|(4u<<11)|0x1fdu,
                     0x40000000u,0 };
  uint32_t abslo[]={0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,abslo,absup,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==0x3f800000u && s.vf[3].lane[1]==0x40000000u &&
         s.vf[3].lane[2]==0x40800000u && s.vf[3].lane[3]==0x40800000u);
  assert(s.vf[4].lane[0]==0x3f800000u && s.vf[4].lane[1]==0u &&
         s.vf[4].lane[2]==0x40800000u && s.vf[4].lane[3]==0u);
  /* ABS targeting VF0 is ignored. */
  vu0_reset(&s); s.vf[1].lane[0]=0xbf800000u;
  uint32_t abszero_up[]={ (15u<<21)|(1u<<16)|0x1fdu, 0x40000000u, 0 };
  uint32_t abszero_lo[]={0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,abszero_lo,abszero_up,3);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[0].lane[0]==0u && s.vf[0].lane[3]==0x3f800000u);

  /* OPMSUB uses ACC minus the rotated outer-product terms and writes XYZ only. */
  vu0_reset(&s);
  const float fsxyz[3]={2.0f,3.0f,4.0f}, ftxzy[3]={5.0f,6.0f,7.0f};
  for(unsigned i=0;i<3;i++){s.vf[1].lane[i]=fbits(fsxyz[i]);s.vf[2].lane[i]=fbits(ftxzy[i]);s.acc.lane[i]=fbits(100.0f);}
  s.vf[3].lane[3]=fbits(77.0f);
  uint32_t opmsub_up[]={(14u<<21)|(2u<<16)|(1u<<11)|(3u<<6)|0x2eu,0x40000000u,0};
  uint32_t opmsub_lo[]={0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,opmsub_lo,opmsub_up,3);assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==fbits(100.0f-3.0f*7.0f));
  assert(s.vf[3].lane[1]==fbits(100.0f-4.0f*5.0f));
  assert(s.vf[3].lane[2]==fbits(100.0f-2.0f*6.0f));
  assert(s.vf[3].lane[3]==fbits(77.0f));

  /* OPMULA accumulates the partial outer product into ACC.xyz only. */
  vu0_reset(&s);
  for(unsigned i=0;i<4;i++){s.vf[1].lane[i]=fbits((float)(i+2));s.vf[2].lane[i]=fbits((float)(i+5));s.acc.lane[i]=fbits(99.0f);}
  uint32_t opmula_word=(((0x2eu&0x7cu)<<4)|(0x2eu&3u)|0x3cu);
  uint32_t opmula_up[]={(14u<<21)|(2u<<16)|(1u<<11)|opmula_word,0x40000000u,0};
  uint32_t opmula_lo[]={0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,opmula_lo,opmula_up,3);assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.acc.lane[0]==fbits(3.0f*7.0f));
  assert(s.acc.lane[1]==fbits(4.0f*5.0f));
  assert(s.acc.lane[2]==fbits(2.0f*6.0f));
  assert(s.acc.lane[3]==fbits(99.0f));

  /* ITOF/FTOI special encodings: four fractional scales and lane masks. */
  vu0_reset(&s);
  s.vf[1].lane[0]=16u;s.vf[1].lane[1]=(uint32_t)-32;s.vf[1].lane[2]=0x00010000u;s.vf[1].lane[3]=0;
  uint32_t cvt_up[]={ (15u<<21)|(2u<<16)|(1u<<11)|(((0x10u&0x7cu)<<4)|(0x10u&3u)|0x3cu),
                      (15u<<21)|(3u<<16)|(2u<<11)|(((0x15u&0x7cu)<<4)|(0x15u&3u)|0x3cu),
                      0x40000000u,0};
  uint32_t cvt_lo[]={0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,cvt_lo,cvt_up,4);assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[2].lane[0]==fbits(16.0f)&&s.vf[2].lane[1]==fbits(-32.0f));
  assert(s.vf[3].lane[0]==256u&&s.vf[3].lane[1]==(uint32_t)-512);

  /* ACC destination: ADD.A, MULA, MADDA and MSUBA forms. */
  vu0_reset(&s);
  for(unsigned i=0;i<4;i++){s.vf[1].lane[i]=fbits((float)(i+1));s.vf[2].lane[i]=fbits(2.0f);s.acc.lane[i]=fbits(10.0f);}
  uint32_t acc_up[]={ (15u<<21)|(2u<<16)|(1u<<11)|(((0x28u&0x7cu)<<4)|(0x28u&3u)|0x3cu),
                      (15u<<21)|(2u<<16)|(1u<<11)|(((0x2au&0x7cu)<<4)|(0x2au&3u)|0x3cu),
                      (15u<<21)|(2u<<16)|(1u<<11)|(((0x29u&0x7cu)<<4)|(0x29u&3u)|0x3cu),
                      (15u<<21)|(2u<<16)|(1u<<11)|(((0x2du&0x7cu)<<4)|(0x2du&3u)|0x3cu),
                      0x40000000u,0};
  uint32_t acc_lo[6];for(unsigned i=0;i<6;i++)acc_lo[i]=0x8000033cu;
  load_words(&s,0,acc_lo,acc_up,6);assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.acc.lane[0]==fbits(2.0f)&&s.acc.lane[3]==fbits(8.0f));

  /* VCLIP appends six signed-plane comparisons to the 24-bit clip history. */
  vu0_reset(&s);
  s.vf[1].lane[0]=fbits(2.0f); s.vf[1].lane[1]=fbits(-3.0f); s.vf[1].lane[2]=fbits(0.5f);
  s.vf[2].lane[3]=fbits(1.0f);
  uint32_t clip_sp=0x1fu;
  uint32_t clip_word=(15u<<21)|(2u<<16)|(1u<<11)|(((clip_sp&0x7cu)<<4)|(clip_sp&3u)|0x3cu);
  uint32_t clip_up[]={clip_word,0x40000000u,0};
  uint32_t clip_lo[]={0x8000033cu,0x8000033cu,0x8000033cu};
  load_words(&s,0,clip_lo,clip_up,3); assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.clip_flags==0x000009u); /* +X outside and -Y outside */

  /* MOVE/MR32, MFIR and MTIR preserve lane masks and sign-extend VI values. */
  vu0_reset(&s); s.vi[1]=0xff80u;
  for(unsigned i=0;i<4;i++) s.vf[2].lane[i]=0x11110000u+i;
  uint32_t enc_move=(0x30u<<4)|0x3cu;
  uint32_t enc_mr32=(0x31u<<4)|0x3du;
  uint32_t move_lo[]={ 0x80000000u|(0x0fu<<21)|(3u<<16)|(2u<<11)|enc_move,
                       0x80000000u|(0x0fu<<21)|(4u<<16)|(3u<<11)|enc_mr32,
                       0x80000000u|(0x0fu<<21)|(5u<<16)|(1u<<11)|(((0x3du&0x7cu)<<4)|(0x3du&3u)|0x3cu),
                       0x80000000u|(2u<<16)|(5u<<11)|(1u<<21)|(((0x3cu&0x7cu)<<4)|(0x3cu&3u)|0x3cu),
                       0x8000033cu,0x8000033cu };
  uint32_t move_up[]={0,0,0,0,0x40000000u,0}; load_words(&s,0,move_lo,move_up,6);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==0x11110000u && s.vf[3].lane[3]==0x11110003u);
  assert(s.vf[4].lane[0]==0x11110003u && s.vf[4].lane[1]==0x11110000u);
  assert(s.vf[5].lane[0]==0xffffff80u && s.vi[2]==0xff80u);

  /* DIV/SQRT/RSQRT and WAITQ special encodings; scalar selector fields are tested. */
  vu0_reset(&s);
  s.vf[1].lane[0]=fbits(6.0f); s.vf[2].lane[0]=fbits(2.0f);
  s.vf[2].lane[1]=fbits(3.0f); s.vf[1].lane[1]=fbits(9.0f);
  uint32_t divsp=0x38u, sqrtsp=0x39u, rsqrtsp=0x3au, waitqsp=0x3bu;
  uint32_t divlo[]={(0x80000000u|((divsp&0x7cu)<<4)|(divsp&3u)|0x3cu)|(2u<<16)|(1u<<11),
                    (0x80000000u|((waitqsp&0x7cu)<<4)|(waitqsp&3u)|0x3cu),
                    (0x80000000u|((sqrtsp&0x7cu)<<4)|(sqrtsp&3u)|0x3cu)|(1u<<23)|(2u<<16),
                    (0x80000000u|((waitqsp&0x7cu)<<4)|(waitqsp&3u)|0x3cu),
                    (0x80000000u|((rsqrtsp&0x7cu)<<4)|(rsqrtsp&3u)|0x3cu)|(1u<<23)|(1u<<21)|(2u<<16)|(1u<<11),
                    (0x80000000u|((waitqsp&0x7cu)<<4)|(waitqsp&3u)|0x3cu),
                    0x8000033cu,0x8000033cu};
  uint32_t divup[]={0,0,0,0,0,0,0x40000000u,0};
  load_words(&s,0,divlo,divup,8); assert(vu0_exec_program(&s,0,16)==VU0_OK);
  assert(s.q_bits==fbits(1.0f)); /* RSQRT: 3/sqrt(9) */
  assert(s.q_ready_cycle==29u && s.cycles==32u);
  /* DIV and SQRT intermediates are also observable in isolated programs. */
  vu0_reset(&s); s.vf[1].lane[0]=fbits(6.0f); s.vf[2].lane[0]=fbits(2.0f);
  uint32_t onlydiv[]={(0x80000000u|((0x38u&0x7cu)<<4)|0x3cu)|(2u<<16)|(1u<<11),0x8000033cu,0x8000033cu};
  uint32_t onlydivhi[]={0,0x40000000u,0}; load_words(&s,0,onlydiv,onlydivhi,3);
  assert(vu0_exec_program(&s,0,8)==VU0_OK && s.q_bits==fbits(3.0f));
  vu0_reset(&s); s.vf[2].lane[2]=fbits(-16.0f);
  uint32_t onlysqrt[]={(0x80000000u|((0x39u&0x7cu)<<4)|0x3du)|(2u<<16)|(1u<<24),0x8000033cu,0x8000033cu};
  load_words(&s,0,onlysqrt,onlydivhi,3);
  assert(vu0_exec_program(&s,0,8)==VU0_OK && s.q_bits==fbits(4.0f) && (s.status_flags&0x10u));

  /* Q is not published early; WAITQ advances to the FDIV completion cycle. */
  vu0_reset(&s);
  s.vf[1].lane[0]=fbits(2.0f); s.vf[3].lane[0]=fbits(6.0f); s.vf[2].lane[0]=fbits(2.0f);
  uint32_t mulq_upper = (15u<<21)|(2u<<16)|(1u<<11)|(((0x1cu&0x7cu)<<4)|0x3cu);
  uint32_t qpipe_lo[]={
    (0x80000000u|((0x38u&0x7cu)<<4)|0x3cu)|(2u<<16)|(3u<<11),
    0x8000033cu,0x8000033cu,0x8000033cu,0x8000033cu
  };
  uint32_t qpipe_up[]={0,mulq_upper,0,0x40000000u,0};
  load_words(&s,0,qpipe_lo,qpipe_up,5);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.acc.lane[0]==fbits(2.0f)); /* old Q=1 was read before the DIV writeback */
  assert(s.q_bits==fbits(3.0f));

  vu0_reset(&s);
  s.vf[1].lane[0]=fbits(2.0f); s.vf[3].lane[0]=fbits(6.0f); s.vf[2].lane[0]=fbits(2.0f);
  qpipe_lo[1]=(0x80000000u|((0x3bu&0x7cu)<<4)|0x3cu);
  qpipe_up[1]=mulq_upper;
  load_words(&s,0,qpipe_lo,qpipe_up,5);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.acc.lane[0]==fbits(6.0f)); /* WAITQ made Q=3 visible to paired Upper */

  /* Clip/status/MAC flag instructions: SET, AND/OR/EQ and GET forms. */
  vu0_reset(&s); s.mac_flags=0x00f3u; s.clip_flags=0x123456u; s.status_flags=0x05a5u; s.vi[1]=0x0033u;
  uint32_t flaglo[]={
    (0x11u<<25)|0x00abcdefu,                         /* FCSET */
    (0x12u<<25)|(2u<<16)|0x0000000fu,               /* FCAND */
    (0x10u<<25)|(3u<<16)|0x00abcdefu,               /* FCEQ */
    (0x1cu<<25)|(4u<<16),                            /* FCGET */
    (0x15u<<25)|0x0000055au,                         /* FSSET */
    (0x16u<<25)|(5u<<16)|0x0000000au,               /* FSAND */
    (0x14u<<25)|(6u<<16)|0x0000055au,               /* FSEQ */
    (0x1au<<25)|(7u<<16)|(1u<<11),                  /* FMAND */
    (0x18u<<25)|(8u<<16)|(1u<<11),                  /* FMEQ */
    (0x1bu<<25)|(9u<<16)|(1u<<11),                  /* FMOR */
    0x8000033cu,0x8000033cu};
  uint32_t flagup[12]={0}; flagup[10]=0x40000000u;
  load_words(&s,0,flaglo,flagup,12); assert(vu0_exec_program(&s,0,16)==VU0_OK);
  assert(s.clip_flags==0xabcdefu && s.vi[2]==0x000fu && s.vi[3]==0u && s.vi[4]==0xcdefu);
  assert(s.status_flags==0x55au && s.vi[5]==0x000au && s.vi[6]==1u);
  assert(s.vi[7]==0x0033u && s.vi[8]==0u && s.vi[9]==0x00f3u);

  /* ILW/ISW use doubleword offsets and honor per-lane masks. */
  vu0_reset(&s); s.vi[2]=0x20u;
  put32(s.data_mem+0x28u,0x11223344u); put32(s.data_mem+0x2cu,0x55667788u);
  put32(s.data_mem+0x30u,0x99aabbccu); put32(s.data_mem+0x34u,0xddeeff00u);
  uint32_t ilwisw_lo[]={
    (0x04u<<25)|(0x0au<<21)|(3u<<16)|(2u<<11)|1u, /* ILW.zx vf3,1(vi2) */
    (0x05u<<25)|(0x0au<<21)|(3u<<16)|(2u<<11)|2u, /* ISW.zx vf3,2(vi2) */
    0x8000033cu,0x8000033cu};
  uint32_t ilwisw_up[]={0,0,0x40000000u,0};
  load_words(&s,0,ilwisw_lo,ilwisw_up,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==0x11223344u && s.vf[3].lane[2]==0x99aabbccu);
  assert(s.data_mem[0x30u]==0x44u && s.data_mem[0x38u]==0xccu); /* x/z only */

  /* ILWR/ISWR SPECIAL encodings transfer selected words at [VIbase]. */
  vu0_reset(&s); s.vi[2]=3u;
  for (unsigned lane=0; lane<4; ++lane) {
    put32(s.data_mem+48u+lane*4u,0xa0a00000u+lane);
    s.vf[4].lane[lane]=0xb0b00000u+lane;
  }
  const uint32_t ilwr=(0x40u<<25)|(0x0au<<21)|(3u<<15)|(2u<<10)|(0x0fu<<5)|0x1eu;
  const uint32_t iswr=(0x40u<<25)|(0x0au<<21)|(4u<<15)|(2u<<10)|(0x0fu<<5)|0x1fu;
  uint32_t regmemlo[]={ilwr,iswr,0x8000033cu,0x8000033cu};
  uint32_t regmemhi[]={0,0,0x40000000u,0}; load_words(&s,0,regmemlo,regmemhi,4);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vf[3].lane[0]==0xa0a00000u && s.vf[3].lane[2]==0xa0a00002u);
  assert(s.data_mem[48u]==0x00u && s.data_mem[56u]==0x02u);

  /* LQI/SQI and LQD/SQD update the byte pointer by 8, not 16. */
  vu0_reset(&s); s.vi[2]=0x40u;
  put32(s.data_mem+0x40u,0x01020304u); put32(s.data_mem+0x44u,0x11121314u);
  put32(s.data_mem+0x48u,0x21222324u); put32(s.data_mem+0x4cu,0x31323334u);
  const uint32_t lqi=(0x34u<<4)|0x3cu, sqi=(0x35u<<4)|0x3du;
  const uint32_t lqd=(0x36u<<4)|0x3eu, sqd=(0x37u<<4)|0x3fu;
  uint32_t updmemlo[]={0x80000000u|(15u<<21)|(1u<<16)|(2u<<11)|lqi,
                       0x80000000u|(15u<<21)|(1u<<16)|(2u<<11)|sqi,
                       0x80000000u|(15u<<21)|(1u<<16)|(2u<<11)|lqd,
                       0x80000000u|(15u<<21)|(1u<<16)|(2u<<11)|sqd,
                       0x8000033cu,0x8000033cu};
  uint32_t updmemhi[]={0,0,0,0,0x40000000u,0};
  load_words(&s,0,updmemlo,updmemhi,6);
  assert(vu0_exec_program(&s,0,8)==VU0_OK);
  assert(s.vi[2]==0x40u);


  /* Unsupported opcodes fail closed. */
  vu0_reset(&s); uint32_t bad[]={(2u<<25),0x8000033cu}; uint32_t badhi[]={0,0x40000000u}; load_words(&s,0,bad,badhi,2);
  assert(vu0_exec_program(&s,0,8)==VU0_ERR_UNSUPPORTED);
  puts("VU0 VCALLMS/VCALLMSR + Upper OPMULA/OPMSUB/ITOF/FTOI/ACC-destination/ABS/ADD/MUL/SUB/MADD/MSUB/MAX/MINI + broadcast MADDx..w/MSUBx..w/MAXx..w/MINIx..w + Lower integer/branch/memory + MPG/E-delay/strict-trap tests: PASS");
  return 0;
}
