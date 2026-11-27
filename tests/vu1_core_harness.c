#include "../vu0_micro/vu1_core.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
int main(void) {
  VU1State v; vu1_reset(&v);
  assert(v.vf[0].lane[3] == 0x3f800000u && v.q_bits == 0x3f800000u);
  uint8_t payload[16]; for (unsigned i=0;i<sizeof(payload);++i) payload[i]=(uint8_t)(i+1u);
  size_t consumed=99;
  assert(vu1_vif_mpg(&v, 2, 2, payload, sizeof(payload), &consumed)==VU1_OK);
  assert(consumed==16 && memcmp(v.micro_mem+16,payload,16)==0);
  assert(v.micro_valid[2] && v.micro_valid[3]);
  assert(vu1_vif_mpg(&v, 0, 2, payload, 8, &consumed)==VU1_ERR_VIF_TRUNCATED && consumed==0);
  assert(vu1_load_micro(&v, 1, payload, 8)==VU1_ERR_RANGE);
  assert(vu1_load_micro(&v, VU1_MICRO_MEM_BYTES-8u, payload, 16)==VU1_ERR_RANGE);
  assert(vu1_load_micro(&v, VU1_MICRO_MEM_BYTES-8u, payload, 8)==VU1_OK);
  assert(v.micro_valid[VU1_MICRO_INSN_COUNT-1u]);
  assert(vu1_vif_mpg(&v, 2047, 2, payload, sizeof(payload), &consumed)==VU1_ERR_RANGE);
  puts("VU1 independent state + 16 KiB micro-memory + MPG bounds harness: PASS");
  return 0;
}
