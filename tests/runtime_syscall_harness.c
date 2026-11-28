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

        /* Guest-side table writes are immediately visible to syscall dispatch. */
        wr32(table + 0x82u * 4u, 0x00100000u);
        c.r[3].lo = 0x82u;
        ps2_syscall(&c);
        if ((s32)c.r[2].lo != 42) return 33;
        call_nr(&c, 0x74, 0x82u, 0u);
        if (rd32(table + 0x82u * 4u) != 0u) return 34;
        call_nr(&c, 0x74, 256u, word);
        if ((s32)c.r[2].lo != -22) return 35;
        puts("Kernel syscall table + FindAddress four-hit chain: PASS");
    }
    return 0;
}
