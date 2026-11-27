#include "vif1.h"
#include <string.h>
#include <limits.h>

static uint32_t vif1_vif_rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void vif1_vif_wr32(uint8_t *p, uint32_t x) {
  p[0]=(uint8_t)x; p[1]=(uint8_t)(x>>8); p[2]=(uint8_t)(x>>16); p[3]=(uint8_t)(x>>24);
}
static size_t vif1_align4(size_t n) { return (n + 3u) & ~(size_t)3u; }
static uint32_t vif1_bits_read_le(const uint8_t *p, size_t bit_off, unsigned bits) {
  uint32_t v=0;
  for (unsigned b=0;b<bits;b++)
    v |= ((((uint32_t)p[(bit_off+b)>>3]) >> ((bit_off+b)&7u)) & 1u) << b;
  return v;
}
static uint32_t vif1_sign_extend_u32(uint32_t x, unsigned bits) {
  if (bits < 32u && (x & (1u << (bits-1u)))) x |= ~((1u << bits)-1u);
  return x;
}
static VIF1Result vif1_sync(VIF1State *v, unsigned level) {
  if (v->sync_sink) {
    VIF1Result r=v->sync_sink(v->sync_opaque,level);
    if (r!=VIF1_OK) return r;
  } else if (v->vu && v->vu->running) {
    return VIF1_ERR_CALLBACK;
  }
  ++v->flush_count;
  return VIF1_OK;
}

void vif1_reset(VIF1State *v, VU1State *vu) {
  if (!v) return;
  memset(v,0,sizeof(*v)); v->vu=vu; v->cl=1; v->wl=1;
}

static VIF1Result vif1_unpack(VIF1State *v, uint32_t code, const uint8_t *p,
                         size_t avail, size_t *used) {
  const unsigned num0=(code>>16)&255u;
  const unsigned count=num0?num0:256u;
  const unsigned fmt=(code>>24)&15u;
  const unsigned vn=(fmt>>2)&3u, vl=fmt&3u, comps=vn+1u;
  const bool usn=((code>>14)&1u)!=0, flg=((code>>15)&1u)!=0;
  const bool mask_enabled=((code>>28)&1u)!=0;
  const unsigned addr0=code&0x3ffu;
  const unsigned bits=vl==0u?32u:vl==1u?16u:vl==2u?8u:5u;
  if (vl==3u && vn!=3u) return VIF1_ERR_UNSUPPORTED;
  const unsigned cl=v->cl?v->cl:256u, wl=v->wl?v->wl:256u;
  const size_t source_count=(cl<wl)
    ? ((size_t)(count/wl)*cl + (count%wl<cl?count%wl:cl)) : count;
  const size_t src_bits=(vl==3u)?16u:(size_t)bits*comps;
  if (source_count>SIZE_MAX/src_bits) return VIF1_ERR_RANGE;
  const size_t payload=vif1_align4((source_count*src_bits+7u)/8u);
  if (avail<payload) return VIF1_ERR_TRUNCATED;

  uint32_t dest=(addr0+(flg?v->tops:0u))&0x3ffu;
  size_t srcvec=0;
  unsigned written=0;
  for (unsigned i=0;i<count;i++) {
    const bool input_vector=(i%wl)<cl;
    if (dest>=VU1_DATA_MEM_BYTES/16u) return VIF1_ERR_RANGE;
    uint32_t lane[4]={0,0,0,0};
    if (!input_vector) {
      for (unsigned c=0;c<4u;c++) lane[c]=v->row[c];
    } else if (vl==3u) {
      const uint32_t packed=vif1_bits_read_le(p,srcvec*16u,16u);
      for (unsigned c=0;c<3u;c++) {
        const uint32_t raw=(packed>>(c*5u))&31u;
        lane[c]=usn?raw:vif1_sign_extend_u32(raw,5u);
      }
      lane[3]=(packed>>15)&1u;
    } else {
      for (unsigned c=0;c<comps;c++) {
        const uint32_t raw=vif1_bits_read_le(p,srcvec*src_bits+(size_t)c*bits,bits);
        lane[c]=(vl==0u || usn)?raw:vif1_sign_extend_u32(raw,bits);
      }
    }
    if (input_vector) {
      if (v->mode==1u || v->mode==2u) {
        for (unsigned c=0;c<comps;c++) lane[c]+=v->row[c];
      }
    }
    for (unsigned c=0;c<4u;c++) {
      const unsigned action=mask_enabled
        ? ((v->mask>>(((i&3u)*8u)+(c*2u)))&3u) : 0u;
      uint8_t *dst=v->vu->data_mem+(size_t)dest*16u+c*4u;
      if (action==0u) vif1_vif_wr32(dst,lane[c]);
      else if (action==1u) vif1_vif_wr32(dst,v->row[c]);
      else if (action==2u) vif1_vif_wr32(dst,v->col[c]);
    }
    if (input_vector) {
      if (v->mode==2u) for (unsigned c=0;c<comps;c++) v->row[c]=lane[c];
      ++srcvec;
    }
    ++dest; ++written;
  }
  v->unpacked_vectors+=written;
  *used=payload;
  return VIF1_OK;
}

