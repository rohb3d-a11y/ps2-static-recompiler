# Unsupported instruction-site analysis

- Report: `re_report.txt`
- Unsupported report entries: **32**
- Unique (PC, word, opcode) sites: **17**

| PC | Instruction word | Primary opcode | Report entries | rs | rt | rd | sa | funct |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `0x0010FEA4` | `0x4A00D839` | `0x12` | 16 | 16 | 0 | 27 | 0 | 57 |
| `0x0013D774` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x0013D8A4` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x0013DA0C` | `0x4A001D38` | `0x12` | 1 | 16 | 0 | 3 | 20 | 56 |
| `0x0013E164` | `0x4A001D38` | `0x12` | 1 | 16 | 0 | 3 | 20 | 56 |
| `0x0013E26C` | `0x4A001D38` | `0x12` | 1 | 16 | 0 | 3 | 20 | 56 |
| `0x0013E55C` | `0x4A001D38` | `0x12` | 1 | 16 | 0 | 3 | 20 | 56 |
| `0x0013E7E0` | `0x4A001D38` | `0x12` | 1 | 16 | 0 | 3 | 20 | 56 |
| `0x0013EC54` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x0013EEDC` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x0013F2F0` | `0x4A000378` | `0x12` | 1 | 16 | 0 | 0 | 13 | 56 |
| `0x0013F694` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x0013F858` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x001403E0` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x00140694` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x00140F90` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |
| `0x001411AC` | `0x4A000138` | `0x12` | 1 | 16 | 0 | 0 | 4 | 56 |

## Opcode totals

- Opcode `0x12`: 32 report entries

## Interpretation

This script reports raw fields only. It does not claim that an unsupported instruction is safe to emulate, nor does it infer microprogram semantics. Repeated report entries at one PC can arise because the same instruction is included in multiple discovered function spans.
