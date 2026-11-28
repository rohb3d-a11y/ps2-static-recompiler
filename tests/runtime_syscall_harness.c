#include "ps2_runtime.h"
#include <stdio.h>
#include <string.h>

static void call_nr(Ctx *c, s32 nr, u32 a0, u32 a1) {
    c->r[3].lo = (u64)(s64)nr;
    c->r[4].lo = a0;
    c->r[5].lo = a1;
    ps2_syscall(c);
}

int main(void) {
    Ctx c; memset(&c, 0, sizeof(c));
    /* Set custom syscall 0x81 to translated function 0x00100000 via KSEG0 alias. */
    call_nr(&c, 0x74, 0x81u, 0x80100000u);
    if ((s32)c.r[2].lo != 0) return 10;
    c.r[3].lo = 0x81u;
    c.r[4].lo = 0x1234u;
    c.r[5].lo = 0x5678u;
    ps2_syscall(&c);
    if ((s32)c.r[2].lo != 42) return 11;
    /* Clearing a handler restores normal -ENOSYS diagnostics. */
    call_nr(&c, 0x74, 0x81u, 0u);
    if ((s32)c.r[2].lo != 0) return 12;
    call_nr(&c, 0x81, 0u, 0u);
    if ((s32)c.r[2].lo != -38) return 13;
    puts("SetSyscall guest callback dispatch: PASS");

    /* PS2SDK guest-visible syscall table: FindAddress must discover the
       registered handler after the three EE RAM aliases in the retail scan. */
    {
        const u32 table = 0x80011F80u;
        const u32 word = 0x0011BC90u;
        const u32 data_phys = 0x00438734u;
        const u32 end = 0x80080000u;
        u32 found;

        wr32(data_phys, word);
        found = ps2_find_address(4u, end, word);
        if (found != data_phys) return 20;
        found = ps2_find_address(found + 4u, end, word);
        if (found != 0x20438734u) return 21;
        found = ps2_find_address(found + 4u, end, word);
        if (found != 0x30438734u) return 22;
        found = ps2_find_address(found + 4u, end, word);
        if (found != 0u) return 23;

        call_nr(&c, 0x74, 131u, word);
        if ((s32)c.r[2].lo != 0) return 24;
        if (rd32(table + 131u * 4u) != word) return 25;

        /* The cached index must be rebuilt after SetSyscall adds a RAM match. */
        found = ps2_find_address(4u, end, word);
        if (found != data_phys) return 26;
        found = ps2_find_address(found + 4u, end, word);
        if (found != 0x20438734u) return 27;
        found = ps2_find_address(found + 4u, end, word);
        if (found != 0x30438734u) return 28;
        found = ps2_find_address(found + 4u, end, word);
        if (found != table + 131u * 4u) return 29;
        found = ps2_find_address(found + 4u, end, word);
        if (found != 0u) return 30;

        if (ps2_find_address(4u, 0x00100000u, word) != 0u) return 31;
        if (ps2_find_address(0x00100000u, 0x02000000u, word) != data_phys) return 32;

        /* FindAddress compares stored words exactly. KSEG aliases apply to
           scan addresses, not to pointer values stored in guest memory. */
        {
            const u32 alias_addr = 0x00438800u;
            wr32(alias_addr, 0x81234560u);
            if (ps2_find_address(alias_addr, alias_addr + 4u, 0x81234560u) != alias_addr) return 49;
            if (ps2_find_address(alias_addr, alias_addr + 4u, 0x01234560u) != 0u) return 50;

            wr32(alias_addr + 4u, 0x01234564u);
            if (ps2_find_address(alias_addr + 4u, alias_addr + 8u, 0x01234564u) != alias_addr + 4u) return 51;
            if (ps2_find_address(alias_addr + 4u, alias_addr + 8u, 0x81234564u) != 0u) return 52;

            const u32 cache_addr = alias_addr + 0x10u;
            if (ps2_find_address(cache_addr, cache_addr + 4u, 0x81234568u) != 0u) return 53;
            wr32(cache_addr, 0x81234568u);
            if (ps2_find_address(cache_addr, cache_addr + 4u, 0x81234568u) != cache_addr) return 54;
            wr32(cache_addr, 0x01234568u);
            if (ps2_find_address(cache_addr, cache_addr + 4u, 0x81234568u) != 0u) return 55;
        }

        /* Guest-side table writes are immediately visible to syscall dispatch. */
        wr32(table + 0x82u * 4u, 0x00100000u);
        c.r[3].lo = 0x82u;
        ps2_syscall(&c);
        if ((s32)c.r[2].lo != 42) return 33;
        call_nr(&c, 0x74, 0x82u, 0u);
        if (rd32(table + 0x82u * 4u) != 0u) return 34;
        call_nr(&c, 0x74, 0x12Cu, 0x00100000u);
        if ((s32)c.r[2].lo != 0 || rd32(table + 0x12Cu * 4u) != 0x00100000u) return 35;
        call_nr(&c, 0x74, (u32)-15358, 0x00100000u);
        if ((s32)c.r[2].lo != 0 || rd32(0x80002F88u) != 0x00100000u) return 36;
        call_nr(&c, -15358, 0u, 0u);
        if ((s32)c.r[2].lo != 42) return 37;
        /* The OSD GetEntryAddress stub searches the six-entry table copied
           to 0x80076710, not the main syscall table. */
        struct OSDEntry { u32 number, handler; } osd_entries[6] = {
            {0xFCu, 0x80074138u}, {0xFEu, 0x80074088u},
            {0xFDu, 0x80074350u}, {0xFFu, 0x800742A8u},
            {(u32)-15358, 0x80074498u}, {0x12Cu, 0x80074000u}
        };
        memcpy(ps2_ram + 0x00405000u, osd_entries, sizeof(osd_entries));
        c.r[6].lo = sizeof(osd_entries);
        call_nr(&c, 90, 0x80076710u, 0x00405000u);
        call_nr(&c, 91, 0xFCu, 0x80076000u);
        if ((u32)c.r[2].lo != 0x80074138u) return 38;
        call_nr(&c, 91, (u32)-15358, 0x80076000u);
        if ((u32)c.r[2].lo != 0x80074498u) return 39;
        call_nr(&c, 91, 0x12Cu, 0x80076000u);
        if ((u32)c.r[2].lo != 0x80074000u) return 40;
        call_nr(&c, 0x74, 0x7FFFFFFFu, word);
        if ((s32)c.r[2].lo != -22) return 38;
        puts("Kernel syscall table + FindAddress four-hit chain: PASS");
    }

    /* Copy/GetEntryAddress are used by the retail OSD kernel patch sequence. */
    {
        const u32 src = 0x00401000u, dst = 0x80004000u;
        wr32(src, 0x12345678u); wr32(src + 4u, 0x89ABCDEFu);
        c.r[6].lo = 8u;
        call_nr(&c, 90, dst, src);
        if ((s32)c.r[2].lo != 0 || rd32(dst) != 0x12345678u || rd32(dst + 4u) != 0x89ABCDEFu) return 39;
    }

    /* OSD config and SIF register/DMA syscall paths. */
    {
        const u32 cfg = 0x00402000u;
        wr32(cfg, 0x00123456u);
        call_nr(&c, 0x74, 74u, 0x80074138u);
        call_nr(&c, 0x74, 75u, 0x80074088u);
        call_nr(&c, 74, cfg, 0u);
        wr32(cfg, 0u);
        call_nr(&c, 75, cfg, 0u);
        if (rd32(cfg) != 0x00123456u) return 40;

        call_nr(&c, 121, 0x80000001u, 0xAABBCCDDu);
        call_nr(&c, 122, 0x80000001u, 0u);
        if ((u32)c.r[2].lo != 0xAABBCCDDu) return 41;
        call_nr(&c, 120, 0u, 0u);
        if ((s32)c.r[2].lo != 0) return 42;

        ps2_runtime_sif_dma_test_init();
        u8* iop = ps2_runtime_iop_ram_test_ptr();
        if (!iop) return 43;
        const u32 desc = 0x00403000u;
        const u32 ee_src = 0x00404000u;
        const u32 ee_dst = 0x00404100u;
        wr32(ee_src, 0x11223344u); wr32(ee_src + 4u, 0x55667788u);
        struct DmaDesc { u32 src, dest, size, attr; } transfer = {ee_src, 0x1C000100u, 8u, 0u};
        memcpy(ps2_ram + desc, &transfer, sizeof(transfer));
        call_nr(&c, 119, desc, 1u);
        const u32 dma_id = (u32)c.r[2].lo;
        if (dma_id == 0u || memcmp(iop + 0x100u, ps2_ram + ee_src, 8u) != 0) return 44;
        call_nr(&c, 118, dma_id, 0u);
        if ((s32)c.r[2].lo != -1) return 45;

        transfer.src = 0x1C000100u; transfer.dest = ee_dst;
        memcpy(ps2_ram + desc, &transfer, sizeof(transfer));
        call_nr(&c, 119, desc, 1u);
        if ((u32)c.r[2].lo == 0u || memcmp(ps2_ram + ee_dst, iop + 0x100u, 8u) != 0) return 46;
    }
    /* DMAC handler registration/removal must retain the guest callback pointer. */
    {
        call_nr(&c, 18, 5u, 0x00100000u);
        const u32 handler_id = (u32)c.r[2].lo;
        if (handler_id == 0u) return 47;
        call_nr(&c, 19, 5u, handler_id);
        if ((s32)c.r[2].lo != 0) return 48;
    }
    return 0;
}
