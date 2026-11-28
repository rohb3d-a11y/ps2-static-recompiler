#include "ps2_runtime.h"
#include <stdio.h>
#include <string.h>

void func_00100000(Ctx* c);

int main(void) {
    Ctx c;
    memset(&c, 0, sizeof(c));
    const u32 target = 0x12345678u;
    memcpy(ps2_ram + 0x104004u, &target, sizeof(target));
    c.r[4].lo = 0x104000u;
    c.r[5].lo = 0x10400Cu;
    c.r[6].lo = target;
    func_00100000(&c);
    if ((u32)c.r[2].lo != 0x104004u) {
        fprintf(stderr, "word-search leaf result mismatch: 0x%08X\n", (u32)c.r[2].lo);
        return 1;
    }
    puts("guest linear word-search specialization: PASS");
    return 0;
}
