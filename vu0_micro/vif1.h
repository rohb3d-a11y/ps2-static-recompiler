#ifndef PS2_VIF1_H
#define PS2_VIF1_H
#include "vu1_core.h"
#ifdef __cplusplus
extern "C" {
#endif

#define VIF1_MMIO_BASE 0x10003c00u
#define VIF1_MMIO_SIZE 0x100u
#define VIF1_STREAM_BUFFER_BYTES (1024u * 1024u + 64u)

typedef enum {
  VIF1_OK=0, VIF1_ERR_ARGUMENT, VIF1_ERR_TRUNCATED, VIF1_ERR_RANGE,
  VIF1_ERR_COMMAND, VIF1_ERR_UNSUPPORTED, VIF1_ERR_CALLBACK
} VIF1Result;
typedef struct {
  uint16_t cl, wl, base, offset, tops, itop, itops, top;
  uint8_t dbf, mode;
  uint32_t mask, row[4], col[4], mark;
  uint32_t code, stat, err, fbrst;
  bool path3_masked;
  uint64_t commands, unpacked_vectors, micro_instructions;
  uint8_t stream_buffer[VIF1_STREAM_BUFFER_BYTES];
  size_t stream_size;
  VU1State *vu;
  VIF1Result (*direct_sink)(void *opaque, const uint8_t *data, size_t bytes, bool high_priority);
  void *direct_opaque;
  VIF1Result (*micro_call)(void *opaque, uint16_t address, bool continue_mode);
  void *micro_opaque;
  /* level: 1=FLUSHE, 2=FLUSH, 3=FLUSHA, 4=MSCALF pre-sync */
  VIF1Result (*sync_sink)(void *opaque, unsigned level);
  void *sync_opaque;
  VIF1Result (*path3_mask_sink)(void *opaque, bool masked);
  void *path3_opaque;
  uint64_t mscal_count, direct_bytes, interrupt_count, flush_count;
} VIF1State;
void vif1_reset(VIF1State *v, VU1State *vu);
VIF1Result vif1_process(VIF1State *v, const uint8_t *stream, size_t bytes, size_t *consumed);
VIF1Result vif1_feed(VIF1State *v, const uint8_t *stream, size_t bytes);
uint32_t vif1_read_reg(const VIF1State *v, uint32_t offset);
VIF1Result vif1_write_reg(VIF1State *v, uint32_t offset, uint32_t value);
#ifdef __cplusplus
}
#endif
#endif
