#include "ps2_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
extern void func_00100000(Ctx* c);
static void check_lanes(const char* name, const R128* v, const uint32_t e[4]) {
    uint32_t got[4]; memcpy(got, v, 16);
    for (int i=0;i<4;i++) if (got[i] != e[i]) {
        fprintf(stderr, "%s lane %d: got %08x expected %08x\\n", name, i, got[i], e[i]); exit(1);
    }
}
int main(void) {
    Ctx c; memset(&c,0,sizeof(c));
    const uint32_t a[4]={1u,0xFFFFFFFBu,12u,5u};
    const uint32_t b[4]={1u,0xFFFFFFFDu,10u,5u};
    memcpy(&c.r[1],a,16); memcpy(&c.r[2],b,16);
    float f1=-2.5f, f3=2.5f;
    memcpy(&c.f[1],&f1,4); memcpy(&c.f[3],&f3,4);
    func_00100000(&c);
    const uint32_t padd[4]={2u,0xFFFFFFF8u,22u,10u};
    const uint32_t psub[4]={0u,0xFFFFFFFEu,2u,0u};
    const uint32_t pcgt[4]={0u,0u,0xFFFFFFFFu,0u};
    const uint32_t pmax[4]={1u,0xFFFFFFFDu,12u,5u};
    const uint32_t pceq[4]={0xFFFFFFFFu,0u,0u,0xFFFFFFFFu};
    const uint32_t pmin[4]={1u,0xFFFFFFFBu,10u,5u};
    check_lanes("PADDW",&c.r[3],padd); check_lanes("PSUBW",&c.r[4],psub);
    check_lanes("PCGTW",&c.r[5],pcgt); check_lanes("PMAXW",&c.r[6],pmax);
    check_lanes("PCEQW",&c.r[7],pceq); check_lanes("PMINW",&c.r[8],pmin);
    if(c.r[9].lo!=(c.r[1].lo&c.r[2].lo)||c.r[9].hi!=(c.r[1].hi&c.r[2].hi)) return 2;
    if(c.r[10].lo!=(c.r[1].lo^c.r[2].lo)||c.r[10].hi!=(c.r[1].hi^c.r[2].hi)) return 3;
    if(c.r[11].lo!=(c.r[1].lo|c.r[2].lo)||c.r[11].hi!=(c.r[1].hi|c.r[2].hi)) return 4;
    if(c.r[12].lo!=~(c.r[1].lo|c.r[2].lo)||c.r[12].hi!=~(c.r[1].hi|c.r[2].hi)) return 5;

    /* MMI1: exercise saturation, extraction and byte/halfword operations. */
    const uint32_t a1[4]={0x0001FFFFu,0x80007FFFu,0x0002FFFFu,0x7FFF8000u};
    const uint32_t b1[4]={0x00020001u,0x80010002u,0x0001FFFFu,0x00028000u};
    memcpy(&c.r[1],a1,16); memcpy(&c.r[2],b1,16);
    func_00100000(&c);
    const uint32_t padduw[4]={0x00040000u,0xFFFFFFFFu,0x0004FFFEu,0x80020000u};
    const uint32_t psubuw[4]={0u,0u,0x00010000u,0x7FFD0000u};
    const uint32_t pextuw[4]={0x0001FFFFu,0x0002FFFFu,0x00028000u,0x7FFF8000u};
    check_lanes("PADDUW",&c.r[14],padduw);
    check_lanes("PSUBUW",&c.r[15],psubuw);
    check_lanes("PEXTUW",&c.r[16],pextuw);
    const uint16_t padduh[8]={0xFFFFu,3u,0x8001u,0xFFFFu,0xFFFFu,3u,0xFFFFu,0x8001u};
    const uint16_t psubuh[8]={0xFFFEu,0u,0x7FFDu,0u,0u,1u,0u,0x7FFDu};
    const uint16_t pceqh[8]={0u,0u,0u,0u,0xFFFFu,0u,0xFFFFu,0u};
    const uint16_t padsbh[8]={0xFFFEu,0xFFFFu,0x7FFDu,0xFFFFu,0xFFFEu,3u,0u,0x8001u};
    const uint16_t pminh[8]={0xFFFFu,1u,2u,0x8000u,0xFFFFu,1u,0x8000u,2u};
    uint16_t got16[8];
    memcpy(got16,&c.r[17],16); if(memcmp(got16,padduh,16)!=0) return 7;
    memcpy(got16,&c.r[18],16); if(memcmp(got16,psubuh,16)!=0) return 8;
    memcpy(got16,&c.r[21],16); if(memcmp(got16,pceqh,16)!=0) return 9;
    memcpy(got16,&c.r[25],16); if(memcmp(got16,padsbh,16)!=0) return 10;
    memcpy(got16,&c.r[26],16); if(memcmp(got16,pminh,16)!=0) return 11;
    const uint8_t paddub[16]={255,255,3,0,255,127,1,255,255,255,3,0,0,255,255,127};
    const uint8_t psubub[16]={254,255,0,0,253,127,0,0,0,0,1,0,0,0,253,127};
    uint8_t got8[16];
    memcpy(got8,&c.r[19],16); if(memcmp(got8,paddub,16)!=0) return 12;
    memcpy(got8,&c.r[20],16); if(memcmp(got8,psubub,16)!=0) return 13;
    const uint32_t pabsw[4]={0x0001FFFFu,0x7FFF8001u,0x0002FFFFu,0x7FFF8000u};
    check_lanes("PABSW",&c.r[23],pabsw);
    const uint16_t pabsh[8]={1u,1u,0x7FFFu,0x8000u,1u,2u,0x8000u,0x7FFFu};
    memcpy(got16,&c.r[24],16); if(memcmp(got16,pabsh,16)!=0) return 14;
    const uint32_t expected_neg[4]={0xFFFFFFFEu,0xFFFFFFFEu,0xFFFFFFFEu,0xFFFFFFFDu};
    const uint32_t expected_pos[4]={2u,2u,3u,2u};
    for (u32 mode=0; mode<4; ++mode) {
        c.fcr31=mode; func_00100000(&c);
        uint32_t neg=0,pos=0; memcpy(&neg,&c.f[2],4); memcpy(&pos,&c.f[4],4);
        if (neg!=expected_neg[mode] || pos!=expected_pos[mode]) {
            fprintf(stderr,"CVT.W.S rounding mode %u failed: neg=%08x pos=%08x\n",mode,neg,pos); return 6;
        }
    }
    /* COP1 accumulator operations and correctly encoded compare functions. */
    c.facc = 0.0f;
    c.r[30].lo = 0x2000u;
    c.r[10].lo = 0xA5A55A5Au;
    c.r[12].lo = 0x12345678u;
    const R128 memq = {0x1122334455667788ull, 0x99AABBCCDDEEFF00ull};
    const R128 qmtc = {0x12345678ABCDEF01ull, 0xFEDCBA9876543210ull};
    wr128(0x2000u, memq);
    memcpy(&c.r[29], &qmtc, 16);
    func_00100000(&c);
    if (fabsf(c.f[8] - 0.0f) > 0.0001f) return 60;          /* MADD.S */
    if (fabsf(c.f[9] - (-12.5f)) > 0.0001f) return 61;     /* MSUB.S */
    if (fabsf(c.f[10] - sqrtf(2.5f)) > 0.0001f) return 62; /* RSQRT.S */
    if (fabsf(c.f[11] - 2.5f) > 0.0001f || fabsf(c.f[12] - (-2.5f)) > 0.0001f) return 63;
    if (c.fcr31 & (1u << 23)) return 64; /* trailing C.F clears condition */
    if (fabsf(c.facc - (-6.25f)) > 0.0001f) return 65; /* MADDA/MSUBA accumulator */
    if (memcmp(&c.r[28], &memq, 16) != 0) return 66; /* LQC2 + QMFC2 */
    if (memcmp(ps2_ram + 0x2010, &memq, 16) != 0) return 67; /* SQC2 */
    if (memcmp(&c.vf[8], &qmtc, 16) != 0) return 68; /* QMTC2 */
    if ((u32)c.vu_ctrl[3] != 0xABCDEF01u || (u32)c.r[27].lo != 0xABCDEF01u) return 69;
    if ((u32)c.cop0[12] != 0xABCDEF01u || (u32)c.r[13].lo != 0xABCDEF01u) return 70;

    /* 64-bit partial loads/stores for each byte offset, checked byte-for-byte. */
    for (u32 off = 0; off < 8; ++off) {
        u8 src[8], initial[8], expected[8], got[8];
        for (u32 i = 0; i < 8; ++i) { src[i] = (u8)(0x10u + i); initial[i] = (u8)(0xA0u + i); }
        memcpy(ps2_ram + 0x2100, src, 8);
        memcpy(&c.r[14].lo, initial, 8);
        memcpy(expected, initial, 8);
        for (u32 i = 0; i <= off; ++i) expected[7u - off + i] = src[i];
        u64 ldl = ps2_ldl(0x2100u + off, c.r[14].lo);
        memcpy(got, &ldl, 8); if (memcmp(got, expected, 8) != 0) return 71;
        memcpy(expected, initial, 8);
        for (u32 i = off; i < 8; ++i) expected[i - off] = src[i];
        u64 ldr = ps2_ldr(0x2100u + off, c.r[14].lo);
        memcpy(got, &ldr, 8); if (memcmp(got, expected, 8) != 0) return 72;

        u8 store[8]; for (u32 i = 0; i < 8; ++i) store[i] = (u8)(0xD0u + i);
        u64 sv = 0; memcpy(&sv, store, 8); memset(ps2_ram + 0x2110, 0x55, 8);
        ps2_sdl(0x2110u + off, sv); memcpy(got, ps2_ram + 0x2110, 8);
        memset(expected, 0x55, 8);
        for (u32 i = 0; i <= off; ++i) expected[i] = store[7u - off + i];
        if (memcmp(got, expected, 8) != 0) return 73;
        memset(ps2_ram + 0x2120, 0x55, 8); ps2_sdr(0x2120u + off, sv);
        memcpy(got, ps2_ram + 0x2120, 8); memset(expected, 0x55, 8);
        for (u32 i = 0; i < 8u - off; ++i) expected[i + off] = store[i];
        if (memcmp(got, expected, 8) != 0) return 74;
    }
    puts("MMI/FPU/COP0/COP2/LDL-LDR-SDL-SDR regression: PASS");
    return 0;
}
