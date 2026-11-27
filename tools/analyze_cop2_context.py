#!/usr/bin/env python3
"""Extract bounded MIPS instruction windows around unsupported COP2 sites in an ELF."""
from __future__ import annotations
import argparse, pathlib, re, struct

PATTERN = re.compile(r"\[UNIMPL\].*?at (0x[0-9A-Fa-f]+) word=(0x[0-9A-Fa-f]+) \(op=0x([0-9A-Fa-f]+)\)")
REGS = ['$zero','$at','$v0','$v1','$a0','$a1','$a2','$a3','$t0','$t1','$t2','$t3','$t4','$t5','$t6','$t7','$s0','$s1','$s2','$s3','$s4','$s5','$s6','$s7','$t8','$t9','$k0','$k1','$gp','$sp','$fp','$ra']

def decode(w: int, pc: int) -> str:
    op=w>>26; rs=(w>>21)&31; rt=(w>>16)&31; rd=(w>>11)&31; sa=(w>>6)&31; fn=w&63; imm=w&0xffff
    if w == 0: return 'nop'
    if op == 0:
        names={8:'jr',9:'jalr',12:'syscall',13:'break',16:'mfhi',17:'mthi',18:'mflo',19:'mtlo',24:'mult',25:'multu',26:'div',27:'divu',32:'add',33:'addu',34:'sub',35:'subu',36:'and',37:'or',38:'xor',39:'nor',42:'slt',43:'sltu'}
        n=names.get(fn, f'special/fn{fn}')
        if fn in (0,2,3,4,6,7): return f'{n} {REGS[rd]}, {REGS[rt]}, {sa}'
        if fn in (8,9): return f'{n} {REGS[rs]}' + (f', {REGS[rd]}' if fn==9 else '')
        if fn in (12,13): return n
        if fn in (16,18): return f'{n} {REGS[rd]}'
        if fn in (17,19): return f'{n} {REGS[rs]}'
        return f'{n} {REGS[rd]}, {REGS[rs]}, {REGS[rt]}'
    if op in (2,3): return f"{'j' if op==2 else 'jal'} 0x{(((pc+4)&0xf0000000)|((w&0x03ffffff)<<2)):08X}"
    if op in (4,5,6,7,1): return f'branch/op{op} rs={REGS[rs]} rt={REGS[rt]} -> 0x{(pc+4+((imm if imm<0x8000 else imm-0x10000)<<2))&0xffffffff:08X}'
    if op == 18:
        names={1:'qmfc2',2:'cfc2',5:'qmtc2',6:'ctc2'}
        if rs in names: return f'{names[rs]} rt={REGS[rt]} rd/vf={rd}'
        if rs == 16 and fn == 56:
            target = ((w >> 6) & 0x7FFF) * 8
            return f'VCALLMS microprogram_start=0x{target:04X} (encoded_index=0x{((w >> 6) & 0x7FFF):04X})'
        if rs == 16 and fn == 57:
            return 'VCALLMSR microprogram_start_from=CMSAR0'
        if rs>=16:
            vf_fn=w&63; vu_idx=(w&3)|((w>>4)&0x7c)
            return f'COP2-macro rs={rs} vf_fn={vf_fn} vu_index={vu_idx} raw_fields(rs={rs},rt={rt},rd={rd},sa={sa},fn={fn})'
        return f'COP2 rs={rs} rt={rt} rd={rd} raw'
    imm_signed=imm if imm<0x8000 else imm-0x10000
    names={8:'addi',9:'addiu',10:'slti',11:'sltiu',12:'andi',13:'ori',14:'xori',15:'lui',32:'lb',33:'lh',34:'lwl',35:'lw',36:'lbu',37:'lhu',38:'lwr',39:'lwu',40:'sb',41:'sh',42:'swl',43:'sw',46:'swr',55:'ld',63:'sd'}
    n=names.get(op, f'op{op}')
    if op==15: return f'{n} {REGS[rt]}, 0x{imm:04X}'
    return f'{n} {REGS[rt]}, {imm_signed}({REGS[rs]})' if op in (32,33,34,35,36,37,38,39,40,41,42,43,46,55,63) else f'{n} {REGS[rt]}, {REGS[rs]}, 0x{imm:04X}'

