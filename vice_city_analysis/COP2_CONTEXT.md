# COP2 surrounding-instruction analysis

- ELF: `SLUS_205.52`
- Unique COP2 sites: **17**
- Window: **±8** instructions

## VU0 microprogram calls

| EE address | Instruction | Start address |
|---:|---|---:|
| `0x0010FEA4` | VCALLMSR | `CMSAR0` |
| `0x0013D774` | VCALLMS | `0x0020` |
| `0x0013D8A4` | VCALLMS | `0x0020` |
| `0x0013DA0C` | VCALLMS | `0x03A0` |
| `0x0013E164` | VCALLMS | `0x03A0` |
| `0x0013E26C` | VCALLMS | `0x03A0` |
| `0x0013E55C` | VCALLMS | `0x03A0` |
| `0x0013E7E0` | VCALLMS | `0x03A0` |
| `0x0013EC54` | VCALLMS | `0x0020` |
| `0x0013EEDC` | VCALLMS | `0x0020` |
| `0x0013F2F0` | VCALLMS | `0x0068` |
| `0x0013F694` | VCALLMS | `0x0020` |
| `0x0013F858` | VCALLMS | `0x0020` |
| `0x001403E0` | VCALLMS | `0x0020` |
| `0x00140694` | VCALLMS | `0x0020` |
| `0x00140F90` | VCALLMS | `0x0020` |
| `0x001411AC` | VCALLMS | `0x0020` |

> CALLMS decoding follows the VCALLMS immediate field. VCALLMSR obtains its start address from CMSAR0. This is static decoding only; the microprogram memory and execution engine are not yet implemented.

> Disassembly is a lightweight static decoder. Unknown instructions remain raw; this report does not claim VU microprogram semantics.

## Site `0x0010FEA4` (reported word `0x4A00D839`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0010FE84` | `0x30620001` | `andi $v0, $v1, 0x0001` *(delay slot)* |
| `0x0010FE88` | `0x03E00008` | `jr $ra` |
| `0x0010FE8C` | `0x24020003` | `addiu $v0, $zero, 0x0003` *(delay slot)* |
| `0x0010FE90` | `0x03E00008` | `jr $ra` |
| `0x0010FE94` | `0x00021080` | `special/fn0 $v0, $v0, 2` *(delay slot)* |
| `0x0010FE98` | `0x3084FFFF` | `andi $a0, $a0, 0xFFFF` |
| `0x0010FE9C` | `0x48C4D800` | `ctc2 rt=$a0 rd/vf=27` |
| `0x0010FEA0` | `0x03E00008` | `jr $ra` |
| `0x0010FEA4` | `0x4A00D839` | `VCALLMSR microprogram_start_from=CMSAR0` **<-- unsupported site** |
| `0x0010FEA8` | `0x4842D000` | `cfc2 rt=$v0 rd/vf=26` |
| `0x0010FEAC` | `0x03E00008` | `jr $ra` |
| `0x0010FEB0` | `0x3042FFFF` | `andi $v0, $v0, 0xFFFF` *(delay slot)* |
| `0x0010FEB4` | `0x00000000` | `nop` |
| `0x0010FEB8` | `0x27BDFFE0` | `addiu $sp, $sp, 0xFFE0` |
| `0x0010FEBC` | `0xFFB00000` | `sd $s0, 0($sp)` |
| `0x0010FEC0` | `0xFFBF0010` | `sd $ra, 16($sp)` |
| `0x0010FEC4` | `0x0C043F3E` | `jal 0x0010FCF8` |

