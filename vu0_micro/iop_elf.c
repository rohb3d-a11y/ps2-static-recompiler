#include "iop_elf.h"

#include <limits.h>
#include <string.h>

#define ELF_HEADER_SIZE 52u
#define ELF_PROGRAM_HEADER_SIZE 32u
#define ELF_SECTION_HEADER_SIZE 40u
#define ELF_SYMBOL_SIZE 16u
#define ELF_REL_SIZE 8u
#define PT_LOAD 1u
#define SHT_NULL 0u
#define SHT_PROGBITS 1u
#define SHT_SYMTAB 2u
#define SHT_STRTAB 3u
#define SHT_NOBITS 8u
#define SHT_REL 9u
#define SHF_ALLOC 0x2u
#define SHN_UNDEF 0u
#define SHN_ABS 0xFFF1u

enum {
    R_MIPS_NONE = 0,
    R_MIPS_16 = 1,
    R_MIPS_32 = 2,
    R_MIPS_REL32 = 3,
    R_MIPS_26 = 4,
    R_MIPS_HI16 = 5,
    R_MIPS_LO16 = 6,
    R_MIPS_GPREL16 = 7,
    R_MIPS_PC16 = 10,
    R_MIPS_GPREL32 = 12
};

typedef struct {
    uint32_t name, type, flags, address, offset, size;
    uint32_t link, info, alignment, entry_size;
} ElfSection;

typedef struct {
    uint32_t name, value, size;
    uint8_t info, other;
    uint16_t section;
} ElfSymbol;

typedef struct {
    uint32_t offset, info;
} ElfRelocation;

typedef struct {
    uint32_t address;
    uint32_t symbol;
    uint32_t high_immediate;
} PendingHi16;

