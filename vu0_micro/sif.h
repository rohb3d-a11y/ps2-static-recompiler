#ifndef PS2_SIF_H
#define PS2_SIF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SIF_IOP_RAM_SIZE (2u * 1024u * 1024u)
#define SIF_MAX_DMA_TRANSFERS 32u
#define SIF_DMA_HISTORY 64u
#define SIF_FIFO_CAPACITY (64u * 1024u)
#define SIF_EE_REG_BASE 0x1000F200u
#define SIF_IOP_REG_BASE 0x1D000000u
#define SIF_REG_MSCOM 0x00u
#define SIF_REG_SMCOM 0x10u
#define SIF_REG_MSFLAG 0x20u
#define SIF_REG_SMFLAG 0x30u
#define SIF_REG_CTRL 0x40u
#define SIF_REG_BD6 0x60u

#define SIF_REG_ID_SYSTEM 0x80000000u
enum {
    SIF_LEGACY_REG_MAINADDR = 1u,
    SIF_LEGACY_REG_SUBADDR = 2u,
    SIF_LEGACY_REG_MSFLAG = 3u,
    SIF_LEGACY_REG_SMFLAG = 4u,
};
#define SIF_SYSREG_SUBADDR (SIF_REG_ID_SYSTEM | 0u)
#define SIF_SYSREG_MAINADDR (SIF_REG_ID_SYSTEM | 1u)
#define SIF_SYSREG_RPCINIT (SIF_REG_ID_SYSTEM | 2u)

#define SIF_STAT_SIFINIT 0x00010000u
#define SIF_STAT_CMDINIT 0x00020000u
#define SIF_STAT_BOOTEND 0x00040000u

/* EE-side SifDmaTransfer_t: src, dest, size, attr (four 32-bit words). */
typedef struct {
    uint32_t src;
    uint32_t dest;
    uint32_t size;
    uint32_t attr;
} SIFDmaTransfer;

typedef enum {
    SIF_OK = 0,
    SIF_ERR_ARGUMENT = 1,
    SIF_ERR_RANGE = 2,
    SIF_ERR_CAPACITY = 3
} SIFResult;

typedef struct {
    uint32_t id;
    int32_t status;
    uint32_t used;
} SIFDmaRecord;

typedef struct {
    uint8_t iop_ram[SIF_IOP_RAM_SIZE];
    uint8_t fifo_sif0[SIF_FIFO_CAPACITY];
    uint8_t fifo_sif1[SIF_FIFO_CAPACITY];
    uint32_t sif0_head, sif0_tail, sif0_used;
    uint32_t sif1_head, sif1_tail, sif1_used;
    uint32_t regs[7];
    uint32_t legacy_regs[5];
    uint32_t sys_regs[3];
    uint32_t next_dma_id;
    uint32_t dma_count;
    uint32_t dma_cursor;
    uint32_t dchain_enabled;
    SIFDmaRecord dma_history[SIF_DMA_HISTORY];
} SIFState;

void sif_init(SIFState *state);
uint32_t sif_read_ee_reg(const SIFState *state, uint32_t address);
SIFResult sif_write_ee_reg(SIFState *state, uint32_t address, uint32_t value);
uint32_t sif_read_iop_reg(const SIFState *state, uint32_t address);
SIFResult sif_write_iop_reg(SIFState *state, uint32_t address, uint32_t value);
SIFResult sif_set_reg(SIFState *state, uint32_t reg, uint32_t value);
uint32_t sif_get_reg(const SIFState *state, uint32_t reg);
SIFResult sif_ee_send(SIFState *state, const void *data, size_t bytes);
SIFResult sif_iop_receive(SIFState *state, void *data, size_t bytes);
SIFResult sif_iop_send(SIFState *state, const void *data, size_t bytes);
SIFResult sif_ee_receive(SIFState *state, void *data, size_t bytes);
uint32_t sif_fifo_available(const SIFState *state, int iop_to_ee);
SIFResult sif_submit_dma(SIFState *state,
                         uint8_t *ee_ram,
                         size_t ee_ram_size,
                         const SIFDmaTransfer *transfers,
                         uint32_t count,
                         uint32_t *transfer_id);
int32_t sif_dma_status(const SIFState *state, uint32_t transfer_id);
SIFResult sif_dma_begin(SIFState *state, uint32_t *transfer_id);
void sif_dma_mark_in_progress(SIFState *state);
void sif_dma_set_status(SIFState *state, uint32_t transfer_id, int32_t status);
void sif_dma_complete_pending(SIFState *state);
void sif_dma_fail_pending(SIFState *state);
void sif_set_dchain(SIFState *state, int enabled);
uint8_t *sif_iop_memory(SIFState *state, uint32_t address, size_t bytes);
const uint8_t *sif_iop_memory_const(const SIFState *state, uint32_t address, size_t bytes);

#ifdef __cplusplus
}
#endif

#endif