## Site `0x0013D774` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013D754` | `0x27A70090` | `addiu $a3, $sp, 0x0090` |
| `0x0013D758` | `0x27A200A0` | `addiu $v0, $sp, 0x00A0` |
| `0x0013D75C` | `0xD90C0000` | `op54 $t4, $t0, 0x0000` |
| `0x0013D760` | `0xD8ED0000` | `op54 $t5, $a3, 0x0000` |
| `0x0013D764` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x0013D768` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x0013D76C` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x0013D770` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x0013D774` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x0013D778` | `0x1000004E` | `branch/op4 rs=$zero rt=$zero -> 0x0013D8B4` |
| `0x0013D77C` | `0x0060502D` | `special/fn45 $t2, $v1, $zero` *(delay slot)* |
| `0x0013D780` | `0x24630001` | `addiu $v1, $v1, 0x0001` |
| `0x0013D784` | `0x00000000` | `nop` |
| `0x0013D788` | `0x0069102A` | `slt $v0, $v1, $t1` |
| `0x0013D78C` | `0x1440FFC2` | `branch/op5 rs=$v0 rt=$zero -> 0x0013D698` |
| `0x0013D790` | `0x000310C0` | `special/fn0 $v0, $v1, 3` *(delay slot)* |
| `0x0013D794` | `0x10000047` | `branch/op4 rs=$zero rt=$zero -> 0x0013D8B4` |

## Site `0x0013D8A4` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013D884` | `0x27A70090` | `addiu $a3, $sp, 0x0090` |
| `0x0013D888` | `0x27A200A0` | `addiu $v0, $sp, 0x00A0` |
| `0x0013D88C` | `0xD90C0000` | `op54 $t4, $t0, 0x0000` |
| `0x0013D890` | `0xD8ED0000` | `op54 $t5, $a3, 0x0000` |
| `0x0013D894` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x0013D898` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x0013D89C` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x0013D8A0` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x0013D8A4` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x0013D8A8` | `0x0060502D` | `special/fn45 $t2, $v1, $zero` |
| `0x0013D8AC` | `0x00000000` | `nop` |
| `0x0013D8B0` | `0x24630001` | `addiu $v1, $v1, 0x0001` |
| `0x0013D8B4` | `0x00000000` | `nop` |
| `0x0013D8B8` | `0x8622002C` | `lh $v0, 44($s1)` |
| `0x0013D8BC` | `0x0062102A` | `slt $v0, $v1, $v0` |
| `0x0013D8C0` | `0x1440FFB6` | `branch/op5 rs=$v0 rt=$zero -> 0x0013D79C` |
| `0x0013D8C4` | `0x000310C0` | `special/fn0 $v0, $v1, 3` *(delay slot)* |

## Site `0x0013DA0C` (reported word `0x4A001D38`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013D9EC` | `0x716A1488` | `op28 $t2, $t3, 0x1488` |
| `0x0013D9F0` | `0x7FA20030` | `op31 $v0, $sp, 0x0030` |
| `0x0013D9F4` | `0x27A20000` | `addiu $v0, $sp, 0x0000` |
| `0x0013D9F8` | `0xD98C0000` | `op54 $t4, $t4, 0x0000` |
| `0x0013D9FC` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x0013DA00` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x0013DA04` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x0013DA08` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x0013DA0C` | `0x4A001D38` | `VCALLMS microprogram_start=0x03A0 (encoded_index=0x0074)` **<-- unsupported site** |
| `0x0013DA10` | `0x48420801` | `cfc2 rt=$v0 rd/vf=1` |
| `0x0013DA14` | `0x0002102B` | `sltu $v0, $zero, $v0` |
| `0x0013DA18` | `0x03E00008` | `jr $ra` |
| `0x0013DA1C` | `0x27BD0060` | `addiu $sp, $sp, 0x0060` *(delay slot)* |
| `0x0013DA20` | `0x27BDFC30` | `addiu $sp, $sp, 0xFC30` |
| `0x0013DA24` | `0x3C027000` | `lui $v0, 0x7000` |
| `0x0013DA28` | `0xFFBF0090` | `sd $ra, 144($sp)` |
| `0x0013DA2C` | `0x34421FF0` | `ori $v0, $v0, 0x1FF0` |

