#ifndef PS2_VU1_CORE_H
#define PS2_VU1_CORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define VU1_MICRO_MEM_BYTES 16384u
#define VU1_DATA_MEM_BYTES 16384u
#define VU1_MICRO_INSN_COUNT (VU1_MICRO_MEM_BYTES / 8u)
#define VU1_PIPE_MAX_WRITES 128u
#define VU1_FMAC_STAGES 6u
typedef enum { VU1_PIPE_VF=1, VU1_PIPE_VI, VU1_PIPE_MAC_STATUS, VU1_PIPE_STATUS, VU1_PIPE_CLIP } VU1PipelineWriteKind;
typedef struct { uint64_t ready_cycle; uint32_t value; uint8_t kind, reg, lane, reserved; } VU1PipelineWrite;
typedef struct { uint32_t lane[4]; } VU1Vec4Bits;
typedef enum {
  VU1_OK=0, VU1_ERR_ARGUMENT, VU1_ERR_RANGE, VU1_ERR_EMPTY_CALL,
  VU1_ERR_STEP_LIMIT, VU1_ERR_UNSUPPORTED, VU1_ERR_VIF_TRUNCATED,
  VU1_ERR_VIF_COMMAND, VU1_ERR_RESTRICTION, VU1_ERR_XGKICK_SINK
} VU1Result;
typedef VU1Result (*VU1XgkickSink)(void *opaque, const uint8_t *data, size_t available_bytes, uint16_t qword_address);
typedef struct {
  uint8_t micro_mem[VU1_MICRO_MEM_BYTES];
  uint8_t data_mem[VU1_DATA_MEM_BYTES];
  uint8_t micro_valid[VU1_MICRO_INSN_COUNT];
  VU1Vec4Bits vf[32], acc;
  uint16_t vi[16];
  uint32_t q_bits, i_bits, p_bits, r_bits, mac_flags, status_flags, clip_flags;
  uint16_t top, itop;
  uint32_t pc, branch_target;
  bool branch_pending;
  uint64_t steps, cycles, q_ready_cycle;
  uint32_t q_pending_bits, q_pending_status;
  bool q_pending;
  uint32_t p_pending_bits;
  uint64_t p_ready_cycle;
  bool p_pending;
  VU1PipelineWrite pipeline_writes[VU1_PIPE_MAX_WRITES];
  uint32_t pipeline_write_count;
  uint64_t fmac_stage_tokens[VU1_FMAC_STAGES], fmac_next_token;
  uint64_t pipeline_raw_stalls, pipeline_waw_ordered, pipeline_fmac_issues;
  bool running, ended, strict;
  VU1Result last_error;
  VU1XgkickSink xgkick_sink;
  void *xgkick_opaque;
  uint64_t xgkick_requests;
  uint16_t last_xgkick_qword;
  bool xgkick_pending;
} VU1State;
void vu1_reset(VU1State *vu);
VU1Result vu1_load_micro(VU1State *vu, uint32_t byte_offset, const uint8_t *src, uint32_t bytes);
VU1Result vu1_vif_mpg(VU1State *vu, uint16_t imm, uint8_t num, const uint8_t *payload, size_t payload_bytes, size_t *consumed);
VU1Result vu1_exec_program(VU1State *vu, uint32_t start_pc_bytes, uint64_t max_steps);
VU1Result vu1_call_micro(VU1State *vu, uint16_t address_units, uint64_t max_steps);
VU1Result vu1_call_micro_continue(VU1State *vu, uint64_t max_steps);
VU1Result vu1_call_micro_reg(VU1State *vu, uint64_t max_steps);
void vu1_set_xgkick_sink(VU1State *vu, VU1XgkickSink sink, void *opaque);
#ifdef __cplusplus
}
#endif
#endif
