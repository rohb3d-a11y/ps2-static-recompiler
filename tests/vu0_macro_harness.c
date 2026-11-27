#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "ps2_runtime.h"

extern void ps2_call(Ctx* c, u32 addr);
extern const unsigned ps2_entry_point;

static void setf(R128* v, unsigned lane, float value) {
    u32 raw[4];
    memcpy(raw, v, sizeof(raw));
    memcpy(&raw[lane], &value, sizeof(value));
    memcpy(v, raw, sizeof(raw));
}
static float getf(const R128* v, unsigned lane) {
    u32 raw[4];
    float value;
    memcpy(raw, v, sizeof(raw));
    memcpy(&value, &raw[lane], sizeof(value));
    return value;
}
static void seti(R128* v, unsigned lane, int32_t value) {
    u32 raw[4];
    memcpy(raw, v, sizeof(raw));
    memcpy(&raw[lane], &value, sizeof(value));
    memcpy(v, raw, sizeof(raw));
}
static int32_t geti(const R128* v, unsigned lane) {
    u32 raw[4];
    int32_t value;
    memcpy(raw, v, sizeof(raw));
    memcpy(&value, &raw[lane], sizeof(value));
    return value;
}

int main(void) {
    Ctx c;
    memset(&c, 0, sizeof(c));
    c.vu_q = 1.0f;
    c.vu_i = 1.0f;
    setf(&c.vf[1], 0, 1.0f); setf(&c.vf[1], 1, 2.0f);
    setf(&c.vf[1], 2, 3.0f); setf(&c.vf[1], 3, 4.0f);
    setf(&c.vf[2], 0, 10.0f); setf(&c.vf[2], 1, 20.0f);
    setf(&c.vf[2], 2, 30.0f); setf(&c.vf[2], 3, 40.0f);
    setf(&c.vu_acc, 0, 100.0f); setf(&c.vu_acc, 1, 100.0f);
    setf(&c.vu_acc, 2, 100.0f); setf(&c.vu_acc, 3, 100.0f);
    seti(&c.vf[9], 0, 1); seti(&c.vf[9], 1, -2);
    seti(&c.vf[9], 2, 3); seti(&c.vf[9], 3, -4);
    setf(&c.vf[10], 0, 1.5f); setf(&c.vf[10], 1, -2.75f);
    setf(&c.vf[10], 2, 3.0e10f); setf(&c.vf[10], 3, -3.0e10f);

    ps2_call(&c, ps2_entry_point);

    assert(fabsf(getf(&c.vf[4], 0) - 11.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[4], 1) - 22.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[4], 2) - 33.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[4], 3) - 44.0f) < 0.0001f);

    assert(fabsf(getf(&c.vf[5], 0) + 9.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[5], 3) + 36.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[6], 0) - 10.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[6], 3) - 40.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[7], 0) - 140.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[7], 3) - 260.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[8], 0) - 110.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[8], 3) - 260.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[13], 0) - 1.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[13], 3) - 4.0f) < 0.0001f);

    assert(fabsf(getf(&c.vf[11], 0) - 1.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[11], 1) + 2.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[11], 2) - 3.0f) < 0.0001f);
    assert(fabsf(getf(&c.vf[11], 3) + 4.0f) < 0.0001f);
    assert(geti(&c.vf[12], 0) == 1);
    assert(geti(&c.vf[12], 1) == -2);
    assert(geti(&c.vf[12], 2) == INT32_MAX);
    assert(geti(&c.vf[12], 3) == INT32_MIN);

    /* ACC-only VU macro forms. */
    assert(fabsf(getf(&c.vu_acc, 0) - 10.0f) < 0.0001f);
    assert(fabsf(getf(&c.vu_acc, 1) - 40.0f) < 0.0001f);
    assert(fabsf(getf(&c.vu_acc, 2) - 90.0f) < 0.0001f);
    assert(fabsf(getf(&c.vu_acc, 3) - 160.0f) < 0.0001f);
    puts("VU0 macro arithmetic passed");
    return 0;
}
