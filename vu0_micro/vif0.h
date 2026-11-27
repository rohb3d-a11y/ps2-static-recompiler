#ifndef PS2_VIF0_H
#define PS2_VIF0_H
#include "vu0_micro.h"
#ifdef __cplusplus
extern "C" {
#endif
#define VIF0_MMIO_BASE 0x10008000u
#define VIF0_MMIO_SIZE 0x100u
typedef enum { VIF0_OK=0, VIF0_ERR_ARGUMENT, VIF0_ERR_TRUNCATED, VIF0_ERR_RANGE, VIF0_ERR_COMMAND, VIF0_ERR_UNSUPPORTED, VIF0_ERR_CALLBACK } VIF0Result;
typedef struct {
  uint16_t cl, wl, base, offset, tops, itop;
  uint8_t mode;
  uint32_t mask, row[4], col[4], mark;
  uint32_t code, stat, err;
  uint64_t commands, unpacked_vectors, micro_instructions;
  /* Streaming DMA input: incomplete command bytes remain here between feeds. */
  uint8_t stream_buffer[65536];
  size_t stream_size;
  VU0State *vu;
  /* DIRECT payload is passed intact to the caller's GIF/path-2 sink. */
  VIF0Result (*direct_sink)(void *opaque, const uint8_t *data, size_t bytes, bool high_priority);
  void *direct_opaque;
  /* MSCAL/MSCNT callback; start address is in 8-byte microinstruction units. */
  VIF0Result (*micro_call)(void *opaque, uint16_t address, bool continue_mode);
  void *micro_opaque;
} VIF0State;
void vif0_reset(VIF0State *v, VU0State *vu);
VIF0Result vif0_process(VIF0State *v, const uint8_t *stream, size_t bytes, size_t *consumed);
/* Append an arbitrary DMA chunk and execute every complete VIF command. */
VIF0Result vif0_feed(VIF0State *v, const uint8_t *stream, size_t bytes);
#ifdef __cplusplus
}
#endif
#endif