## Site `0x0013E164` (reported word `0x4A001D38`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013E144` | `0x7FA202A0` | `op31 $v0, $sp, 0x02A0` |
| `0x0013E148` | `0x27A402B0` | `addiu $a0, $sp, 0x02B0` |
| `0x0013E14C` | `0x27A30270` | `addiu $v1, $sp, 0x0270` |
| `0x0013E150` | `0xD88C0000` | `op54 $t4, $a0, 0x0000` |
| `0x0013E154` | `0xD86E0000` | `op54 $t6, $v1, 0x0000` |
| `0x0013E158` | `0xD86F0010` | `op54 $t7, $v1, 0x0010` |
| `0x0013E15C` | `0xD8700020` | `op54 $s0, $v1, 0x0020` |
| `0x0013E160` | `0xD8710030` | `op54 $s1, $v1, 0x0030` |
| `0x0013E164` | `0x4A001D38` | `VCALLMS microprogram_start=0x03A0 (encoded_index=0x0074)` **<-- unsupported site** |
| `0x0013E168` | `0x10000042` | `branch/op4 rs=$zero rt=$zero -> 0x0013E274` |
| `0x0013E16C` | `0x24100001` | `addiu $s0, $zero, 0x0001` *(delay slot)* |
| `0x0013E170` | `0x8FA501C0` | `lw $a1, 448($sp)` |
| `0x0013E174` | `0x001010C0` | `special/fn0 $v0, $s0, 3` |
| `0x0013E178` | `0x00A26821` | `addu $t5, $a1, $v0` |
| `0x0013E17C` | `0x95A80004` | `lhu $t0, 4($t5)` |
| `0x0013E180` | `0x95A60002` | `lhu $a2, 2($t5)` |
| `0x0013E184` | `0x95A70000` | `lhu $a3, 0($t5)` |

## Site `0x0013E26C` (reported word `0x4A001D38`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013E24C` | `0x26D60001` | `addiu $s6, $s6, 0x0001` |
| `0x0013E250` | `0x00451021` | `addu $v0, $v0, $a1` |
| `0x0013E254` | `0xAC460000` | `sw $a2, 0($v0)` |
| `0x0013E258` | `0xD88C0000` | `op54 $t4, $a0, 0x0000` |
| `0x0013E25C` | `0xD86E0000` | `op54 $t6, $v1, 0x0000` |
| `0x0013E260` | `0xD86F0010` | `op54 $t7, $v1, 0x0010` |
| `0x0013E264` | `0xD8700020` | `op54 $s0, $v1, 0x0020` |
| `0x0013E268` | `0xD8710030` | `op54 $s1, $v1, 0x0030` |
| `0x0013E26C` | `0x4A001D38` | `VCALLMS microprogram_start=0x03A0 (encoded_index=0x0074)` **<-- unsupported site** |
| `0x0013E270` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x0013E274` | `0x00000000` | `nop` |
| `0x0013E278` | `0x87C5002C` | `lh $a1, 44($fp)` |
| `0x0013E27C` | `0x0205102A` | `slt $v0, $s0, $a1` |
| `0x0013E280` | `0x1440FFBB` | `branch/op5 rs=$v0 rt=$zero -> 0x0013E170` |
| `0x0013E284` | `0x00000000` | `nop` *(delay slot)* |
| `0x0013E288` | `0x48420801` | `cfc2 rt=$v0 rd/vf=1` |
| `0x0013E28C` | `0x10400007` | `branch/op4 rs=$v0 rt=$zero -> 0x0013E2AC` |

## Site `0x0013E55C` (reported word `0x4A001D38`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013E53C` | `0x7FA202A0` | `op31 $v0, $sp, 0x02A0` |
| `0x0013E540` | `0x27AF0270` | `addiu $t7, $sp, 0x0270` |
| `0x0013E544` | `0x8FA201F0` | `lw $v0, 496($sp)` |
| `0x0013E548` | `0xD84C0000` | `op54 $t4, $v0, 0x0000` |
| `0x0013E54C` | `0xD9EE0000` | `op54 $t6, $t7, 0x0000` |
| `0x0013E550` | `0xD9EF0010` | `op54 $t7, $t7, 0x0010` |
| `0x0013E554` | `0xD9F00020` | `op54 $s0, $t7, 0x0020` |
| `0x0013E558` | `0xD9F10030` | `op54 $s1, $t7, 0x0030` |
| `0x0013E55C` | `0x4A001D38` | `VCALLMS microprogram_start=0x03A0 (encoded_index=0x0074)` **<-- unsupported site** |
| `0x0013E560` | `0x00131040` | `special/fn0 $v0, $s3, 1` |
| `0x0013E564` | `0x26A90020` | `addiu $t1, $s5, 0x0020` |
| `0x0013E568` | `0x00531821` | `addu $v1, $v0, $s3` |
| `0x0013E56C` | `0x26AA0018` | `addiu $t2, $s5, 0x0018` |
| `0x0013E570` | `0x00034100` | `special/fn0 $t0, $v1, 4` |
| `0x0013E574` | `0x26A20024` | `addiu $v0, $s5, 0x0024` |
| `0x0013E578` | `0x0128C821` | `addu $t9, $t1, $t0` |
| `0x0013E57C` | `0x00483821` | `addu $a3, $v0, $t0` |

