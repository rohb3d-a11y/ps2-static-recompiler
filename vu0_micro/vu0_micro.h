#ifndef PS2_VU0_MICRO_H
#define PS2_VU0_MICRO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define VU0_MICRO_MEM_BYTES 4096u
#define VU0_DATA_MEM_BYTES 4096u
#define VU0_MICRO_INSN_COUNT (VU0_MICRO_MEM_BYTES / 8u)
#define VU0_PIPE_MAX_WRITES 128u
#define VU0_FMAC_STAGES 6u

typedef enum {
  VU0_PIPE_VF = 1,
  VU0_PIPE_VI,
  VU0_PIPE_MAC_STATUS,
  VU0_PIPE_STATUS,
  VU0_PIPE_CLIP
} VU0PipelineWriteKind;
typedef struct {
  uint64_t ready_cycle;
  uint32_t value;
  uint8_t kind, reg, lane, reserved;
} VU0PipelineWrite;
typedef struct { uint32_t lane[4]; } VU0Vec4Bits;
typedef enum {
  VU0_OK=0, VU0_ERR_ARGUMENT, VU0_ERR_RANGE, VU0_ERR_EMPTY_CALL,
  VU0_ERR_STEP_LIMIT, VU0_ERR_UNSUPPORTED, VU0_ERR_VIF_TRUNCATED,
  VU0_ERR_VIF_COMMAND
} VU0Result;
typedef struct {
  uint8_t micro_mem[VU0_MICRO_MEM_BYTES];
  uint8_t data_mem[VU0_DATA_MEM_BYTES];
  uint8_t micro_valid[VU0_MICRO_INSN_COUNT];
  VU0Vec4Bits vf[32];
  VU0Vec4Bits acc;
  uint16_t vi[16];
  uint32_t q_bits, i_bits;
  uint32_t mac_flags, status_flags, clip_flags;
  uint32_t pc; /* byte address, always 8-byte aligned */
  uint32_t branch_target;
  bool branch_pending;
  uint64_t steps;
  uint64_t cycles; /* interpreted VU microcycles; one issue pair per step */
  uint64_t q_ready_cycle;
  uint32_t q_pending_bits, q_pending_status;
  bool q_pending;
  VU0PipelineWrite pipeline_writes[VU0_PIPE_MAX_WRITES];
  uint32_t pipeline_write_count;
  uint64_t fmac_stage_tokens[VU0_FMAC_STAGES];
  uint64_t fmac_next_token;
  uint64_t pipeline_raw_stalls, pipeline_waw_ordered, pipeline_fmac_issues;
  bool running, ended, strict;
  VU0Result last_error;
} VU0State;
void vu0_reset(VU0State *vu);
VU0Result vu0_load_micro(VU0State *vu, uint32_t dst_byte_off, const uint8_t *src, uint32_t len);
VU0Result vu0_vif_mpg(VU0State *vu, uint16_t imm, uint8_t num, const uint8_t *payload, size_t payload_bytes, size_t *consumed);
VU0Result vu0_exec_program(VU0State *vu, uint32_t start_pc_bytes, uint64_t max_steps);
/* COP2 VCALLMS/VCALLMSR addresses are expressed in 8-byte micro-instruction units. */
VU0Result vu0_call_micro(VU0State *vu, uint16_t address_units, uint64_t max_steps);
VU0Result vu0_call_micro_reg(VU0State *vu, uint64_t max_steps);
#ifdef __cplusplus
}
#endif
#endif
