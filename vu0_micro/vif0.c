#include "vif0.h"
#include <string.h>
#include <limits.h>
static uint32_t vif_rd32(const uint8_t*p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void vif_wr32(uint8_t*p,uint32_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);p[2]=(uint8_t)(x>>16);p[3]=(uint8_t)(x>>24);}
static size_t align4(size_t n){return (n+3u)&~(size_t)3u;}
void vif0_reset(VIF0State*v,VU0State*vu){if(!v)return;memset(v,0,sizeof(*v));v->vu=vu;v->cl=1;v->wl=1;}
static uint32_t bits_read_le(const uint8_t *p, size_t bit_off, unsigned bits) {
 uint32_t v=0; for(unsigned b=0;b<bits;b++) v|=((((uint32_t)p[(bit_off+b)>>3])>>((bit_off+b)&7u))&1u)<<b; return v;
}
static uint32_t sign_extend_u32(uint32_t x,unsigned bits){if(bits<32u&&(x&(1u<<(bits-1u))))x|=~((1u<<bits)-1u);return x;}
static VIF0Result unpack(VIF0State*v,uint32_t code,const uint8_t*p,size_t avail,size_t*used){
 const unsigned num0=(code>>16)&255u,count=num0?num0:256u,fmt=(code>>24)&15u,vn=(fmt>>2)&3u,vl=fmt&3u,comps=vn+1u;
 const bool usn=((code>>14)&1u)!=0,flg=((code>>15)&1u)!=0;const unsigned addr0=code&0x3ffu;
 const unsigned bits=vl==0?32u:vl==1?16u:vl==2?8u:5u;
 if(vl==3u&&vn!=3u)return VIF0_ERR_UNSUPPORTED;
 const unsigned cl=v->cl?v->cl:256u,wl=v->wl?v->wl:256u;
 const size_t source_count=(cl<wl)?((size_t)(count/wl)*cl+(count%wl<cl?count%wl:cl)):count;
 const size_t src_bits=(size_t)bits*comps;
 if(source_count>SIZE_MAX/src_bits)return VIF0_ERR_RANGE;
 const size_t payload=align4((source_count*src_bits+7u)/8u);if(avail<payload)return VIF0_ERR_TRUNCATED;
 uint32_t dest=(addr0+(flg?v->tops:0u))&0x3ffu;size_t srcvec=0;unsigned written=0;
 for(unsigned i=0;i<count;i++){
  const bool write=(i%wl)<cl;if(!write)continue;
  if(dest>=VU0_DATA_MEM_BYTES/16u)return VIF0_ERR_RANGE;
  uint32_t lane[4]={0,0,0,0x3f800000u};
  for(unsigned c=0;c<comps;c++){
   uint32_t raw=bits_read_le(p,srcvec*src_bits+(size_t)c*bits,bits),value;
   if(vl==0u)value=raw;
   else if(vl==3u&&c==3u)value=raw?0xffffffffu:0u;
   else if(usn){value=(vl==3u)?((raw<<3)|(raw>>2)):raw;}
   else value=sign_extend_u32(raw,bits);
   lane[c]=value;
  }
  /* STMOD transforms incoming data before the per-lane VIF mask is applied. */
  for(unsigned c=0;c<comps;c++){
   if(v->mode==1u)lane[c]+=v->row[c];
   else if(v->mode==2u)lane[c]+=v->row[c];
  }
  for(unsigned c=0;c<4;c++){
   const unsigned action=(v->mask>>(((i&3u)*8u)+(c*2u)))&3u;
   uint8_t *dst=v->vu->data_mem+(size_t)dest*16u+c*4u;
   if(action==0u)vif_wr32(dst,lane[c]);
   else if(action==1u)vif_wr32(dst,v->row[c]);
   else if(action==2u)vif_wr32(dst,v->col[c]);
   /* action 3 preserves the old destination lane */
  }
  if(v->mode==2u)for(unsigned c=0;c<comps;c++)v->row[c]=lane[c];
  dest=(dest+1u)&0x3ffu;srcvec++;written++;
 }
 v->unpacked_vectors+=written;*used=payload;return VIF0_OK;
}
VIF0Result vif0_process(VIF0State*v,const uint8_t*s,size_t bytes,size_t*consumed){
 if (consumed) *consumed=0;
 if (!v || !v->vu || (!s && bytes)) return VIF0_ERR_ARGUMENT;
 size_t pos=0,command_start=0;
 while(pos+4u<=bytes){command_start=pos;uint32_t code=vif_rd32(s+pos);pos+=4;unsigned cmd=(code>>24)&0x7fu,num=(code>>16)&255u;uint16_t imm=(uint16_t)code;size_t n=0;VIF0Result r=VIF0_OK;
  switch(cmd){
   case 0x00: break;
   case 0x01: v->cl=imm&255u;v->wl=(imm>>8)&255u;break;
   case 0x02: v->offset=imm&0x3ffu;v->tops=v->base;break;
   case 0x03: v->base=imm&0x3ffu;break;
   case 0x04: v->itop=imm&0x3ffu;break;
   case 0x05: v->mode=imm&3u;if(v->mode==3u)return VIF0_ERR_COMMAND;break;
   case 0x06: case 0x07: v->mark=imm;break;
   case 0x10: case 0x11: case 0x13: /* synchronization is supplied by runtime integration */ break;
   case 0x14: case 0x15: case 0x17:
     if(v->micro_call){r=v->micro_call(v->micro_opaque,imm,(cmd==0x17));if(r!=VIF0_OK)return r;}break;
   case 0x20: n=4;if(bytes-pos<n)goto truncated;v->mask=vif_rd32(s+pos);break;
   case 0x30: case 0x31: n=16;if(bytes-pos<n)goto truncated;for(unsigned i=0;i<4;i++)(cmd==0x30?v->row:v->col)[i]=vif_rd32(s+pos+i*4u);break;
   case 0x4a: { n=(size_t)(num?num:256u)*8u; if(bytes-pos<n)goto truncated; VU0Result vr=vu0_vif_mpg(v->vu,imm,(uint8_t)num,s+pos,n,NULL); if(vr!=VU0_OK)return vr==VU0_ERR_RANGE?VIF0_ERR_RANGE:VIF0_ERR_TRUNCATED; v->micro_instructions+=n/8u; break; }
   case 0x50: case 0x51: n=(size_t)imm*16u;if(bytes-pos<n)goto truncated;if(v->direct_sink){r=v->direct_sink(v->direct_opaque,s+pos,n,cmd==0x51);if(r!=VIF0_OK)return r;}break;
   default:
     if(cmd>=0x60u&&cmd<=0x7fu){r=unpack(v,code,s+pos,bytes-pos,&n);if(r==VIF0_ERR_TRUNCATED)goto truncated;if(r!=VIF0_OK)return r;}
     else return VIF0_ERR_COMMAND;
  }
  pos+=n;v->commands++;v->code=code;
 }
 if (pos!=bytes) goto truncated;
 if (consumed) *consumed=pos;
 return VIF0_OK;
truncated: if(consumed)*consumed=command_start;return VIF0_ERR_TRUNCATED;
}

VIF0Result vif0_feed(VIF0State *v,const uint8_t *stream,size_t bytes){
 if(!v||(!stream&&bytes))return VIF0_ERR_ARGUMENT;
 if(bytes>sizeof(v->stream_buffer)-v->stream_size)return VIF0_ERR_RANGE;
 if(bytes)memcpy(v->stream_buffer+v->stream_size,stream,bytes);
 v->stream_size+=bytes;
 size_t consumed=0;
 VIF0Result r=vif0_process(v,v->stream_buffer,v->stream_size,&consumed);
 if(consumed){v->stream_size-=consumed;memmove(v->stream_buffer,v->stream_buffer+consumed,v->stream_size);}
 if(r==VIF0_ERR_TRUNCATED)return VIF0_OK;
 return r;
}