## Site `0x0013E7E0` (reported word `0x4A001D38`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013E7C0` | `0x64080001` | `op25 $t0, $zero, 0x0001` |
| `0x0013E7C4` | `0xA3A80140` | `sb $t0, 320($sp)` |
| `0x0013E7C8` | `0x8FA801F0` | `lw $t0, 496($sp)` |
| `0x0013E7CC` | `0xD90C0000` | `op54 $t4, $t0, 0x0000` |
| `0x0013E7D0` | `0xD9EE0000` | `op54 $t6, $t7, 0x0000` |
| `0x0013E7D4` | `0xD9EF0010` | `op54 $t7, $t7, 0x0010` |
| `0x0013E7D8` | `0xD9F00020` | `op54 $s0, $t7, 0x0020` |
| `0x0013E7DC` | `0xD9F10030` | `op54 $s1, $t7, 0x0030` |
| `0x0013E7E0` | `0x4A001D38` | `VCALLMS microprogram_start=0x03A0 (encoded_index=0x0074)` **<-- unsupported site** |
| `0x0013E7E4` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x0013E7E8` | `0x0216402A` | `slt $t0, $s0, $s6` |
| `0x0013E7EC` | `0x1500FF79` | `branch/op5 rs=$t0 rt=$zero -> 0x0013E5D4` |
| `0x0013E7F0` | `0x00000000` | `nop` *(delay slot)* |
| `0x0013E7F4` | `0x27A402F0` | `addiu $a0, $sp, 0x02F0` |
| `0x0013E7F8` | `0x27A302E0` | `addiu $v1, $sp, 0x02E0` |
| `0x0013E7FC` | `0x27A203C4` | `addiu $v0, $sp, 0x03C4` |
| `0x0013E800` | `0x48450801` | `cfc2 rt=$a1 rd/vf=1` |

## Site `0x0013EC54` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013EC34` | `0x8FA20200` | `lw $v0, 512($sp)` |
| `0x0013EC38` | `0x24550010` | `addiu $s5, $v0, 0x0010` |
| `0x0013EC3C` | `0xD84C0000` | `op54 $t4, $v0, 0x0000` |
| `0x0013EC40` | `0xDAAD0000` | `op54 $t5, $s5, 0x0000` |
| `0x0013EC44` | `0xD9EE0000` | `op54 $t6, $t7, 0x0000` |
| `0x0013EC48` | `0xD9EF0010` | `op54 $t7, $t7, 0x0010` |
| `0x0013EC4C` | `0xD9F00020` | `op54 $s0, $t7, 0x0020` |
| `0x0013EC50` | `0xD9F10030` | `op54 $s1, $t7, 0x0030` |
| `0x0013EC54` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x0013EC58` | `0x8FA2024C` | `lw $v0, 588($sp)` |
| `0x0013EC5C` | `0x00111880` | `special/fn0 $v1, $s1, 2` |
| `0x0013EC60` | `0x24100001` | `addiu $s0, $zero, 0x0001` |
| `0x0013EC64` | `0x26890018` | `addiu $t1, $s4, 0x0018` |
| `0x0013EC68` | `0x26840004` | `addiu $a0, $s4, 0x0004` |
| `0x0013EC6C` | `0x268A0020` | `addiu $t2, $s4, 0x0020` |
| `0x0013EC70` | `0x7FB000D0` | `op31 $s0, $sp, 0x00D0` |
| `0x0013EC74` | `0x00433821` | `addu $a3, $v0, $v1` |

## Site `0x0013EEDC` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013EEBC` | `0x00000000` | `nop` |
| `0x0013EEC0` | `0x8FA80200` | `lw $t0, 512($sp)` |
| `0x0013EEC4` | `0xD90C0000` | `op54 $t4, $t0, 0x0000` |
| `0x0013EEC8` | `0xDAAD0000` | `op54 $t5, $s5, 0x0000` |
| `0x0013EECC` | `0xD9EE0000` | `op54 $t6, $t7, 0x0000` |
| `0x0013EED0` | `0xD9EF0010` | `op54 $t7, $t7, 0x0010` |
| `0x0013EED4` | `0xD9F00020` | `op54 $s0, $t7, 0x0020` |
| `0x0013EED8` | `0xD9F10030` | `op54 $s1, $t7, 0x0030` |
| `0x0013EEDC` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x0013EEE0` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x0013EEE4` | `0x00000000` | `nop` |
| `0x0013EEE8` | `0x0216402A` | `slt $t0, $s0, $s6` |
| `0x0013EEEC` | `0x1500FF7B` | `branch/op5 rs=$t0 rt=$zero -> 0x0013ECDC` |
| `0x0013EEF0` | `0x00000000` | `nop` *(delay slot)* |
| `0x0013EEF4` | `0x27A40330` | `addiu $a0, $sp, 0x0330` |
| `0x0013EEF8` | `0x27A30320` | `addiu $v1, $sp, 0x0320` |
| `0x0013EEFC` | `0x27A203CC` | `addiu $v0, $sp, 0x03CC` |