def load_segments(path: pathlib.Path):
    b=path.read_bytes()
    if len(b)<52 or b[:4]!=b'\x7fELF' or b[4]!=1 or b[5]!=1: raise ValueError('expected ELF32 little-endian')
    phoff=struct.unpack_from('<I',b,28)[0]; entsz=struct.unpack_from('<H',b,42)[0]; count=struct.unpack_from('<H',b,44)[0]
    seg=[]
    for i in range(count):
        p=phoff+i*entsz
        typ,off,vaddr,paddr,filesz,memsz,flags,align=struct.unpack_from('<8I',b,p)
        if typ==1 and filesz: seg.append((vaddr, vaddr+filesz, off, b))
    return seg

def word_at(segments, addr):
    for start,end,off,b in segments:
        if start <= addr and addr+4 <= end and (addr-start)%4==0:
            return struct.unpack_from('<I',b,off+addr-start)[0]
    return None

def main():
    ap=argparse.ArgumentParser(description=__doc__); ap.add_argument('elf',type=pathlib.Path); ap.add_argument('report',type=pathlib.Path); ap.add_argument('-r','--radius',type=int,default=8); ap.add_argument('-o','--output',type=pathlib.Path); a=ap.parse_args()
    seg=load_segments(a.elf); sites={}
    for line in a.report.read_text(errors='replace').splitlines():
        m=PATTERN.search(line)
        if m:
            pc,w,op=(int(x,16) for x in m.groups())
            if op==0x12: sites[pc]=w
    calls=[]
    for pc, word in sorted(sites.items()):
        if ((word >> 26) & 63) == 18 and ((word >> 21) & 31) == 16:
            fn = word & 63
            if fn == 56: calls.append((pc, 'VCALLMS', ((word >> 6) & 0x7FFF) * 8))
            elif fn == 57: calls.append((pc, 'VCALLMSR', None))
    out=[f'# COP2 surrounding-instruction analysis','',f'- ELF: `{a.elf.name}`',f'- Unique COP2 sites: **{len(sites)}**',f'- Window: **±{a.radius}** instructions','', '## VU0 microprogram calls', '', '| EE address | Instruction | Start address |', '|---:|---|---:|']
    for pc, kind, target in calls:
        shown = 'CMSAR0' if target is None else f'0x{target:04X}'
        out.append(f'| `0x{pc:08X}` | {kind} | `{shown}` |')
    out += ['', '> CALLMS decoding follows the VCALLMS immediate field. VCALLMSR obtains its start address from CMSAR0. This is static decoding only; the microprogram memory and execution engine are not yet implemented.', '', '> Disassembly is a lightweight static decoder. Unknown instructions remain raw; this report does not claim VU microprogram semantics.','']
    for pc, expected in sorted(sites.items()):
        out += [f'## Site `0x{pc:08X}` (reported word `0x{expected:08X}`)','', '| Address | Word | Disassembly |','|---:|---:|---|']
        for delta in range(-a.radius,a.radius+1):
            addr=pc+delta*4; w=word_at(seg,addr)
            if w is None: continue
            prev=word_at(seg, addr-4) if addr >= 4 else None
            prev_op=(prev >> 26) if prev is not None else -1
            prev_fn=(prev & 63) if prev is not None and prev_op==0 else -1
            is_delay=(prev_op in (1,2,3,4,5,6,7) or (prev_op==0 and prev_fn in (8,9)))
            mark=' **<-- unsupported site**' if addr==pc else (' *(delay slot)*' if is_delay else '')
            out.append(f'| `0x{addr:08X}` | `0x{w:08X}` | `{decode(w,addr)}`{mark} |')
        out.append('')
    result='\n'.join(out)+'\n'
    if a.output: a.output.write_text(result)
    else: print(result,end='')
if __name__=='__main__': main()
