#include "vu0_micro.h"
#include <string.h>
#include <math.h>

static uint32_t rd32le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr32le(uint8_t *p, uint32_t v) {
  p[0]=(uint8_t)v; p[1]=(uint8_t)(v>>8); p[2]=(uint8_t)(v>>16); p[3]=(uint8_t)(v>>24);
}
static uint16_t vi_read(const VU0State *vu, unsigned r) { return r == 0u ? 0u : vu->vi[r & 15u]; }
static void vi_write(VU0State *vu, unsigned r, uint16_t v) { if ((r & 15u) != 0u) vu->vi[r & 15u] = v; }
static int32_t sx11(uint32_t x) { x &= 0x7ffu; return (x & 0x400u) ? (int32_t)(x | 0xfffff800u) : (int32_t)x; }
static int32_t sx5(uint32_t x) { x &= 31u; return (x & 16u) ? (int32_t)(x | 0xffffffe0u) : (int32_t)x; }
void vu0_reset(VU0State *vu) {
  if (!vu) return;
  memset(vu, 0, sizeof(*vu));
  vu->vf[0].lane[3] = 0x3f800000u;
  vu->q_bits = 0x3f800000u; vu->i_bits = 0x3f800000u;
}
VU0Result vu0_load_micro(VU0State *vu, uint32_t off, const uint8_t *src, uint32_t len) {
  if (!vu || (!src && len)) return VU0_ERR_ARGUMENT;
  if ((off & 7u) || (len & 7u) || (uint64_t)off + len > VU0_MICRO_MEM_BYTES) return VU0_ERR_RANGE;
  if (len) { memcpy(vu->micro_mem + off, src, len); memset(vu->micro_valid + off / 8u, 1, len / 8u); }
  return VU0_OK;
}
VU0Result vu0_vif_mpg(VU0State *vu, uint16_t imm, uint8_t num, const uint8_t *payload, size_t bytes, size_t *consumed) {
  if (consumed) *consumed = 0;
  if (!vu || (!payload && bytes)) return VU0_ERR_ARGUMENT;
  const size_t count = num ? (size_t)num : 256u, len = count * 8u;
  const uint64_t off = (uint64_t)imm * 8u;
  if (off + len > VU0_MICRO_MEM_BYTES) return VU0_ERR_RANGE;
  if (bytes < len) return VU0_ERR_VIF_TRUNCATED;
  VU0Result r = vu0_load_micro(vu, (uint32_t)off, payload, (uint32_t)len);
  if (r == VU0_OK && consumed) *consumed = len;
  return r;
}

/* Convert VU bit-pattern registers to/from host IEEE-754 single precision.
   This models ordinary finite arithmetic; VU-specific denormal/overflow and
   MAC/status flag behavior are intentionally not claimed here. */
static float vu_f32(uint32_t bits) { float f; memcpy(&f, &bits, sizeof(f)); return f; }
static uint32_t vu_bits(float f) { uint32_t bits; memcpy(&bits, &f, sizeof(bits)); return bits; }
static float vu_scalar(const VU0State *v, unsigned reg, unsigned lane) { return vu_f32(v->vf[reg & 31u].lane[lane & 3u]); }
static uint32_t vu_saturate_result(float f) {
  if (isnan(f)) return 0x7fc00000u;
  if (f > 3.402823466e+38F) return 0x7f7fffffu;
  if (f < -3.402823466e+38F) return 0xff7fffffu;
  return vu_bits(f);
}

/* Execute the deliberately small, validated subset of the Upper pipe.
   ABS is decoded by its dedicated special-format encoding.
   Standard vector encodings: ADD/MUL/MAX/SUB/MSUB/MINI=0x28/0x2a/
   0x2b/0x2c/0x2d/0x2f; broadcast MADD/MSUB/MAX/MINI occupy
   0x08..0x17. */