static VIF1Result vif1_start_micro(VIF1State *v, uint32_t cmd, uint16_t imm) {
  VIF1Result r=VIF1_OK;
  v->itops=v->itop;
  v->tops=v->dbf ? (uint16_t)((v->base+v->offset)&0x3ffu) : v->base;
  v->top=v->tops;
  v->dbf^=1u;
  v->vu->top=v->top;
  v->vu->itop=v->itops;
  if (cmd==0x15u) {
    r=vif1_sync(v,4u);
    if (r!=VIF1_OK) return r;
  }
  if (v->micro_call) r=v->micro_call(v->micro_opaque,imm,cmd==0x17u);
  else {
    VU1Result vr=(cmd==0x17u)
      ? vu1_call_micro_continue(v->vu,1000000u)
      : vu1_call_micro(v->vu,imm,1000000u);
    if (vr!=VU1_OK) r=VIF1_ERR_CALLBACK;
  }
  if (r==VIF1_OK) ++v->mscal_count;
  return r;
}

VIF1Result vif1_process(VIF1State *v, const uint8_t *s, size_t bytes, size_t *consumed) {
  if (consumed) *consumed=0;
  if (!v || !v->vu || (!s && bytes)) return VIF1_ERR_ARGUMENT;
  size_t pos=0, command_start=0;
  while (pos+4u<=bytes) {
    command_start=pos;
    const uint32_t code=vif1_vif_rd32(s+pos); pos+=4u;
    const unsigned cmd=(code>>24)&0x7fu, num=(code>>16)&255u;
    const bool interrupt=(code&0x80000000u)!=0u;
    const uint16_t imm=(uint16_t)code;
    size_t n=0; VIF1Result r=VIF1_OK;
    switch (cmd) {
      case 0x00: break;
      case 0x01: v->cl=imm&255u; v->wl=(imm>>8)&255u; break;
      case 0x02:
        v->offset=imm&0x3ffu; v->dbf=0u; v->base=v->tops;
        break;
      case 0x03: v->base=imm&0x3ffu; break;
      case 0x04: v->itop=imm&0x3ffu; break;
      case 0x05: v->mode=imm&3u; if (v->mode==3u) return VIF1_ERR_COMMAND; break;
      case 0x06:
        v->path3_masked=((imm>>15)&1u)!=0u;
        if (v->path3_mask_sink) {
          r=v->path3_mask_sink(v->path3_opaque,v->path3_masked);
          if (r!=VIF1_OK) return r;
        }
        break;
      case 0x07: v->mark=imm; break;
      case 0x10: r=vif1_sync(v,1u); if (r!=VIF1_OK) return r; break;
      case 0x11: r=vif1_sync(v,2u); if (r!=VIF1_OK) return r; break;
      case 0x13: r=vif1_sync(v,3u); if (r!=VIF1_OK) return r; break;
      case 0x14: case 0x15: case 0x17:
        r=vif1_start_micro(v,cmd,imm); if (r!=VIF1_OK) return r;
        break;
      case 0x20:
        n=4u; if (bytes-pos<n) goto truncated;
        v->mask=vif1_vif_rd32(s+pos); break;
      case 0x30: case 0x31:
        n=16u; if (bytes-pos<n) goto truncated;
        for (unsigned i=0;i<4u;i++)
          (cmd==0x30u?v->row:v->col)[i]=vif1_vif_rd32(s+pos+i*4u);
        break;
      case 0x4a: {
        n=(size_t)(num?num:256u)*8u;
        if (bytes-pos<n) goto truncated;
        VU1Result vr=vu1_vif_mpg(v->vu,imm,(uint8_t)num,s+pos,n,NULL);
        if (vr!=VU1_OK) return vr==VU1_ERR_RANGE?VIF1_ERR_RANGE:VIF1_ERR_TRUNCATED;
        v->micro_instructions+=n/8u;
        break;
      }
      case 0x50: case 0x51: {
        const size_t qwc=imm?imm:65536u;
        if (qwc>SIZE_MAX/16u) return VIF1_ERR_RANGE;
        n=qwc*16u;
        if (bytes-pos<n) goto truncated;
        if (v->direct_sink) {
          r=v->direct_sink(v->direct_opaque,s+pos,n,cmd==0x51u);
          if (r!=VIF1_OK) return r;
        }
        v->direct_bytes+=n;
        break;
      }
      default:
        if (cmd>=0x60u && cmd<=0x7fu) {
          r=vif1_unpack(v,code,s+pos,bytes-pos,&n);
          if (r==VIF1_ERR_TRUNCATED) goto truncated;
          if (r!=VIF1_OK) return r;
        } else return VIF1_ERR_COMMAND;
        break;
    }
    pos+=n; v->commands++; v->code=code;
    if (interrupt) { ++v->interrupt_count; v->stat|=1u; }
  }
  if (pos!=bytes) goto truncated;
  if (consumed) *consumed=pos;
  return VIF1_OK;
truncated:
  if (consumed) *consumed=command_start;
  return VIF1_ERR_TRUNCATED;
}

