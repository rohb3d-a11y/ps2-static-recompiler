#ifndef PS2_IOP_ELF_H
#define PS2_IOP_ELF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IOP_ELF_MAX_SECTIONS 256u
#define IOP_ELF_ET_REL 1u
#define IOP_ELF_ET_EXEC 2u
#define IOP_ELF_ET_IRX 0xFF80u
#define IOP_ELF_SHT_IOPMOD 0x70000080u
#define IOP_ELF_MACHINE_MIPS 8u

typedef int (*IOPElfResolveSymbol)(void *opaque, const char *name,
                                   uint32_t *address);

typedef enum {
    IOP_ELF_OK = 0,
    IOP_ELF_ERR_ARGUMENT,
    IOP_ELF_ERR_MAGIC,
    IOP_ELF_ERR_FORMAT,
    IOP_ELF_ERR_MACHINE,
    IOP_ELF_ERR_BOUNDS,
    IOP_ELF_ERR_CAPACITY,
    IOP_ELF_ERR_UNDEFINED_SYMBOL,
    IOP_ELF_ERR_RELOCATION,
    IOP_ELF_ERR_UNSUPPORTED_RELOCATION
} IOPElfResult;

typedef struct {
    uint32_t entry;
    uint32_t gp;
    uint32_t load_begin;
    uint32_t load_end;
    uint32_t section_count;
    uint16_t module_version;
    char module_name[32];
    uint32_t section_addresses[IOP_ELF_MAX_SECTIONS];
} IOPElfImage;


#define IOP_IRX_MAX_MODULES 64u
#define IOP_IRX_MAX_EXPORTS 128u

typedef struct {
    char name[9];
    uint16_t version;
    uint32_t function_count;
    uint32_t functions[IOP_IRX_MAX_EXPORTS];
} IOPIrxExport;

typedef struct {
    uint32_t count;
    IOPIrxExport modules[IOP_IRX_MAX_MODULES];
} IOPIrxRegistry;

IOPElfResult iop_elf_load(const uint8_t *file, size_t file_size,
                          uint8_t *iop_ram, size_t ram_size,
                          uint32_t load_address,
                          IOPElfResolveSymbol resolve_symbol,
                          void *resolve_opaque,
                          IOPElfImage *image);

int iop_elf_align_module_address(uint32_t end_address,
                                  uint32_t *aligned_address);

IOPElfResult iop_irx_register_exports(uint8_t *iop_ram, size_t ram_size,
                                      const IOPElfImage *image,
                                      IOPIrxRegistry *registry);
IOPElfResult iop_irx_resolve_imports(uint8_t *iop_ram, size_t ram_size,
                                     const IOPElfImage *image,
                                     const IOPIrxRegistry *registry);
const char *iop_elf_result_string(IOPElfResult result);

#ifdef __cplusplus
}
#endif

#endif