static bool upper_exec(VU0State *v, uint32_t x) {
  if ((x & 0x07ffffffu) == 0u) return true; /* control-only/NOP upper word */
  /* ABS uses a dedicated special encoding: ABS.dest fs,ft.  Its lower
     11 bits are fixed to 0x1fd; fs is the destination and ft the source. */
  /* SPECIAL upper encodings: ACC-destination arithmetic and fixed-point conversions.
     SPECIAL is encoded in bits 5..2 as 1111; bc/op is reconstructed from
     bits 7..6 and 1..0 (the same split used by VU assemblers). */
  if ((x & 0x3cu) == 0x3cu) {
    const unsigned sp = (x & 3u) | ((x >> 4) & 0x7cu);
    const unsigned mask = (x >> 21) & 15u;
    const unsigned ftreg = (x >> 16) & 31u;
    const unsigned fsreg = (x >> 11) & 31u;
    const unsigned bc = sp & 3u;
    if (sp == 0x1fu) { /* CLIPw: append six signed plane tests to 24-bit clip history. */
      uint32_t w = v->vf[ftreg].lane[3];
      int32_t threshold = (int32_t)((w & 0x7f800000u) ? (w & 0x7fffffffu) : 0x007fffffu);
      const uint32_t sign = 0x80000000u;
      uint32_t flags = (v->clip_flags << 6) & 0x00ffffffu;
      for (unsigned lane=0; lane<3; ++lane) {
        const int32_t bits = (int32_t)v->vf[fsreg].lane[lane];
        if ((int32_t)((uint32_t)bits) > threshold) flags |= 1u << (lane*2u);
        if ((int32_t)((uint32_t)bits ^ sign) > threshold) flags |= 1u << (lane*2u+1u);
      }
      v->clip_flags = flags;
      return true;
    }
    if (sp == 0x2eu) { /* OPMULA: partial cross product into ACC.xyz */
      if (mask & 8u) v->acc.lane[0] = vu_bits(vu_f32(v->vf[fsreg].lane[1]) * vu_f32(v->vf[ftreg].lane[2]));
      if (mask & 4u) v->acc.lane[1] = vu_bits(vu_f32(v->vf[fsreg].lane[2]) * vu_f32(v->vf[ftreg].lane[0]));
      if (mask & 2u) v->acc.lane[2] = vu_bits(vu_f32(v->vf[fsreg].lane[0]) * vu_f32(v->vf[ftreg].lane[1]));
      return true; /* OPMULA has no W result. */
    }
    if (sp >= 0x10u && sp <= 0x17u) {
      const bool itof = sp < 0x14u;
      const unsigned shift = (sp & 3u) == 0u ? 0u : ((sp & 3u) == 1u ? 4u : ((sp & 3u) == 2u ? 12u : 15u));
      if (ftreg != 0u) for (unsigned lane=0; lane<4; ++lane) if (mask & (8u >> lane)) {
        const uint32_t raw = v->vf[fsreg].lane[lane];
        if (itof) {
          float f = (float)(int32_t)raw;
          if (shift) f = ldexpf(f, -(int)shift);
          v->vf[ftreg].lane[lane] = vu_bits(f);
        } else {
          float f = vu_f32(raw);
          if (shift) f = ldexpf(f, (int)shift);
          int32_t q;
          if (!isfinite(f) || f >= 2147483648.0f) q = INT32_MAX;
          else if (f <= -2147483648.0f) q = INT32_MIN;
          else q = (int32_t)truncf(f);
          v->vf[ftreg].lane[lane] = (uint32_t)q;
        }
      }
      return true;
    }
    /* ACC variants mirror the corresponding VF operations.  Broadcast variants
       use the selected component of ft; standard variants use matching lanes. */
    const bool bc_form = sp <= 0x0fu;
    const unsigned baseop = bc_form ? (sp & 0x0cu) : sp;
    const bool acc_add = baseop == 0x00u || baseop == 0x28u;
    const bool acc_sub = baseop == 0x04u || baseop == 0x2cu;
    const bool acc_madd = baseop == 0x08u || baseop == 0x29u;
    const bool acc_msub = baseop == 0x0cu || baseop == 0x2du;
    const bool acc_mul = baseop == 0x2au || (sp >= 0x18u && sp <= 0x1cu);
    const bool scalar_q = sp == 0x1cu || sp == 0x20u || sp == 0x21u || sp == 0x25u;
    const bool scalar_i = sp == 0x22u || sp == 0x23u || sp == 0x26u || sp == 0x27u;
    const bool scalar_form = scalar_q || scalar_i;
    const bool scalar_mul = sp == 0x1cu;
    const bool scalar_add = sp == 0x20u || sp == 0x22u || sp == 0x26u;
    const bool scalar_madd = sp == 0x21u || sp == 0x23u;
    const bool scalar_msub = sp == 0x25u || sp == 0x27u;
    const bool scalar_sub = sp == 0x26u;
    if (acc_add || acc_sub || acc_madd || acc_msub || acc_mul || scalar_form) {
      for (unsigned lane=0; lane<4; ++lane) if (mask & (8u >> lane)) {
        const float a=vu_f32(v->vf[fsreg].lane[lane]);
        const float b=scalar_form ? vu_f32(scalar_q ? v->q_bits : v->i_bits) : vu_f32(v->vf[ftreg].lane[bc_form ? bc : lane]);
        const float ac=vu_f32(v->acc.lane[lane]);
        float r;
        if (scalar_mul) r=a*b;
        else if (scalar_add) r=a+b;
        else if (scalar_madd) r=ac+a*b;
        else if (scalar_msub) r=ac-a*b;
        else if (scalar_sub) r=a-b;
        else if (acc_add) r=a+b;
        else if (acc_sub) r=a-b;
        else if (acc_mul) r=a*b;
        else if (acc_madd) r=ac+a*b;
        else r=ac-a*b;
        v->acc.lane[lane]=vu_bits(r);
      }
      return true;
    }
  }
  if ((x & 0x7ffu) == 0x1fdu && (x & 0x06000000u) == 0u) {
    const unsigned abs_dest = (x >> 21) & 15u;
    const unsigned abs_ft = (x >> 16) & 31u;
    const unsigned abs_fs = (x >> 11) & 31u;
    if (abs_fs == 0u) return true;
    for (unsigned lane = 0; lane < 4; ++lane) {
      if ((abs_dest & (8u >> lane)) != 0u)
        v->vf[abs_fs].lane[lane] = v->vf[abs_ft].lane[lane] & 0x7fffffffu;
    }
    return true;
  }
  const unsigned op = x & 0x3fu;
  const unsigned dest = (x >> 21) & 15u;
  const unsigned ft = (x >> 16) & 31u;
  const unsigned fs = (x >> 11) & 31u;
  const unsigned fd = (x >> 6) & 31u;
  const bool madd = op == 0x29u || (op >= 0x08u && op <= 0x0bu);
  const bool msub = op == 0x2du || (op >= 0x0cu && op <= 0x0fu);
  const bool maxop = op == 0x2bu || (op >= 0x10u && op <= 0x13u);
  const bool miniop = op == 0x2fu || (op >= 0x14u && op <= 0x17u);
  const bool broadcast = (op >= 0x08u && op <= 0x17u);
  const unsigned bc = op & 3u;
  const bool opmsub = op == 0x2eu;
  if (op != 0x28u && op != 0x2au && op != 0x2cu && !madd && !msub && !maxop && !miniop && !opmsub) return false;
  if (fd == 0u) return true; /* VF0 is immutable. */
  for (unsigned lane = 0; lane < 4; ++lane) {
    if (opmsub) {
      if (lane >= 3u || (dest & (8u >> lane)) == 0u || fd == 0u) continue;
      const unsigned j=(lane+1u)%3u, k=(lane+2u)%3u;
      const float r=vu_f32(v->acc.lane[lane]) - vu_f32(v->vf[fs].lane[j]) * vu_f32(v->vf[ft].lane[k]);
      v->vf[fd].lane[lane]=vu_bits(r);
      continue;
    }
    if ((dest & (8u >> lane)) == 0u) continue;
    const float a = vu_f32(v->vf[fs].lane[lane]);
    const float b = vu_f32(v->vf[ft].lane[broadcast ? bc : lane]);
    float result;
    if (madd || msub) {
      const float acc = vu_f32(v->acc.lane[lane]);
      result = madd ? acc + a * b : acc - a * b;
      v->vf[fd].lane[lane] = vu_bits(result);
    } else if (maxop || miniop) {
      /* Compare IEEE-754 encodings without host FP corner-case conversions.
         This matches the VU's signed-magnitude ordering for ordinary values. */
      const uint32_t ab = v->vf[fs].lane[lane];
      const uint32_t bb = v->vf[ft].lane[broadcast ? bc : lane];
      const int32_t ai = (int32_t)ab, bi = (int32_t)bb;
      const uint32_t chosen = maxop
        ? (((ai < 0 && bi < 0) ? (ai < bi) : (ai > bi)) ? ab : bb)
        : (((ai < 0 && bi < 0) ? (ai > bi) : (ai < bi)) ? ab : bb);
      v->vf[fd].lane[lane] = chosen;
    } else {
      result = op == 0x28u ? a + b : (op == 0x2au ? a * b : a - b);
      v->vf[fd].lane[lane] = vu_bits(result);
    }
  }
  return true;
}

