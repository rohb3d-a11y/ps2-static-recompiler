#include "../vu0_micro/vif0.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned calls,direct_bytes;static uint16_t last_addr;static bool last_cont,last_high;
static VIF0Result call_cb(void*o,uint16_t a,bool c){(void)o;calls++;last_addr=a;last_cont=c;return VIF0_OK;}
static VIF0Result direct_cb(void*o,const uint8_t*p,size_t n,bool h){(void)o;assert(p);direct_bytes+=(unsigned)n;last_high=h;return VIF0_OK;}
static void put32(unsigned char*p,unsigned x){p[0]=(unsigned char)x;p[1]=(unsigned char)(x>>8);p[2]=(unsigned char)(x>>16);p[3]=(unsigned char)(x>>24);}
static unsigned get32(const unsigned char*p){return (unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);}
int main(void){VU0State vu;VIF0State vif;vu0_reset(&vu);vif0_reset(&vif,&vu);vif.micro_call=call_cb;vif.direct_sink=direct_cb;
 unsigned char s[256]={0};size_t n=0;
 /* STCYCL(CL=2,WL=3), STMOD, STROW, then UNPACK V2_32 x3. */
 put32(s+n,0x01000000u|0x0302u);n+=4;put32(s+n,0x05000000u);n+=4;
 put32(s+n,0x30000000u);n+=4;put32(s+n,0x3f800000u);n+=4;put32(s+n,0x40000000u);n+=4;put32(s+n,0x40400000u);n+=4;put32(s+n,0x40800000u);n+=4;
 put32(s+n,0x64030000u);n+=4; /* V2_32, NUM=3, address=0 */
 for(unsigned i=1;i<=2;i++){put32(s+n,i);n+=4;put32(s+n,i+10);n+=4;}
 assert(vif0_process(&vif,s,n,NULL)==VIF0_OK);assert(vif.unpacked_vectors==2); /* CL=2,WL=3 => 2 written */
 assert(vu.data_mem[0]==1&&vu.data_mem[4]==11);assert(vu.data_mem[16]==2&&vu.data_mem[20]==12);
 /* STMASK: lane 0=ROW, lane 1=COL, lane 2=preserve, lane 3=data. */
 memset(s,0,sizeof(s));put32(s,0x20000000u);put32(s+4,0x00000039u);
 put32(s+8,0x30000000u);put32(s+12,0x11111111u);put32(s+16,0x22222222u);put32(s+20,0x33333333u);put32(s+24,0x44444444u);
 put32(s+28,0x31000000u);put32(s+32,0xaaaaaaaaU);put32(s+36,0xbbbbbbbbU);put32(s+40,0xccccccccU);put32(s+44,0xddddddddU);
 put32(s+48,0x6c010000u);put32(s+52,1u);put32(s+56,2u);put32(s+60,3u);put32(s+64,4u);
 vu.data_mem[8]=0x55u;assert(vif0_process(&vif,s,68,NULL)==VIF0_OK);
 assert(vu.data_mem[0]==0x11u&&vu.data_mem[4]==0xbbu&&vu.data_mem[8]==0x55u&&vu.data_mem[12]==4u);
 /* MPG and MSCAL / MSCNT callback. */
 memset(s,0,sizeof(s));put32(s,0x4a010002u);for(unsigned i=0;i<8;i++)s[4+i]=(unsigned char)i;
 assert(vif0_process(&vif,s,12,NULL)==VIF0_OK);assert(vu.micro_valid[2]);assert(vif.micro_instructions==1);
 put32(s,0x14000020u);put32(s+4,0x17000068u);assert(vif0_process(&vif,s,8,NULL)==VIF0_OK);assert(calls==2&&last_addr==0x68&&last_cont);
 /* DIRECT transfers exactly immediate QWC payload. */
 put32(s,0x50000002u);assert(vif0_process(&vif,s,36,NULL)==VIF0_OK);assert(direct_bytes==32&&!last_high);
 /* truncated command payload is rejected without out-of-bounds access */
 put32(s,0x20000000u);assert(vif0_process(&vif,s,4,NULL)==VIF0_ERR_TRUNCATED);
 /* Streaming DMA chunks: split the command header and UNPACK payload across feeds. */
 memset(s,0,sizeof(s));vif.mask=0;vif.mode=0;put32(s,0x6c010000u);put32(s+4,0x12345678u);put32(s+8,0xabcdef01u);put32(s+12,0x0badc0deu);put32(s+16,0xfeedfaceu);
 assert(vif0_feed(&vif,s,2)==VIF0_OK);assert(vif.stream_size==2);
 assert(vif0_feed(&vif,s+2,7)==VIF0_OK);assert(vif.stream_size==9);
 assert(vif0_feed(&vif,s+9,11)==VIF0_OK);assert(vif.stream_size==0);
 assert(get32(vu.data_mem)==0x12345678u&&get32(vu.data_mem+4)==0xabcdef01u&&get32(vu.data_mem+8)==0x0badc0deu&&get32(vu.data_mem+12)==0xfeedfaceu);
 /* unknown opcode is never silently accepted */
 put32(s,0x22000000u);assert(vif0_process(&vif,s,4,NULL)==VIF0_ERR_COMMAND);
 puts("VIF0 command/MPG/UNPACK/DIRECT harness: PASS");return 0;}