## Site `0x0013F2F0` (reported word `0x4A000378`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013F2D0` | `0x4600081C` | `op17 $zero, $s0, 0x081C` |
| `0x0013F2D4` | `0xE7A0005C` | `op57 $zero, $sp, 0x005C` |
| `0x0013F2D8` | `0xD8CC0000` | `op54 $t4, $a2, 0x0000` |
| `0x0013F2DC` | `0xD8AD0000` | `op54 $t5, $a1, 0x0000` |
| `0x0013F2E0` | `0xDA0E0000` | `op54 $t6, $s0, 0x0000` |
| `0x0013F2E4` | `0xD88F0000` | `op54 $t7, $a0, 0x0000` |
| `0x0013F2E8` | `0xD8500000` | `op54 $s0, $v0, 0x0000` |
| `0x0013F2EC` | `0xD8710000` | `op54 $s1, $v1, 0x0000` |
| `0x0013F2F0` | `0x4A000378` | `VCALLMS microprogram_start=0x0068 (encoded_index=0x000D)` **<-- unsupported site** |
| `0x0013F2F4` | `0x27A40060` | `addiu $a0, $sp, 0x0060` |
| `0x0013F2F8` | `0x27A2011C` | `addiu $v0, $sp, 0x011C` |
| `0x0013F2FC` | `0x48450801` | `cfc2 rt=$a1 rd/vf=1` |
| `0x0013F300` | `0xF8810000` | `op62 $at, $a0, 0x0000` |
| `0x0013F304` | `0xF8620000` | `op62 $v0, $v1, 0x0000` |
| `0x0013F308` | `0x482C1800` | `qmfc2 rt=$t4 rd/vf=3` |
| `0x0013F30C` | `0x10A0000F` | `branch/op4 rs=$a1 rt=$zero -> 0x0013F34C` |
| `0x0013F310` | `0xAC4C0000` | `sw $t4, 0($v0)` *(delay slot)* |