static uint16_t get16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static int span_ok(size_t total, uint32_t offset, uint32_t bytes) {
    return (uint64_t)offset + (uint64_t)bytes <= (uint64_t)total;
}
static int ram_span(size_t total, uint32_t address, uint32_t bytes) {
    uint32_t physical = address;
    if (address >= 0x80000000u && address < 0xC0000000u)
        physical = address & 0x1FFFFFFFu;
    else if (address >= 0x1C000000u && address < 0x1C200000u)
        physical = address - 0x1C000000u;
    return (uint64_t)physical + bytes <= total;
}
static uint32_t ram_offset(uint32_t address) {
    if (address >= 0x80000000u && address < 0xC0000000u)
        return address & 0x1FFFFFFFu;
    if (address >= 0x1C000000u && address < 0x1C200000u)
        return address - 0x1C000000u;
    return address;
}
static int read_section(const uint8_t *file, size_t file_size,
                        uint32_t offset, uint32_t index, uint16_t entsize,
                        ElfSection *section) {
    uint64_t pos = (uint64_t)offset + (uint64_t)index * entsize;
    if (entsize < ELF_SECTION_HEADER_SIZE || pos + ELF_SECTION_HEADER_SIZE > file_size)
        return 0;
    const uint8_t *p = file + (size_t)pos;
    section->name = get32(p + 0);
    section->type = get32(p + 4);
    section->flags = get32(p + 8);
    section->address = get32(p + 12);
    section->offset = get32(p + 16);
    section->size = get32(p + 20);
    section->link = get32(p + 24);
    section->info = get32(p + 28);
    section->alignment = get32(p + 32);
    section->entry_size = get32(p + 36);
    return 1;
}
static int read_symbol(const uint8_t *file, size_t file_size,
                       const ElfSection *symtab, uint32_t index,
                       ElfSymbol *symbol) {
    uint32_t entsize = symtab->entry_size ? symtab->entry_size : ELF_SYMBOL_SIZE;
    uint64_t pos = (uint64_t)symtab->offset + (uint64_t)index * entsize;
    if (entsize < ELF_SYMBOL_SIZE || pos + ELF_SYMBOL_SIZE > file_size)
        return 0;
    if ((uint64_t)(index + 1u) * entsize > symtab->size)
        return 0;
    const uint8_t *p = file + (size_t)pos;
    symbol->name = get32(p + 0);
    symbol->value = get32(p + 4);
    symbol->size = get32(p + 8);
    symbol->info = p[12];
    symbol->other = p[13];
    symbol->section = get16(p + 14);
    return 1;
}
static int section_string(const uint8_t *file, size_t file_size,
                          const ElfSection *strings, uint32_t name_offset,
                          const char **name) {
    if (!span_ok(file_size, strings->offset, strings->size) ||
        name_offset >= strings->size) return 0;
    const char *p = (const char *)(file + strings->offset + name_offset);
    size_t remaining = strings->size - name_offset;
    if (!memchr(p, 0, remaining)) return 0;
    *name = p;
    return 1;
}
static IOPElfResult resolve_symbol_value(const uint8_t *file, size_t file_size,
                                         const ElfSection *symtab,
                                         const ElfSection *strtab,
                                         const uint32_t *section_addresses,
                                         uint32_t section_count,
                                         uint32_t index,
                                         IOPElfResolveSymbol resolver,
                                         void *opaque,
                                         uint32_t *value,
                                         const char **symbol_name) {
    ElfSymbol symbol;
    const char *name = "";
    if (!read_symbol(file, file_size, symtab, index, &symbol) ||
        !section_string(file, file_size, strtab, symbol.name, &name))
        return IOP_ELF_ERR_BOUNDS;
    if (symbol_name) *symbol_name = name;
    if (symbol.section == SHN_UNDEF) {
        if (symbol.name == 0u) { *value = 0u; return IOP_ELF_OK; }
        if (resolver && resolver(opaque, name, value)) return IOP_ELF_OK;
        return IOP_ELF_ERR_UNDEFINED_SYMBOL;
    }
    if (symbol.section == SHN_ABS) { *value = symbol.value; return IOP_ELF_OK; }
    if (symbol.section >= section_count || section_addresses[symbol.section] == UINT32_MAX)
        return IOP_ELF_ERR_FORMAT;
    *value = section_addresses[symbol.section] + symbol.value;
    return IOP_ELF_OK;
}
static IOPElfResult apply_relocations(const uint8_t *file, size_t file_size,
                                     uint8_t *ram, size_t ram_size,
                                     const ElfSection *sections,
                                     const uint32_t *section_addresses,
                                     uint32_t section_count,
                                     IOPElfResolveSymbol resolver,
                                     void *opaque, uint32_t gp) {
    for (uint32_t ri = 0; ri < section_count; ++ri) {
        const ElfSection *relsec = &sections[ri];
        if (relsec->type != SHT_REL) continue;
        if (relsec->info >= section_count || relsec->link >= section_count)
            return IOP_ELF_ERR_FORMAT;
        const ElfSection *target = &sections[relsec->info];
        const ElfSection *symtab = &sections[relsec->link];
        if (symtab->type != SHT_SYMTAB || symtab->link >= section_count)
            return IOP_ELF_ERR_FORMAT;
        const ElfSection *strtab = &sections[symtab->link];
        if (strtab->type != SHT_STRTAB || !span_ok(file_size, relsec->offset, relsec->size))
            return IOP_ELF_ERR_BOUNDS;
        uint32_t entsize = relsec->entry_size ? relsec->entry_size : ELF_REL_SIZE;
        if (entsize < ELF_REL_SIZE || relsec->size % entsize != 0u)
            return IOP_ELF_ERR_FORMAT;
        if (section_addresses[relsec->info] == UINT32_MAX)
            return IOP_ELF_ERR_FORMAT;

        PendingHi16 pending[256];
        uint32_t pending_count = 0u;
        for (uint32_t offset = 0; offset < relsec->size; offset += entsize) {
            const uint8_t *r = file + relsec->offset + offset;
            ElfRelocation relocation = {get32(r), get32(r + 4)};
            uint32_t symbol_index = relocation.info >> 8;
            uint32_t type = relocation.info & 0xFFu;
            uint32_t place = section_addresses[relsec->info] + relocation.offset;
            if ((uint64_t)relocation.offset + 4u > target->size ||
                !ram_span(ram_size, place, 4u))
                return IOP_ELF_ERR_BOUNDS;
            uint8_t *word_ptr = ram + ram_offset(place);
            uint32_t instruction = get32(word_ptr);
            uint32_t symbol_value = 0u;
            IOPElfResult rr = resolve_symbol_value(file, file_size, symtab, strtab,
                section_addresses, section_count, symbol_index, resolver, opaque,
                &symbol_value, NULL);
            if (rr != IOP_ELF_OK) return rr;
            uint32_t addend = instruction;

            switch (type) {
            case R_MIPS_NONE:
                break;
            case R_MIPS_32:
            case R_MIPS_REL32:
                put32(word_ptr, symbol_value + addend);
                break;
            case R_MIPS_26: {
                uint32_t target_address = symbol_value + ((addend & 0x03FFFFFFu) << 2);
                if ((target_address & 0xF0000000u) != ((place + 4u) & 0xF0000000u))
                    return IOP_ELF_ERR_RELOCATION;
                put32(word_ptr, (instruction & 0xFC000000u) |
                                ((target_address >> 2) & 0x03FFFFFFu));
                break;
            }
            case R_MIPS_16: {
                int64_t value = (int64_t)(int32_t)symbol_value + (int16_t)(uint16_t)addend;
                if (value < INT16_MIN || value > INT16_MAX)
                    return IOP_ELF_ERR_RELOCATION;
                put16(word_ptr, (uint16_t)value);
                break;
            }
            case R_MIPS_HI16:
                if (pending_count >= 256u) return IOP_ELF_ERR_CAPACITY;
                pending[pending_count].address = place;
                pending[pending_count].symbol = symbol_index;
                pending[pending_count].high_immediate = instruction & 0xFFFFu;
                ++pending_count;
                break;
            case R_MIPS_LO16: {
                int16_t low = (int16_t)(uint16_t)addend;
                uint32_t full = symbol_value + (uint32_t)(int32_t)low;
                put16(word_ptr, (uint16_t)full);
                for (uint32_t pi = 0; pi < pending_count; ) {
                    if (pending[pi].symbol == symbol_index) {
                        int64_t combined = ((int64_t)(int16_t)(uint16_t)pending[pi].high_immediate << 16)
                                           + (int64_t)low + (int64_t)(int32_t)symbol_value;
                        uint32_t high_value = (uint32_t)((combined + 0x8000) >> 16);
                        uint32_t high_place = ram_offset(pending[pi].address);
                        uint32_t high_word = get32(ram + high_place);
                        put16(ram + high_place, (uint16_t)high_value);
                        (void)high_word;
                        pending[pi] = pending[pending_count - 1u];
                        --pending_count;
                    } else ++pi;
                }
                break;
            }
            case R_MIPS_GPREL16: {
                int64_t value = (int64_t)(int32_t)symbol_value +
                    (int16_t)(uint16_t)addend - (int64_t)(int32_t)gp;
                if (value < INT16_MIN || value > INT16_MAX)
                    return IOP_ELF_ERR_RELOCATION;
                put16(word_ptr, (uint16_t)value);
                break;
            }
            case R_MIPS_GPREL32:
                put32(word_ptr, symbol_value + addend - gp);
                break;
            case R_MIPS_PC16: {
                int64_t displacement = (int64_t)(int32_t)symbol_value +
                    ((int64_t)(int16_t)(uint16_t)addend << 2) - (int64_t)place;
                if ((displacement & 3) != 0 ||
                    displacement / 4 < INT16_MIN || displacement / 4 > INT16_MAX)
                    return IOP_ELF_ERR_RELOCATION;
                put16(word_ptr, (uint16_t)(int16_t)(displacement / 4));
                break;
            }
            default:
                return IOP_ELF_ERR_UNSUPPORTED_RELOCATION;
            }
        }
        if (pending_count != 0u) return IOP_ELF_ERR_RELOCATION;
    }
    return IOP_ELF_OK;
}