/* Execute the supported integer/load-store/branch portion of the Lower pipe.
   Returns false for an opcode not yet implemented; all accesses are checked. */
static bool lower_exec(VU0State *v, uint32_t x, uint32_t pc, uint32_t *target, bool *taken) {
  if (x == 0x8000033cu) return true; /* architectural VU NOP */
  const unsigned op7 = (x >> 25) & 0x7fu;
  const unsigned it = (x >> 16) & 15u, is = (x >> 11) & 15u, id = (x >> 6) & 15u;
  const uint16_t a = vi_read(v, is), b = vi_read(v, it);
  *taken = false; *target = pc + 8u;
  if ((x & 0x80000000u) != 0u) {
    const unsigned op = x & 0x3fu;
    uint16_t z = 0;
    switch (op) {
      case 0x30: z=(uint16_t)(a+b); vi_write(v,id,z); return true; /* IADD */
      case 0x31: z=(uint16_t)(a-b); vi_write(v,id,z); return true; /* ISUB */
      case 0x32: { const unsigned dst=(x>>16)&15u, src=(x>>11)&15u; z=(uint16_t)(vi_read(v,src)+sx5(x>>6)); vi_write(v,dst,z); return true; }
      case 0x34: vi_write(v,id,(uint16_t)(a&b)); return true;
      case 0x35: vi_write(v,id,(uint16_t)(a|b)); return true;
      default: break;
    }
    if (((x >> 25) & 0x7fu) == 0x40u && ((x >> 5) & 0x1fu) == 0x0fu) {
      /* ILWR/ISWR use the SPECIAL 1000000 format. The base VI is a
         quadword address; each selected component transfers one word. */
      const unsigned mask = (x >> 21) & 15u;
      const unsigned vf = (x >> 15) & 31u;
      const unsigned base = (x >> 10) & 15u;
      const unsigned fn = x & 31u;
      if (fn != 0x1eu && fn != 0x1fu) return false;
      const uint32_t addr = (uint32_t)vi_read(v, base) * 16u;
      for (unsigned lane = 0; lane < 4; ++lane) if (mask & (8u >> lane)) {
        const uint32_t word_addr = addr + lane * 4u;
        if (word_addr > VU0_DATA_MEM_BYTES - 4u) return false;
        if (fn == 0x1eu) {
          if (vf != 0u) v->vf[vf].lane[lane] = rd32le(v->data_mem + word_addr);
        } else {
          wr32le(v->data_mem + word_addr, v->vf[vf].lane[lane]);
        }
      }
      return true;
    }
    if (op >= 0x3c && op <= 0x3f) {
      const unsigned sp = (x & 3u) | ((x >> 4) & 0x7cu);
      switch (sp) {
        case 0x38: { /* DIV Q,fs.e,ft.e */
          const unsigned ft_lane=(x>>23)&3u, fs_lane=(x>>21)&3u;
          const uint32_t ft_bits=v->vf[(x>>16)&31u].lane[ft_lane], fs_bits=v->vf[(x>>11)&31u].lane[fs_lane];
          const float ft=vu_f32(ft_bits), fs=vu_f32(fs_bits); v->status_flags &= ~0x30u;
          if (ft == 0.0f) { v->status_flags |= (fs == 0.0f) ? 0x10u : 0x20u; v->q_bits=((ft_bits ^ fs_bits)&0x80000000u) ? 0xff7fffffu : 0x7f7fffffu; }
          else v->q_bits=vu_saturate_result(fs/ft);
          v->q_ready_cycle=v->cycles+7u; return true;
        }
        case 0x39: { /* SQRT Q,ft.e */
          const unsigned lane=(x>>23)&3u; const float ft=vu_scalar(v,(x>>16)&31u,lane);
          v->status_flags &= ~0x30u; if (ft < 0.0f) v->status_flags |= 0x10u;
          v->q_bits=vu_saturate_result(sqrtf(fabsf(ft))); v->q_ready_cycle=v->cycles+7u; return true;
        }
        case 0x3a: { /* RSQRT Q,ft.e,fs.e */
          const unsigned ft_lane=(x>>23)&3u, fs_lane=(x>>21)&3u;
          const uint32_t ft_bits=v->vf[(x>>16)&31u].lane[ft_lane], fs_bits=v->vf[(x>>11)&31u].lane[fs_lane];
          const float ft=vu_f32(ft_bits), fs=vu_f32(fs_bits); v->status_flags &= ~0x30u;
          if (ft == 0.0f) { v->status_flags |= 0x20u; if (fs == 0.0f) v->q_bits=0x7f7fffffu; else v->q_bits=((ft_bits ^ fs_bits)&0x80000000u) ? 0xff7fffffu : 0x7f7fffffu; }
          else if (fs < 0.0f) { v->status_flags |= 0x10u; v->q_bits=vu_saturate_result(ft/sqrtf(fabsf(fs))); }
          else if (fs == 0.0f) { v->status_flags |= 0x20u; v->q_bits=(ft_bits&0x80000000u) ? 0xff7fffffu : 0x7f7fffffu; }
          else v->q_bits=vu_saturate_result(ft/sqrtf(fs));
          v->q_ready_cycle=v->cycles+13u; return true;
        }
        case 0x3b: /* WAITQ: stall until the outstanding FDIV result is ready */
          if (v->cycles < v->q_ready_cycle) v->cycles = v->q_ready_cycle;
          return true;
        case 0x7b: /* WAITP: P/EFU latency is not yet modeled */ return true;
        case 0x30: { /* MOVE.dest ft,fs */
          const unsigned dest=(x>>21)&15u, ft=(x>>16)&31u, fs=(x>>11)&31u;
          if (ft != 0u) for (unsigned lane=0; lane<4; ++lane)
            if (dest & (8u >> lane)) v->vf[ft].lane[lane]=v->vf[fs].lane[lane];
          return true;
        }
        case 0x31: { /* MR32.dest: rotate fs by one 32-bit lane */
          const unsigned dest=(x>>21)&15u, ft=(x>>16)&31u, fs=(x>>11)&31u;
          if (ft != 0u) for (unsigned lane=0; lane<4; ++lane)
            if (dest & (8u >> lane)) v->vf[ft].lane[lane]=v->vf[fs].lane[(lane+3u)&3u];
          return true;
        }
        case 0x3d: { /* MFIR.dest ft,is */
          const unsigned dest=(x>>21)&15u, ft=(x>>16)&31u, src_vi=(x>>11)&15u;
          const uint32_t value=(uint32_t)(int32_t)(int16_t)vi_read(v,src_vi);
          if (ft != 0u) for (unsigned lane=0; lane<4; ++lane)
            if (dest & (8u >> lane)) v->vf[ft].lane[lane]=value;
          return true;
        }
        case 0x3c: { /* MTIR: move selected VF component to VI */
          const unsigned dst_vi=(x>>16)&15u, src_vf=(x>>11)&31u;
          const unsigned lane=(x>>21)&3u;
          vi_write(v,dst_vi,(uint16_t)v->vf[src_vf].lane[lane]);
          return true;
        }
        case 0x34: case 0x35: case 0x36: case 0x37: {
          const unsigned vf=(x>>16)&15u, base=(x>>11)&15u;
          const int32_t delta = (sp==0x34 || sp==0x35) ? 8 : -8;
          const uint32_t addr=(uint32_t)vi_read(v,base) & 0xfffu;
          if (addr > VU0_DATA_MEM_BYTES-16u) return false;
          if (sp==0x34 || sp==0x36) { if (vf != 0u) for (unsigned i=0;i<4;i++) v->vf[vf].lane[i]=rd32le(v->data_mem+addr+i*4u); }
          else { for (unsigned i=0;i<4;i++) wr32le(v->data_mem+addr+i*4u,v->vf[vf].lane[i]); }
          vi_write(v,base,(uint16_t)(vi_read(v,base)+delta)); return true;
        }
        default: return false;
      }
    }
    return false;
  }
  switch (op7) {
    case 0x10: case 0x11: case 0x12: case 0x13: { /* FCEQ/FCSET/FCAND/FCOR */
      const uint32_t imm=x&0x00ffffffu;
      if (op7==0x11) v->clip_flags=imm;
      else if (op7==0x10) vi_write(v,it,(uint16_t)(v->clip_flags==imm));
      else if (op7==0x12) vi_write(v,it,(uint16_t)(v->clip_flags&imm));
      else vi_write(v,it,(uint16_t)(v->clip_flags|imm));
      return true;
    }
    case 0x14: case 0x15: case 0x16: case 0x17: { /* FSEQ/FSSET/FSAND/FSOR */
      const uint16_t imm=(uint16_t)(x&0x0fffu);
      if (op7==0x15) v->status_flags=imm;
      else if (op7==0x14) vi_write(v,it,(uint16_t)((v->status_flags&0x0fffu)==imm));
      else if (op7==0x16) vi_write(v,it,(uint16_t)(v->status_flags&imm));
      else vi_write(v,it,(uint16_t)(v->status_flags|imm));
      return true;
    }
    case 0x18: case 0x1a: case 0x1b: { /* FMEQ/FMAND/FMOR */
      const uint32_t rhs=vi_read(v,is)&0xffffu, lhs=v->mac_flags&0xffffu;
      if (op7==0x18) vi_write(v,it,(uint16_t)(lhs==rhs));
      else if (op7==0x1a) vi_write(v,it,(uint16_t)(lhs&rhs));
      else vi_write(v,it,(uint16_t)(lhs|rhs));
      return true;
    }
    case 0x1c: /* FCGET */
      vi_write(v,it,(uint16_t)(v->clip_flags&0xffffu)); return true;
    case 0x04: case 0x05: { /* ILW / ISW: word lanes, offset is in doublewords */
      const unsigned vf=(x>>16)&31u, base=(x>>11)&15u;
      const uint32_t addr=(uint32_t)vi_read(v,base) + (x&0x7ffu)*8u;
      const unsigned mask=(x>>21)&15u;
      for (unsigned lane=0; lane<4; ++lane) if (mask & (8u>>lane)) {
        const uint32_t word_addr=addr+lane*4u;
        if (word_addr > VU0_DATA_MEM_BYTES-4u) return false;
        if (op7==0x04) { if (vf!=0u) v->vf[vf].lane[lane]=rd32le(v->data_mem+word_addr); }
        else wr32le(v->data_mem+word_addr,v->vf[vf].lane[lane]);
      }
      return true;
    }
    case 0x00: case 0x01: { /* LQ / SQ: signed 11-bit quadword offset */
      const unsigned vf=(x>>16)&31u, base=(x>>11)&15u;
      const int64_t addr=(int64_t)vi_read(v,base)*16 + (int64_t)sx11(x)*16;
      if (addr < 0 || addr > (int64_t)VU0_DATA_MEM_BYTES-16) return false;
      for (unsigned i=0;i<4;i++) {
        if (op7==0x00) { if (vf != 0u) v->vf[vf].lane[i]=rd32le(v->data_mem+(size_t)addr+i*4u); }
        else wr32le(v->data_mem+(size_t)addr+i*4u,v->vf[vf].lane[i]);
      }
      return true;
    }
    case 0x08: case 0x09: case 0x0a: case 0x0b: { /* IADDIU / ISUBIU / IANDI / IORI */
      const unsigned dst=(x>>16)&15u, src=(x>>11)&15u;
      const uint16_t imm=(uint16_t)(((x>>21)&15u)<<11 | (x&0x7ffu));
      const uint16_t value=vi_read(v,src);
      switch(op7) {
        case 0x08: vi_write(v,dst,(uint16_t)(value+imm)); break;
        case 0x09: vi_write(v,dst,(uint16_t)(value-imm)); break;
        case 0x0a: vi_write(v,dst,(uint16_t)(value&imm)); break;
        case 0x0b: vi_write(v,dst,(uint16_t)(value|imm)); break;
      }
      return true;
    }
    case 0x20: case 0x21: case 0x24: case 0x25: case 0x28: case 0x29: case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
      bool cond=false; const unsigned rs=(x>>11)&15u, rt=(x>>16)&15u;
      switch(op7) {
        case 0x20: cond=true; break; /* B */
        case 0x21: cond=true; vi_write(v,15,(uint16_t)(pc+16u)); break; /* BAL link */
        case 0x24: *target=vi_read(v,rs); *taken=true; return true; /* JR */
        case 0x25: cond=true; vi_write(v,15,(uint16_t)(pc+16u)); *target=vi_read(v,rs); *taken=true; return true; /* JALR */
        case 0x28: cond=vi_read(v,rs)==vi_read(v,rt); break;
        case 0x29: cond=vi_read(v,rs)!=vi_read(v,rt); break;
        case 0x2c: cond=(int16_t)vi_read(v,rs)<0; break;
        case 0x2d: cond=(int16_t)vi_read(v,rs)>0; break;
        case 0x2e: cond=(int16_t)vi_read(v,rs)<=0; break;
        case 0x2f: cond=(int16_t)vi_read(v,rs)>=0; break;
        default: break;
      }
      if (cond) { *target=(uint32_t)((int64_t)pc+8+(int64_t)sx11(x)*8); *taken=true; }
      return true;
    }
    default: return false;
  }
}

