#include "ps2_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
extern void func_00100000(Ctx* c);

static void eq_words(const char* label, const R128* got, const uint32_t exp[4]) {
    uint32_t g[4]; memcpy(g, got, 16);
    for (int i = 0; i < 4; ++i) if (g[i] != exp[i]) {
        fprintf(stderr, "%s[%d]=%08x expected %08x\n", label, i, g[i], exp[i]); exit(1);
    }
}
static void eq_half(const char* label, const R128* got, const uint16_t exp[8]) {
    uint16_t g[8]; memcpy(g, got, 16);
    for (int i = 0; i < 8; ++i) if (g[i] != exp[i]) {
        fprintf(stderr, "%s[%d]=%04x expected %04x\n", label, i, g[i], exp[i]); exit(1);
    }
}
static void eq_byte(const char* label, const R128* got, const uint8_t exp[16]) {
    uint8_t g[16]; memcpy(g, got, 16);
    for (int i = 0; i < 16; ++i) if (g[i] != exp[i]) {
        fprintf(stderr, "%s[%d]=%02x expected %02x\n", label, i, g[i], exp[i]); exit(1);
    }
}
int main(void) {
    Ctx c; memset(&c, 0, sizeof(c));
    const uint32_t a[4] = {0x00010002u,0x00030004u,0x00050006u,0x00070008u};
    const uint32_t b[4] = {0x00110012u,0x00130014u,0x00150016u,0x00170018u};
    memcpy(&c.r[1], a, 16); memcpy(&c.r[2], b, 16);
    c.r[5].lo = 4;
    func_00100000(&c);

    const uint16_t paddh[8] = {20,18,24,22,28,26,32,30};
    const uint16_t psubh[8] = {(uint16_t)-16,(uint16_t)-16,(uint16_t)-16,(uint16_t)-16,(uint16_t)-16,(uint16_t)-16,(uint16_t)-16,(uint16_t)-16};
    const uint16_t pcgth[8] = {0,0,0,0,0,0,0,0};
    const uint16_t pmaxh[8] = {18,17,20,19,22,21,24,23};
    eq_half("PADDH", &c.r[16], paddh);
    eq_half("PSUBH", &c.r[17], psubh);
    eq_half("PCGTH", &c.r[18], pcgth);
    eq_half("PMAXH", &c.r[19], pmaxh);

    const uint8_t psubb[16] = {
        (uint8_t)(0x12-0x02),(uint8_t)(0x11-0x01),(uint8_t)(0x14-0x04),(uint8_t)(0x13-0x03),
        (uint8_t)(0x16-0x06),(uint8_t)(0x15-0x05),(uint8_t)(0x18-0x08),(uint8_t)(0x17-0x07),
        (uint8_t)(0x12-0x02),(uint8_t)(0x11-0x01),(uint8_t)(0x14-0x04),(uint8_t)(0x13-0x03),
        (uint8_t)(0x16-0x06),(uint8_t)(0x15-0x05),(uint8_t)(0x18-0x08),(uint8_t)(0x17-0x07)
    };
    /* The byte order in the word lanes is little-endian; expected values are checked below. */
    const uint8_t psubb_expected[16] = {0xF0,0,0xF0,0,0xF0,0,0xF0,0,0xF0,0,0xF0,0,0xF0,0,0xF0,0};
    (void)psubb;
    eq_byte("PSUBB", &c.r[20], psubb_expected);

    const uint32_t pextlw[4] = {b[0],a[0],b[1],a[1]};
    const uint32_t ppacw[4] = {b[0],b[2],a[0],a[2]};
    const uint32_t pcpyld[4] = {b[0],b[1],a[0],a[1]};
    const uint32_t pcpyud[4] = {a[2],a[3],b[2],b[3]};
    eq_words("PEXTWL", &c.r[21], pextlw);
    eq_words("PPACW", &c.r[22], ppacw);
    eq_words("PCPYLD", &c.r[27], pcpyld);
    eq_words("PCPYUD", &c.r[28], pcpyud);

    const uint16_t pextlh[8] = {0x12,0x02,0x11,0x01,0x14,0x04,0x13,0x03};
    const uint16_t ppach[8] = {0x12,0x14,0x16,0x18,0x02,0x04,0x06,0x08};
    eq_half("PEXTLH", &c.r[23], pextlh);
    eq_half("PPACH", &c.r[24], ppach);

    const uint8_t pextlb[16] = {0x12,0x02,0,0,0x11,0x01,0,0,0x14,0x04,0,0,0x13,0x03,0,0};
    const uint8_t ppacb[16] = {0x12,0x11,0x14,0x13,0x16,0x15,0x18,0x17,0x02,0x01,0x04,0x03,0x06,0x05,0x08,0x07};
    eq_byte("PEXTLB", &c.r[25], pextlb);
    eq_byte("PPACB", &c.r[26], ppacb);

    if (c.SA != 4) { fprintf(stderr, "MTSA/SA expected 4, got %llu\n", (unsigned long long)c.SA); return 2; }
    if (c.r[14].lo != 40) { fprintf(stderr, "MFSA got %llu\n", (unsigned long long)c.r[14].lo); return 3; }
    if (c.r[15].lo != 4) { fprintf(stderr, "MTSA/MFSA got %llu\n", (unsigned long long)c.r[15].lo); return 4; }

    /* QFSRV: (RS:RT) >> 24, retaining the low 128-bit result. */
    /* Check explicit halves using the architectural 256-bit concatenation formula. */
    uint64_t qlo = (c.r[2].lo >> 40) | (c.r[2].hi << 24);
    uint64_t qhi = (c.r[2].hi >> 40) | (c.r[1].lo << 24);
    if (c.r[13].lo != qlo || c.r[13].hi != qhi) {
        fprintf(stderr, "QFSRV mismatch got %016llx:%016llx expected %016llx:%016llx\n",
                (unsigned long long)c.r[13].hi, (unsigned long long)c.r[13].lo,
                (unsigned long long)qhi, (unsigned long long)qlo); return 5;
    }

    puts("Extended MMI0/MMI2/MMI3/SA/QFSRV semantic regression: PASS");
    return 0;
}