static IOPElfResult load_exec(const uint8_t *file, size_t file_size,
                              uint8_t *ram, size_t ram_size,
                              uint32_t phoff, uint16_t phentsize, uint16_t phnum,
                              uint32_t entry, IOPElfImage *image) {
    int loaded_entry = 0;
    uint32_t low = UINT32_MAX, high = 0u;
    if (phnum && phentsize < ELF_PROGRAM_HEADER_SIZE) return IOP_ELF_ERR_FORMAT;
    for (uint32_t i = 0; i < phnum; ++i) {
        uint64_t pos = (uint64_t)phoff + (uint64_t)i * phentsize;
        if (pos + ELF_PROGRAM_HEADER_SIZE > file_size) return IOP_ELF_ERR_BOUNDS;
        const uint8_t *p = file + (size_t)pos;
        uint32_t type = get32(p);
        uint32_t offset = get32(p + 4);
        uint32_t vaddr = get32(p + 8);
        uint32_t filesz = get32(p + 16);
        uint32_t memsz = get32(p + 20);
        if (type != PT_LOAD) continue;
        if (filesz > memsz || !span_ok(file_size, offset, filesz) ||
            !ram_span(ram_size, vaddr, memsz))
            return IOP_ELF_ERR_BOUNDS;
        uint32_t physical = ram_offset(vaddr);
        memcpy(ram + physical, file + offset, filesz);
        memset(ram + physical + filesz, 0, memsz - filesz);
        if (vaddr <= entry && (uint64_t)entry + 4u <= (uint64_t)vaddr + memsz)
            loaded_entry = 1;
        if (physical < low) low = physical;
        if ((uint64_t)physical + memsz > high) high = physical + memsz;
    }
    if (!loaded_entry) return IOP_ELF_ERR_FORMAT;
    image->entry = entry;
    image->gp = 0u;
    image->load_begin = low == UINT32_MAX ? 0u : low;
    image->load_end = high;
    image->section_count = 0u;
    return IOP_ELF_OK;
}