## Site `0x0013F694` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013F674` | `0x27A70100` | `addiu $a3, $sp, 0x0100` |
| `0x0013F678` | `0x27A20110` | `addiu $v0, $sp, 0x0110` |
| `0x0013F67C` | `0xD90C0000` | `op54 $t4, $t0, 0x0000` |
| `0x0013F680` | `0xD8ED0000` | `op54 $t5, $a3, 0x0000` |
| `0x0013F684` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x0013F688` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x0013F68C` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x0013F690` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x0013F694` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x0013F698` | `0x100000BD` | `branch/op4 rs=$zero rt=$zero -> 0x0013F990` |
| `0x0013F69C` | `0x00000000` | `nop` *(delay slot)* |
| `0x0013F6A0` | `0x0002143C` | `special/fn60 $v0, $zero, $v0` |
| `0x0013F6A4` | `0x0002143F` | `special/fn63 $v0, $zero, $v0` |
| `0x0013F6A8` | `0x0202102A` | `slt $v0, $s0, $v0` |
| `0x0013F6AC` | `0x1440FFC4` | `branch/op5 rs=$v0 rt=$zero -> 0x0013F5C0` |
| `0x0013F6B0` | `0x00000000` | `nop` *(delay slot)* |
| `0x0013F6B4` | `0x100000B6` | `branch/op4 rs=$zero rt=$zero -> 0x0013F990` |

## Site `0x0013F858` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0013F838` | `0x27A90100` | `addiu $t1, $sp, 0x0100` |
| `0x0013F83C` | `0x27A80110` | `addiu $t0, $sp, 0x0110` |
| `0x0013F840` | `0xD94C0000` | `op54 $t4, $t2, 0x0000` |
| `0x0013F844` | `0xD92D0000` | `op54 $t5, $t1, 0x0000` |
| `0x0013F848` | `0xD90E0000` | `op54 $t6, $t0, 0x0000` |
| `0x0013F84C` | `0xD90F0010` | `op54 $t7, $t0, 0x0010` |
| `0x0013F850` | `0xD9100020` | `op54 $s0, $t0, 0x0020` |
| `0x0013F854` | `0xD9110030` | `op54 $s1, $t0, 0x0030` |
| `0x0013F858` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x0013F85C` | `0x10400049` | `branch/op4 rs=$v0 rt=$zero -> 0x0013F984` |
| `0x0013F860` | `0x00000000` | `nop` *(delay slot)* |
| `0x0013F864` | `0x94C90000` | `lhu $t1, 0($a2)` |
| `0x0013F868` | `0x3C023C00` | `lui $v0, 0x3C00` |
| `0x0013F86C` | `0x44820800` | `op17 $v0, $a0, 0x0800` |
| `0x0013F870` | `0x24020001` | `addiu $v0, $zero, 0x0001` |
| `0x0013F874` | `0x00094040` | `special/fn0 $t0, $t1, 1` |
| `0x0013F878` | `0x01094021` | `addu $t0, $t0, $t1` |

## Site `0x001403E0` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x001403C0` | `0x27A300D0` | `addiu $v1, $sp, 0x00D0` |
| `0x001403C4` | `0x27A200E0` | `addiu $v0, $sp, 0x00E0` |
| `0x001403C8` | `0xD88C0000` | `op54 $t4, $a0, 0x0000` |
| `0x001403CC` | `0xD86D0000` | `op54 $t5, $v1, 0x0000` |
| `0x001403D0` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x001403D4` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x001403D8` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x001403DC` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x001403E0` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x001403E4` | `0x100000AF` | `branch/op4 rs=$zero rt=$zero -> 0x001406A4` |
| `0x001403E8` | `0x0180682D` | `special/fn45 $t5, $t4, $zero` *(delay slot)* |
| `0x001403EC` | `0x00000000` | `nop` |
| `0x001403F0` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x001403F4` | `0x00000000` | `nop` |
| `0x001403F8` | `0x0204402A` | `slt $t0, $s0, $a0` |
| `0x001403FC` | `0x1500FF8C` | `branch/op5 rs=$t0 rt=$zero -> 0x00140230` |
| `0x00140400` | `0x001040C0` | `special/fn0 $t0, $s0, 3` *(delay slot)* |