VIF1Result vif1_feed(VIF1State *v, const uint8_t *stream, size_t bytes) {
  if (!v || (!stream && bytes)) return VIF1_ERR_ARGUMENT;
  if (bytes>sizeof(v->stream_buffer)-v->stream_size) return VIF1_ERR_RANGE;
  if (bytes) memcpy(v->stream_buffer+v->stream_size,stream,bytes);
  v->stream_size+=bytes;
  size_t consumed=0;
  VIF1Result r=vif1_process(v,v->stream_buffer,v->stream_size,&consumed);
  if (consumed) {
    v->stream_size-=consumed;
    memmove(v->stream_buffer,v->stream_buffer+consumed,v->stream_size);
  }
  if (r==VIF1_ERR_TRUNCATED) return VIF1_OK;
  return r;
}

uint32_t vif1_read_reg(const VIF1State *v, uint32_t offset) {
  if (!v) return 0u;
  switch (offset) {
    case 0x00: return v->stat;
    case 0x20: return v->err;
    case 0x30: return v->mark;
    case 0x40: return (uint32_t)v->cl|((uint32_t)v->wl<<8);
    case 0x50: return v->mode;
    case 0x60: return (uint32_t)((v->code>>16)&255u);
    case 0x70: return v->mask;
    case 0x80: return v->code;
    case 0x90: return v->itops;
    case 0xa0: return v->base;
    case 0xb0: return v->offset;
    case 0xc0: return v->tops;
    case 0xd0: return v->itop;
    case 0xe0: return v->top;
    default: return 0u;
  }
}

VIF1Result vif1_write_reg(VIF1State *v, uint32_t offset, uint32_t value) {
  if (!v) return VIF1_ERR_ARGUMENT;
  switch (offset) {
    case 0x10:
      v->fbrst=value;
      if ((value&1u)!=0u) { VU1State *vu=v->vu; vif1_reset(v,vu); }
      return VIF1_OK;
    case 0x30: v->mark=value&0xffffu; v->stat&=~1u; return VIF1_OK;
    case 0x40: v->cl=(uint16_t)(value&255u); v->wl=(uint16_t)((value>>8)&255u); return VIF1_OK;
    case 0x50: v->mode=(uint8_t)(value&3u); return v->mode==3u?VIF1_ERR_COMMAND:VIF1_OK;
    case 0x70: v->mask=value; return VIF1_OK;
    case 0xa0: v->base=(uint16_t)(value&0x3ffu); return VIF1_OK;
    case 0xb0: v->offset=(uint16_t)(value&0x3ffu); v->dbf=0u; return VIF1_OK;
    case 0xd0: v->itop=(uint16_t)(value&0x3ffu); return VIF1_OK;
    default: return VIF1_ERR_ARGUMENT;
  }
}
