#!/usr/bin/env python3
import struct
import sys

path = sys.argv[1] if len(sys.argv) > 1 else "SLUS_205.52"
targets = [0x00113274, 0x0011BC90, 0x0011BCD4, 0x0011C2A8, 0x0011B410, 0x00438F10, 0x004380D8, 0x004B1600, 0x00346020, 0x80076000, 0x80075000, 0x00439620, 0x00439640, 0x00439650, 0x00115184, 0x001151D8]
data = open(path, "rb").read()
if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
    raise SystemExit("expected ELF32 little-endian input")
eh = struct.unpack_from("<16sHHIIIIIHHHHHH", data, 0)
phoff, phentsize, phnum = eh[5], eh[9], eh[10]
segments = []
for i in range(phnum):
    p = struct.unpack_from("<IIIIIIII", data, phoff + i * phentsize)
    p_type, p_offset, p_vaddr, _, p_filesz, p_memsz, p_flags, p_align = p
    if p_type == 1:
        segments.append((p_vaddr, p_vaddr + p_filesz, p_offset))

def va_to_off(va):
    for lo, hi, off in segments:
        if lo <= va and va + 4 <= hi:
            return off + va - lo
    return None

names = ["zero","at","v0","v1","a0","a1","a2","a3","t0","t1","t2","t3","t4","t5","t6","t7","s0","s1","s2","s3","s4","s5","s6","s7","t8","t9","k0","k1","gp","sp","fp","ra"]
def reg(n): return "$" + names[n]
def dis(w, pc):
    op=w>>26; rs=(w>>21)&31; rt=(w>>16)&31; rd=(w>>11)&31; sa=(w>>6)&31; fn=w&63
    imm=w&0xffff; simm=imm if imm<0x8000 else imm-0x10000
    if op==0:
        m={0:"sll",2:"srl",3:"sra",8:"jr",9:"jalr",12:"syscall",13:"break",33:"addu",35:"subu",36:"and",37:"or",38:"xor",42:"slt",43:"sltu"}
        if fn in (8,): return f"jr {reg(rs)}"
        if fn==9: return f"jalr {reg(rd)},{reg(rs)}"
        if fn in (12,13): return "syscall" if fn==12 else "break"
        if fn in (0,2,3): return f"{m[fn]} {reg(rd)},{reg(rt)},{sa}"
        if fn in m: return f"{m[fn]} {reg(rd)},{reg(rs)},{reg(rt)}"
    m={2:"j",3:"jal",4:"beq",5:"bne",6:"blez",7:"bgtz",8:"addi",9:"addiu",10:"slti",11:"sltiu",12:"andi",13:"ori",14:"xori",15:"lui",32:"lb",33:"lh",35:"lw",36:"lbu",37:"lhu",40:"sb",41:"sh",43:"sw"}
    if op in (2,3): return f"{m[op]} 0x{(((pc+4)&0xf0000000)|((w&0x03ffffff)<<2)):08X}"
    if op in (4,5,6,7): return f"{m[op]} {reg(rs)},{reg(rt) if op in (4,5) else ''},0x{(pc+4+(simm<<2))&0xffffffff:08X}"
    if op==15: return f"lui {reg(rt)},0x{imm:04X}"
    if op in m:
        if op in (12,13,14,10,11,8,9): return f"{m[op]} {reg(rt)},{reg(rs)},0x{imm:04X} ({simm})"
        return f"{m[op]} {reg(rt)},{simm}({reg(rs)})"
    return f".word 0x{w:08X}"

def dump(center, before=24, after=24):
    print(f"\n=== MIPS window around 0x{center:08X} ===")
    for pc in range(center-before*4, center+(after+1)*4, 4):
        off=va_to_off(pc)
        if off is None:
            print(f"0x{pc:08X}: <not file-backed>")
            continue
        w=struct.unpack_from("<I", data, off)[0]
        mark=">>" if pc==center else "  "
        print(f"{mark} 0x{pc:08X}: {w:08X}  {dis(w,pc)}")
for t in targets:
    dump(t, before=48, after=48)

# Find every direct JAL that enters the syscall-0x83 wrapper at 0x0011BCD0.
print("\\n=== Direct callers of the FindAddress syscall wrapper ===")
seen = set()
for lo, hi, file_off in segments:
    for pc in range(lo, hi - 3, 4):
        off = file_off + pc - lo
        word = struct.unpack_from("<I", data, off)[0]
        if (word >> 26) != 3:
            continue
        target = (((pc + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)) & 0xFFFFFFFF
        if target == 0x0011BCD0 and pc not in seen:
            seen.add(pc)
            print(f"JAL caller at 0x{pc:08X}")
            dump(pc, before=32, after=64)