IOPElfResult iop_elf_load(const uint8_t *file, size_t file_size,
                          uint8_t *iop_ram, size_t ram_size,
                          uint32_t load_address,
                          IOPElfResolveSymbol resolve_symbol,
                          void *resolve_opaque,
                          IOPElfImage *image) {
    uint16_t type, machine, phentsize, phnum, shentsize, shnum;
    uint32_t entry, phoff, shoff;
    ElfSection sections[IOP_ELF_MAX_SECTIONS];
    uint32_t addresses[IOP_ELF_MAX_SECTIONS];
    uint32_t cursor, low = UINT32_MAX, high = 0u, gp = 0u, entry_point = 0u;
    int have_entry = 0;

    if (!file || !iop_ram || !image || file_size < ELF_HEADER_SIZE)
        return IOP_ELF_ERR_ARGUMENT;
    if (memcmp(file, "\x7F""ELF", 4) != 0) return IOP_ELF_ERR_MAGIC;
    if (file[4] != 1u || file[5] != 1u || file[6] != 1u)
        return IOP_ELF_ERR_FORMAT;

    type = get16(file + 16);
    machine = get16(file + 18);
    entry = get32(file + 24);
    phoff = get32(file + 28);
    shoff = get32(file + 32);
    phentsize = get16(file + 42);
    phnum = get16(file + 44);
    shentsize = get16(file + 46);
    shnum = get16(file + 48);

    if (machine != IOP_ELF_MACHINE_MIPS) return IOP_ELF_ERR_MACHINE;
    memset(image, 0, sizeof(*image));

    if (type == IOP_ELF_ET_EXEC)
        return load_exec(file, file_size, iop_ram, ram_size,
                         phoff, phentsize, phnum, entry, image);
    if (type != IOP_ELF_ET_REL || shnum == 0u || shnum > IOP_ELF_MAX_SECTIONS ||
        shentsize < ELF_SECTION_HEADER_SIZE ||
        !span_ok(file_size, shoff, (uint32_t)((uint64_t)shentsize * shnum)))
        return IOP_ELF_ERR_FORMAT;

    for (uint32_t i = 0; i < shnum; ++i) {
        if (!read_section(file, file_size, shoff, i, shentsize, &sections[i]))
            return IOP_ELF_ERR_BOUNDS;
        addresses[i] = UINT32_MAX;
        if (sections[i].type != SHT_NOBITS &&
            !span_ok(file_size, sections[i].offset, sections[i].size))
            return IOP_ELF_ERR_BOUNDS;
    }

    cursor = load_address;
    for (uint32_t i = 0; i < shnum; ++i) {
        const ElfSection *section = &sections[i];
        if ((section->flags & SHF_ALLOC) == 0u || section->type == SHT_NULL) continue;
        uint32_t align = section->alignment;
        if (align > 1u) {
            if ((align & (align - 1u)) != 0u) return IOP_ELF_ERR_FORMAT;
            uint64_t aligned = ((uint64_t)cursor + align - 1u) & ~((uint64_t)align - 1u);
            if (aligned > UINT32_MAX) return IOP_ELF_ERR_BOUNDS;
            cursor = (uint32_t)aligned;
        }
        if (!ram_span(ram_size, cursor, section->size)) return IOP_ELF_ERR_BOUNDS;
        addresses[i] = cursor;
        if (section->type == SHT_NOBITS) memset(iop_ram + ram_offset(cursor), 0, section->size);
        else if (section->size) memcpy(iop_ram + ram_offset(cursor), file + section->offset, section->size);
        if (cursor < low) low = cursor;
        if ((uint64_t)cursor + section->size > high) high = cursor + section->size;
        cursor += section->size;
    }

    /* Resolve _gp and module entry symbol before applying relocations. */
    for (uint32_t i = 0; i < shnum; ++i) {
        if (sections[i].type != SHT_SYMTAB || sections[i].link >= shnum) continue;
        const ElfSection *symtab = &sections[i], *strtab = &sections[symtab->link];
        if (symtab->entry_size < ELF_SYMBOL_SIZE || symtab->size % symtab->entry_size != 0u ||
            strtab->type != SHT_STRTAB) return IOP_ELF_ERR_FORMAT;
        uint32_t count = symtab->size / symtab->entry_size;
        for (uint32_t n = 0; n < count; ++n) {
            ElfSymbol symbol;
            const char *name = NULL;
            uint32_t value = 0u;
            if (!read_symbol(file, file_size, symtab, n, &symbol) ||
                !section_string(file, file_size, strtab, symbol.name, &name))
                return IOP_ELF_ERR_BOUNDS;
            if (symbol.section == SHN_UNDEF) continue;
            if (symbol.section == SHN_ABS) value = symbol.value;
            else if (symbol.section < shnum && addresses[symbol.section] != UINT32_MAX)
                value = addresses[symbol.section] + symbol.value;
            else continue;
            if (strcmp(name, "_gp") == 0) gp = value;
            else if (strcmp(name, "_start") == 0 || strcmp(name, "start") == 0) {
                entry_point = value;
                have_entry = 1;
            }
        }
    }

    IOPElfResult reloc_result = apply_relocations(file, file_size, iop_ram,
        ram_size, sections, addresses, shnum, resolve_symbol, resolve_opaque, gp);
    if (reloc_result != IOP_ELF_OK) return reloc_result;

    if (!have_entry) {
        for (uint32_t i = 0; i < shnum; ++i) {
            if ((sections[i].flags & SHF_ALLOC) && sections[i].type == SHT_PROGBITS) {
                entry_point = addresses[i];
                have_entry = 1;
                break;
            }
        }
    }
    if (!have_entry || !ram_span(ram_size, entry_point, 4u))
        return IOP_ELF_ERR_FORMAT;

    image->entry = entry_point;
    image->gp = gp;
    image->load_begin = low == UINT32_MAX ? 0u : low;
    image->load_end = high;
    image->section_count = shnum;
    for (uint32_t i = 0; i < shnum; ++i) image->section_addresses[i] = addresses[i];
    return IOP_ELF_OK;
}

const char *iop_elf_result_string(IOPElfResult result) {
    switch (result) {
    case IOP_ELF_OK: return "ok";
    case IOP_ELF_ERR_ARGUMENT: return "invalid argument";
    case IOP_ELF_ERR_MAGIC: return "not an ELF file";
    case IOP_ELF_ERR_FORMAT: return "invalid ELF format";
    case IOP_ELF_ERR_MACHINE: return "ELF machine is not MIPS";
    case IOP_ELF_ERR_BOUNDS: return "ELF or IOP RAM bounds violation";
    case IOP_ELF_ERR_CAPACITY: return "loader capacity exceeded";
    case IOP_ELF_ERR_UNDEFINED_SYMBOL: return "unresolved IOP module symbol";
    case IOP_ELF_ERR_RELOCATION: return "invalid or out-of-range MIPS relocation";
    case IOP_ELF_ERR_UNSUPPORTED_RELOCATION: return "unsupported MIPS relocation type";
    default: return "unknown IOP ELF loader error";
    }
}
