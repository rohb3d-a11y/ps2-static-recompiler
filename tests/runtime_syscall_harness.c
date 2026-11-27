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
    return 0;
}
