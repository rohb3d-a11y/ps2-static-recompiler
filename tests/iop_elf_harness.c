#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../vu0_micro/iop_elf.h"

#define TEST_IOP_RAM_SIZE (2u * 1024u * 1024u)

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static size_t align4(size_t value) { return (value + 3u) & ~(size_t)3u; }

static void section(uint8_t *p, uint32_t name, uint32_t type,
                    uint32_t flags, uint32_t offset, uint32_t size,
                    uint32_t link, uint32_t info, uint32_t align,
                    uint32_t entsize) {
    put32(p + 0, name); put32(p + 4, type); put32(p + 8, flags);
    put32(p + 12, 0u); put32(p + 16, offset); put32(p + 20, size);
    put32(p + 24, link); put32(p + 28, info);
    put32(p + 32, align); put32(p + 36, entsize);
}

static size_t make_relocatable_elf(uint8_t *file, size_t capacity) {
    static const char strings[] = "\0_start\0object\0";
    static const char section_names[] =
        "\0.text\0.data\0.symtab\0.strtab\0.rel.text\0.shstrtab\0";
    const size_t text_off = 52u;
    const size_t text_size = 20u;
    const size_t data_off = text_off + text_size;
    const size_t sym_off = align4(data_off + 4u);
    const size_t sym_size = 3u * 16u;
    const size_t str_off = sym_off + sym_size;
    const size_t str_size = sizeof(strings) - 1u;
    const size_t rel_off = align4(str_off + str_size);
    const size_t rel_size = 3u * 8u;
    const size_t shstr_off = rel_off + rel_size;
    const size_t shstr_size = sizeof(section_names) - 1u;
    const size_t shoff = align4(shstr_off + shstr_size);
    const size_t total = shoff + 7u * 40u;
    assert(total <= capacity);
    memset(file, 0, total);

    memcpy(file, "\x7F""ELF", 4);
    file[4] = 1u; file[5] = 1u; file[6] = 1u;
    put16(file + 16, IOP_ELF_ET_REL);
    put16(file + 18, IOP_ELF_MACHINE_MIPS);
    put32(file + 20, 1u);
    put32(file + 32, (uint32_t)shoff);
    put16(file + 40, 52u);
    put16(file + 46, 40u);
    put16(file + 48, 7u);
    put16(file + 50, 6u);

    /* _start: lui/addiu pair relocated to the .data object, then .word object. */
    put32(file + text_off + 0u, 0x3C080000u);
    put32(file + text_off + 4u, 0x25080000u);
    put32(file + text_off + 8u, 0u);
    put32(file + text_off + 12u, 0x03E00008u);
    put32(file + text_off + 16u, 0u);
    put32(file + data_off, 0x12345678u);
    memcpy(file + str_off, strings, str_size);
    memcpy(file + shstr_off, section_names, shstr_size);

    /* Symbol 1 is _start in .text, symbol 2 is object in .data. */
    put32(file + sym_off + 16u, 1u);
    put32(file + sym_off + 20u, 0u);
    put32(file + sym_off + 24u, 20u);
    file[sym_off + 28u] = 0x12u;
    put16(file + sym_off + 30u, 1u);
    put32(file + sym_off + 32u, 8u);
    put32(file + sym_off + 36u, 0u);
    put32(file + sym_off + 40u, 4u);
    file[sym_off + 44u] = 0x11u;
    put16(file + sym_off + 46u, 2u);

    /* HI16/LO16 pair plus R_MIPS_32 against .data's global symbol. */
    put32(file + rel_off + 0u, 0u);
    put32(file + rel_off + 4u, (2u << 8) | 5u);
    put32(file + rel_off + 8u, 4u);
    put32(file + rel_off + 12u, (2u << 8) | 6u);
    put32(file + rel_off + 16u, 8u);
    put32(file + rel_off + 20u, (2u << 8) | 2u);

    section(file + shoff + 0u * 40u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    section(file + shoff + 1u * 40u, 1u, 1u, 6u, (uint32_t)text_off, (uint32_t)text_size, 0u, 0u, 4u, 0u);
    section(file + shoff + 2u * 40u, 7u, 1u, 3u, (uint32_t)data_off, 4u, 0u, 0u, 4u, 0u);
    section(file + shoff + 3u * 40u, 13u, 2u, 0u, (uint32_t)sym_off, (uint32_t)sym_size, 4u, 1u, 4u, 16u);
    section(file + shoff + 4u * 40u, 21u, 3u, 0u, (uint32_t)str_off, (uint32_t)str_size, 0u, 0u, 1u, 0u);
    section(file + shoff + 5u * 40u, 29u, 9u, 0u, (uint32_t)rel_off, (uint32_t)rel_size, 3u, 1u, 4u, 8u);
    section(file + shoff + 6u * 40u, 39u, 3u, 0u, (uint32_t)shstr_off, (uint32_t)shstr_size, 0u, 0u, 1u, 0u);
    return total;
}

static size_t make_exec_elf(uint8_t *file, size_t capacity) {
    assert(capacity >= 88u);
    memset(file, 0, 88u);
    memcpy(file, "\x7F""ELF", 4);
    file[4] = 1u; file[5] = 1u; file[6] = 1u;
    put16(file + 16, IOP_ELF_ET_EXEC);
    put16(file + 18, IOP_ELF_MACHINE_MIPS);
    put32(file + 20, 1u);
    put32(file + 24, 0x00020000u);
    put32(file + 28, 52u);
    put16(file + 40, 52u);
    put16(file + 42, 32u);
    put16(file + 44, 1u);
    put32(file + 52, 1u);          /* PT_LOAD */
    put32(file + 56, 84u);
    put32(file + 60, 0x00020000u);
    put32(file + 64, 0x00020000u);
    put32(file + 68, 4u);
    put32(file + 72, 8u);
    put32(file + 76, 5u);
    put32(file + 80, 0x1000u);
    put32(file + 84, 0xDEADBEEFu);
    return 88u;
}


static size_t make_irx_elf(uint8_t *file, size_t capacity) {
    const uint32_t text_off = 52u, meta_off = 60u, shoff = 112u;
    const uint32_t meta_size = 34u;
    const size_t total = shoff + 3u * 40u;
    assert(capacity >= total);
    memset(file, 0, total);
    memcpy(file, "\x7F""ELF", 4);
    file[4] = 1u; file[5] = 1u; file[6] = 1u;
    put16(file + 16, IOP_ELF_ET_IRX);
    put16(file + 18, IOP_ELF_MACHINE_MIPS);
    put32(file + 20, 1u);
    put32(file + 32, shoff);
    put16(file + 40, 52u);
    put16(file + 46, 40u);
    put16(file + 48, 3u);
    put16(file + 50, 0u);
    put32(file + text_off, 0x03E00008u);
    put32(file + text_off + 4u, 0u);
    /* .iopmod: module-id pointer, _start, gp, text/data/bss sizes, version, name. */
    put32(file + meta_off + 0u, 0x00010022u);
    put32(file + meta_off + 4u, 0x00010000u);
    put32(file + meta_off + 8u, 0x00010000u);
    put32(file + meta_off + 12u, 8u);
    put32(file + meta_off + 16u, 0u);
    put32(file + meta_off + 20u, 0u);
    put16(file + meta_off + 24u, 0x0102u);
    memcpy(file + meta_off + 26u, "testmod", 8u);
    section(file + shoff, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    section(file + shoff + 40u, 0u, 1u, 6u, text_off, 8u, 0u, 0u, 4u, 0u);
    section(file + shoff + 80u, 0u, IOP_ELF_SHT_IOPMOD, 2u, meta_off, meta_size, 0u, 0u, 4u, 0u);
    return total;
}

static void test_sce_irx_type_and_iopmod_metadata(void) {
    uint8_t file[256], ram[TEST_IOP_RAM_SIZE] = {0};
    IOPElfImage image;
    size_t bytes = make_irx_elf(file, sizeof(file));
    assert(iop_elf_load(file, bytes, ram, sizeof(ram), 0x10000u,
        NULL, NULL, &image) == IOP_ELF_OK);
    assert(image.entry == 0x10000u);
    assert(image.gp == 0x10000u);
    assert(image.module_version == 0x0102u);
    assert(strcmp(image.module_name, "testmod") == 0);
    assert(image.section_count == 3u);
}

static void test_et_rel_sections_and_mips_relocations(void) {
    uint8_t file[1024], ram[TEST_IOP_RAM_SIZE] = {0};
    IOPElfImage image;
    size_t bytes = make_relocatable_elf(file, sizeof(file));
    IOPElfResult result = iop_elf_load(file, bytes, ram, sizeof(ram),
        0x10000u, NULL, NULL, &image);
    assert(result == IOP_ELF_OK);
    assert(image.entry == 0x10000u);
    assert(image.load_begin == 0x10000u);
    assert(image.load_end == 0x10018u);
    assert(image.section_count == 7u);
    assert(image.section_addresses[1] == 0x10000u);
    assert(image.section_addresses[2] == 0x10014u);
    assert(get32(ram + 0x10000u) == 0x3C080001u); /* HI16 carry */
    assert(get32(ram + 0x10004u) == 0x25080014u); /* LO16 */
    assert(get32(ram + 0x10008u) == 0x00010014u); /* R_MIPS_32 */
    assert(get32(ram + 0x10014u) == 0x12345678u);
}

static void test_et_exec_segments_and_bss(void) {
    uint8_t file[128], ram[TEST_IOP_RAM_SIZE] = {0};
    IOPElfImage image;
    size_t bytes = make_exec_elf(file, sizeof(file));
    IOPElfResult result = iop_elf_load(file, bytes, ram, sizeof(ram),
        0u, NULL, NULL, &image);
    assert(result == IOP_ELF_OK);
    assert(image.entry == 0x20000u);
    assert(get32(ram + 0x20000u) == 0xDEADBEEFu);
    assert(get32(ram + 0x20004u) == 0u);
    assert(image.load_begin == 0x20000u && image.load_end == 0x20008u);
}

static void test_rejects_bad_machine_and_truncated_elf(void) {
    uint8_t file[128], ram[TEST_IOP_RAM_SIZE] = {0};
    IOPElfImage image;
    size_t bytes = make_exec_elf(file, sizeof(file));
    put16(file + 18, 3u);
    assert(iop_elf_load(file, bytes, ram, sizeof(ram), 0u,
        NULL, NULL, &image) == IOP_ELF_ERR_MACHINE);
    assert(iop_elf_load(file, 20u, ram, sizeof(ram), 0u,
        NULL, NULL, &image) == IOP_ELF_ERR_ARGUMENT);
}


static void test_irx_import_export_linking(void) {
    uint8_t *ram = (uint8_t *)calloc(1, TEST_IOP_RAM_SIZE);
    IOPElfImage exporter, importer;
    IOPIrxRegistry registry;
    assert(ram != NULL);
    memset(&registry, 0, sizeof(registry));

    /* IRX export table: sysmem v1.02 exports ordinal 0 at 0x00050100. */
    put32(ram + 0x30000u, 0x41C00000u);
    put32(ram + 0x30004u, 0u);
    put16(ram + 0x30008u, 0x0102u);
    put16(ram + 0x3000Au, 0u);
    memcpy(ram + 0x3000Cu, "sysmem", 6u);
    put32(ram + 0x30014u, 0x00050100u);
    put32(ram + 0x30018u, 0u);
    memset(&exporter, 0, sizeof(exporter));
    exporter.load_begin = 0x30000u;
    exporter.load_end = 0x3001Cu;
    assert(iop_irx_register_exports(ram, TEST_IOP_RAM_SIZE,
        &exporter, &registry) == IOP_ELF_OK);
    assert(registry.count == 1u);
    assert(strcmp(registry.modules[0].name, "sysmem") == 0);
    assert(registry.modules[0].function_count == 1u);
    assert(registry.modules[0].functions[0] == 0x00050100u);

    /* Import table requests sysmem v1.01 ordinal 0; loadcore replaces jr/ordinal. */
    put32(ram + 0x30100u, 0x41E00000u);
    put32(ram + 0x30104u, 0u);
    put16(ram + 0x30108u, 0x0101u);
    put16(ram + 0x3010Au, 0u);
    memcpy(ram + 0x3010Cu, "sysmem", 6u);
    put32(ram + 0x30114u, 0x03E00008u);
    put32(ram + 0x30118u, 0x24000000u);
    put32(ram + 0x3011Cu, 0u);
    put32(ram + 0x30120u, 0u);
    memset(&importer, 0, sizeof(importer));
    importer.load_begin = 0x30100u;
    importer.load_end = 0x30124u;
    assert(iop_irx_resolve_imports(ram, TEST_IOP_RAM_SIZE,
        &importer, &registry) == IOP_ELF_OK);
    assert(get32(ram + 0x30114u) ==
        (0x08000000u | ((0x00050100u >> 2) & 0x03FFFFFFu)));
    assert(get32(ram + 0x30118u) == 0u);

    /* A missing module is reported rather than leaving the import stub live. */
    put16(ram + 0x30108u, 0x0200u);
    assert(iop_irx_resolve_imports(ram, TEST_IOP_RAM_SIZE,
        &importer, &registry) == IOP_ELF_ERR_UNDEFINED_SYMBOL);
    free(ram);
}

static void test_iopboot_module_alignment(void) {
    uint32_t next = 0u;
    assert(iop_elf_align_module_address(0x00001490u, &next) && next == 0x00001500u);
    assert(iop_elf_align_module_address(0x00001500u, &next) && next == 0x00001500u);
    assert(iop_elf_align_module_address(0x00001501u, &next) && next == 0x00001600u);
    assert(iop_elf_align_module_address(0x00010000u, &next) && next == 0x00010000u);
    assert(iop_elf_align_module_address(0xFFFFFF00u, &next) && next == 0xFFFFFF00u);
    assert(!iop_elf_align_module_address(0xFFFFFF01u, &next));
    assert(!iop_elf_align_module_address(UINT32_MAX, &next));
    assert(!iop_elf_align_module_address(0u, NULL));
}

int main(void) {
    test_et_rel_sections_and_mips_relocations();
    test_sce_irx_type_and_iopmod_metadata();
    test_et_exec_segments_and_bss();
    test_rejects_bad_machine_and_truncated_elf();
    test_irx_import_export_linking();
    test_iopboot_module_alignment();
    puts("IOP ELF/IRX-style loader tests: PASS");
    return 0;
}