/* -------------------------------------------------------------------------
 * VU0 cycle scheduler.
 *
 * Architectural state is updated only when a scheduled write reaches its
 * visibility cycle.  FMAC-derived VF/flag writes use the four-cycle
 * interpreter-visible latency; integer VI writes use the one-cycle bypass.
 * The six stage tags are M/T/X/Y/Z/S bookkeeping for the in-flight FMAC
 * stream.  Z->S retirement is represented at the documented +4 boundary.
 * ------------------------------------------------------------------------- */
static void pipeline_enqueue(VU0State *v, uint8_t kind, uint8_t reg,
                             uint8_t lane, uint32_t value, uint64_t ready) {
  VU0PipelineWrite *w;
  if (v->pipeline_write_count >= VU0_PIPE_MAX_WRITES) return;
  for (uint32_t i = 0; i < v->pipeline_write_count; ++i) {
    const VU0PipelineWrite *pending = &v->pipeline_writes[i];
    if (pending->kind == kind && pending->reg == reg && pending->lane == lane &&
        pending->ready_cycle > v->cycles) {
      ++v->pipeline_waw_ordered; /* FIFO retirement preserves last-writer order. */
      break;
    }
  }
  w = &v->pipeline_writes[v->pipeline_write_count++];
  w->kind = kind; w->reg = reg; w->lane = lane; w->reserved = 0;
  w->value = value; w->ready_cycle = ready;
}