## Site `0x00140694` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x00140674` | `0x27A400D0` | `addiu $a0, $sp, 0x00D0` |
| `0x00140678` | `0x27A300E0` | `addiu $v1, $sp, 0x00E0` |
| `0x0014067C` | `0xD90C0000` | `op54 $t4, $t0, 0x0000` |
| `0x00140680` | `0xD88D0000` | `op54 $t5, $a0, 0x0000` |
| `0x00140684` | `0xD86E0000` | `op54 $t6, $v1, 0x0000` |
| `0x00140688` | `0xD86F0010` | `op54 $t7, $v1, 0x0010` |
| `0x0014068C` | `0xD8700020` | `op54 $s0, $v1, 0x0020` |
| `0x00140690` | `0xD8710030` | `op54 $s1, $v1, 0x0030` |
| `0x00140694` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x00140698` | `0x0040682D` | `special/fn45 $t5, $v0, $zero` |
| `0x0014069C` | `0x00000000` | `nop` |
| `0x001406A0` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x001406A4` | `0x00000000` | `nop` |
| `0x001406A8` | `0x86A2002C` | `lh $v0, 44($s5)` |
| `0x001406AC` | `0x0202102A` | `slt $v0, $s0, $v0` |
| `0x001406B0` | `0x1440FF56` | `branch/op5 rs=$v0 rt=$zero -> 0x0014040C` |
| `0x001406B4` | `0x001010C0` | `special/fn0 $v0, $s0, 3` *(delay slot)* |

## Site `0x00140F90` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x00140F70` | `0x27A600B0` | `addiu $a2, $sp, 0x00B0` |
| `0x00140F74` | `0x27A200C0` | `addiu $v0, $sp, 0x00C0` |
| `0x00140F78` | `0xD8EC0000` | `op54 $t4, $a3, 0x0000` |
| `0x00140F7C` | `0xD8CD0000` | `op54 $t5, $a2, 0x0000` |
| `0x00140F80` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x00140F84` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x00140F88` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x00140F8C` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x00140F90` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x00140F94` | `0x10000089` | `branch/op4 rs=$zero rt=$zero -> 0x001411BC` |
| `0x00140F98` | `0x0200102D` | `special/fn45 $v0, $s0, $zero` *(delay slot)* |
| `0x00140F9C` | `0x00000000` | `nop` |
| `0x00140FA0` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x00140FA4` | `0x00000000` | `nop` |
| `0x00140FA8` | `0x020C302A` | `slt $a2, $s0, $t4` |
| `0x00140FAC` | `0x14C0FF8C` | `branch/op5 rs=$a2 rt=$zero -> 0x00140DE0` |
| `0x00140FB0` | `0x001030C0` | `special/fn0 $a2, $s0, 3` *(delay slot)* |

## Site `0x001411AC` (reported word `0x4A000138`)

| Address | Word | Disassembly |
|---:|---:|---|
| `0x0014118C` | `0x27A600B0` | `addiu $a2, $sp, 0x00B0` |
| `0x00141190` | `0x27A200C0` | `addiu $v0, $sp, 0x00C0` |
| `0x00141194` | `0xD8EC0000` | `op54 $t4, $a3, 0x0000` |
| `0x00141198` | `0xD8CD0000` | `op54 $t5, $a2, 0x0000` |
| `0x0014119C` | `0xD84E0000` | `op54 $t6, $v0, 0x0000` |
| `0x001411A0` | `0xD84F0010` | `op54 $t7, $v0, 0x0010` |
| `0x001411A4` | `0xD8500020` | `op54 $s0, $v0, 0x0020` |
| `0x001411A8` | `0xD8510030` | `op54 $s1, $v0, 0x0030` |
| `0x001411AC` | `0x4A000138` | `VCALLMS microprogram_start=0x0020 (encoded_index=0x0004)` **<-- unsupported site** |
| `0x001411B0` | `0x0200102D` | `special/fn45 $v0, $s0, $zero` |
| `0x001411B4` | `0x00000000` | `nop` |
| `0x001411B8` | `0x26100001` | `addiu $s0, $s0, 0x0001` |
| `0x001411BC` | `0x00000000` | `nop` |
| `0x001411C0` | `0x8666002C` | `lh $a2, 44($s3)` |
| `0x001411C4` | `0x0206302A` | `slt $a2, $s0, $a2` |
| `0x001411C8` | `0x14C0FF7C` | `branch/op5 rs=$a2 rt=$zero -> 0x00140FBC` |
| `0x001411CC` | `0x001030C0` | `special/fn0 $a2, $s0, 3` *(delay slot)* |

