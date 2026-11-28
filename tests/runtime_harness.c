#include "ps2_runtime.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void call_nr(Ctx *c, s32 nr, u32 a0, u32 a1) {
    c->r[3].lo = (u64)(s64)nr;
    c->r[4].lo = a0;
    c->r[5].lo = a1;
    ps2_syscall(c);
}

int main(void) {
    Ctx c; memset(&c, 0, sizeof(c));

    /* Main RAM and unknown MMIO write/read shadow. */
    hw_write(0x00000100u, 0x89ABCDEFu, 4);
    if (rd32(0x00000100u) != 0x89ABCDEFu) return 10;
    hw_write(0x1000B000u, 0x12345678u, 4);
    if (hw_read(0x1000B000u, 4) != 0x12345678u) return 11;
    if (hw_read(0x1000B001u, 1) != 0x56u) return 14;
    hw_write(0x1000B001u, 0xBBAAu, 2);
    if (hw_read(0x1000B000u, 4) != 0x12BBAA78u) return 15;
    hw_write(0x1000A011u, 0xABu, 1);
    if (hw_read(0x1000A010u, 4) != 0x0000AB00u) return 16;

    /* EE INTC: GS VBLANK raises IRQ2; STAT is W1C and MASK writes toggle bits. */
    {
        const unsigned before = ps2_runtime_get_unmapped_count();
        for (unsigned i = 0; i < 64u; ++i) (void)hw_read(0x12001000u, 4);
        if ((hw_read(0x1000F000u, 4) & 4u) == 0u) return 64;
        hw_write(0x1000F000u, 4u, 4);
        if ((hw_read(0x1000F000u, 4) & 4u) != 0u) return 65;
        hw_write(0x1000F010u, 4u, 4);
        if (hw_read(0x1000F010u, 4) != 4u) return 66;
        hw_write(0x1000F010u, 4u, 4);
        if (hw_read(0x1000F010u, 4) != 0u) return 67;
        if (ps2_runtime_get_unmapped_count() != before) return 68;
    }

    /* EE physical 0x1C000000 window is a direct alias of IOP RAM. */
    {
        u8 *iop_ram = ps2_runtime_iop_ram_test_ptr();
        u32 actual = 0u;
        if (!iop_ram) return 69;
        memset(iop_ram + 4u, 0, sizeof(actual));
        hw_write(0x1C000004u, 0x00001C60u, 4);
        memcpy(&actual, iop_ram + 4u, sizeof(actual));
        if (actual != 0x00001C60u || hw_read(0x1C000004u, 4) != 0x00001C60u)
            return 70;
        hw_write(0x1C000004u, 0u, 4);
        memcpy(&actual, iop_ram + 4u, sizeof(actual));
        if (actual != 0u) return 71;
        puts("EE-to-IOP direct RAM window: PASS");
    }

    /* Scratchpad overrun must be contained, not access outside 16 KiB. */
    hw_write(0x70003FFCu, 0x1122334455667788ull, 8);
    if (hw_read(0x70003FFCu, 8) != 0) return 12;
    hw_write(0x70003FF0u, 0xAABBCCDDEEFF0011ull, 8);
    if (hw_read(0x70003FF0u, 8) != 0xAABBCCDDEEFF0011ull) return 13;

    /* IOP host-file bridge: mounted-root path, read, seek, close, traversal rejection. */
    if (ps2_iop_set_root("./tests/iop") != 0) return 20;
    int fd = ps2_iop_open("cdrom0:DATA.BIN", 0);
    if (fd < 3) return 21;
    char buf[16] = {0};
    if (ps2_iop_read(fd, buf, 5) != 5 || memcmp(buf, "HELLO", 5) != 0) return 22;
    if (ps2_iop_seek(fd, 1, SEEK_SET) != 1) return 23;
    memset(buf, 0, sizeof(buf));
    if (ps2_iop_read(fd, buf, 2) != 2 || memcmp(buf, "EL", 2) != 0) return 24;
    if (ps2_iop_close(fd) != 0) return 25;
    fd = ps2_iop_open("host:WRITE.BIN", 1);
    if (fd < 3 || ps2_iop_write(fd, "SAVE", 4) != 4 || ps2_iop_close(fd) != 0) return 28;
    fd = ps2_iop_open("cdrom0:WRITE.BIN", 0);
    memset(buf, 0, sizeof(buf));
    if (fd < 3 || ps2_iop_read(fd, buf, 4) != 4 || memcmp(buf, "SAVE", 4) != 0 || ps2_iop_close(fd) != 0) return 29;
    remove("./tests/iop/WRITE.BIN");
    if (ps2_iop_open("host:../escape.bin", 0) != -1) return 26;
    if (ps2_pad_read(0) != 0xFFFFu || ps2_pad_read(2) != 0xFFFFu) return 27;

    /* EE syscall numbers from ps2sdk: CreateThread=0x20, StartThread=0x22,
       GetThreadId=0x2f. Creation is parsed; scheduler absence is explicit. */
    wr32(0x200u, 0);             /* status */
    wr32(0x204u, 0x00100000u);   /* func */
    wr32(0x208u, 0x001FF000u);   /* stack */
    wr32(0x20Cu, 0x1000u);       /* stack_size */
    wr32(0x210u, 0x00101000u);   /* gp */
    wr32(0x214u, 10u);           /* priority */
    call_nr(&c, 0x20, 0x200u, 0);
    if ((s32)c.r[2].lo != 1) return 30;
    call_nr(&c, 0x2F, 0, 0);
    if ((s32)c.r[2].lo != 1) return 31;
    call_nr(&c, 0x22, 1, 0x1234u);
    if ((s32)c.r[2].lo != -38) return 32;
    call_nr(&c, 0x21, 1, 0);
    if ((s32)c.r[2].lo != 0) return 33;

    /* PS2SDK startup syscalls: SetupThread(0x3c), SetupHeap(0x3d), EndOfHeap(0x3e). */
    c.r[6].lo = 0x10000u;       /* stack_size */
    c.r[7].lo = 0x12345000u;   /* args pointer */
    c.r[8].lo = 0x00100000u;   /* root_func */
    call_nr(&c, 0x3C, 0u, 0xFFFFFFFFu); /* gp=0, stack=-1 => top of EE RAM */
    if ((u32)c.r[2].lo != PS2_RAM_SIZE) return 38;
    if (ps2_runtime_get_main_stack_pointer() != PS2_RAM_SIZE) return 39;
    if ((u32)c.r[28].lo != 0u) return 43;
    call_nr(&c, 0x2F, 0, 0);
    if ((s32)c.r[2].lo != 1) return 44;

    call_nr(&c, 0x3D, 0x008B9180u, 0xFFFFFFFFu);
    if ((s32)c.r[2].lo != 0) return 45;
    if (ps2_runtime_get_heap_base() != 0x008B9180u) return 46;
    call_nr(&c, 0x3E, 0, 0);
    if ((u32)c.r[2].lo != PS2_RAM_SIZE) return 47;
    call_nr(&c, 0x3D, 0x00300000u, 0x1000u);
    if ((s32)c.r[2].lo != 0) return 48;
    call_nr(&c, 0x3E, 0, 0);
    if ((u32)c.r[2].lo != 0x00301000u) return 49;
    call_nr(&c, 0x3D, 0x04000000u, 0x1000u);
    if ((s32)c.r[2].lo != -22) return 53;

    /* FindAddress (0x83): word scan, KSEG alias normalization, and not-found case. */
    /* User/KUSEG scans begin at 1 MiB; kernel low memory is KSEG-only. */
    wr32(0x104000u, 0x11111111u); wr32(0x104004u, 0x12345678u); wr32(0x104008u, 0x33333333u);
    wr32(0x4000u, 0x11111111u); wr32(0x4004u, 0x12345678u); wr32(0x4008u, 0x33333333u);
    call_nr(&c, 0x83, 0x104000u, 0x10400Cu); c.r[6].lo = 0x12345678u; ps2_syscall(&c);
    if ((u32)c.r[2].lo != 0x104004u) return 34;
    call_nr(&c, 0x83, 0x80004000u, 0x8000400Cu); c.r[6].lo = 0x80123456u; ps2_syscall(&c);
    if ((u32)c.r[2].lo != 0u) return 35; /* target is not a value in this alias table */
    wr32(0x4004u, 0x80123456u);
    call_nr(&c, 0x83, 0x4000u, 0x400Cu); c.r[6].lo = 0x80123456u; ps2_syscall(&c);
    if ((u32)c.r[2].lo != 0u) return 62; /* low physical RAM is not in KUSEG scan window */
    call_nr(&c, 0x83, 0x80004000u, 0x8000400Cu); c.r[6].lo = 0x80123456u; ps2_syscall(&c);
    if ((u32)c.r[2].lo != 0x80004004u) return 36;
    call_nr(&c, 0x83, 0x80004000u, 0x8000400Cu); c.r[6].lo = 0x00123456u; ps2_syscall(&c);
    if ((u32)c.r[2].lo != 0u) return 58; /* FindAddress compares the stored word exactly. */
    call_nr(&c, 0x83, 0x4000u, 0x400Cu); c.r[6].lo = 0xDEADBEEFu; ps2_syscall(&c);
    if ((u32)c.r[2].lo != 0u) return 37;
    /* Fast FindAddress must cross virtual holes without probing MMIO and preserve alias order. */
    wr32(0x00438734u, 0x0011BC90u);
    {
        unsigned before = ps2_runtime_get_unmapped_count();
        u32 found = ps2_find_address(0x00438738u, 0x80080000u, 0x0011BC90u);
        if (found != 0x20438734u) return 54; /* first reachable alias after the start */
        if (ps2_runtime_get_unmapped_count() != before) return 55;
        found = ps2_find_address(0x20438738u, 0x80080000u, 0x0011BC90u);
        if (found != 0x30438734u) return 56; /* accelerated uncached mirror */
        found = ps2_find_address(0x30438738u, 0x80080000u, 0x0011BC90u);
        if (found != 0u) return 57; /* KSEG0 alias is beyond this end bound */
        if (ps2_runtime_get_unmapped_count() != before) return 59;
    }
    /* Accelerated-uncached window must be a true alias for normal memory access. */
    wr32(0x00138734u, 0x11223344u);
    if (rd32(0x30138734u) != 0x11223344u) return 60;
    wr32(0x30138734u, 0x55667788u);
    if (rd32(0x00138734u) != 0x55667788u) return 61;

    /* Basic counting semaphore HLE. */
    wr32(0x300u, 0); wr32(0x304u, 2); wr32(0x308u, 1);
    call_nr(&c, 0x40, 0x300u, 0);
    if ((s32)c.r[2].lo != 1) return 40;
    call_nr(&c, 0x45, 1, 0);
    if ((s32)c.r[2].lo != 0) return 41;
    call_nr(&c, 0x45, 1, 0);
    if ((s32)c.r[2].lo != -38) return 42;

    call_nr(&c, 0x7FFF, 0, 0);
    if ((s32)c.r[2].lo != -38) return 50;
    ps2_unimpl(&c, 0x00100040u, 0xFFFFFFFFu);
    if (ps2_runtime_get_unimplemented_count() != 1) return 51;
    ps2_call(&c, 0xDEADBEEFu);
    if ((s64)c.r[2].lo != -1) return 52;

    puts("Runtime/IOP/MMIO/syscall regression: PASS");
    return 0;
}