static void pipeline_retire(VU0State *v) {
  uint32_t i = 0;
  while (i < v->pipeline_write_count) {
    VU0PipelineWrite *w = &v->pipeline_writes[i];
    if (w->ready_cycle <= v->cycles) {
      switch (w->kind) {
        case VU0_PIPE_VF:
          if (w->reg != 0u && w->reg < 32u && w->lane < 4u)
            v->vf[w->reg].lane[w->lane] = w->value;
          break;
        case VU0_PIPE_VI:
          if (w->reg != 0u && w->reg < 16u) v->vi[w->reg] = (uint16_t)w->value;
          break;
        case VU0_PIPE_MAC_STATUS: {
          const uint32_t mac = w->value & 0xffffu;
          uint32_t flags = 0;
          if (mac & 0x000fu) flags |= 0x1u;
          if (mac & 0x00f0u) flags |= 0x2u;
          if (mac & 0x0f00u) flags |= 0x4u;
          if (mac & 0xf000u) flags |= 0x8u;
          v->mac_flags = mac;
          v->status_flags = (v->status_flags & 0x0c30u) | flags |
                            ((v->status_flags & 0x000fu) << 6);
          break;
        }
        case VU0_PIPE_STATUS:
          v->status_flags = w->value & 0x0fffu;
          break;
        case VU0_PIPE_CLIP:
          v->clip_flags = w->value & 0x00ffffffu;
          break;
        default: break;
      }
      memmove(w, w + 1, (size_t)(v->pipeline_write_count - i - 1u) * sizeof(*w));
      --v->pipeline_write_count;
    } else {
      ++i;
    }
  }
  if (v->q_pending && v->q_ready_cycle <= v->cycles) {
    v->q_bits = v->q_pending_bits;
    v->status_flags = (v->status_flags & ~0x30u) | (v->q_pending_status & 0x30u);
    v->q_pending = false;
  }
}

static void pipeline_clock_fmac(VU0State *v) {
  /* Stage S is a writeback boundary; the architectural queue owns the data. */
  v->fmac_stage_tokens[5] = v->fmac_stage_tokens[4];
  v->fmac_stage_tokens[4] = v->fmac_stage_tokens[3];
  v->fmac_stage_tokens[3] = v->fmac_stage_tokens[2];
  v->fmac_stage_tokens[2] = v->fmac_stage_tokens[1];
  v->fmac_stage_tokens[1] = v->fmac_stage_tokens[0];
  v->fmac_stage_tokens[0] = 0;
  /* S is sampled on the same +4 boundary used by the hardware interpreter. */
  if (v->fmac_stage_tokens[5] != 0u) v->fmac_stage_tokens[5] = 0;
}

static void pipeline_advance_to(VU0State *v, uint64_t target) {
  while (v->cycles < target) {
    ++v->cycles;
    pipeline_clock_fmac(v);
    pipeline_retire(v);
  }
  pipeline_retire(v);
}

static uint32_t pipeline_mac_result(uint32_t mac, unsigned lane, uint32_t bits) {
  const unsigned shift = 3u - lane;
  const uint32_t sign = bits & 0x80000000u;
  const unsigned exponent = (bits >> 23) & 0xffu;
  const uint32_t sbit = 0x10u << shift;
  const uint32_t zbit = 0x01u << shift;
  const uint32_t ubit = 0x100u << shift;
  const uint32_t obit = 0x1000u << shift;
  mac = sign ? (mac | sbit) : (mac & ~sbit);
  if ((bits & 0x7fffffffu) == 0u) {
    mac = (mac & ~(ubit | obit)) | zbit;
  } else if (exponent == 0u) {
    mac = (mac & ~obit) | ubit | zbit;
  } else if (exponent == 0xffu) {
    mac = (mac & ~(zbit | ubit)) | obit;
  } else {
    mac &= ~(zbit | ubit | obit);
  }
  return mac;
}

static uint32_t pipeline_condition_fmac_result(uint32_t bits) {
  const uint32_t sign = bits & 0x80000000u;
  const unsigned exponent = (bits >> 23) & 0xffu;
  if (exponent == 0u) return sign; /* VU flushes denormals to signed zero. */
  if (exponent == 0xffu) return sign | 0x7f7fffffu;
  return bits;
}

static bool pipeline_upper_has_mac_flags(uint32_t x) {
  if ((x & 0x3cu) == 0x3cu) return false; /* conversions, ABS, ACC/CLIP forms */
  const unsigned op = x & 0x3fu;
  return op == 0x28u || op == 0x2au || op == 0x2cu || op == 0x29u ||
         op == 0x2du || op == 0x2eu || (op >= 0x08u && op <= 0x0fu);
}

static uint8_t pipeline_decode_lane_mask(unsigned mask) {
  uint8_t lanes = 0;
  for (unsigned lane = 0; lane < 4; ++lane)
    if ((mask & (8u >> lane)) != 0u) lanes |= (uint8_t)(1u << lane);
  return lanes;
}

static void pipeline_upper_reads(uint32_t x, uint8_t reads[32]) {
  unsigned mask, fs, ft, op, lane;
  bool broadcast;
  if (x == 0u || (x & 0x80000000u) != 0u) return;
  mask = (x >> 21) & 15u;
  fs = (x >> 11) & 31u;
  ft = (x >> 16) & 31u;
  if ((x & 0x7ffu) == 0x1fdu && (x & 0x06000000u) == 0u) {
    reads[ft] |= pipeline_decode_lane_mask(mask); /* ABS reads Ft, writes Fs. */
    return;
  }
  if ((x & 0x3cu) == 0x3cu) {
    const unsigned sp = (x & 3u) | ((x >> 4) & 0x7cu);
    if (sp >= 0x10u && sp <= 0x17u) reads[fs] |= pipeline_decode_lane_mask(mask); /* ITOF/FTOI */
    else if (sp == 0x1fu) { reads[fs] |= 0x07u; reads[ft] |= 0x08u; } /* CLIP */
    else if (sp == 0x1cu || sp == 0x20u || sp == 0x21u || sp == 0x22u ||
             sp == 0x23u || sp == 0x25u || sp == 0x26u || sp == 0x27u) {
      reads[fs] |= pipeline_decode_lane_mask(mask);
    } else {
      const unsigned bc = sp & 3u;
      reads[fs] |= pipeline_decode_lane_mask(mask);
      if (sp <= 0x0fu) reads[ft] |= (uint8_t)(1u << bc);
      else reads[ft] |= (uint8_t)mask;
    }
    return;
  }
  op = x & 0x3fu;
  broadcast = op >= 0x08u && op <= 0x17u;
  lane = op & 3u;
  reads[fs] |= pipeline_decode_lane_mask(mask);
  reads[ft] |= (uint8_t)(broadcast ? (1u << lane) : pipeline_decode_lane_mask(mask));
}

static void pipeline_lower_reads(uint32_t x, uint8_t reads[32]) {
  const unsigned op7 = (x >> 25) & 0x7fu;
  if ((x & 0x80000000u) != 0u) {
    const unsigned sp = (x & 3u) | ((x >> 4) & 0x7cu);
    if (op7 == 0x40u && ((x >> 5) & 31u) == 0x0fu && (x & 31u) == 0x1fu) {
      reads[(x >> 15) & 31u] |= pipeline_decode_lane_mask((x >> 21) & 15u); /* ISWR */
    } else if (sp == 0x31u || sp == 0x30u) {
      reads[(x >> 11) & 31u] |= 0x0fu; /* MR32/MOVE */
    } else if (sp == 0x3cu) {
      reads[(x >> 11) & 31u] |= (uint8_t)(1u << ((x >> 21) & 3u)); /* MTIR */
    } else if (sp == 0x35u || sp == 0x37u) {
      reads[(x >> 16) & 15u] |= 0x0fu; /* SQI/SQD */
    } else if (sp == 0x38u || sp == 0x39u || sp == 0x3au) {
      if (sp == 0x39u) reads[(x >> 16) & 31u] |= (uint8_t)(1u << ((x >> 23) & 3u));
      else {
        reads[(x >> 16) & 31u] |= (uint8_t)(1u << ((x >> 23) & 3u));
        reads[(x >> 11) & 31u] |= (uint8_t)(1u << ((x >> 21) & 3u));
      }
    } else if (sp == 0x3du) {
      /* MFIR reads VI and writes VF, so no VF source. */
    } else if (op7 == 0x40u && ((x >> 5) & 31u) == 0x0fu && (x & 31u) == 0x1eu) {
      /* ILWR writes VF. */
    }
  } else if (op7 == 0x01u) {
    reads[(x >> 16) & 31u] |= 0x0fu; /* SQ */
  } else if (op7 == 0x05u) {
    reads[(x >> 16) & 31u] |= pipeline_decode_lane_mask((x >> 21) & 15u); /* ISW */
  }
}

static bool pipeline_is_waitq(uint32_t x) {
  if ((x & 0x80000000u) == 0u) return false;
  return (((x & 3u) | ((x >> 4) & 0x7cu)) == 0x3bu);
}
static bool pipeline_is_q_producer(uint32_t x) {
  unsigned sp;
  if ((x & 0x80000000u) == 0u) return false;
  sp = (x & 3u) | ((x >> 4) & 0x7cu);
  return sp == 0x38u || sp == 0x39u || sp == 0x3au;
}

static uint64_t pipeline_raw_conflict(const VU0State *v, const uint8_t reads[32]) {
  uint64_t due = UINT64_MAX;
  for (uint32_t i = 0; i < v->pipeline_write_count; ++i) {
    const VU0PipelineWrite *w = &v->pipeline_writes[i];
    if (w->kind == VU0_PIPE_VF && w->reg < 32u && w->lane < 4u &&
        (reads[w->reg] & (uint8_t)(1u << w->lane)) != 0u && w->ready_cycle < due)
      due = w->ready_cycle;
  }
  return due;
}

static bool pipeline_prepare_pair(VU0State *v, uint32_t lower, uint32_t upper) {
  uint8_t reads[32] = {0};
  uint64_t conflict;
  pipeline_upper_reads(upper, reads);
  pipeline_lower_reads(lower, reads);
  for (;;) {
    pipeline_retire(v);
    conflict = pipeline_raw_conflict(v, reads);
    if (conflict == UINT64_MAX) break;
    if (conflict <= v->cycles) break;
    ++v->pipeline_raw_stalls;
    pipeline_advance_to(v, conflict);
  }
  if ((pipeline_is_waitq(lower) || pipeline_is_q_producer(lower)) && v->q_pending &&
      v->q_ready_cycle > v->cycles)
    pipeline_advance_to(v, v->q_ready_cycle);
  return v->pipeline_write_count < VU0_PIPE_MAX_WRITES - 8u;
}

static bool pipeline_issue_pair(VU0State *v, uint32_t lower, uint32_t upper,
                                uint32_t pc, uint32_t *target, bool *taken) {
  VU0State shadow = *v;
  uint32_t old_vi[16], old_status, old_clip;
  VU0Vec4Bits old_vf[32];
  uint64_t issue_cycle = v->cycles;
  bool fmac = upper != 0u && (upper & 0x80000000u) == 0u;
  bool q_producer = pipeline_is_q_producer(lower);
  memcpy(old_vi, v->vi, sizeof(old_vi));
  memcpy(old_vf, v->vf, sizeof(old_vf));
  old_status = v->status_flags;
  old_clip = v->clip_flags;

  if ((upper & 0x80000000u) == 0u) {
    if (!upper_exec(&shadow, upper) || !lower_exec(&shadow, lower, pc, target, taken))
      return false;
  }

  /* Unscheduled side effects are committed now: local memories, ACC and
     integer/vector calculation temporaries. Architectural VF/VI/flag/Q state
     is captured below and enters its dedicated queue. */
  memcpy(v->data_mem, shadow.data_mem, sizeof(v->data_mem));
  v->acc = shadow.acc;
  for (unsigned reg = 1; reg < 32; ++reg) {
    for (unsigned lane = 0; lane < 4; ++lane) {
      uint32_t result = shadow.vf[reg].lane[lane];
      if (result != old_vf[reg].lane[lane]) {
        if (pipeline_upper_has_mac_flags(upper) && reg == ((upper >> 6) & 31u))
          result = pipeline_condition_fmac_result(result);
        pipeline_enqueue(v, VU0_PIPE_VF, (uint8_t)reg, (uint8_t)lane,
                         result, issue_cycle + 4u);
      }
    }
  }
  for (unsigned reg = 1; reg < 16; ++reg) {
    if (shadow.vi[reg] != old_vi[reg])
      pipeline_enqueue(v, VU0_PIPE_VI, (uint8_t)reg, 0,
                       shadow.vi[reg], issue_cycle + 1u);
  }

  /* FCSET/FSSET are direct control-register writes. CLIPw and arithmetic
     flag snapshots use the delayed FMAC writeback path. */
  if (shadow.clip_flags != old_clip) {
    if (((lower >> 25) & 0x7fu) == 0x11u) v->clip_flags = shadow.clip_flags;
    else pipeline_enqueue(v, VU0_PIPE_CLIP, 0, 0, shadow.clip_flags, issue_cycle + 4u);
  }
  if (shadow.status_flags != old_status && !q_producer) {
    if (((lower >> 25) & 0x7fu) == 0x15u) v->status_flags = shadow.status_flags;
    else pipeline_enqueue(v, VU0_PIPE_STATUS, 0, 0, shadow.status_flags, issue_cycle + 4u);
  }
  if (q_producer) {
    v->q_pending = true;
    v->q_pending_bits = shadow.q_bits;
    v->q_pending_status = shadow.status_flags;
    v->q_ready_cycle = shadow.q_ready_cycle;
  }

  /* MAC/STATUS are generated for arithmetic Upper FMAC instructions only.
     Non-arithmetic operations (ABS, MAX/MINI, conversions, MOVE, loads) do
     not perturb these flags. */
  if (pipeline_upper_has_mac_flags(upper)) {
    const unsigned op = upper & 0x3fu;
    const unsigned fd = (upper >> 6) & 31u;
    const unsigned mask = (upper >> 21) & 15u;
    uint32_t mac = 0;
    if (op == 0x28u || op == 0x2au || op == 0x2cu || op == 0x29u ||
        op == 0x2du || op == 0x2eu || (op >= 0x08u && op <= 0x0fu)) {
      if (fd < 32u) {
        for (unsigned lane = 0; lane < 4; ++lane) if (mask & (8u >> lane))
          mac = pipeline_mac_result(mac, lane, shadow.vf[fd].lane[lane]);
        pipeline_enqueue(v, VU0_PIPE_MAC_STATUS, 0, 0, mac, issue_cycle + 4u);
      }
    }
  }

  if (fmac) {
    v->fmac_stage_tokens[0] = ++v->fmac_next_token;
    ++v->pipeline_fmac_issues;
  }
  return true;
}

static void pipeline_flush_all(VU0State *v) {
  while (v->pipeline_write_count != 0u || v->q_pending) {
    uint64_t due = UINT64_MAX;
    for (uint32_t i = 0; i < v->pipeline_write_count; ++i)
      if (v->pipeline_writes[i].ready_cycle < due) due = v->pipeline_writes[i].ready_cycle;
    if (v->q_pending && v->q_ready_cycle < due) due = v->q_ready_cycle;
    if (due == UINT64_MAX) break;
    if (due <= v->cycles) pipeline_retire(v);
    else pipeline_advance_to(v, due);
  }
}

VU0Result vu0_exec_program(VU0State *vu, uint32_t start, uint64_t budget) {
  if (!vu) return VU0_ERR_ARGUMENT;
  if ((start&7u)||start>=VU0_MICRO_MEM_BYTES||budget==0) return VU0_ERR_RANGE;
  if (!vu->micro_valid[start/8u]) { vu->last_error=VU0_ERR_EMPTY_CALL; return VU0_ERR_EMPTY_CALL; }
  vu->pc=start; vu->steps=0; vu->cycles=0; vu->q_ready_cycle=0;
  vu->q_pending=false; vu->pipeline_write_count=0;
  memset(vu->fmac_stage_tokens, 0, sizeof(vu->fmac_stage_tokens));
  vu->fmac_next_token=0; vu->pipeline_raw_stalls=0; vu->pipeline_waw_ordered=0;
  vu->pipeline_fmac_issues=0;
  vu->running=true; vu->ended=false; vu->branch_pending=false; vu->last_error=VU0_OK;
  bool end_pending=false;
  while(vu->running) {
    if(vu->pc>=VU0_MICRO_MEM_BYTES||(vu->pc&7u)) { vu->last_error=VU0_ERR_RANGE; break; }
    const size_t idx=vu->pc/8u;
    if(!vu->micro_valid[idx]) { vu->last_error=VU0_ERR_EMPTY_CALL; break; }
    if(vu->steps>=budget) { vu->last_error=VU0_ERR_STEP_LIMIT; break; }
    const uint32_t pc=vu->pc, lower=rd32le(vu->micro_mem+pc), upper=rd32le(vu->micro_mem+pc+4u);
    const bool delay=vu->branch_pending;
    uint32_t branch_target=pc+8u; bool branch_taken=false;
    if ((upper & 0x80000000u)==0u) {
      if (!pipeline_prepare_pair(vu, lower, upper) ||
          !pipeline_issue_pair(vu, lower, upper, pc, &branch_target, &branch_taken)) {
        vu->last_error=VU0_ERR_UNSUPPORTED; break;
      }
    }
    ++vu->steps;
    ++vu->cycles;
    pipeline_clock_fmac(vu);
    pipeline_retire(vu);
    vu->pc=pc+8u;
    if(delay) { vu->pc=vu->branch_target; vu->branch_pending=false; }
    else if(branch_taken) { vu->branch_pending=true; vu->branch_target=branch_target; }
    if(end_pending) { vu->running=false; vu->ended=true; break; }
    if((upper&0x40000000u)!=0u) end_pending=true;
  }
  if(vu->last_error!=VU0_OK) { vu->running=false; return vu->last_error; }
  if (vu->ended) pipeline_flush_all(vu);
  return vu->ended?VU0_OK:VU0_ERR_STEP_LIMIT;
}

VU0Result vu0_call_micro(VU0State *vu, uint16_t address_units, uint64_t max_steps) {
  const uint32_t byte_address = (uint32_t)address_units * 8u;
  return vu0_exec_program(vu, byte_address, max_steps);
}
VU0Result vu0_call_micro_reg(VU0State *vu, uint64_t max_steps) {
  if (!vu) return VU0_ERR_ARGUMENT;
  /* VU0 VI15 is CMSAR0, the microprogram start address register. */
  return vu0_call_micro(vu, vu->vi[15], max_steps);
}
