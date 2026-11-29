#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include <deque>
#include <unordered_set>
#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

using u8  = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8  = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;

static s64 sx(u32 v, int bits) {
    u32 sign_bit = 1u << (bits - 1);
    u32 mask = (bits == 32) ? 0xFFFFFFFFu : ((1u << bits) - 1u);
    v &= mask;
    if (v & sign_bit) {
        u64 ext = (~0ULL) << bits;
        return (s64)((u64)v | ext);
    }
    return (s64)v;
}

static std::string R(int n) { return "c->r[" + std::to_string(n) + "].lo"; }
static std::string F(int n) { return "c->f[" + std::to_string(n) + "]"; }

static std::string fname(u32 addr) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "func_%08X", addr);
    return buf;
}

static std::string hex32(u32 v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return buf;
}

// --------------------------------------------------------------------- ELF
struct ElfSeg {
    u32 va = 0;
    u32 memsz = 0;
    u32 flags = 0; // PF_X = 1, PF_W = 2, PF_R = 4
    std::vector<u8> data;
    bool is_exec() const { return (flags & 1u) != 0; }
};

struct ExtractedString {
    u32 addr = 0;
    std::string text;
};

class Elf {
public:
    u32 entry = 0;
    std::vector<ElfSeg> segs; // all PT_LOAD segments (code + rodata + data)
    std::map<u32, std::string> symbols;
    std::vector<ExtractedString> strings;

    explicit Elf(const std::string& path) {
        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f) { std::cerr << "error: cannot open ELF: " << path << "\n"; std::exit(1); }
        std::streamsize sz = f.tellg();
        if (sz < 52) { std::cerr << "error: file too small\n"; std::exit(1); }
        f.seekg(0, std::ios::beg);
        std::vector<u8> d((size_t)sz);
        if (!f.read(reinterpret_cast<char*>(d.data()), sz)) { std::cerr << "error: read failed\n"; std::exit(1); }

        if (d[0] != 0x7F || d[1] != 'E' || d[2] != 'L' || d[3] != 'F' || d[4] != 1 || d[5] != 1) {
            std::cerr << "error: need a 32-bit little-endian ELF\n";
            std::exit(1);
        }

        auto rd16 = [&](size_t off) -> u16 { u16 v = 0; std::memcpy(&v, d.data() + off, 2); return v; };
        auto rd32 = [&](size_t off) -> u32 { u32 v = 0; std::memcpy(&v, d.data() + off, 4); return v; };

        u16 machine   = rd16(18);
        entry         = rd32(24);
        u32 phoff     = rd32(28);
        u32 shoff     = rd32(32);
        u16 phentsize = rd16(42);
        u16 phnum     = rd16(44);
        u16 shentsize = rd16(46);
        u16 shnum     = rd16(48);

        if (machine != 8) {
            std::cerr << "error: not a MIPS ELF (machine=" << machine << ")\n";
            std::exit(1);
        }
        if (phnum != 0 && (phentsize < 32 || (u64)phoff + (u64)phentsize * phnum > d.size())) {
            std::cerr << "error: invalid ELF program-header table\n";
            std::exit(1);
        }
        if (shnum != 0 && (shentsize < 40 || (u64)shoff + (u64)shentsize * shnum > d.size())) {
            std::cerr << "error: invalid ELF section-header table\n";
            std::exit(1);
        }

        for (u16 i = 0; i < phnum; ++i) {
            size_t base = (size_t)phoff + (size_t)i * phentsize;
            if (base + 32 > d.size()) break;
            u32 t     = rd32(base + 0);
            u32 off   = rd32(base + 4);
            u32 va    = rd32(base + 8);
            u32 fsz   = rd32(base + 16);
            u32 msz   = rd32(base + 20);
            u32 fl    = rd32(base + 24);
            if (t == 1u) {
                if ((u64)off + fsz > d.size() || msz < fsz || (u64)va + msz > 0x100000000ULL) {
                    std::cerr << "error: invalid PT_LOAD segment bounds\n";
                    std::exit(1);
                }
                ElfSeg seg;
                seg.va = va;
                seg.memsz = msz;
                seg.flags = fl;
                seg.data.assign(d.begin() + off, d.begin() + off + fsz);
                if (seg.memsz > seg.data.size()) {
                    seg.data.resize(seg.memsz, 0);
                }
                extract_strings(va, seg.data);
                segs.push_back(std::move(seg));
            }
        }

        if (shoff && shnum && shentsize >= 40) {
            for (u16 i = 0; i < shnum; ++i) {
                size_t sbase = (size_t)shoff + (size_t)i * shentsize;
                if (sbase + 40 > d.size()) break;
                u32 typ = rd32(sbase + 4), off = rd32(sbase + 16), size = rd32(sbase + 20), link = rd32(sbase + 24);
                if (typ == 2 && link < shnum) {
                    size_t lbase = (size_t)shoff + (size_t)link * shentsize;
                    if (lbase + 20 > d.size()) continue;
                    u32 stroff = rd32(lbase + 16);
                    for (u32 j = 0; j + 16 <= size; j += 16) {
                        size_t sym_off = (size_t)off + j;
                        if (sym_off + 16 > d.size()) break;
                        u32 name_off = rd32(sym_off + 0), val = rd32(sym_off + 4);
                        u8 info = d[sym_off + 12];
                        if ((info & 15) == 2 && val != 0 && (size_t)stroff + name_off < d.size()) {
                            const char* p = reinterpret_cast<const char*>(d.data() + stroff + name_off);
                            size_t max_len = d.size() - ((size_t)stroff + name_off);
                            std::string sname(p, strnlen(p, max_len));
                            if (!sname.empty()) symbols[val] = sname;
                        }
                    }
                }
            }
        }
    }

    void extract_strings(u32 va, const std::vector<u8>& data) {
        std::string cur;
        u32 cur_addr = 0;
        for (size_t i = 0; i < data.size(); ++i) {
            u8 ch = data[i];
            if (ch >= 0x20 && ch <= 0x7E) {
                if (cur.empty()) cur_addr = va + (u32)i;
                cur.push_back((char)ch);
            } else {
                if (cur.size() >= 4 && strings.size() < 8000) {
                    strings.push_back({cur_addr, cur});
                }
                cur.clear();
            }
        }
        if (cur.size() >= 4 && strings.size() < 8000) {
            strings.push_back({cur_addr, cur});
        }
    }

    struct OptWord { bool ok = false; u32 val = 0; bool has_value() const { return ok; } };

    bool is_exec_addr(u32 addr) const {
        for (const auto& seg : segs) {
            if (seg.is_exec() && addr >= seg.va && (u64)addr + 4 <= (u64)seg.va + seg.data.size()) {
                return true;
            }
        }
        return false;
    }

    bool has_word(u32 addr) const { return read_word(addr).has_value(); }

    OptWord read_word(u32 addr) const {
        for (const auto& seg : segs) {
            if (addr >= seg.va && (u64)addr + 4 <= (u64)seg.va + seg.data.size()) {
                u32 w = 0;
                std::memcpy(&w, seg.data.data() + (addr - seg.va), 4);
                return {true, w};
            }
        }
        return {false, 0};
    }

    bool looks_like_leaf_or_callback(u32 target) const {
        if ((target & 3u) != 0u || !is_exec_addr(target)) return false;
        /* Stripped PS2 executables often keep callback tables in the same RWX
           PT_LOAD as code. A conservative root candidate should contain a
           return through $ra in its first 256 bytes; this rejects most data
           pointers without requiring a prologue (leaf functions often have none). */
        for (u32 off = 0; off < 0x100u; off += 4u) {
            if ((u64)target + off + 4u > 0x100000000ull) break;
            auto word = read_word(target + off);
            if (!word.ok) break;
            const u32 w = word.val;
            const u32 op = w >> 26;
            const u32 rs = (w >> 21) & 31u;
            const u32 fn = w & 63u;
            if (op == 0u && rs == 31u && fn == 8u) return true; // jr $ra
        }
        return false;
    }

    std::vector<u32> discover_callback_roots() const {
        struct Candidate { u32 addr; u32 target; };
        std::vector<Candidate> candidates;
        for (const auto& seg : segs) {
            if (seg.data.size() < 12u) continue;
            for (size_t off = 0; off + 8u <= seg.data.size(); off += 4u) {
                u32 id = 0, target = 0;
                std::memcpy(&id, seg.data.data() + off, 4);
                std::memcpy(&target, seg.data.data() + off + 4u, 4);
                /* Callback descriptor: small non-zero selector followed by a
                   pointer into executable memory. Do not treat every aligned
                   executable pointer as a root; require an adjacent descriptor
                   and a callable-looking target to reduce false positives. */
                if (id == 0u || id > 0xFFu || !looks_like_leaf_or_callback(target)) continue;
                candidates.push_back({seg.va + (u32)off, target});
            }
        }
        std::vector<u32> roots;
        for (const auto& c : candidates) {
            bool neighbour = false;
            for (const auto& other : candidates) {
                if (c.addr == other.addr) continue;
                const u32 distance = c.addr > other.addr ? c.addr - other.addr : other.addr - c.addr;
                if (distance <= 0x40u) { neighbour = true; break; }
            }
            if (neighbour && std::find(roots.begin(), roots.end(), c.target) == roots.end())
                roots.push_back(c.target);
        }
        std::sort(roots.begin(), roots.end());
        return roots;
    }
};

// ------------------------------------------------------- control-flow decode
struct CtrlInfo {
    std::string kind; // "jr", "jalr", "j", "jal", "br", "bc1", "br_link"
    int reg = 0, link = 0;
    u32 target = 0;
    std::string cond;
    bool likely = false, uncond = false;
};

static bool decode_ctrl(u32 w, u32 pc, CtrlInfo& out) {
    u32 op = (w >> 26) & 63u;
    int rs = (w >> 21) & 31, rt = (w >> 16) & 31;
    u32 fn = w & 63u;
    s64 simm = sx(w & 0xFFFFu, 16);
    u32 tgt = (u32)((s64)pc + 4 + (simm * 4)); // multiply avoids UB when simm is negative
    std::string S = R(rs), T = R(rt);

    if (op == 0) {
        if (fn == 8u) { out = CtrlInfo{"jr", rs, 0, 0, "", false, false}; return true; }
        if (fn == 9u) { out = CtrlInfo{"jalr", rs, (int)((w >> 11) & 31u), 0, "", false, false}; return true; }
        return false;
    }
    if (op == 2u || op == 3u) {
        u32 t = ((pc + 4u) & 0xF0000000u) | ((w & 0x3FFFFFFu) << 2);
        out = CtrlInfo{op == 2u ? "j" : "jal", 0, 0, t, "", false, op == 2u};
        return true;
    }
    if (op == 17u && rs == 8u) {
        bool is_true = (rt & 1) != 0, is_likely = ((rt >> 1) & 1) != 0;
        std::string cnd = is_true ? "((c->fcr31 & (1u << 23)) != 0)" : "((c->fcr31 & (1u << 23)) == 0)";
        out = CtrlInfo{"bc1", 0, 0, tgt, cnd, is_likely, false};
        return true;
    }
    if ((op == 16u || op == 18u) && rs == 8u) {
        bool is_true = (rt & 1) != 0, is_likely = ((rt >> 1) & 1) != 0;
        const char* flag = op == 16u ? "c->cop0_cond" : "c->vu_ctrl[31]";
        std::string cnd = is_true ? (std::string("(") + flag + " != 0u)")
                                  : (std::string("(") + flag + " == 0u)");
        out = CtrlInfo{op == 16u ? "bc0" : "bc2", 0, 0, tgt, cnd, is_likely, false};
        return true;
    }

    struct BrSpec { std::string cond; bool likely; bool uncond; };
    std::map<u32, BrSpec> tbl = {
        {4u,    {S + " == " + T,        false, rs == rt}},
        {5u,    {S + " != " + T,        false, false}},
        {6u,    {"(s64)" + S + " <= 0", false, false}},
        {7u,    {"(s64)" + S + " > 0",  false, false}},
        {0x14u, {S + " == " + T,        true,  rs == rt}},
        {0x15u, {S + " != " + T,        true,  false}},
        {0x16u, {"(s64)" + S + " <= 0", true,  false}},
        {0x17u, {"(s64)" + S + " > 0",  true,  false}},
    };
    auto it = tbl.find(op);
    if (it != tbl.end()) {
        out = CtrlInfo{"br", 0, 0, tgt, it->second.cond, it->second.likely, it->second.uncond};
        return true;
    }

    if (op == 1u) {
        if (rt == 0)  { out = CtrlInfo{"br", 0, 0, tgt, "(s64)" + S + " < 0",  false, false}; return true; }
        if (rt == 1)  { out = CtrlInfo{"br", 0, 0, tgt, "(s64)" + S + " >= 0", false, false}; return true; }
        if (rt == 2)  { out = CtrlInfo{"br", 0, 0, tgt, "(s64)" + S + " < 0",  true,  false}; return true; }
        if (rt == 3)  { out = CtrlInfo{"br", 0, 0, tgt, "(s64)" + S + " >= 0", true,  false}; return true; }
        if (rt == 16) { out = CtrlInfo{"br_link", 0, 31, tgt, "(s64)" + S + " < 0",  false, false}; return true; }
        if (rt == 17) { out = CtrlInfo{"br_link", 0, 31, tgt, "(s64)" + S + " >= 0", false, false}; return true; }
    }
    return false;
}

struct InsnItem {
    u32 pc = 0, word = 0;
    bool has_ctrl = false;
    CtrlInfo ctrl;
    bool has_dsw = false;
    u32 dsw = 0;
};

static std::vector<InsnItem> collect_insns(const Elf& elf, u32 start, u32 end) {
    std::vector<InsnItem> out;
    u32 pc = start;
    while (pc < end) {
        auto ow = elf.read_word(pc);
        if (!ow.has_value()) break;
        InsnItem item{pc, ow.val, false, {}, false, 0};
        if (decode_ctrl(ow.val, pc, item.ctrl)) {
            item.has_ctrl = true;
            auto ods = elf.read_word(pc + 4u);
            if (ods.has_value()) { item.has_dsw = true; item.dsw = ods.val; }
            out.push_back(item);
            if (pc > 0xFFFFFFF0u - 8u) break;
            pc += 8u;
        } else {
            out.push_back(item);
            if (pc > 0xFFFFFFF0u - 4u) break;
            pc += 4u;
        }
    }
    return out;
}

static std::vector<u32> find_jump_table_targets(const Elf& elf, const std::vector<InsnItem>& insns, size_t jr_idx, u32 func_start, u32 func_end) {
    std::vector<u32> targets;
    u32 tbl_base = 0;
    bool have_base = false;
    size_t start_search = jr_idx > 32 ? jr_idx - 32 : 0;
    for (size_t i = jr_idx; i > start_search; --i) {
        u32 w = insns[i - 1].word, op = (w >> 26) & 63u, imm = w & 0xFFFFu;
        s64 simm = sx(imm, 16);
        if (op == 0x0Fu) { tbl_base = (u32)((imm << 16) & 0xFFFFFFFFu); have_base = true; }
        else if ((op == 0x09u || op == 0x08u) && have_base) { tbl_base = (u32)((s64)tbl_base + simm); break; }
    }
    if (!have_base) return targets;
    for (size_t k = 0; k < 128; ++k) {
        auto ow = elf.read_word(tbl_base + (u32)(k * 4u));
        if (!ow.has_value()) break;
        u32 cand = ow.val;
        if (cand >= func_start && cand < func_end && (cand & 3u) == 0 && elf.has_word(cand)) {
            if (std::find(targets.begin(), targets.end(), cand) == targets.end()) targets.push_back(cand);
        } else if (k > 0) {
            break;
        }
    }
    return targets;
}

// Improved function boundary scan:
// First finds reachable internal branch/jump targets inside a bounded window so internal jumps/loops
// do not prematurely split the function, while still stopping cleanly at known function starts or return sites past all internal targets.
template <typename DeferFn>
static std::pair<u32, bool> scan_func(const Elf& elf, u32 start, const std::set<u32>& known_funcs, DeferFn defer_func) {
    // One-pass bounded scan. The old two-pass implementation always walked
    // the full 512 KiB window before checking JR RA, causing repeated work on
    // large, symbol-less retail ELFs.
    const u64 cap64 = std::min<u64>((u64)start + 0x80000ULL, 0x100000000ULL);
    u32 max_target = start;
    u32 pc = start;
    size_t decoded = 0;
    constexpr size_t kMaxInstructionsPerFunction = 0x20000;

    while ((u64)pc < cap64 && decoded < kMaxInstructionsPerFunction) {
        if (pc != start && known_funcs.count(pc) && pc > max_target)
            return {pc, true};
        if (!elf.is_exec_addr(pc))
            return {pc, false};
        auto ow = elf.read_word(pc);
        if (!ow.has_value())
            return {pc, false};

        CtrlInfo c;
        if (decode_ctrl(ow.val, pc, c)) {
            ++decoded;
            if (c.kind == "jal" || c.kind == "br_link")
                defer_func(c.target);
            if (c.kind == "br" || c.kind == "j" || c.kind == "bc1" || c.kind == "br_link") {
                if ((u64)c.target >= start && (u64)c.target < cap64 && c.target > max_target)
                    max_target = c.target;
            }

            const bool is_jr31 = (c.kind == "jr" && c.reg == 31);
            const bool is_uncond_br = (c.kind == "br" && c.uncond);
            const bool is_outside_j = (c.kind == "j" &&
                ((u64)c.target < start || (u64)c.target >= cap64 || known_funcs.count(c.target)));
            if ((is_jr31 || is_uncond_br || is_outside_j) && (u64)pc + 8ULL > max_target)
                return {pc + 8u, false};
            if (pc > 0xFFFFFFF0u - 8u) return {pc, false};
            pc += 8u; // control instruction + delay slot
        } else {
            ++decoded;
            if (pc > 0xFFFFFFF0u - 4u) return {pc, false};
            pc += 4u;
        }
    }
    // Safety-bound exhaustion is an incomplete heuristic span, not a proven
    // function boundary. It is still bounded so a malformed ELF cannot hang us.
    return {std::max(pc, max_target), false};
}

// ------------------------------------------------------ instruction emission
static bool emit_simple(u32 w, u32 pc, std::vector<std::string>& out_stmts) {
    out_stmts.clear();
    if (w == 0) return true;

    u32 op = (w >> 26) & 63u;
    int rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31;
    int fs = (w >> 11) & 31, ft = (w >> 16) & 31, fd = (w >> 6) & 31;
    u32 sa = (w >> 6) & 31u, fn = w & 63u, imm = w & 0xFFFFu;
    s64 simm = sx(imm, 16);

    std::string S = R(rs), T = R(rt), D = R(rd);
    std::string A = "(u32)(" + S + " + (u64)(s64)(" + std::to_string(simm) + "))";

    auto wr = [&](int reg, const std::string& expr) {
        if (reg != 0) out_stmts.push_back(R(reg) + " = " + expr + ";");
    };

    if (op == 0) {
        std::map<u32, std::string> sp = {
            {0x00u, "SX32((u32)" + T + " << " + std::to_string(sa) + ")"},
            {0x02u, "SX32((u32)" + T + " >> " + std::to_string(sa) + ")"},
            {0x03u, "SX32((s32)" + T + " >> " + std::to_string(sa) + ")"},
            {0x04u, "SX32((u32)" + T + " << (" + S + " & 31))"},
            {0x06u, "SX32((u32)" + T + " >> (" + S + " & 31))"},
            {0x07u, "SX32((s32)" + T + " >> (" + S + " & 31))"},
            {0x14u, T + " << (" + S + " & 63)"},
            {0x16u, T + " >> (" + S + " & 63)"},
            {0x17u, "(u64)((s64)" + T + " >> (" + S + " & 63))"},
            {0x20u, "SX32(" + S + " + " + T + ")"},
            {0x21u, "SX32(" + S + " + " + T + ")"},
            {0x22u, "SX32(" + S + " - " + T + ")"},
            {0x23u, "SX32(" + S + " - " + T + ")"},
            {0x24u, S + " & " + T},
            {0x25u, S + " | " + T},
            {0x26u, S + " ^ " + T},
            {0x27u, "~(" + S + " | " + T + ")"},
            {0x2Au, "(u64)((s64)" + S + " < (s64)" + T + ")"},
            {0x2Bu, "(u64)(" + S + " < " + T + ")"},
            {0x2Cu, S + " + " + T},
            {0x2Du, S + " + " + T},
            {0x2Eu, S + " - " + T},
            {0x2Fu, S + " - " + T},
            {0x38u, T + " << " + std::to_string(sa)},
            {0x3Au, T + " >> " + std::to_string(sa)},
            {0x3Bu, "(u64)((s64)" + T + " >> " + std::to_string(sa) + ")"},
            {0x3Cu, T + " << " + std::to_string(sa + 32u)},
            {0x3Eu, T + " >> " + std::to_string(sa + 32u)},
            {0x3Fu, "(u64)((s64)" + T + " >> " + std::to_string(sa + 32u) + ")"},
            {0x10u, "c->HI"},
            {0x12u, "c->LO"},
        };
        auto it = sp.find(fn);
        if (it != sp.end()) { wr(rd, it->second); return true; }
        if (fn == 0x0Au) { if (rd) out_stmts.push_back("if (" + T + " == 0) " + D + " = " + S + ";"); return true; }
        if (fn == 0x0Bu) { if (rd) out_stmts.push_back("if (" + T + " != 0) " + D + " = " + S + ";"); return true; }
        if (fn == 0x0Fu) return true;
        if (fn == 0x28u) { wr(rd, "c->SA"); return true; } // MFSA
        if (fn == 0x29u) { out_stmts.push_back("c->SA = " + S + ";"); return true; } // MTSA
        if (fn == 0x0Cu) { out_stmts.push_back("c->pc = " + hex32(pc) + "u; ps2_syscall(c);"); return true; }
        if (fn == 0x0Du) { out_stmts.push_back("c->pc = " + hex32(pc) + "u; ps2_break(c, " + hex32(w) + "u);"); return true; }
        if (fn == 0x11u) { out_stmts.push_back("c->HI = " + S + ";"); return true; }
        if (fn == 0x13u) { out_stmts.push_back("c->LO = " + S + ";"); return true; }
        if (fn == 0x18u) {
            out_stmts.push_back("{ s64 p = (s64)(s32)" + S + " * (s64)(s32)" + T + "; c->LO = SX32(p); c->HI = SX32(p >> 32); }");
            wr(rd, "c->LO");
            return true;
        }
        if (fn == 0x19u) {
            out_stmts.push_back("{ u64 p = (u64)(u32)" + S + " * (u64)(u32)" + T + "; c->LO = SX32(p); c->HI = SX32(p >> 32); }");
            wr(rd, "c->LO");
            return true;
        }
        if (fn == 0x1Au) { out_stmts.push_back("ps2_div(c, " + S + ", " + T + ");"); return true; }
        if (fn == 0x1Bu) { out_stmts.push_back("ps2_divu(c, " + S + ", " + T + ");"); return true; }
        return false;
    }

    // R5900 MMI: the primary function is bits 0..5 and the sub-opcode is SA (bits 6..10).
    // Decode the four MMI subgroups separately; treating the primary function as the
    // individual operation silently translated unrelated instructions into wrong results.
    if (op == 0x1Cu) {
        const u32 sub = sa;
        const std::string rD = "c->r[" + std::to_string(rd) + "]";
        const std::string rS = "c->r[" + std::to_string(rs) + "]";
        const std::string rT = "c->r[" + std::to_string(rt) + "]";
        auto vec_call = [&](const char* helper) {
            if (rd != 0) out_stmts.push_back(std::string(helper) + "(&" + rD + ", &" + rS + ", &" + rT + ");");
        };
        auto unary_call = [&](const char* helper) {
            if (rd != 0) out_stmts.push_back(std::string(helper) + "(&" + rD + ", &" + rT + ");");
        };
        auto bitwise = [&](const char* op_text) {
            if (rd != 0) {
                out_stmts.push_back(rD + ".lo = " + rS + ".lo " + op_text + " " + rT + ".lo; " +
                                    rD + ".hi = " + rS + ".hi " + op_text + " " + rT + ".hi;");
            }
        };
        switch (fn) {
        case 0x00u: // MADD signed word, accumulator is HI0:LO0
        case 0x01u: { // MADDU
            std::string product = fn == 0x00u
                ? "(u64)((s64)(s32)(u32)" + S + " * (s64)(s32)(u32)" + T + ")"
                : "((u64)(u32)" + S + " * (u64)(u32)" + T + ")";
            out_stmts.push_back("{ u64 acc = ((u64)(u32)c->HI << 32) | (u32)c->LO; u64 prod = " + product +
                                "; acc += prod; c->LO = SX32((u32)acc); c->HI = SX32((u32)(acc >> 32)); }");
            wr(rd, "c->LO"); return true;
        }
        case 0x04u: // PLZCW
            unary_call("ps2_mmi_plzcw"); return true;
        case 0x08u: // MMI0
            switch (sub) {
            case 0: vec_call("ps2_mmi_paddw"); return true;
            case 1: vec_call("ps2_mmi_psubw"); return true;
            case 2: vec_call("ps2_mmi_pcgtw"); return true;
            case 3: vec_call("ps2_mmi_pmaxw"); return true;
            case 4: vec_call("ps2_mmi_paddh"); return true;
            case 5: vec_call("ps2_mmi_psubh"); return true;
            case 6: vec_call("ps2_mmi_pcgth"); return true;
            case 7: vec_call("ps2_mmi_pmaxh"); return true;
            case 8: vec_call("ps2_mmi_paddb"); return true;
            case 9: vec_call("ps2_mmi_psubb"); return true;
            case 10: vec_call("ps2_mmi_pcgtb"); return true;
            case 16: vec_call("ps2_mmi_paddsw"); return true;
            case 17: vec_call("ps2_mmi_psubsw"); return true;
            case 18: vec_call("ps2_mmi_pextlw"); return true;
            case 19: vec_call("ps2_mmi_ppacw"); return true;
            case 20: vec_call("ps2_mmi_paddsh"); return true;
            case 21: vec_call("ps2_mmi_psubsh"); return true;
            case 22: vec_call("ps2_mmi_pextlh"); return true;
            case 23: vec_call("ps2_mmi_ppach"); return true;
            case 24: vec_call("ps2_mmi_paddsb"); return true;
            case 25: vec_call("ps2_mmi_psubsb"); return true;
            case 26: vec_call("ps2_mmi_pextlb"); return true;
            case 27: vec_call("ps2_mmi_ppacb"); return true;
            case 30: unary_call("ps2_mmi_pext5"); return true;
            case 31: unary_call("ps2_mmi_ppac5"); return true;
            default: return false;
            }
        case 0x10u: // MFHI1
            wr(rd, "c->HI1"); return true;
        case 0x11u: // MTHI1
            out_stmts.push_back("c->HI1 = " + S + ";"); return true;
        case 0x12u: // MFLO1
            wr(rd, "c->LO1"); return true;
        case 0x13u: // MTLO1
            out_stmts.push_back("c->LO1 = " + S + ";"); return true;
        case 0x18u: // MULT1
            out_stmts.push_back("{ s64 p = (s64)(s32)(u32)" + S + " * (s64)(s32)(u32)" + T + "; c->LO1 = SX32((u32)p); c->HI1 = SX32((u32)((u64)p >> 32)); }"); return true;
        case 0x19u: // MULTU1
            out_stmts.push_back("{ u64 p = (u64)(u32)" + S + " * (u64)(u32)" + T + "; c->LO1 = SX32((u32)p); c->HI1 = SX32((u32)(p >> 32)); }"); return true;
        case 0x1Au: out_stmts.push_back("ps2_mmi_div1(c," + S + "," + T + ",0);"); return true;
        case 0x1Bu: out_stmts.push_back("ps2_mmi_div1(c," + S + "," + T + ",1);"); return true;
        case 0x20u: case 0x21u: { // MADD1 / MADDU1
            std::string product = fn == 0x20u
                ? "(u64)((s64)(s32)(u32)" + S + " * (s64)(s32)(u32)" + T + ")"
                : "((u64)(u32)" + S + " * (u64)(u32)" + T + ")";
            out_stmts.push_back("{ u64 acc = ((u64)(u32)c->HI1 << 32) | (u32)c->LO1; u64 prod = " + product +
                                "; acc += prod; c->LO1 = SX32((u32)acc); c->HI1 = SX32((u32)(acc >> 32)); }");
            wr(rd, "c->LO1"); return true;
        }
        case 0x28u: // MMI1
            switch (sub) {
            case 1: unary_call("ps2_mmi_pabsw"); return true;
            case 2: vec_call("ps2_mmi_pceqw"); return true;
            case 3: vec_call("ps2_mmi_pminw"); return true;
            case 4: vec_call("ps2_mmi_padsbh"); return true;
            case 5: unary_call("ps2_mmi_pabsh"); return true;
            case 6: vec_call("ps2_mmi_pceqh"); return true;
            case 7: vec_call("ps2_mmi_pminh"); return true;
            case 10: vec_call("ps2_mmi_pceqb"); return true;
            case 16: vec_call("ps2_mmi_padduw"); return true;
            case 17: vec_call("ps2_mmi_psubuw"); return true;
            case 18: vec_call("ps2_mmi_pextuw"); return true;
            case 20: vec_call("ps2_mmi_padduh"); return true;
            case 21: vec_call("ps2_mmi_psubuh"); return true;
            case 22: vec_call("ps2_mmi_pextuh"); return true;
            case 24: vec_call("ps2_mmi_paddub"); return true;
            case 25: vec_call("ps2_mmi_psubub"); return true;
            case 26: vec_call("ps2_mmi_pextub"); return true;
            case 27:
                if (rd != 0) out_stmts.push_back("ps2_mmi_qfsrv(&" + rD + ", &" + rS + ", &" + rT + ", c->SA);");
                return true;
            default: return false;
            }
        case 0x09u: // MMI2
            switch (sub) {
            case 0: vec_call("ps2_mmi_pmaddw"); return true;
            case 2: vec_call("ps2_mmi_psllvw"); return true;
            case 3: vec_call("ps2_mmi_psrlvw"); return true;
            case 4: vec_call("ps2_mmi_pmsubw"); return true;
            case 8: if (rd != 0) out_stmts.push_back(rD + " = c->HI;"); return true;
            case 9: if (rd != 0) out_stmts.push_back(rD + " = c->LO;"); return true;
            case 10: vec_call("ps2_mmi_pinth"); return true;
            case 12: out_stmts.push_back("ps2_mmi_pmultw(c, &" + rS + ", &" + rT + ");"); return true;
            case 13: out_stmts.push_back("ps2_mmi_pdivw(c, " + S + ", " + T + ");"); return true;
            case 14: if (rd != 0) out_stmts.push_back(rD + ".lo = " + rT + ".lo; " + rD + ".hi = " + rS + ".lo;"); return true;
            case 16: vec_call("ps2_mmi_pmaddh"); return true;
            case 17: vec_call("ps2_mmi_phmadh"); return true;
            case 18: bitwise("&"); return true;
            case 19: bitwise("^"); return true;
            case 20: vec_call("ps2_mmi_pmsubh"); return true;
            case 21: vec_call("ps2_mmi_phmsbh"); return true;
            case 26: unary_call("ps2_mmi_pexeh"); return true;
            case 27: unary_call("ps2_mmi_prevh"); return true;
            case 28: vec_call("ps2_mmi_pmulth"); return true;
            case 29: out_stmts.push_back("ps2_mmi_pdivbw(c, " + S + ", " + T + ");"); return true;
            case 30: unary_call("ps2_mmi_pexew"); return true;
            case 31: unary_call("ps2_mmi_prot3w"); return true;
            default: return false;
            }
        case 0x29u: // MMI3
            switch (sub) {
            case 0: vec_call("ps2_mmi_pmadduw"); return true;
            case 3: vec_call("ps2_mmi_psravw"); return true;
            case 8: if (rd != 0) out_stmts.push_back("c->HI = " + rS + ".lo;"); return true;
            case 9: if (rd != 0) out_stmts.push_back("c->LO = " + rS + ".lo;"); return true;
            case 10: vec_call("ps2_mmi_pinteh"); return true;
            case 12: out_stmts.push_back("ps2_mmi_pmultuw(c, &" + rS + ", &" + rT + ");"); return true;
            case 13: out_stmts.push_back("ps2_mmi_pdivuw(c, " + S + ", " + T + ");"); return true;
            case 14: if (rd != 0) out_stmts.push_back(rD + ".lo = " + rS + ".hi; " + rD + ".hi = " + rT + ".hi;"); return true;
            case 18: bitwise("|"); return true;
            case 19: if (rd != 0) out_stmts.push_back(rD + ".lo = ~(" + rS + ".lo | " + rT + ".lo); " + rD + ".hi = ~(" + rS + ".hi | " + rT + ".hi);"); return true;
            case 26: unary_call("ps2_mmi_pexch"); return true;
            case 27: unary_call("ps2_mmi_pcpyh"); return true;
            case 30: unary_call("ps2_mmi_pexcw"); return true;
            default: return false;
            }
        case 0x34u: // PSLLW
            if (rd != 0) { out_stmts.push_back("ps2_mmi_psllw(&" + rD + ", &" + rT + ", " + std::to_string(sa) + "u);"); }
            return true;
        case 0x36u: // PSRLW
            if (rd != 0) { out_stmts.push_back("ps2_mmi_psrlw(&" + rD + ", &" + rT + ", " + std::to_string(sa) + "u);"); }
            return true;
        case 0x37u: // PSRAW
            if (rd != 0) { out_stmts.push_back("ps2_mmi_psraw(&" + rD + ", &" + rT + ", " + std::to_string(sa) + "u);"); }
            return true;
        case 0x3Cu: // PSLLH
            if (rd != 0) { out_stmts.push_back("ps2_mmi_psllh(&" + rD + ", &" + rT + ", " + std::to_string(sa) + "u);"); }
            return true;
        case 0x3Eu: // PSRLH
            if (rd != 0) { out_stmts.push_back("ps2_mmi_psrlh(&" + rD + ", &" + rT + ", " + std::to_string(sa) + "u);"); }
            return true;
        case 0x3Fu: // PSRAH
            if (rd != 0) { out_stmts.push_back("ps2_mmi_psrah(&" + rD + ", &" + rT + ", " + std::to_string(sa) + "u);"); }
            return true;
        default: return false;
        }
    }

    // COP0 register transfers: model the architectural register bank, not a full TLB/cache.
    if (op == 16u) {
        if (rs == 0) { // MFC0
            if (rt != 0) out_stmts.push_back(R(rt) + " = SX32(c->cop0[" + std::to_string(rd) + "]);");
            return true;
        }
        if (rs == 4) { // MTC0
            out_stmts.push_back("c->cop0[" + std::to_string(rd) + "] = (u32)" + R(rt) + ";");
            return true;
        }
        if (rs == 16) { // COP0 CO: ERET and selected privileged operations.
            if (fn == 0x18u) { // ERET: restore EPC/ErrorEPC and transfer control.
                out_stmts.push_back("c->pc = " + hex32(pc) + "u; ps2_eret(c); return;");
                return true;
            }
            if (fn == 0x38u) { out_stmts.push_back("c->cop0[12] |= 1u;"); return true; } // EI
            if (fn == 0x39u) { out_stmts.push_back("c->cop0[12] &= ~1u;"); return true; } // DI
            if (fn == 0x01u || fn == 0x02u || fn == 0x06u || fn == 0x08u) return true; // TLB ops (HLE no TLB)
        }
        return false;
    }

    // COP2 transfer instructions. Vector ALU/micro execution is still a separate VU task.
    if (op == 18u) {
        if (rs == 1) { // QMFC2
            if (rt != 0) out_stmts.push_back("c->r[" + std::to_string(rt) + "] = c->vf[" + std::to_string(rd) + "];");
            return true;
        }
        if (rs == 2) { // CFC2
            if (rt != 0) out_stmts.push_back(R(rt) + " = SX32(c->vu_ctrl[" + std::to_string(rd) + "]);");
            return true;
        }
        if (rs == 5) { // QMTC2
            if (rd != 0) out_stmts.push_back("c->vf[" + std::to_string(rd) + "] = c->r[" + std::to_string(rt) + "];");
            return true;
        }
        if (rs == 6) { // CTC2
            out_stmts.push_back("c->vu_ctrl[" + std::to_string(rd) + "] = (u32)" + R(rt) + ";");
            return true;
        }
        if (rs == 16 && fn == 56u) { // VCALLMS: immediate micro address in 8-byte units
            out_stmts.push_back("ps2_vu0_call(c, " + hex32(w) + "u);");
            return true;
        }
        if (rs == 16 && fn == 57u) { // VCALLMSR: address from VU0 CMSAR0 (VI15)
            out_stmts.push_back("ps2_vu0_call(c, " + hex32(w) + "u);");
            return true;
        }
        if (rs >= 16 && ((w >> 21) & 15u) != 0u) {
            /* Emit a vector macro only when this exact sub-op has a data-path implementation. */
            u32 vu_fn = fn;
            u32 vu_index = (w & 3u) | ((w >> 4) & 0x7Cu);
            bool supported = false;
            if (vu_fn >= 60u) {
                supported = (vu_index == 0u || vu_index == 9u || vu_index == 10u ||
                             vu_index == 16u || vu_index == 20u || vu_index == 24u ||
                             vu_index == 41u || vu_index == 42u || vu_index == 48u);
            } else {
                supported = ((vu_fn >= 8u && vu_fn <= 45u) && vu_fn != 46u) || vu_fn == 47u;
            }
            if (supported) {
                out_stmts.push_back("ps2_vu0_macro(c, " + hex32(w) + "u);");
                return true;
            }
        }
        return false;
    }

    // COP1 (FPU)
    if (op == 17u) {
        if (rs == 0) {
            if (rt != 0) out_stmts.push_back("{ u32 raw = 0; memcpy(&raw, &" + F(fs) + ", 4); " + R(rt) + " = SX32(raw); }");
            return true;
        }
        if (rs == 2) {
            if (rt != 0) {
                if (fs == 31) out_stmts.push_back(R(rt) + " = SX32(c->fcr31);");
                else out_stmts.push_back(R(rt) + " = 0ULL;");
            }
            return true;
        }
        if (rs == 4) {
            out_stmts.push_back("{ u32 raw = (u32)" + R(rt) + "; memcpy(&" + F(fs) + ", &raw, 4); }");
            return true;
        }
        if (rs == 6) {
            if (fs == 31) out_stmts.push_back("c->fcr31 = (u32)" + R(rt) + ";");
            return true;
        }
        if (rs == 16) { // FMT = S
            if (fn == 0x00u) { out_stmts.push_back(F(fd) + " = " + F(fs) + " + " + F(ft) + ";"); return true; }
            if (fn == 0x01u) { out_stmts.push_back(F(fd) + " = " + F(fs) + " - " + F(ft) + ";"); return true; }
            if (fn == 0x02u) { out_stmts.push_back(F(fd) + " = " + F(fs) + " * " + F(ft) + ";"); return true; }
            if (fn == 0x03u) { out_stmts.push_back(F(fd) + " = (" + F(ft) + " != 0.0f) ? (" + F(fs) + " / " + F(ft) + ") : 0.0f;"); return true; }
            if (fn == 0x04u) { out_stmts.push_back(F(fd) + " = (" + F(fs) + " >= 0.0f) ? sqrtf(" + F(fs) + ") : 0.0f;"); return true; }
            if (fn == 0x05u) { out_stmts.push_back(F(fd) + " = fabsf(" + F(fs) + ");"); return true; }
            if (fn == 0x06u) { out_stmts.push_back(F(fd) + " = " + F(fs) + ";"); return true; }
            if (fn == 0x07u) { out_stmts.push_back(F(fd) + " = -" + F(fs) + ";"); return true; }
            if (fn == 0x16u) { // RSQRT.S: fd = ft / sqrt(fs)
                out_stmts.push_back(F(fd) + " = ps2_rsqrt_s(" + F(fs) + ", " + F(ft) + ");"); return true;
            }
            if (fn == 0x18u) { out_stmts.push_back("c->facc = " + F(fs) + " + " + F(ft) + ";"); return true; } // ADDA.S
            if (fn == 0x19u) { out_stmts.push_back("c->facc = " + F(fs) + " - " + F(ft) + ";"); return true; } // SUBA.S
            if (fn == 0x1Au) { out_stmts.push_back("c->facc = " + F(fs) + " * " + F(ft) + ";"); return true; } // MULA.S
            if (fn == 0x1Cu) { out_stmts.push_back(F(fd) + " = c->facc + (" + F(fs) + " * " + F(ft) + ");"); return true; } // MADD.S
            if (fn == 0x1Du) { out_stmts.push_back(F(fd) + " = c->facc - (" + F(fs) + " * " + F(ft) + ");"); return true; } // MSUB.S
            if (fn == 0x1Eu) { out_stmts.push_back("c->facc = c->facc + (" + F(fs) + " * " + F(ft) + ");"); return true; } // MADDA.S
            if (fn == 0x1Fu) { out_stmts.push_back("c->facc = c->facc - (" + F(fs) + " * " + F(ft) + ");"); return true; } // MSUBA.S
            if (fn == 0x24u) { // CVT.W.S: store integer bit pattern into float register fd
                out_stmts.push_back("{ s32 iv = ps2_cvt_w_s(" + F(fs) + ", c->fcr31); u32 raw = 0; memcpy(&raw, &iv, 4); memcpy(&" + F(fd) + ", &raw, 4); }");
                return true;
            }
            if (fn == 0x28u) { out_stmts.push_back(F(fd) + " = fmaxf(" + F(fs) + ", " + F(ft) + ");"); return true; } // MAX.S
            if (fn == 0x29u) { out_stmts.push_back(F(fd) + " = fminf(" + F(fs) + ", " + F(ft) + ");"); return true; } // MIN.S
            if (fn == 0x30u) { out_stmts.push_back("c->fcr31 &= ~(1u << 23);"); return true; } // C.F
            if (fn == 0x32u) { out_stmts.push_back("if (!isnan(" + F(fs) + ") && !isnan(" + F(ft) + ") && " + F(fs) + " == " + F(ft) + ") c->fcr31 |= (1u << 23); else c->fcr31 &= ~(1u << 23);"); return true; } // C.EQ
            if (fn == 0x34u) { out_stmts.push_back("if (!isnan(" + F(fs) + ") && !isnan(" + F(ft) + ") && " + F(fs) + " < " + F(ft) + ") c->fcr31 |= (1u << 23); else c->fcr31 &= ~(1u << 23);"); return true; } // C.LT
            if (fn == 0x36u) { out_stmts.push_back("if (!isnan(" + F(fs) + ") && !isnan(" + F(ft) + ") && " + F(fs) + " <= " + F(ft) + ") c->fcr31 |= (1u << 23); else c->fcr31 &= ~(1u << 23);"); return true; } // C.LE
        }
        if (rs == 20) { // FMT = W
            if (fn == 0x20u) { // CVT.S.W: reinterpret 32-bit word in fs as signed int -> float in fd
                out_stmts.push_back("{ s32 iv = 0; memcpy(&iv, &" + F(fs) + ", 4); " + F(fd) + " = (float)iv; }");
                return true;
            }
        }
        return false;
    }

    if (op == 0x36u) { out_stmts.push_back("c->vf[" + std::to_string(rt) + "] = rd128(" + A + ");"); return true; } // LQC2
    if (op == 0x3Eu) { out_stmts.push_back("wr128(" + A + ", c->vf[" + std::to_string(rt) + "]);"); return true; } // SQC2
    if (op == 0x31u) { out_stmts.push_back("{ u32 raw = rd32(" + A + "); memcpy(&" + F(rt) + ", &raw, 4); }"); return true; }
    if (op == 0x39u) { out_stmts.push_back("{ u32 raw = 0; memcpy(&raw, &" + F(rt) + ", 4); wr32(" + A + ", raw); }"); return true; }

    if (op == 1u && (rt == 24 || rt == 25)) { // MTSAB / MTSAH
        if (rt == 24) out_stmts.push_back("c->SA = (((" + S + " ^ (u64)(s64)(" + std::to_string(simm) + ")) & 0xFu) << 3);");
        else out_stmts.push_back("c->SA = (((" + S + " ^ (u64)(s64)(" + std::to_string(simm) + ")) & 0x7u) << 4);");
        return true;
    }

    char hex_imm[32], hex_lui[32];
    std::snprintf(hex_imm, sizeof(hex_imm), "0x%XULL", imm);
    std::snprintf(hex_lui, sizeof(hex_lui), "0x%Xu", (imm << 16) & 0xFFFFFFFFu);

    std::map<u32, std::string> imm_ops = {
        {0x08u, "SX32(" + S + " + (u64)(s64)(" + std::to_string(simm) + "))"},
        {0x09u, "SX32(" + S + " + (u64)(s64)(" + std::to_string(simm) + "))"},
        {0x18u, S + " + (u64)(s64)(" + std::to_string(simm) + ")"},
        {0x19u, S + " + (u64)(s64)(" + std::to_string(simm) + ")"},
        {0x0Au, "(u64)((s64)" + S + " < (s64)(" + std::to_string(simm) + "))"},
        {0x0Bu, "(u64)(" + S + " < (u64)(s64)(" + std::to_string(simm) + "))"},
        {0x0Cu, S + " & " + hex_imm},
        {0x0Du, S + " | " + hex_imm},
        {0x0Eu, S + " ^ " + hex_imm},
        {0x0Fu, std::string("SX32(") + hex_lui + ")"},
    };
    auto iit = imm_ops.find(op);
    if (iit != imm_ops.end()) { wr(rt, iit->second); return true; }

    std::map<u32, std::string> loads = {
        {0x20u, "(u64)(s64)(s8)rd8(" + A + ")"},
        {0x21u, "(u64)(s64)(s16)rd16(" + A + ")"},
        {0x23u, "SX32(rd32(" + A + "))"},
        {0x24u, "(u64)rd8(" + A + ")"},
        {0x25u, "(u64)rd16(" + A + ")"},
        {0x27u, "(u64)rd32(" + A + ")"},
        {0x37u, "rd64(" + A + ")"},
        {0x22u, "ps2_lwl(" + A + ", " + T + ")"},
        {0x26u, "ps2_lwr(" + A + ", " + T + ")"},
        {0x1Au, "ps2_ldl(" + A + ", " + T + ")"},
        {0x1Bu, "ps2_ldr(" + A + ", " + T + ")"},
    };
    auto lit = loads.find(op);
    if (lit != loads.end()) { wr(rt, lit->second); return true; }

    std::map<u32, std::string> stores = {
        {0x28u, "wr8(" + A + ", (u8)" + T + ");"},
        {0x29u, "wr16(" + A + ", (u16)" + T + ");"},
        {0x2Bu, "wr32(" + A + ", (u32)" + T + ");"},
        {0x3Fu, "wr64(" + A + ", " + T + ");"},
        {0x2Au, "ps2_swl(" + A + ", " + T + ");"},
        {0x2Eu, "ps2_swr(" + A + ", " + T + ");"},
        {0x2Cu, "ps2_sdl(" + A + ", " + T + ");"},
        {0x2Du, "ps2_sdr(" + A + ", " + T + ");"},
    };
    auto sit = stores.find(op);
    if (sit != stores.end()) { out_stmts.push_back(sit->second); return true; }

    if (op == 0x1Eu) { if (rt != 0) out_stmts.push_back("c->r[" + std::to_string(rt) + "] = rd128(" + A + ");"); return true; }
    if (op == 0x1Fu) { out_stmts.push_back("wr128(" + A + ", c->r[" + std::to_string(rt) + "]);"); return true; }
    if (op == 0x2Fu || op == 0x33u) return true;
    return false;
}

static bool is_linear_word_search_leaf(const Elf& elf, u32 start, u32 end) {
    /* Common stripped PS2SDK/game helper: aligned u32 search over [a0, a1),
       returning the matching guest address in a0 (or zero if absent).
       Recognize the complete 16-word leaf so we can replace its 500M-iteration
       guest loop with the equivalent range-aware runtime scanner. */
    static const u32 pattern[16] = {
        0x8C820000u, 0x1046000Bu, 0x0085102Bu, 0x5040000Au,
        0x0002200Au, 0x24840004u, 0x8C820000u, 0x10460005u,
        0x0085102Bu, 0x5440FFFCu, 0x24840004u, 0x10000002u,
        0x0002200Au, 0x0002200Au, 0x03E00008u, 0x0080102Du
    };
    if ((u64)end != (u64)start + sizeof(pattern)) return false;
    for (u32 i = 0; i < 16u; ++i) {
        const auto word = elf.read_word(start + i * 4u);
        if (!word.has_value() || word.val != pattern[i]) return false;
    }
    return true;
}

static std::string gen_function(
    const Elf& elf, u32 s, u32 end, bool fall,
    const std::set<u32>& known,
    std::map<std::string, int>& stats,
    std::vector<std::string>& re_notes
) {
    auto call_expr = [&](u32 t) -> std::string {
        if (known.count(t))
            return "if (ps2_runtime_call_enter(c, " + hex32(t) + "u)) { " + fname(t) + "(c); ps2_runtime_call_leave(); }";
        return "ps2_call(c, " + hex32(t) + "u);";
    };

    auto emit_or_unimpl = [&](u32 w, u32 pc, std::vector<std::string>& out) {
        if (!emit_simple(w, pc, out)) {
            char key[64];
            u32 op = (w >> 26) & 63u;
            if (op == 0x1Cu) {
                std::snprintf(key, sizeof(key), "MMI fn=0x%02X sa=0x%02X", w & 63u, (w >> 6) & 31u);
            } else if (op == 0) {
                std::snprintf(key, sizeof(key), "SPECIAL fn=0x%02X", w & 63u);
            } else {
                std::snprintf(key, sizeof(key), "op=0x%02X", op);
            }
            stats[key]++;
            re_notes.push_back("  [UNIMPL] " + fname(s) + " at " + hex32(pc) + " word=" + hex32(w) + " (" + key + ")");
            out.push_back("ps2_unimpl(c, " + hex32(pc) + "u, " + hex32(w) + "u);");
        }
    };

    auto emit_delay = [&](const InsnItem& item, std::vector<std::string>& out) {
        if (!item.has_dsw) return;
        CtrlInfo ds_ctrl;
        if (decode_ctrl(item.dsw, item.pc + 4u, ds_ctrl)) {
            out.push_back("/* branch in delay slot not supported at " + hex32(item.pc + 4u) + " */");
            return;
        }
        out.push_back("if ((g_ee_instruction_budget || g_iop_initialized) && !ps2_runtime_instruction_tick(c, " + hex32(item.pc + 4u) + "u)) return;");
        out.push_back("c->pc = " + hex32(item.pc + 4u) + "u; ps2_runtime_set_pc(" + hex32(item.pc + 4u) + "u);");
        emit_or_unimpl(item.dsw, item.pc + 4u, out);
    };

    auto insns = collect_insns(elf, s, end);
    if (is_linear_word_search_leaf(elf, s, end)) {
        re_notes.push_back("  [OPT] " + fname(s) + " at " + hex32(s) + " -> bounded guest word-search helper");
        std::ostringstream fast;
        fast << "void " << fname(s) << "(Ctx* c) {\n"
             << "    c->r[2].lo = SX32(ps2_find_address((u32)c->r[4].lo, (u32)c->r[5].lo, (u32)c->r[6].lo));\n"
             << "    return;\n}\n";
        return fast.str();
    }
    std::set<u32> labels;
    std::set<u32> loop_labels;
    std::map<size_t, std::vector<u32>> jtable_map;
    // A branch target may land on the delay-slot word of another branch.
    // collect_insns() stores that word inside its owner InsnItem, so it is
    // absent from the main instruction vector. Emit an out-of-line label
    // block for such entry points rather than generating a dangling C goto.
    std::map<u32, u32> delay_slot_entries;

    for (const auto& item : insns) {
        if (item.has_ctrl && item.has_dsw && s <= item.pc + 4u && item.pc + 4u < end) {
            delay_slot_entries.emplace(item.pc + 4u, item.dsw);
        }
    }

    for (size_t idx = 0; idx < insns.size(); ++idx) {
        const auto& it = insns[idx];
        if (!it.has_ctrl) continue;
        if ((it.ctrl.kind == "br" || it.ctrl.kind == "j" || it.ctrl.kind == "bc1" || it.ctrl.kind == "bc0" || it.ctrl.kind == "bc2") && s <= it.ctrl.target && it.ctrl.target < end) {
            labels.insert(it.ctrl.target);
            if (it.ctrl.target <= it.pc) loop_labels.insert(it.ctrl.target);
        }
        if (it.ctrl.kind == "jr" && it.ctrl.reg != 31) {
            auto jt = find_jump_table_targets(elf, insns, idx, s, end);
            if (!jt.empty()) {
                jtable_map[idx] = jt;
                for (u32 t : jt) labels.insert(t);
            }
        }
    }
    // Only detach a delay-slot instruction when an actual control-flow edge
    // targets that slot. Ordinary delay slots remain inline with their owner.
    for (auto it = delay_slot_entries.begin(); it != delay_slot_entries.end();) {
        if (!labels.count(it->first)) {
            it = delay_slot_entries.erase(it);
        } else {
            const u32 continuation = it->first + 4u;
            if (continuation < end) labels.insert(continuation);
            ++it;
        }
    }

    std::ostringstream oss;
    auto sym_it = elf.symbols.find(s);
    oss << (sym_it != elf.symbols.end()
        ? ("/* symbol: " + sym_it->second + " (" + hex32(s) + ".." + hex32(end) + ") */\n")
        : ("/* range: " + hex32(s) + ".." + hex32(end) + " */\n"));
    oss << "void " << fname(s) << "(Ctx* c) {\n";
    // Some discovered branch targets are deliberately conservative (e.g.
    // jump-table candidates). Keep their labels valid without failing strict
    // builds on -Wunused-label when the CFG does not reference them directly.
    std::set<u32> declared_labels = labels;
    for (const auto& entry : delay_slot_entries) declared_labels.insert(entry.first);
    if (std::any_of(delay_slot_entries.begin(), delay_slot_entries.end(),
            [end](const auto& item) { return item.first + 4u == end; })) declared_labels.insert(end);
    for (u32 addr : declared_labels) {
        char ref_label[32];
        std::snprintf(ref_label, sizeof(ref_label), "L_%08X", addr);
        oss << "    if (0) goto " << ref_label << ";\n";
    }

    for (size_t idx = 0; idx < insns.size(); ++idx) {
        const auto& it = insns[idx];
        if (labels.count(it.pc)) {
            char lbl[32];
            std::snprintf(lbl, sizeof(lbl), "L_%08X:;", it.pc);
            oss << lbl << "\n";
        }
        oss << "    if ((g_ee_instruction_budget || g_iop_initialized) && !ps2_runtime_instruction_tick(c, " << hex32(it.pc) << "u)) return;\n";
        if (loop_labels.count(it.pc))
            oss << "    if (!ps2_runtime_loop_tick(c, " << hex32(it.pc) << "u)) return;\n";
        oss << "    c->pc = " << hex32(it.pc) << "u; ps2_runtime_set_pc(" << hex32(it.pc) << "u);\n";
        if (!it.has_ctrl) {
            std::vector<std::string> stmts;
            emit_or_unimpl(it.word, it.pc, stmts);
            for (const auto& st : stmts) oss << "    " << st << "  /* " << hex32(it.pc) << " */\n";
            continue;
        }

        const auto& c = it.ctrl;
        std::vector<std::string> ds, body;
        emit_delay(it, ds);

        if (c.kind == "br" || c.kind == "bc1" || c.kind == "bc0" || c.kind == "bc2") {
            u32 t = c.target;
            char jlbl[32];
            std::snprintf(jlbl, sizeof(jlbl), "goto L_%08X;", t);
            std::string jump = (s <= t && t < end) ? std::string(jlbl) : ("{ " + call_expr(t) + " return; }");
            if (c.uncond) { body = ds; body.push_back(jump); }
            else if (c.likely) { body.push_back("if (" + c.cond + ") {"); body.insert(body.end(), ds.begin(), ds.end()); body.push_back(jump); body.push_back("}"); }
            else { body.push_back("{"); body.push_back("int cond = (" + c.cond + ");"); body.insert(body.end(), ds.begin(), ds.end()); body.push_back("if (cond) " + jump); body.push_back("}"); }
        } else if (c.kind == "br_link") {
            re_notes.push_back("  [BR_LINK] " + fname(s) + " at " + hex32(it.pc) + " -> " + hex32(c.target));
            body.push_back("{");
            body.push_back("int cond = (" + c.cond + ");");
            body.push_back(R(31) + " = " + hex32(it.pc + 8u) + "u;");
            body.insert(body.end(), ds.begin(), ds.end());
            body.push_back("if (cond) { " + call_expr(c.target) + " }");
            body.push_back("}");
        } else if (c.kind == "j") {
            u32 t = c.target;
            if (s <= t && t < end) {
                char jlbl[32];
                std::snprintf(jlbl, sizeof(jlbl), "goto L_%08X;", t);
                body = ds; body.push_back(jlbl);
            } else {
                re_notes.push_back("  [TAIL/JUMP] " + fname(s) + " at " + hex32(it.pc) + " -> " + hex32(t));
                body = ds; body.push_back(call_expr(t)); body.push_back("return;");
            }
        } else if (c.kind == "jal") {
            re_notes.push_back("  [CALL] " + fname(s) + " at " + hex32(it.pc) + " -> " + hex32(c.target));
            body.push_back(R(31) + " = " + hex32(it.pc + 8u) + "u;");
            body.insert(body.end(), ds.begin(), ds.end());
            body.push_back(call_expr(c.target));
        } else if (c.kind == "jr" && c.reg == 31) {
            body = ds; body.push_back("return;");
        } else if (c.kind == "jr") {
            re_notes.push_back("  [INDIRECT JR] " + fname(s) + " at " + hex32(it.pc) + " reg=" + R(c.reg));
            body.push_back("{");
            body.push_back("u32 t = (u32)" + R(c.reg) + ";");
            body.insert(body.end(), ds.begin(), ds.end());
            auto jtit = jtable_map.find(idx);
            if (jtit != jtable_map.end()) {
                for (u32 jt_addr : jtit->second) {
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "if (t == 0x%08Xu) goto L_%08X;", jt_addr, jt_addr);
                    body.push_back(buf);
                }
            }
            body.push_back("ps2_call(c, t); return;");
            body.push_back("}");
        } else if (c.kind == "jalr") {
            re_notes.push_back("  [INDIRECT JALR] " + fname(s) + " at " + hex32(it.pc) + " reg=" + R(c.reg));
            body.push_back("{");
            body.push_back("u32 t = (u32)" + R(c.reg) + ";");
            if (c.link != 0) body.push_back(R(c.link) + " = " + hex32(it.pc + 8u) + "u;");
            body.insert(body.end(), ds.begin(), ds.end());
            body.push_back("ps2_call(c, t);");
            body.push_back("}");
        }

        oss << "    /* " << hex32(it.pc) << ": " << hex32(it.word) << " */\n";
        for (const auto& b : body) oss << "    " << b << "\n";
    }

    // Normal sequential flow must skip the detached delay-slot entry blocks.
    if (!delay_slot_entries.empty()) {
        oss << "    goto L_FUNC_EXIT;\n";
        for (const auto& entry : delay_slot_entries) {
            const u32 slot_pc = entry.first;
            const u32 next_pc = slot_pc + 4u;
            char slot_label[32];
            char next_label[32];
            std::snprintf(slot_label, sizeof(slot_label), "L_%08X:;", slot_pc);
            std::snprintf(next_label, sizeof(next_label), "L_%08X;", next_pc);
            oss << slot_label << "\n";
            oss << "    if ((g_ee_instruction_budget || g_iop_initialized) && !ps2_runtime_instruction_tick(c, " << hex32(slot_pc) << "u)) return;\n";
            if (loop_labels.count(slot_pc))
                oss << "    if (!ps2_runtime_loop_tick(c, " << hex32(slot_pc) << "u)) return;\n";
            oss << "    c->pc = " << hex32(slot_pc) << "u; ps2_runtime_set_pc(" << hex32(slot_pc) << "u);\n";
            std::vector<std::string> slot_stmts;
            CtrlInfo nested_ctrl;
            if (decode_ctrl(entry.second, slot_pc, nested_ctrl)) {
                // Control transfers in a delay slot are architecturally
                // unpredictable on this target; make the limitation explicit.
                slot_stmts.push_back("ps2_unimpl(c, " + hex32(slot_pc) + "u, " + hex32(entry.second) + "u);");
            } else {
                emit_or_unimpl(entry.second, slot_pc, slot_stmts);
            }
            for (const auto& st : slot_stmts) oss << "    " << st << "  /* delay-slot entry " << hex32(slot_pc) << " */\n";
            oss << "    goto " << next_label << "\n";
        }
    }
    if (labels.count(end) || std::any_of(delay_slot_entries.begin(), delay_slot_entries.end(),
            [end](const auto& item) { return item.first + 4u == end; })) {
        char end_label[32];
        std::snprintf(end_label, sizeof(end_label), "L_%08X:;", end);
        oss << end_label << "\n";
    }
    if (!delay_slot_entries.empty()) oss << "L_FUNC_EXIT:;\n";
    if (fall) oss << "    " << call_expr(end) << "\n";
    oss << "    return;\n}\n";
    return oss.str();
}

// --------------------------------------------------------- runtime templates
static const char* RUNTIME_H = R"(#ifndef PS2_RUNTIME_H
#define PS2_RUNTIME_H

#include <stdint.h>
#include <string.h>
#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t u8;   typedef uint16_t u16;  typedef uint32_t u32;  typedef uint64_t u64;
typedef int8_t s8;    typedef int16_t s16;   typedef int32_t s32;   typedef int64_t s64;

typedef struct { u64 lo, hi; } R128;
typedef struct Ctx {
    R128 r[32];             /* EE GPRs */
    float f[32];            /* EE scalar FPRs */
    float facc;             /* COP1 accumulator used by MADD/MADDA forms */
    u32 fcr31;
    u32 cop0[32];           /* HLE CP0 register bank (not a full TLB model) */
    u32 cop0_cond;
    u32 pc;                  /* current guest instruction PC for runtime diagnostics */
    R128 vf[32];            /* VU0 vector registers exposed through COP2 transfers */
    R128 vu_acc;            /* VU0 accumulator register */
    float vu_q;             /* VU0 Q scalar (reset to 1.0) */
    float vu_i;             /* VU0 I scalar (reset to 1.0) */
    u32 vu_ctrl[32];        /* VU0 control registers */
    u64 HI, LO;            /* low 64-bit halves of EE HI/LO */
    u64 HI1, LO1;          /* upper 64-bit halves */
    u64 SA;                /* funnel shift amount, in bits */
 } Ctx;

/* VU0 macro arithmetic subset. The guest's XYZW mask is bits 24..21,
   with bit 3 selecting X and bit 0 selecting W. This models the data path;
   VU MAC/status/clip flags and microprogram scheduling are still separate. */
static inline float ps2_vu_bits_f32(u32 bits) {
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}
static inline u32 ps2_vu_f32_bits(float value) {
    u32 bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}
static inline s32 ps2_vu_float_to_i32_sat(float value) {
    u32 bits = ps2_vu_f32_bits(value);
    if ((bits & 0x7F800000u) >= 0x4F000000u)
        return (bits & 0x80000000u) ? INT32_MIN : INT32_MAX;
    return (s32)value; /* in-range conversion truncates toward zero */
}
static inline int ps2_vu0_macro_supported(u32 word) {
    if (((word >> 26) & 63u) != 18u || ((word >> 21) & 31u) < 16u)
        return 0;
    u32 fn = word & 63u;
    if (fn >= 60u) {
        u32 index = (word & 3u) | ((word >> 4) & 0x7Cu);
        switch (index) {
        case 0u: case 9u: case 10u: case 16u: case 20u:
        case 24u: case 41u: case 42u: case 48u:
            return 1;
        default:
            return 0;
        }
    }
    switch (fn) {
    case 8u: case 9u: case 10u: case 11u:
    case 16u: case 17u: case 18u: case 19u:
    case 20u: case 21u: case 22u: case 23u:
    case 24u: case 25u: case 26u: case 27u:
    case 28u: case 29u: case 30u: case 31u:
    case 32u: case 33u: case 34u: case 35u:
    case 36u: case 37u: case 38u: case 39u:
    case 40u: case 41u: case 42u: case 43u: case 44u: case 45u: case 47u:
        return 1;
    default:
        return 0;
    }
}
static inline void ps2_vu0_macro(Ctx* c, u32 word) {
    const u32 fn = word & 63u;
    const unsigned mask = (word >> 21) & 15u;
    const unsigned ft = (word >> 16) & 31u;
    const unsigned fs = (word >> 11) & 31u;
    const unsigned fd = (word >> 6) & 31u;
    if (mask == 0u) return;

    u32 src_s_bits[4], src_t_bits[4], acc_bits[4], dst_bits[4];
    memcpy(src_s_bits, &c->vf[fs], sizeof(src_s_bits));
    memcpy(src_t_bits, &c->vf[ft], sizeof(src_t_bits));
    memcpy(acc_bits, &c->vu_acc, sizeof(acc_bits));
    memcpy(dst_bits, &c->vf[fd], sizeof(dst_bits));

    enum { VU_ADD, VU_SUB, VU_MUL, VU_MADD, VU_MSUB, VU_MAX, VU_MIN,
           VU_ITOF, VU_FTOI, VU_MOVE };
    int operation = -1;
    int accumulator_destination = 0;
    int scalar_component = -2; /* -2 = matching vector lane, -1 = scalar Q/I */
    float scalar_value = 0.0f;

    if (fn >= 60u) {
        const u32 index = (word & 3u) | ((word >> 4) & 0x7Cu);
        switch (index) {
        case 0u:  operation = VU_ADD; accumulator_destination = 1; scalar_component = 0; break; /* VADDAx */
        case 9u:  operation = VU_MADD; accumulator_destination = 1; scalar_component = 1; break; /* VMADDAy */
        case 10u: operation = VU_MADD; accumulator_destination = 1; scalar_component = 2; break; /* VMADDAz */
        case 16u: operation = VU_ITOF; break; /* VITOF0 */
        case 20u: operation = VU_FTOI; break; /* VFTOI0 */
        case 24u: operation = VU_MUL; accumulator_destination = 1; scalar_component = 0; break; /* VMULAx */
        case 41u: operation = VU_MADD; accumulator_destination = 1; scalar_component = -2; break; /* VMADDA */
        case 42u: operation = VU_MUL; accumulator_destination = 1; scalar_component = -2; break; /* VMULA */
        case 48u: operation = VU_MOVE; break; /* VMOVE */
        default: return;
        }
    } else {
        if (fn <= 3u) { operation = VU_ADD; scalar_component = (int)fn; }
        else if (fn >= 4u && fn <= 7u) { operation = VU_SUB; scalar_component = (int)(fn - 4u); }
        else if (fn >= 8u && fn <= 11u) { operation = VU_MADD; scalar_component = (int)(fn - 8u); }
        else if (fn >= 12u && fn <= 15u) { operation = VU_MSUB; scalar_component = (int)(fn - 12u); }
        else if (fn >= 16u && fn <= 19u) { operation = VU_MAX; scalar_component = (int)(fn - 16u); }
        else if (fn >= 20u && fn <= 23u) { operation = VU_MIN; scalar_component = (int)(fn - 20u); }
        else if (fn >= 24u && fn <= 27u) { operation = VU_MUL; scalar_component = (int)(fn - 24u); }
        else switch (fn) {
            case 28u: operation = VU_MUL; scalar_component = -1; scalar_value = c->vu_q; break;
            case 29u: operation = VU_MAX; scalar_component = -1; scalar_value = c->vu_i; break;
            case 30u: operation = VU_MUL; scalar_component = -1; scalar_value = c->vu_i; break;
            case 31u: operation = VU_MIN; scalar_component = -1; scalar_value = c->vu_i; break;
            case 32u: operation = VU_ADD; scalar_component = -1; scalar_value = c->vu_q; break;
            case 33u: operation = VU_MADD; scalar_component = -1; scalar_value = c->vu_q; break;
            case 34u: operation = VU_ADD; scalar_component = -1; scalar_value = c->vu_i; break;
            case 35u: operation = VU_MADD; scalar_component = -1; scalar_value = c->vu_i; break;
            case 36u: operation = VU_SUB; scalar_component = -1; scalar_value = c->vu_q; break;
            case 37u: operation = VU_MSUB; scalar_component = -1; scalar_value = c->vu_q; break;
            case 38u: operation = VU_SUB; scalar_component = -1; scalar_value = c->vu_i; break;
            case 39u: operation = VU_MSUB; scalar_component = -1; scalar_value = c->vu_i; break;
            case 40u: operation = VU_ADD; scalar_component = -2; break;
            case 41u: operation = VU_MADD; scalar_component = -2; break;
            case 42u: operation = VU_MUL; scalar_component = -2; break;
            case 43u: operation = VU_MAX; scalar_component = -2; break;
            case 44u: operation = VU_SUB; scalar_component = -2; break;
            case 45u: operation = VU_MSUB; scalar_component = -2; break;
            case 47u: operation = VU_MIN; scalar_component = -2; break;
            default: return;
        }
    }

    if (operation == VU_MOVE) {
        if (ft != 0u) {
            for (unsigned lane = 0; lane < 4u; ++lane) {
                if ((mask & (1u << (3u - lane))) != 0u) dst_bits[lane] = src_s_bits[lane];
            }
            memcpy(&c->vf[ft], dst_bits, sizeof(dst_bits));
        }
        return;
    }

    if (operation == VU_ITOF || operation == VU_FTOI) {
        if (ft == 0u) return;
        for (unsigned lane = 0; lane < 4u; ++lane) {
            if ((mask & (1u << (3u - lane))) == 0u) continue;
            if (operation == VU_ITOF) {
                s32 integer_value;
                memcpy(&integer_value, &src_s_bits[lane], sizeof(integer_value));
                dst_bits[lane] = ps2_vu_f32_bits((float)integer_value);
            } else {
                dst_bits[lane] = (u32)ps2_vu_float_to_i32_sat(ps2_vu_bits_f32(src_s_bits[lane]));
            }
        }
        memcpy(&c->vf[ft], dst_bits, sizeof(dst_bits));
        return;
    }

    if (scalar_component >= 0) scalar_value = ps2_vu_bits_f32(src_t_bits[(unsigned)scalar_component]);
    for (unsigned lane = 0; lane < 4u; ++lane) {
        if ((mask & (1u << (3u - lane))) == 0u) continue;
        const float a = ps2_vu_bits_f32(src_s_bits[lane]);
        const float b = scalar_component == -2 ? ps2_vu_bits_f32(src_t_bits[lane]) : scalar_value;
        const float acc = ps2_vu_bits_f32(acc_bits[lane]);
        float result = 0.0f;
        switch (operation) {
        case VU_ADD:  result = a + b; break;
        case VU_SUB:  result = a - b; break;
        case VU_MUL:  result = a * b; break;
        case VU_MADD: result = acc + a * b; break;
        case VU_MSUB: result = acc - a * b; break;
        case VU_MAX:  result = fmaxf(a, b); break;
        case VU_MIN:  result = fminf(a, b); break;
        default: return;
        }
        const u32 result_bits = ps2_vu_f32_bits(result);
        if (accumulator_destination) acc_bits[lane] = result_bits;
        else if (fd != 0u) dst_bits[lane] = result_bits;
    }
    if (accumulator_destination) memcpy(&c->vu_acc, acc_bits, sizeof(acc_bits));
    else if (fd != 0u) memcpy(&c->vf[fd], dst_bits, sizeof(dst_bits));
}

typedef struct { u32 addr; void (*fn)(Ctx*); } PS2FuncEntry;
extern const PS2FuncEntry ps2_func_table[];
extern const int ps2_func_count;
extern const unsigned ps2_entry_point;

#define PS2_RAM_SIZE (32u * 1024u * 1024u)
#define PS2_SPR_SIZE (16u * 1024u)
static inline u32 ps2_phys_addr(u32 a) {
    /* EE accelerated uncached RAM window maps 0x30100000..0x31FFFFFF
       onto physical 0x00100000..0x01FFFFFF. */
    if (a >= 0x30100000u && a < 0x32000000u) return a - 0x30000000u;
    return a & 0x1FFFFFFFu;
}
#define PS2_PHYS(a)  ps2_phys_addr((u32)(a))
#define PS2_IS_SPR(a) (((a) & ~0x3FFFu) == 0x70000000u)

extern u8 ps2_ram[PS2_RAM_SIZE];

u64  hw_read(u32 vaddr, int size);
void hw_write(u32 vaddr, u64 v, int size);
R128 hw_read128(u32 vaddr);
void hw_write128(u32 vaddr, R128 v);

#define DEF_RD(N, T, SZ) \
    static inline T rd##N(u32 a) { \
        if (PS2_IS_SPR(a)) return (T)hw_read(a, SZ); \
        u32 p = PS2_PHYS(a); \
        if ((u64)p + sizeof(T) <= PS2_RAM_SIZE) { T v; memcpy(&v, ps2_ram + p, sizeof v); return v; } \
        return (T)hw_read(a, SZ); \
    }
void ps2_ram_write_mark(u32 offset, size_t bytes);
void ps2_iop_ram_write_mark(void);
void ps2_spr_write_mark(void);
#define DEF_WR(N, T, SZ) \
    static inline void wr##N(u32 a, T v) { \
        if (PS2_IS_SPR(a)) { hw_write(a, v, SZ); return; } \
        u32 p = PS2_PHYS(a); \
        if ((u64)p + sizeof(T) <= PS2_RAM_SIZE) { memcpy(ps2_ram + p, &v, sizeof v); ps2_ram_write_mark(p, sizeof v); return; } \
        hw_write(a, v, SZ); \
    }
DEF_RD(8, u8, 1)   DEF_RD(16, u16, 2)   DEF_RD(32, u32, 4)   DEF_RD(64, u64, 8)
DEF_WR(8, u8, 1)   DEF_WR(16, u16, 2)   DEF_WR(32, u32, 4)   DEF_WR(64, u64, 8)

static inline R128 rd128(u32 a) {
    u32 al = a & ~15u;
    if (PS2_IS_SPR(al)) return hw_read128(al);
    u32 p = PS2_PHYS(al);
    R128 v;
    if ((u64)p + 16 <= PS2_RAM_SIZE) { memcpy(&v, ps2_ram + p, 16); return v; }
    return hw_read128(al);
}
static inline void wr128(u32 a, R128 v) {
    u32 al = a & ~15u;
    if (PS2_IS_SPR(al)) { hw_write128(al, v); return; }
    u32 p = PS2_PHYS(al);
    if ((u64)p + 16 <= PS2_RAM_SIZE) { memcpy(ps2_ram + p, &v, 16); ps2_ram_write_mark(p, 16u); return; }
    hw_write128(al, v);
}

#define SX32(x) ((u64)(s64)(s32)(u32)(x))

static inline s32 ps2_cvt_w_s(float val, u32 fcr31) {
    // FCR31.RM: 0=nearest-even, 1=zero, 2=+infinity, 3=-infinity.
    if (!isfinite(val)) return INT32_MIN;
    double x = (double)val;
    double rounded = 0.0;
    switch (fcr31 & 3u) {
    case 0: {
        double lo = floor(x);
        double frac = x - lo;
        if (frac < 0.5) rounded = lo;
        else if (frac > 0.5) rounded = lo + 1.0;
        else rounded = (fmod(fabs(lo), 2.0) == 0.0) ? lo : lo + 1.0;
        break;
    }
    case 1: rounded = trunc(x); break;
    case 2: rounded = ceil(x); break;
    default: rounded = floor(x); break;
    }
    // The PS2 FPU's integer indefinite result is 0x80000000 on invalid range.
    if (rounded < (double)INT32_MIN || rounded > (double)INT32_MAX) return INT32_MIN;
    return (s32)rounded;
}

static inline float ps2_rsqrt_s(float denominator, float numerator) {
    /* R5900 RSQRT.S computes Ft / sqrt(Fs). Preserve IEEE exceptional values. */
    return numerator / sqrtf(denominator);
}

static inline void ps2_mmi_paddw(R128* d, const R128* s, const R128* t) {
    u32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; i++) r[i] = a[i] + b[i];
    memcpy(d, r, 16);
}
static inline void ps2_mmi_psubw(R128* d, const R128* s, const R128* t) {
    u32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; i++) r[i] = a[i] - b[i];
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pcgtw(R128* d, const R128* s, const R128* t) {
    s32 a[4], b[4]; u32 r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; i++) r[i] = (a[i] > b[i]) ? 0xFFFFFFFFu : 0u;
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pmaxw(R128* d, const R128* s, const R128* t) {
    s32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; i++) r[i] = (a[i] > b[i]) ? a[i] : b[i];
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pminw(R128* d, const R128* s, const R128* t) {
    s32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; i++) r[i] = (a[i] < b[i]) ? a[i] : b[i];
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pceqw(R128* d, const R128* s, const R128* t) {
    u32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; i++) r[i] = (a[i] == b[i]) ? 0xFFFFFFFFu : 0u;
    memcpy(d, r, 16);
}

/* MMI1 operations. Unsigned add/sub operations saturate, unlike PADDW/PSUBW. */
static inline void ps2_mmi_padduw(R128* d, const R128* s, const R128* t) {
    u32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; ++i) { u64 v = (u64)a[i] + b[i]; r[i] = v > UINT32_MAX ? UINT32_MAX : (u32)v; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_psubuw(R128* d, const R128* s, const R128* t) {
    u32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; ++i) r[i] = a[i] < b[i] ? 0u : a[i] - b[i];
    memcpy(d, r, 16);
}
static inline void ps2_mmi_padduh(R128* d, const R128* s, const R128* t) {
    u16 a[8], b[8], r[8]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 8; ++i) { u32 v = (u32)a[i] + b[i]; r[i] = v > UINT16_MAX ? UINT16_MAX : (u16)v; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_psubuh(R128* d, const R128* s, const R128* t) {
    u16 a[8], b[8], r[8]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 8; ++i) r[i] = a[i] < b[i] ? 0u : (u16)(a[i] - b[i]);
    memcpy(d, r, 16);
}
static inline void ps2_mmi_paddub(R128* d, const R128* s, const R128* t) {
    u8 a[16], b[16], r[16]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 16; ++i) { unsigned v = (unsigned)a[i] + b[i]; r[i] = v > UINT8_MAX ? UINT8_MAX : (u8)v; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_psubub(R128* d, const R128* s, const R128* t) {
    u8 a[16], b[16], r[16]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 16; ++i) r[i] = a[i] < b[i] ? 0u : (u8)(a[i] - b[i]);
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pextuw(R128* d, const R128* s, const R128* t) {
    u32 a[4], b[4], r[4]; memcpy(a, s, 16); memcpy(b, t, 16);
    r[0] = b[2]; r[1] = a[2]; r[2] = b[3]; r[3] = a[3]; memcpy(d, r, 16);
}
static inline void ps2_mmi_pextuh(R128* d, const R128* s, const R128* t) {
    u16 a[8], b[8], r[8]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 4; ++i) { r[i * 2] = b[i + 4]; r[i * 2 + 1] = a[i + 4]; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pextub(R128* d, const R128* s, const R128* t) {
    u8 a[16], b[16], r[16]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 8; ++i) { r[i * 2] = b[i + 8]; r[i * 2 + 1] = a[i + 8]; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pabsw(R128* d, const R128* t) {
    u32 a[4], r[4]; memcpy(a, t, 16);
    for (int i = 0; i < 4; ++i) { s32 v; memcpy(&v, &a[i], 4); r[i] = v < 0 ? 0u - a[i] : a[i]; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pabsh(R128* d, const R128* t) {
    u16 a[8], r[8]; memcpy(a, t, 16);
    for (int i = 0; i < 8; ++i) { s16 v; memcpy(&v, &a[i], 2); r[i] = v < 0 ? (u16)(0u - a[i]) : a[i]; }
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pceqh(R128* d, const R128* s, const R128* t) {
    u16 a[8], b[8], r[8]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 8; ++i) r[i] = a[i] == b[i] ? UINT16_MAX : 0u;
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pminh(R128* d, const R128* s, const R128* t) {
    s16 a[8], b[8], r[8]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 8; ++i) r[i] = a[i] < b[i] ? a[i] : b[i];
    memcpy(d, r, 16);
}
static inline void ps2_mmi_pceqb(R128* d, const R128* s, const R128* t) {
    u8 a[16], b[16], r[16]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 16; ++i) r[i] = a[i] == b[i] ? UINT8_MAX : 0u;
    memcpy(d, r, 16);
}
static inline void ps2_mmi_padsbh(R128* d, const R128* s, const R128* t) {
    u16 a[8], b[8], r[8]; memcpy(a, s, 16); memcpy(b, t, 16);
    for (int i = 0; i < 8; ++i) r[i] = i < 4 ? (u16)(a[i] - b[i]) : (u16)(a[i] + b[i]);
    memcpy(d, r, 16);
}

static inline s32 ps2_sat_s32(s64 x) { return x > INT32_MAX ? INT32_MAX : (x < INT32_MIN ? INT32_MIN : (s32)x); }
static inline s16 ps2_sat_s16(s32 x) { return x > INT16_MAX ? INT16_MAX : (x < INT16_MIN ? INT16_MIN : (s16)x); }
static inline s8 ps2_sat_s8(s32 x) { return x > INT8_MAX ? INT8_MAX : (x < INT8_MIN ? INT8_MIN : (s8)x); }
static inline u32 ps2_asr32(u32 x, unsigned sh) { if (!sh) return x; return (x >> sh) | ((x & 0x80000000u) ? (~0u << (32u - sh)) : 0u); }
static inline u16 ps2_asr16(u16 x, unsigned sh) { if (!sh) return x; return (u16)((x >> sh) | ((x & 0x8000u) ? (u16)(0xFFFFu << (16u - sh)) : 0u)); }
#define PS2_MMI_LANE_HELPER(NAME, TYPE, COUNT, EXPR) \
static inline void NAME(R128* d, const R128* s, const R128* t) { TYPE a[COUNT], b[COUNT], r[COUNT]; memcpy(a,s,16); memcpy(b,t,16); for (int i=0;i<(COUNT);++i) r[i]=(TYPE)(EXPR); memcpy(d,r,16); }
PS2_MMI_LANE_HELPER(ps2_mmi_paddh,u16,8,(u32)a[i]+b[i])
PS2_MMI_LANE_HELPER(ps2_mmi_psubh,u16,8,(u32)a[i]-b[i])
PS2_MMI_LANE_HELPER(ps2_mmi_paddb,u8,16,(u32)a[i]+b[i])
PS2_MMI_LANE_HELPER(ps2_mmi_psubb,u8,16,(u32)a[i]-b[i])
#undef PS2_MMI_LANE_HELPER
static inline void ps2_mmi_pcgth(R128* d,const R128* s,const R128* t){s16 a[8],b[8];u16 r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<8;i++)r[i]=a[i]>b[i]?0xFFFFu:0;memcpy(d,r,16);}
static inline void ps2_mmi_pmaxh(R128* d,const R128* s,const R128* t){s16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<8;i++)r[i]=a[i]>b[i]?a[i]:b[i];memcpy(d,r,16);}
static inline void ps2_mmi_pcgtb(R128* d,const R128* s,const R128* t){s8 a[16],b[16];u8 r[16];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<16;i++)r[i]=a[i]>b[i]?0xFFu:0;memcpy(d,r,16);}
static inline void ps2_mmi_paddsw(R128*d,const R128*s,const R128*t){s32 a[4],b[4],r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=ps2_sat_s32((s64)a[i]+b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_psubsw(R128*d,const R128*s,const R128*t){s32 a[4],b[4],r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=ps2_sat_s32((s64)a[i]-b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_paddsh(R128*d,const R128*s,const R128*t){s16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<8;i++)r[i]=ps2_sat_s16((s32)a[i]+b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_psubsh(R128*d,const R128*s,const R128*t){s16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<8;i++)r[i]=ps2_sat_s16((s32)a[i]-b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_paddsb(R128*d,const R128*s,const R128*t){s8 a[16],b[16],r[16];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<16;i++)r[i]=ps2_sat_s8((s32)a[i]+b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_psubsb(R128*d,const R128*s,const R128*t){s8 a[16],b[16],r[16];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<16;i++)r[i]=ps2_sat_s8((s32)a[i]-b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_pextlw(R128*d,const R128*s,const R128*t){u32 a[4],b[4],r[4];memcpy(a,s,16);memcpy(b,t,16);r[0]=b[0];r[1]=a[0];r[2]=b[1];r[3]=a[1];memcpy(d,r,16);}
static inline void ps2_mmi_pextlh(R128*d,const R128*s,const R128*t){u16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++){r[2*i]=b[i];r[2*i+1]=a[i];}memcpy(d,r,16);}
static inline void ps2_mmi_pextlb(R128*d,const R128*s,const R128*t){u8 a[16],b[16],r[16];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<8;i++){r[2*i]=b[i];r[2*i+1]=a[i];}memcpy(d,r,16);}
static inline void ps2_mmi_ppacw(R128*d,const R128*s,const R128*t){u32 a[4],b[4],r[4];memcpy(a,s,16);memcpy(b,t,16);r[0]=b[0];r[1]=b[2];r[2]=a[0];r[3]=a[2];memcpy(d,r,16);}
static inline void ps2_mmi_ppach(R128*d,const R128*s,const R128*t){u16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++){r[i]=b[2*i];r[i+4]=a[2*i];}memcpy(d,r,16);}
static inline void ps2_mmi_ppacb(R128*d,const R128*s,const R128*t){u8 a[16],b[16],r[16];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<8;i++){r[i]=b[2*i];r[i+8]=a[2*i];}memcpy(d,r,16);}
static inline void ps2_mmi_pext5(R128*d,const R128*t){u16 a[8];u32 r[4];memcpy(a,t,16);for(int i=0;i<4;i++){u16 v=a[i*2];u32 al=(v&0x8000u)?0xFFu:0u, rr=(v>>10)&31u, gg=(v>>5)&31u, bb=v&31u;r[i]=(al<<24)|(((rr<<3)|(rr>>2))<<16)|(((gg<<3)|(gg>>2))<<8)|((bb<<3)|(bb>>2));}memcpy(d,r,16);}
static inline void ps2_mmi_ppac5(R128*d,const R128*t){u32 a[4];u16 r[8]={0};memcpy(a,t,16);for(int i=0;i<4;i++){u32 v=a[i];r[i*2+1]=(u16)(((v>>31)<<15)|(((v>>16)&0xFFu)>>3<<10)|(((v>>8)&0xFFu)>>3<<5)|((v&0xFFu)>>3));}memcpy(d,r,16);}
static inline void ps2_mmi_qfsrv(R128*d,const R128*s,const R128*t,u64 amount){u64 sh=amount&127u;if(sh==0){*d=*t;return;}if(sh<64){d->lo=(t->lo>>sh)|(t->hi<<(64-sh));d->hi=(t->hi>>sh)|(s->lo<<(64-sh));}else{u64 k=sh-64;d->lo=(t->hi>>k)|(s->lo<<(64-k));d->hi=(s->lo>>k)|(s->hi<<(64-k));}}
static inline void ps2_mmi_psllw(R128*d,const R128*t,unsigned sh){u32 a[4];memcpy(a,t,16);for(int i=0;i<4;i++)a[i]<<=sh&31u;memcpy(d,a,16);}
static inline void ps2_mmi_psrlw(R128*d,const R128*t,unsigned sh){u32 a[4];memcpy(a,t,16);for(int i=0;i<4;i++)a[i]>>=sh&31u;memcpy(d,a,16);}
static inline void ps2_mmi_psraw(R128*d,const R128*t,unsigned sh){u32 a[4];memcpy(a,t,16);for(int i=0;i<4;i++)a[i]=ps2_asr32(a[i],sh&31u);memcpy(d,a,16);}
static inline void ps2_mmi_psllh(R128*d,const R128*t,unsigned sh){u16 a[8];memcpy(a,t,16);for(int i=0;i<8;i++)a[i]=(u16)(a[i]<<(sh&15u));memcpy(d,a,16);}
static inline void ps2_mmi_psrlh(R128*d,const R128*t,unsigned sh){u16 a[8];memcpy(a,t,16);for(int i=0;i<8;i++)a[i]=(u16)(a[i]>>(sh&15u));memcpy(d,a,16);}
static inline void ps2_mmi_psrah(R128*d,const R128*t,unsigned sh){u16 a[8];memcpy(a,t,16);for(int i=0;i<8;i++)a[i]=ps2_asr16(a[i],sh&15u);memcpy(d,a,16);}
static inline void ps2_mmi_pcpyh(R128*d,const R128*t){u16 a[8],v;memcpy(a,t,16);v=a[0];for(int i=0;i<8;i++)a[i]=v;memcpy(d,a,16);}
static inline void ps2_mmi_pexch(R128*d,const R128*t){u16 a[8];memcpy(a,t,16);u16 v=a[3];a[3]=a[4];a[4]=v;memcpy(d,a,16);}
static inline void ps2_mmi_pexcw(R128*d,const R128*t){u32 a[4];memcpy(a,t,16);u32 v=a[1];a[1]=a[2];a[2]=v;memcpy(d,a,16);}
static inline void ps2_mmi_pexeh(R128*d,const R128*t){u16 a[8],r[8];memcpy(a,t,16);for(int i=0;i<8;i++)r[i]=a[(i^1)];memcpy(d,r,16);}
static inline void ps2_mmi_prevh(R128*d,const R128*t){u16 a[8],r[8];memcpy(a,t,16);for(int i=0;i<8;i++)r[i]=a[7-i];memcpy(d,r,16);}
static inline void ps2_mmi_pexew(R128*d,const R128*t){u32 a[4],r[4];memcpy(a,t,16);r[0]=a[1];r[1]=a[0];r[2]=a[3];r[3]=a[2];memcpy(d,r,16);}
static inline void ps2_mmi_prot3w(R128*d,const R128*t){u32 a[4],r[4];memcpy(a,t,16);r[0]=a[1];r[1]=a[2];r[2]=a[0];r[3]=a[3];memcpy(d,r,16);}
static inline void ps2_mmi_plzcw(R128*d,const R128*t){u32 a[4],r[4];memcpy(a,t,16);for(int i=0;i<4;i++){u32 x=a[i],sign=x>>31,mask=sign?~x:x;unsigned n=0;for(int b=30;b>=0&&((mask>>b)&1u)==0;b--)n++;r[i]=n;}memcpy(d,r,16);}
static inline void ps2_mmi_pinth(R128*d,const R128*s,const R128*t){u16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++){r[2*i]=b[i+4];r[2*i+1]=a[i+4];}memcpy(d,r,16);}
static inline void ps2_mmi_pinteh(R128*d,const R128*s,const R128*t){u16 a[8],b[8],r[8];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++){r[2*i]=b[2*i];r[2*i+1]=a[2*i];}memcpy(d,r,16);}
static inline void ps2_mmi_pmultw(Ctx*c,const R128*s,const R128*t){s32 a[4],b[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<2;i++){s64 p=(s64)a[i*2]*(s64)b[i*2];if(i==0)c->LO=(u64)p;else c->LO1=(u64)p;}}
static inline void ps2_mmi_pdivw(Ctx*c,const R128*s,const R128*t){s32 a[4],b[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<2;i++){s32 x=a[i*2],y=b[i*2];u64 q=0,r=0;if(y){if(x==INT32_MIN&&y==-1){q=(u32)INT32_MIN;r=0;}else{q=(u32)(x/y);r=(u32)(x%y);}}if(i==0){c->LO=SX32(q);c->HI=SX32(r);}else{c->LO1=SX32(q);c->HI1=SX32(r);}}}
static inline void ps2_mmi_pmaddw(R128*d,const R128*s,const R128*t){s32 a[4],b[4];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)((s64)a[i]*(s64)b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_pmsubw(R128*d,const R128*s,const R128*t){s32 a[4],b[4];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)(0-(u64)((s64)a[i]*(s64)b[i]));memcpy(d,r,16);}
static inline void ps2_mmi_pmadduw(R128*d,const R128*s,const R128*t){u32 a[4],b[4],r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)((u64)a[i]*b[i]);memcpy(d,r,16);}
static inline void ps2_mmi_psravw(R128*d,const R128*s,const R128*t){u32 a[4],b[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)a[i]=ps2_asr32(b[i],a[i]&31u);memcpy(d,a,16);}
static inline void ps2_mmi_div1(Ctx*c,u64 rs,u64 rt,int uns){u32 a=(u32)rs,b=(u32)rt;if(!b){c->LO1=SX32(uns?0xFFFFFFFFu:(a>>31?1u:0xFFFFFFFFu));c->HI1=SX32(a);}else if(!uns&&a==0x80000000u&&b==0xFFFFFFFFu){c->LO1=SX32(0x80000000u);c->HI1=0;}else{c->LO1=SX32(uns?a/b:(u32)((s32)a/(s32)b));c->HI1=SX32(uns?a%b:(u32)((s32)a%(s32)b));}}
static inline void ps2_mmi_pdivbw(Ctx*c,u64 rs,u64 rt){u32 div=(u32)rt&0xFFFFu;u32 a[4];memcpy(a,&rs,8);if(!div)return;for(int i=0;i<4;i++){s32 x=(s32)a[i];c->LO=(u64)(u32)(x/(s32)div);}}
static inline void ps2_mmi_pmaddh(R128*d,const R128*s,const R128*t){s16 a[8],b[8];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)((s32)a[i*2]*b[i*2]+(s32)a[i*2+1]*b[i*2+1]);memcpy(d,r,16);}
static inline void ps2_mmi_pmsubh(R128*d,const R128*s,const R128*t){s16 a[8],b[8];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)(-((s32)a[i*2]*b[i*2]+(s32)a[i*2+1]*b[i*2+1]));memcpy(d,r,16);}
static inline void ps2_mmi_phmadh(R128*d,const R128*s,const R128*t){s16 a[8],b[8];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)((s32)a[i*2]*b[i*2]+(s32)a[i*2+1]*b[i*2+1]);memcpy(d,r,16);}
static inline void ps2_mmi_phmsbh(R128*d,const R128*s,const R128*t){s16 a[8],b[8];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)((s32)a[i*2]*b[i*2]-(s32)a[i*2+1]*b[i*2+1]);memcpy(d,r,16);}
static inline void ps2_mmi_pmulth(R128*d,const R128*s,const R128*t){s16 a[8],b[8];u32 r[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<4;i++)r[i]=(u32)((s32)a[i*2]*b[i*2]);memcpy(d,r,16);}
static inline void ps2_mmi_pmultuw(Ctx*c,const R128*s,const R128*t){u32 a[4],b[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<2;i++){u64 p=(u64)a[i*2]*b[i*2];if(i==0)c->LO=(u32)p,c->HI=(u32)(p>>32);else c->LO1=(u32)p,c->HI1=(u32)(p>>32);}}
static inline void ps2_mmi_pdivuw(Ctx*c,const R128*s,const R128*t){u32 a[4],b[4];memcpy(a,s,16);memcpy(b,t,16);for(int i=0;i<2;i++){u32 x=a[i*2],y=b[i*2];u32 q=y?x/y:UINT32_MAX,r=y?x%y:x;if(i==0){c->LO=SX32(q);c->HI=SX32(r);}else{c->LO1=SX32(q);c->HI1=SX32(r);}}}

static inline u64 ps2_lwl(u32 a, u64 rt) {
    u32 sh = (a & 3) * 8, m = rd32(a & ~3u);
    return SX32(((u32)rt & (0x00FFFFFFu >> sh)) | (m << (24 - sh)));
}
static inline u64 ps2_lwr(u32 a, u64 rt) {
    u32 sh = (a & 3) * 8, m = rd32(a & ~3u);
    return SX32(((u32)rt & (0xFFFFFF00u << (24 - sh))) | (m >> sh));
}
static inline void ps2_swl(u32 a, u64 rt) {
    u32 sh = (a & 3) * 8, al = a & ~3u, m = rd32(al);
    wr32(al, (m & (0xFFFFFF00u << sh)) | ((u32)rt >> (24 - sh)));
}
static inline void ps2_swr(u32 a, u64 rt) {
    u32 sh = (a & 3) * 8, al = a & ~3u, m = rd32(al);
    wr32(al, (m & (0x00FFFFFFu >> (24 - sh))) | ((u32)rt << sh));
}
static inline u64 ps2_ldl(u32 a, u64 rt) {
    u32 sh = (a & 7u) * 8u;
    u64 m = rd64(a & ~7u);
    u64 mask = 0x00FFFFFFFFFFFFFFull >> sh;
    return (rt & mask) | (m << (56u - sh));
}
static inline u64 ps2_ldr(u32 a, u64 rt) {
    u32 sh = (a & 7u) * 8u;
    u64 m = rd64(a & ~7u);
    u64 mask = 0xFFFFFFFFFFFFFF00ull << (56u - sh);
    return (rt & mask) | (m >> sh);
}
static inline void ps2_sdl(u32 a, u64 rt) {
    u32 sh = (a & 7u) * 8u, al = a & ~7u;
    u64 m = rd64(al);
    u64 mask = 0xFFFFFFFFFFFFFF00ull << sh;
    wr64(al, (m & mask) | (rt >> (56u - sh)));
}
static inline void ps2_sdr(u32 a, u64 rt) {
    u32 sh = (a & 7u) * 8u, al = a & ~7u;
    u64 m = rd64(al);
    u64 mask = 0x00FFFFFFFFFFFFFFull >> (56u - sh);
    wr64(al, (m & mask) | (rt << sh));
}

static inline void ps2_div(Ctx* c, u64 a, u64 b) {
    s32 x = (s32)a, y = (s32)b;
    if (y == 0)                         { c->LO = SX32(x < 0 ? 1 : -1); c->HI = SX32(x); }
    else if (x == INT32_MIN && y == -1) { c->LO = SX32(x); c->HI = 0; }
    else                                { c->LO = SX32(x / y); c->HI = SX32(x % y); }
}
static inline void ps2_divu(Ctx* c, u64 a, u64 b) {
    u32 x = (u32)a, y = (u32)b;
    if (y == 0) { c->LO = SX32(-1); c->HI = SX32(x); }
    else        { c->LO = SX32(x / y); c->HI = SX32(x % y); }
}

void ps2_call(Ctx* c, u32 addr);
void ps2_eret(Ctx* c);
void ps2_vu0_call(Ctx* c, u32 word);
u32 ps2_find_address(u32 start, u32 end, u32 target);
void ps2_syscall(Ctx* c);
void ps2_break(Ctx* c, u32 word);
void ps2_runtime_set_trace(int syscalls, int exceptions, int mmio);
void ps2_runtime_set_pc(u32 pc);
extern u64 g_ee_instruction_budget;
extern int g_iop_initialized;
int ps2_runtime_instruction_tick(Ctx* c, u32 pc);
int ps2_runtime_loop_tick(Ctx* c, u32 pc);
int ps2_runtime_call_enter(Ctx* c, u32 addr);
void ps2_runtime_call_leave(void);
u32 ps2_runtime_get_syscall_count(void);
u32 ps2_runtime_get_exception_count(void);
u32 ps2_runtime_get_mmio_trace_count(void);
void ps2_unimpl(Ctx* c, u32 pc, u32 word);

void gs_init(void);
void gs_gif_write(const R128* qword);
void gs_vsync(void);
void ps2_ee_intc_raise(u32 bits);
void gs_shutdown(void);
u16 gs_pad_read(u32 port);

/* Host-backed IOP development bridge. Paths are sandboxed under iop_root. */
int ps2_iop_set_root(const char* root);
int ps2_iop_open(const char* path, int mode); /* 0=read, 1=write, 2=append, 3=read/write */
int ps2_iop_read(int fd, void* dst, u32 bytes);
int ps2_iop_write(int fd, const void* src, u32 bytes);
s64 ps2_iop_seek(int fd, s64 offset, int origin);
int ps2_iop_close(int fd);
int ps2_iop_boot(const char* bios_path);
void ps2_runtime_sif_dma_test_init(void);
int ps2_runtime_iop_dma_test_write(u32 address, u32 value);
int ps2_runtime_iop_dma_test_read(u32 address, u32* value);
u8* ps2_runtime_iop_ram_test_ptr(void);
u64 ps2_iop_run_steps(u64 instruction_budget, const char* phase);
int ps2_iop_load_irx(const char* module_path);
int ps2_iop_link_irx_imports(void);
u16 ps2_pad_read(u32 port); /* PS2 active-low 16-bit button mask */
unsigned ps2_runtime_get_unimplemented_count(void);
unsigned ps2_runtime_get_unmapped_count(void);
u32 ps2_runtime_get_heap_base(void);
u32 ps2_runtime_get_heap_limit(void);
u32 ps2_runtime_get_main_stack_pointer(void);

#ifdef __cplusplus
}
#endif
#endif
)";

static const char* RUNTIME_C = R"(#include "ps2_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include "dma0.h"
#include "vif0.h"
#include "vu0_micro.h"
#include "vu1_core.h"
#include "vif1.h"
#include "dma1.h"
#include "sif.h"
#include "iop_cpu.h"
#include "iop_elf.h"
#include "iop_dma.h"
#include "vu0_micro.c"
#include "vif0.c"
#include "dma0.c"
#include "vu1_core.c"
#include "vif1.c"
#include "dma1.c"
#include "sif.c"
#include "iop_cpu.c"
#include "iop_elf.c"
#include "iop_dma.c"
u8 ps2_ram[PS2_RAM_SIZE];
static DMA0State g_dma0;
static VU0State g_vu0;
static VIF0State g_vif0;
static DMA1State g_dma1;
static VU1State g_vu1;
static VIF1State g_vif1;
static SIFState g_sif;
static IOPCPU g_iop_cpu;
static IOPDMAState g_iop_dma;
typedef struct {
    u32 chcr, madr, qwc, tadr;
    int active, error;
    u32 chain_tag_active, chain_tag_end, chain_tag_irq, chain_tag_spr;
} Ps2EeSifDma;
static Ps2EeSifDma g_ee_sif0, g_ee_sif1;
static void ps2_ee_sif_dma_service(void);
static void ps2_ee_sif_dma_write(u32 address, u64 value, int size, u32 base);
static u32 g_ee_d_stat = 0u, g_ee_d_ctrl = 1u;
static u8* g_iop_bios = NULL;
static size_t g_iop_bios_size = 0u;
int g_iop_initialized = 0;
static int g_iop_boot_config_staged = 0;
static int g_iop_trace = 0;
static int g_iop_config_read_trace_armed = 0;
static u32 g_iop_scheduler_accumulator = 0u;
static u32 g_iop_sif_trace_reads = 0u, g_iop_sif_trace_writes = 0u;
static u32 g_iop_boot_loop_trace = 0u;
static int g_iop_scheduler_logged = 0;
static u32 g_iop_exc_last_code = UINT32_MAX, g_iop_exc_last_pc = UINT32_MAX;
static u32 g_iop_exc_last_instruction = UINT32_MAX, g_iop_exc_last_bad = UINT32_MAX;
static u32 g_iop_exc_last_cause = UINT32_MAX, g_iop_exc_last_status = UINT32_MAX;
static u64 g_iop_exc_repeated = 0u;
static u32 g_iop_exc_unique_emitted = 0u;
static int g_iop_exc_suppression_reported = 0;
static int g_iop_exc_last_emitted = 0;
static IOPIrxRegistry g_iop_exports;
static IOPElfImage g_iop_modules[IOP_IRX_MAX_MODULES];
static u32 g_iop_module_count = 0u;
static u32 g_iop_module_cursor = 0x00010000u;
static int g_vu0_initialized = 0;
static int g_vu1_initialized = 0;
static void ps2_vu0_runtime_init(void);
static u8 ps2_spr[PS2_SPR_SIZE];
static int g_exit_requested = 0;
static int g_strict_mode = 0;
static u32 g_gs_csr = 0;
static u32 g_hw_unmapped_count = 0;
static u32 g_unimpl_count = 0;
static u32 g_next_tid = 1;
static u32 g_current_tid = 1;
static u32 g_intc_mask = 0, g_dmac_mask = 0;
static u32 g_ee_intc_stat = 0u, g_ee_intc_mask = 0u;
void ps2_ee_intc_raise(u32 bits) { g_ee_intc_stat |= bits; }
static u32 g_main_stack_base = 0;
static u32 g_main_stack_pointer = 0;
static u32 g_heap_base = 0;
static u32 g_heap_limit = 0x01F00000u;
/* PS2SDK EE kernel syscall table: KSEG0 0x80011F80 -> EE RAM offset 0x00011F80.
   Keep registrations guest-visible so FindAddress and guest-side kernel patches
   observe the same words that syscall dispatch consumes. */
#define PS2_KERNEL_SYSCALL_TABLE_PHYS 0x00011F80u
static int ps2_kernel_syscall_entry_offset(s32 syscall_number, u32* offset) {
    const s64 value = (s64)PS2_KERNEL_SYSCALL_TABLE_PHYS + (s64)syscall_number * 4;
    if (!offset || value < 0 || value + 4 > (s64)PS2_RAM_SIZE || (value & 3) != 0)
        return 0;
    *offset = (u32)value;
    return 1;
}
static u32 ps2_syscall_handler_get(s32 syscall_number) {
    u32 offset = 0u, handler = 0u;
    if (ps2_kernel_syscall_entry_offset(syscall_number, &offset))
        memcpy(&handler, ps2_ram + offset, sizeof(handler));
    return handler;
}
static int ps2_syscall_handler_set(s32 syscall_number, u32 handler) {
    u32 offset = 0u;
    if (!ps2_kernel_syscall_entry_offset(syscall_number, &offset)) return 0;
    memcpy(ps2_ram + offset, &handler, sizeof(handler));
    ps2_ram_write_mark(offset, sizeof(handler));
    return 1;
}
static int g_trace_syscalls = 0, g_trace_exceptions = 0, g_trace_mmio = 0;
static u32 g_guest_pc = 0;
static u64 g_ee_loop_count = 0, g_ee_loop_budget = 0;
u64 g_ee_instruction_budget = 0;
static u64 g_ee_instruction_count = 0;
static u32 g_ps2_call_depth = 0;
static u32 g_syscall_count = 0, g_exception_count = 0, g_mmio_trace_count = 0;
static u64 g_sif_getreg_calls = 0u, g_sif_smflag_polls = 0u;
static u64 g_ee_iop_ram_write_count = 0u, g_ee_sif_reg_write_count = 0u;
static u32 g_sif_getreg_last_index = 0u, g_sif_getreg_last_value = 0u;
static u32 g_findaddress_trace_count = 0;
static u64 g_findaddress_cache_clock = 0u;
static u64 g_findaddress_cache_builds = 0u, g_findaddress_cache_hits = 0u;
static u64 g_findaddress_iop_generation = 1u, g_findaddress_spr_generation = 1u;
#define PS2_TRACE_EVENT_LIMIT 512u
#define PS2_MMIO_HOT_SLOTS 128u
typedef struct {
    u32 pc, address, count;
    int width, is_write, used;
} Ps2MmioHot;
static Ps2MmioHot g_mmio_hot[PS2_MMIO_HOT_SLOTS];

#define IOP_FILE_SLOTS 32
static FILE* g_iop_files[IOP_FILE_SLOTS];
static char g_iop_root[512] = ".";

typedef struct { u32 addr; u8 value; int used; } HwShadowByte;
static HwShadowByte g_hw_shadow[4096];

typedef struct {
    u32 id, func, stack, stack_size, gp, priority, status, args;
    int used;
} Ps2Thread;
static Ps2Thread g_threads[64];

typedef struct { int count, max_count, used; } Ps2Sema;
static Ps2Sema g_semas[64];
typedef struct { u32 id, handler, arg; int channel, used, enabled; } Ps2DmacHandler;
static Ps2DmacHandler g_dmac_handlers[32];
static u32 g_next_dmac_handler_id = 1u;
static u32 g_osd_config_param = 0u;
static u8 g_osd_config2[4] = {0u, 0u, 0u, 0u};

void ps2_runtime_set_trace(int syscalls, int exceptions, int mmio) {
    g_trace_syscalls = syscalls != 0;
    g_trace_exceptions = exceptions != 0;
    g_trace_mmio = mmio != 0;
    g_syscall_count = 0;
    g_sif_getreg_calls = 0u;
    g_sif_smflag_polls = 0u;
    g_sif_getreg_last_index = 0u;
    g_sif_getreg_last_value = 0u;
    g_findaddress_trace_count = 0;
    g_exception_count = 0;
    g_mmio_trace_count = 0;
    g_iop_exc_last_code = UINT32_MAX;
    g_iop_exc_last_pc = UINT32_MAX;
    g_iop_exc_last_instruction = UINT32_MAX;
    g_iop_exc_last_bad = UINT32_MAX;
    g_iop_exc_last_cause = UINT32_MAX;
    g_iop_exc_last_status = UINT32_MAX;
    g_iop_exc_repeated = 0u;
    g_iop_exc_unique_emitted = 0u;
    g_iop_exc_suppression_reported = 0;
    g_iop_exc_last_emitted = 0;
    memset(g_mmio_hot, 0, sizeof(g_mmio_hot));
}
u32 ps2_runtime_get_syscall_count(void) { return g_syscall_count; }
u32 ps2_runtime_get_exception_count(void) { return g_exception_count; }
u32 ps2_runtime_get_mmio_trace_count(void) { return g_mmio_trace_count; }
void ps2_runtime_set_pc(u32 pc) { g_guest_pc = pc; }
int ps2_runtime_loop_tick(Ctx* c, u32 pc) {
    (void)c;
    if (g_exit_requested) return 0;
    if (g_ee_loop_budget == 0u) return 1;
    if (g_ee_loop_count >= g_ee_loop_budget) {
        fprintf(stderr, "[ps2] EE loop budget exhausted at pc=%08X loops=%llu\\n",
                pc, (unsigned long long)g_ee_loop_count);
        g_exit_requested = 1;
        return 0;
    }
    ++g_ee_loop_count;
    g_guest_pc = pc;
    return 1;
}
int ps2_runtime_instruction_tick(Ctx* c, u32 pc) {
    (void)c;
    if (g_exit_requested) return 0;

    /* EE:IOP clocks are 294.912:36.864 MHz (8:1). The generated EE code
       calls this hook even when the EE instruction budget is disabled if IOP
       is active. Advance eight IOP instructions per 64 EE instructions. */
    if (g_iop_initialized && ++g_iop_scheduler_accumulator >= 64u) {
        g_iop_scheduler_accumulator = 0u;
        if (!g_iop_scheduler_logged) {
            fprintf(stderr, "[iop] interleaved EE/IOP scheduler active ratio=8:1\\n");
            g_iop_scheduler_logged = 1;
        }
        (void)ps2_iop_run_steps(8u, "interleaved");
    }

    if (g_ee_instruction_budget == 0u) {
        g_guest_pc = pc;
        return 1;
    }
    if (g_ee_instruction_count >= g_ee_instruction_budget) {
        fprintf(stderr, "[ps2] EE instruction budget exhausted at pc=%08X instructions=%llu\\n",
                pc, (unsigned long long)g_ee_instruction_count);
        g_exit_requested = 1;
        return 0;
    }
    ++g_ee_instruction_count;
    g_guest_pc = pc;
    return 1;
}
int ps2_runtime_call_enter(Ctx* c, u32 addr) {
    if (g_exit_requested) return 0;
    if (g_ps2_call_depth >= 1024u) {
        fprintf(stderr, "[ps2] EE call-depth limit reached at pc=%08X target=%08X\\n",
                c ? c->pc : 0u, addr);
        g_exit_requested = 1;
        return 0;
    }
    ++g_ps2_call_depth;
    return 1;
}
void ps2_runtime_call_leave(void) {
    if (g_ps2_call_depth) --g_ps2_call_depth;
}
/* The trace summary is only used by the standalone runner, not library harnesses. */
#ifndef PS2_RUNTIME_NO_MAIN
static void ps2_trace_mmio_hotspots(void) {
    if (!g_trace_mmio) return;
    u32 emitted = 0;
    for (u32 rank = 0; rank < 8u; ++rank) {
        Ps2MmioHot* best = NULL;
        for (u32 i = 0; i < PS2_MMIO_HOT_SLOTS; ++i) {
            Ps2MmioHot* candidate = &g_mmio_hot[i];
            if (!candidate->used || candidate->count < 2u) continue;
            if (!best || candidate->count > best->count) best = candidate;
        }
        if (!best) break;
        fprintf(stderr, "[trace:mmio-hot] pc=%08X addr=%08X op=%s width=%d repeats=%u\n",
                best->pc, best->address, best->is_write ? "write" : "read",
                best->width, best->count);
        best->used = 0;
        ++emitted;
    }
    if (!emitted) fprintf(stderr, "[trace:mmio-hot] no repeated unmapped MMIO accesses\n");
}
#endif

static void ps2_trace_syscall(Ctx* c, s32 nr, u32 id, const char* phase) {
    if (strcmp(phase, "enter") == 0) ++g_syscall_count;
    if (!g_trace_syscalls) return;
    if (g_syscall_count > PS2_TRACE_EVENT_LIMIT) {
        if (g_syscall_count == PS2_TRACE_EVENT_LIMIT + 1u)
            fprintf(stderr, "[trace:syscall] further events suppressed (counting continues)\n");
        return;
    }
    fprintf(stderr,
            "[trace:syscall] #%u %s pc=%08X nr=%d id=%u a0=%08X a1=%08X a2=%08X a3=%08X v0=%08X tid=%u ra=%08X\n",
            g_syscall_count, phase, c->pc, nr, id,
            (u32)c->r[4].lo, (u32)c->r[5].lo, (u32)c->r[6].lo,
            (u32)c->r[7].lo, (u32)c->r[2].lo, g_current_tid, (u32)c->r[31].lo);
}

static void ps2_trace_find_address(Ctx* c, u32 start, u32 end, u32 target, u32 result) {
    if (!g_trace_syscalls) return;
    const u32 count = ++g_findaddress_trace_count;
    /* Keep the diagnostic useful after the generic syscall trace is capped. */
    if (count > 64u && (count % 10000u) != 0u) return;
    const u32 ra = (u32)c->r[31].lo;
    const u32 caller = ra >= 8u ? ra - 8u : 0u;
    fprintf(stderr,
            "[trace:findaddress] #%u pc=%08X caller=%08X ra=%08X start=%08X end=%08X target=%08X a3=%08X result=%08X tid=%u\n",
            count, c->pc, caller, ra, start, end, target,
            (u32)c->r[7].lo, result, g_current_tid);
}

static void ps2_trace_exception(const char* kind, Ctx* c, u32 pc, u32 word,
                               u32 status, u32 epc, u32 target) {
    ++g_exception_count;
    if (!g_trace_exceptions) return;
    if (g_exception_count > PS2_TRACE_EVENT_LIMIT) {
        if (g_exception_count == PS2_TRACE_EVENT_LIMIT + 1u)
            fprintf(stderr, "[trace:exception] further events suppressed (counting continues)\n");
        return;
    }
    fprintf(stderr,
            "[trace:exception] #%u %s pc=%08X word=%08X status=%08X epc=%08X target=%08X\n",
            g_exception_count, kind, pc, word, status, epc, target);
    (void)c;
}

static void ps2_trace_unmapped_mmio(const char* operation, u32 address, int size, u64 value) {
    ++g_mmio_trace_count;
    if (!g_trace_mmio) return;
    const int is_write = strcmp(operation, "write") == 0;
    Ps2MmioHot* hot = NULL;
    Ps2MmioHot* free_slot = NULL;
    for (u32 i = 0; i < PS2_MMIO_HOT_SLOTS; ++i) {
        Ps2MmioHot* candidate = &g_mmio_hot[i];
        if (candidate->used && candidate->pc == g_guest_pc &&
            candidate->address == address && candidate->width == size * 8 &&
            candidate->is_write == is_write) {
            hot = candidate;
            break;
        }
        if (!candidate->used && !free_slot) free_slot = candidate;
    }
    if (!hot) hot = free_slot;
    if (hot) {
        if (!hot->used) {
            hot->pc = g_guest_pc;
            hot->address = address;
            hot->width = size * 8;
            hot->is_write = is_write;
            hot->used = 1;
        }
        ++hot->count;
    }
    if (g_mmio_trace_count > PS2_TRACE_EVENT_LIMIT) {
        if (g_mmio_trace_count == PS2_TRACE_EVENT_LIMIT + 1u)
            fprintf(stderr, "[trace:mmio] further unmapped accesses suppressed (counting continues)\n");
        return;
    }
    fprintf(stderr, "[trace:mmio] #%u %s pc=%08X addr=%08X width=%d value=%016llX\n",
            g_mmio_trace_count, operation, g_guest_pc, address, size * 8,
            (unsigned long long)value);
}

static void ps2_runtime_error(const char* what, u32 a, u32 b) {
    static u32 emitted = 0;
    static u32 suppressed = 0;
    if (emitted < 100u) {
        fprintf(stderr, "[ps2] %s (0x%08X, 0x%08X)%s\n", what, a, b,
                g_strict_mode ? " [strict: abort]" : " [permissive: continuing]");
        ++emitted;
    } else {
        ++suppressed;
        if (suppressed == 1u)
            fprintf(stderr, "[ps2] further permissive diagnostics suppressed (counters remain active)\n");
    }
    if (g_strict_mode) abort();
}

static u32 ps2_normalize_kernel_alias(u32 addr);

void ps2_call(Ctx* c, u32 addr) {
    if (!ps2_runtime_call_enter(c, addr)) return;
    addr = ps2_normalize_kernel_alias(addr);
    int lo = 0, hi = ps2_func_count - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        u32 a = ps2_func_table[mid].addr;
        if (a == addr) {
            ps2_func_table[mid].fn(c);
            ps2_runtime_call_leave();
            return;
        }
        if (a < addr) lo = mid + 1; else hi = mid - 1;
    }
    c->r[2].lo = (u64)(s64)-1;
    ps2_runtime_error("call to unrecompiled address", addr, 0);
    ps2_runtime_call_leave();
}

void ps2_eret(Ctx* c) {
    /* R5900 ERET: ERL selects ErrorEPC (CP0 30); otherwise select EPC (CP0 14). */
    const u32 status = c->cop0[12];
    u32 target = 0;
    if ((status & 0x4u) != 0u) {
        c->cop0[12] = status & ~0x4u;
        target = c->cop0[30];
    } else {
        c->cop0[12] = status & ~0x2u;
        target = c->cop0[14];
    }
    ps2_trace_exception("ERET", c, c->pc, 0u, status,
                        (status & 0x4u) ? c->cop0[30] : c->cop0[14], target);
    ps2_call(c, target);
}

void ps2_vu0_call(Ctx* c, u32 word) {
    (void)c;
    ps2_vu0_runtime_init();
    const u32 fn = word & 63u;
    VU0Result result;
    if (fn == 56u) result = vu0_call_micro(&g_vu0, (u16)((word >> 6) & 0x7fffu), 100000u);
    else if (fn == 57u) result = vu0_call_micro_reg(&g_vu0, 100000u);
    else { ps2_runtime_error("invalid VU0 micro call", word, fn); return; }
    if (result != VU0_OK)
        ps2_runtime_error("VU0 microprogram execution failed", word, (u32)result);
}

void ps2_unimpl(Ctx* c, u32 pc, u32 word) {
    ++g_unimpl_count;
    ps2_trace_exception("UNIMPLEMENTED", c, pc, word, c->cop0[12], c->cop0[14], 0u);
    c->r[2].lo = 0;
    ps2_runtime_error("UNIMPLEMENTED instruction", pc, word);
}

void ps2_break(Ctx* c, u32 word) {
    ps2_trace_exception("BREAK", c, c->pc, word, c->cop0[12], c->cop0[14], 0u);
    ps2_runtime_error("BREAK exception", c->pc, word);
}

unsigned ps2_runtime_get_unimplemented_count(void) { return g_unimpl_count; }
unsigned ps2_runtime_get_unmapped_count(void) { return g_hw_unmapped_count; }

static int ps2_mem_span(u32 addr, u32 bytes, u8** out) {
    if (bytes == 0) return 0;
    if (PS2_IS_SPR(addr)) {
        u32 off = addr & 0x3FFFu;
        if ((u64)off + bytes > PS2_SPR_SIZE) return 0;
        *out = ps2_spr + off;
        return 1;
    }
    u32 phys = PS2_PHYS(addr);
    if (phys >= 0x1C000000u && (u64)phys + bytes <= 0x1C800000u) {
        const u32 offset = (phys - 0x1C000000u) & (u32)(sizeof(g_sif.iop_ram) - 1u);
        if ((u64)offset + bytes > sizeof(g_sif.iop_ram)) return 0;
        *out = g_sif.iop_ram + offset;
        return 1;
    }
    if ((u64)phys + bytes > PS2_RAM_SIZE) return 0;
    *out = ps2_ram + phys;
    return 1;
}
static int ps2_iop_is_ee_ram_span(const u8* memory, size_t bytes) {
    const uintptr_t address = (uintptr_t)memory;
    const uintptr_t begin = (uintptr_t)ps2_ram;
    return memory && address >= begin &&
        address - begin <= PS2_RAM_SIZE &&
        bytes <= (size_t)(PS2_RAM_SIZE - (address - begin));
}

/* Trace every bulk path that can modify shared IOP RAM, not only channel DMA. */
static void ps2_iop_trace_memory_write(const char* engine, u32 address,
                                       const u8* destination, size_t bytes) {
    static u32 memory_write_trace_count = 0u;
    if (!g_iop_trace || !engine || !destination || bytes == 0u ||
        bytes > UINT32_MAX) return;

    const uintptr_t pointer = (uintptr_t)destination;
    const uintptr_t begin = (uintptr_t)g_sif.iop_ram;
    if (pointer < begin || pointer - begin > sizeof(g_sif.iop_ram) ||
        bytes > sizeof(g_sif.iop_ram) - (pointer - begin)) return;

    const u32 physical = (u32)(pointer - begin);
    const u64 write_end = (u64)physical + (u64)bytes;
    const int touches_loadcore = physical < 0x600u && write_end > 0x500u;
    const int touches_exports = physical < 0x1CE0u && write_end > 0x1C60u;
    const int touches_config = physical < 0x20100u && write_end > 0x20000u;
    if (!(touches_loadcore || touches_exports || touches_config) ||
        memory_write_trace_count >= 128u) return;

    ++memory_write_trace_count;
    fprintf(stderr,
        "[iop:%s-memory-write] n=%u address=%08X physical=%08X bytes=%zu "
        "loadcore=%d exports=%d config=%d data=",
        engine, memory_write_trace_count, address, physical, bytes,
        touches_loadcore, touches_exports, touches_config);
    const size_t preview = bytes < 32u ? bytes : 32u;
    for (size_t i = 0u; i < preview; ++i)
        fprintf(stderr, "%02X", destination[i]);
    if (bytes > preview) fprintf(stderr, "...");
    fputc('\n', stderr);

    if (touches_loadcore) {
        const u32 dump_start = physical > 0x500u ? physical : 0x500u;
        const u32 dump_end = write_end < 0x600u ? (u32)write_end : 0x600u;
        for (u32 at = dump_start & ~3u; at < dump_end; at += 4u) {
            u32 word = 0u;
            memcpy(&word, g_sif.iop_ram + at, sizeof(word));
            fprintf(stderr, "[iop:%s-loadcore-word] %08X: %08X\n",
                    engine, at, word);
        }
    }
}

static u8* ps2_iop_sif_set_dma_destination(const SIFDmaTransfer* transfer) {
    if (!transfer || transfer->size == 0u) return NULL;
    u8* source = NULL;
    if (!ps2_mem_span(transfer->src, transfer->size, &source) ||
        !ps2_iop_is_ee_ram_span(source, transfer->size)) return NULL;
    return sif_iop_memory(&g_sif, transfer->dest, transfer->size);
}

static void ps2_mark_guest_write(u8* destination, u32 bytes) {
    if (!destination || bytes == 0u) return;
    const uintptr_t dst = (uintptr_t)destination;
    const uintptr_t ram = (uintptr_t)ps2_ram;
    const uintptr_t iop = (uintptr_t)g_sif.iop_ram;
    const uintptr_t spr = (uintptr_t)ps2_spr;
    if (dst >= ram && dst + bytes <= ram + PS2_RAM_SIZE)
        ps2_ram_write_mark((u32)(dst - ram), bytes);
    else if (dst >= iop && dst + bytes <= iop + sizeof(g_sif.iop_ram)) {
        const u32 offset = (u32)(dst - iop);
        ++g_ee_iop_ram_write_count;
        if (g_ee_iop_ram_write_count <= 64u ||
            (((u64)offset <= 0x58u && (u64)offset + bytes > 0x58u) &&
             (g_ee_iop_ram_write_count % 65536u) == 0u)) {
            u32 first = 0u;
            memcpy(&first, destination, bytes >= 4u ? 4u : bytes);
            fprintf(stderr, "[ee:iop-ram-bulk-write] n=%llu offset=%08X bytes=%u first=%08X\n",
                (unsigned long long)g_ee_iop_ram_write_count, offset, bytes, first);
        }
        ps2_iop_ram_write_mark();
    }
    else if (dst >= spr && dst + bytes <= spr + PS2_SPR_SIZE)
        ps2_spr_write_mark();
}
static u32 ps2_osd_get_entry_address(u32 syscall_number, u32 start_index) {
    /* The retail OSD patch copied a six-entry { syscall, handler } table to
       0x80076710; its GetEntryAddress stub searches this table, not the main
       EE kernel syscall table at 0x80011F80. */
    u8* raw = NULL;
    if (!ps2_mem_span(0x80076710u, 6u * 8u, &raw)) return 0u;
    u32 first = start_index < 6u ? start_index : 0u;
    for (u32 i = first; i < 6u; ++i) {
        u32 number = 0u, handler = 0u;
        memcpy(&number, raw + i * 8u, 4u);
        memcpy(&handler, raw + i * 8u + 4u, 4u);
        if (number == syscall_number) return handler;
    }
    return 0u;
}

static bool ps2_dma0_read_memory(void* opaque, uint32_t address, void* dst, size_t bytes) {
    (void)opaque;
    u8* src = NULL;
    if (!dst || bytes > UINT32_MAX || !ps2_mem_span(address, (u32)bytes, &src)) return false;
    memcpy(dst, src, bytes);
    return true;
}
static DMA0Result ps2_dma0_feed_vif(void* opaque, const uint8_t* data, size_t bytes) {
    (void)opaque;
    VIF0Result r = vif0_feed(&g_vif0, data, bytes);
    return r == VIF0_OK ? DMA0_OK : DMA0_ERR_SINK;
}
static VIF0Result ps2_vif0_micro_call(void* opaque, uint16_t address, bool continue_mode) {
    (void)opaque; (void)continue_mode;
    VU0Result r = vu0_exec_program(&g_vu0, (uint32_t)address * 8u, 100000u);
    return r == VU0_OK ? VIF0_OK : VIF0_ERR_CALLBACK;
}
static bool ps2_dma1_read_memory(void* opaque, uint32_t address, void* dst, size_t bytes) {
    (void)opaque;
    u8* src = NULL;
    if (!dst || bytes > UINT32_MAX || !ps2_mem_span(address, (u32)bytes, &src)) return false;
    memcpy(dst, src, bytes);
    return true;
}
static DMA1Result ps2_dma1_feed_vif1(void* opaque, const uint8_t* data, size_t bytes) {
    (void)opaque;
    VIF1Result r = vif1_feed(&g_vif1, data, bytes);
    return r == VIF1_OK ? DMA1_OK : DMA1_ERR_SINK;
}
static VIF1Result ps2_vif1_direct_sink(void* opaque, const uint8_t* data, size_t bytes, bool high_priority) {
    (void)opaque; (void)high_priority;
    if ((!data && bytes) || (bytes & 15u) != 0u) return VIF1_ERR_RANGE;
    for (size_t off = 0; off < bytes; off += 16u) {
        R128 q;
        memcpy(&q, data + off, sizeof(q));
        gs_gif_write(&q);
    }
    return VIF1_OK;
}
static VU1Result ps2_vu1_xgkick_sink(void* opaque, const uint8_t* data, size_t available, uint16_t qword_address) {
    (void)opaque; (void)qword_address;
    if (!data || available < 16u) return VU1_ERR_XGKICK_SINK;
    uint64_t lo = 0;
    memcpy(&lo, data, sizeof(lo));
    const uint64_t nloop = lo & 0x7fffull;
    const unsigned flg = (unsigned)((lo >> 58) & 3ull);
    unsigned nreg = (unsigned)((lo >> 60) & 15ull);
    if (nreg == 0u) nreg = 16u;
    uint64_t payload_qwc = flg == 0u ? nloop * nreg :
                           flg == 1u ? (nloop * nreg + 1u) / 2u : nloop;
    const uint64_t total_qwc = payload_qwc + 1u;
    if (total_qwc > (uint64_t)(available / 16u)) return VU1_ERR_XGKICK_SINK;
    for (uint64_t i = 0; i < total_qwc; ++i) {
        R128 q;
        memcpy(&q, data + (size_t)i * 16u, sizeof(q));
        gs_gif_write(&q);
    }
    return VU1_OK;
}
static void ps2_vu1_runtime_init(void) {
    if (g_vu1_initialized) return;
    vu1_reset(&g_vu1);
    vif1_reset(&g_vif1, &g_vu1);
    g_vif1.direct_sink = ps2_vif1_direct_sink;
    g_vif1.direct_opaque = NULL;
    vu1_set_xgkick_sink(&g_vu1, ps2_vu1_xgkick_sink, NULL);
    dma1_reset(&g_dma1);
    dma1_set_memory(&g_dma1, ps2_dma1_read_memory, NULL);
    dma1_set_vif_sink(&g_dma1, ps2_dma1_feed_vif1, NULL);
    g_vu1_initialized = 1;
}
static void ps2_vu0_runtime_init(void) {
    if (g_vu0_initialized) return;
    vu0_reset(&g_vu0);
    vif0_reset(&g_vif0, &g_vu0);
    g_vif0.micro_call = ps2_vif0_micro_call;
    g_vif0.micro_opaque = NULL;
    dma0_reset(&g_dma0);
    dma0_set_memory(&g_dma0, ps2_dma0_read_memory, NULL);
    dma0_set_vif_sink(&g_dma0, ps2_dma0_feed_vif, NULL);
    g_vu0_initialized = 1;
}
/* Test/debug inspection hooks; returned pointers remain owned by the runtime. */
const uint8_t* ps2_runtime_vu0_data_memory(void) { ps2_vu0_runtime_init(); return g_vu0.data_mem; }
uint32_t ps2_runtime_dma0_register(uint32_t offset) { ps2_vu0_runtime_init(); return dma0_read_reg(&g_dma0, offset); }
const uint8_t* ps2_runtime_vu1_data_memory(void) { ps2_vu1_runtime_init(); return g_vu1.data_mem; }
uint32_t ps2_runtime_dma1_register(uint32_t offset) { ps2_vu1_runtime_init(); return dma1_read_reg(&g_dma1, offset); }
uint32_t ps2_runtime_vif1_register(uint32_t offset) { ps2_vu1_runtime_init(); return vif1_read_reg(&g_vif1, offset); }

static u32 ps2_mem_read32(u32 addr) {
    u8* p = NULL; u32 v = 0;
    if (ps2_mem_span(addr, 4, &p)) memcpy(&v, p, 4);
    return v;
}
static void ps2_mem_write32(u32 addr, u32 value) {
    u8* p = NULL;
    if (ps2_mem_span(addr, 4, &p)) {
        memcpy(p, &value, 4);
        const uintptr_t dst = (uintptr_t)p, ram_begin = (uintptr_t)ps2_ram;
        if (dst >= ram_begin && dst + 4u <= ram_begin + PS2_RAM_SIZE) ps2_ram_write_mark((u32)(dst - ram_begin), 4u);
        else {
            const uintptr_t iop_begin = (uintptr_t)g_sif.iop_ram;
            const uintptr_t spr_begin = (uintptr_t)ps2_spr;
            if (dst >= iop_begin && dst + 4u <= iop_begin + sizeof(g_sif.iop_ram)) {
                const u32 offset = (u32)(dst - iop_begin);
                ++g_ee_iop_ram_write_count;
                if (g_ee_iop_ram_write_count <= 64u || (offset == 0x58u && (g_ee_iop_ram_write_count % 65536u) == 0u))
                    fprintf(stderr, "[ee:iop-ram-write] n=%llu addr=%08X offset=%08X size=4 value=%08X\n",
                        (unsigned long long)g_ee_iop_ram_write_count, addr, offset, value);
                ps2_iop_ram_write_mark();
            } else if (dst >= spr_begin && dst + 4u <= spr_begin + PS2_SPR_SIZE) ps2_spr_write_mark();
        }
    }
}

static Ps2Thread* ps2_find_thread(u32 id) {
    for (int i = 0; i < 64; ++i) if (g_threads[i].used && g_threads[i].id == id) return &g_threads[i];
    return NULL;
}

static int ps2_create_thread(u32 param_addr) {
    /* ee_thread_t layout from ps2sdk: status, func, stack, stack_size, gp,
       initial_priority, current_priority, attr, option (9 x 32-bit fields). */
    u32 func = ps2_mem_read32(param_addr + 4u);
    u32 stack = ps2_mem_read32(param_addr + 8u);
    u32 stack_size = ps2_mem_read32(param_addr + 12u);
    u32 gp = ps2_mem_read32(param_addr + 16u);
    u32 priority = ps2_mem_read32(param_addr + 20u);
    if (!func || !stack || !stack_size || stack_size > (16u * 1024u * 1024u) ||
        (u64)stack + stack_size > 0x100000000ull) return -1;
    u8* stack_mem = NULL;
    if (!ps2_mem_span(stack, stack_size, &stack_mem)) return -1;
    (void)stack_mem;
    for (int i = 0; i < 64; ++i) if (!g_threads[i].used) {
        Ps2Thread* t = &g_threads[i];
        t->used = 1; t->id = g_next_tid++; t->func = func; t->stack = stack;
        t->stack_size = stack_size; t->gp = gp; t->priority = priority; t->status = 0x10u; /* DORMANT */
        t->args = 0;
        ps2_mem_write32(param_addr, t->status);
        return (int)t->id;
    }
    return -1;
}

static u32 ps2_normalize_kernel_alias(u32 addr) {
    if (addr >= 0x20000000u && addr < 0x22000000u) return addr - 0x20000000u;
    if (addr >= 0x30100000u && addr < 0x32000000u) return addr - 0x30000000u;
    if (addr >= 0x80000000u && addr < 0x82000000u) return addr - 0x80000000u;
    if (addr >= 0xA0000000u && addr < 0xA2000000u) return addr - 0xA0000000u;
    return addr;
}

typedef struct {
    u32 target;
    u32* offsets;
    size_t count;
    u32* iop_offsets;
    size_t iop_count;
    u32* spr_offsets;
    size_t spr_count;
    u64 iop_generation;
    u64 spr_generation;
    u64 last_used;
    int valid;
} Ps2FindAddressIndex;

#define PS2_FINDADDRESS_CACHE_SLOTS 16u
static Ps2FindAddressIndex g_findaddress_cache[PS2_FINDADDRESS_CACHE_SLOTS];

static size_t ps2_findaddress_lower_bound(const u32* values, size_t count, u64 needle);

void ps2_iop_ram_write_mark(void) {
    if (++g_findaddress_iop_generation == 0u) g_findaddress_iop_generation = 1u;
}
void ps2_spr_write_mark(void) {
    if (++g_findaddress_spr_generation == 0u) g_findaddress_spr_generation = 1u;
}

void ps2_ram_write_mark(u32 offset, size_t bytes) {
    if (!bytes || offset >= PS2_RAM_SIZE) return;
    u64 write_end = (u64)offset + bytes;
    if (write_end > PS2_RAM_SIZE) write_end = PS2_RAM_SIZE;
    const u32 first_word = offset & ~3u;
    const u32 end_word = (u32)((write_end + 3u) & ~3ull);

    for (size_t i = 0; i < PS2_FINDADDRESS_CACHE_SLOTS; ++i) {
        Ps2FindAddressIndex* index = &g_findaddress_cache[i];
        if (!index->valid) continue;

        /* If an indexed occurrence was touched, it may have disappeared. */
        size_t at = ps2_findaddress_lower_bound(index->offsets, index->count, first_word);
        if (at < index->count && index->offsets[at] < end_word) {
            free(index->offsets);
            free(index->iop_offsets);
            free(index->spr_offsets);
            memset(index, 0, sizeof(*index));
            continue;
        }

        /* A write can create a new occurrence even where none was indexed. */
        for (u32 word = first_word; word < end_word && (u64)word + 4u <= PS2_RAM_SIZE; word += 4u) {
            u32 value;
            memcpy(&value, ps2_ram + word, sizeof(value));
            if (value == index->target) {
                free(index->offsets);
                free(index->iop_offsets);
                free(index->spr_offsets);
                memset(index, 0, sizeof(*index));
                break;
            }
        }
    }
}

static int ps2_findaddress_build_offsets(const u8* memory, size_t bytes,
                                           u32 target, u32** offsets_out,
                                           size_t* count_out) {
    size_t capacity = 0, count = 0;
    u32* offsets = NULL;
    if (!memory || !offsets_out || !count_out) return 0;
    for (size_t off = 0; off + sizeof(u32) <= bytes; off += 4u) {
        u32 value;
        memcpy(&value, memory + off, sizeof(value));
        /* FindAddress searches literal words. Normalize the scan address,
           never the pointer value stored in the guest memory. */
        if (value != target) continue;
        if (count == capacity) {
            size_t next = capacity ? capacity * 2u : 64u;
            if (next < capacity || next > SIZE_MAX / sizeof(u32)) {
                free(offsets);
                return 0;
            }
            u32* grown = (u32*)realloc(offsets, next * sizeof(u32));
            if (!grown) {
                free(offsets);
                return 0;
            }
            offsets = grown;
            capacity = next;
        }
        offsets[count++] = (u32)off;
    }
    *offsets_out = offsets;
    *count_out = count;
    return 1;
}

static Ps2FindAddressIndex* ps2_findaddress_index(u32 target) {
    Ps2FindAddressIndex* slot = NULL;
    Ps2FindAddressIndex* oldest = &g_findaddress_cache[0];
    for (size_t i = 0; i < PS2_FINDADDRESS_CACHE_SLOTS; ++i) {
        Ps2FindAddressIndex* candidate = &g_findaddress_cache[i];
        if (candidate->valid && candidate->target == target) {
            if (candidate->iop_generation == g_findaddress_iop_generation &&
                candidate->spr_generation == g_findaddress_spr_generation) {
                candidate->last_used = ++g_findaddress_cache_clock;
                ++g_findaddress_cache_hits;
                return candidate;
            }
            slot = candidate; /* Rebuild this target in place after IOP/SPR writes. */
            break;
        }
        if (!candidate->valid && !slot) slot = candidate;
        if (candidate->valid && candidate->last_used < oldest->last_used) oldest = candidate;
    }
    if (!slot) slot = oldest;
    free(slot->offsets);
    free(slot->iop_offsets);
    free(slot->spr_offsets);
    memset(slot, 0, sizeof(*slot));

    if (!ps2_findaddress_build_offsets(ps2_ram, PS2_RAM_SIZE, target,
                                       &slot->offsets, &slot->count) ||
        !ps2_findaddress_build_offsets(g_sif.iop_ram, sizeof(g_sif.iop_ram), target,
                                       &slot->iop_offsets, &slot->iop_count) ||
        !ps2_findaddress_build_offsets(ps2_spr, PS2_SPR_SIZE, target,
                                       &slot->spr_offsets, &slot->spr_count)) {
        free(slot->offsets);
        free(slot->iop_offsets);
        free(slot->spr_offsets);
        memset(slot, 0, sizeof(*slot));
        return NULL;
    }

    slot->target = target;
    slot->iop_generation = g_findaddress_iop_generation;
    slot->spr_generation = g_findaddress_spr_generation;
    slot->last_used = ++g_findaddress_cache_clock;
    slot->valid = 1;
    ++g_findaddress_cache_builds;
    fprintf(stderr, "[ps2] findaddress-index target=%08X ee=%zu iop=%zu spr=%zu\\n",
            target, slot->count, slot->iop_count, slot->spr_count);
    return slot;
}
static size_t ps2_findaddress_lower_bound(const u32* values, size_t count, u64 needle) {
    size_t first = 0, last = count;
    while (first < last) {
        size_t mid = first + (last - first) / 2u;
        if ((u64)values[mid] < needle) first = mid + 1u;
        else last = mid;
    }
    return first;
}

u32 ps2_find_address(u32 start, u32 end, u32 target) {
    /* FindAddress enumerates every occurrence of a pointer by calling again
       with previous_result+4. A full memory scan on every call is quadratic.
       Index EE RAM, IOP RAM, and scratchpad offsets once per target, then use
       binary search while preserving virtual alias ordering. EE RAM writes
       invalidate only affected matches; IOP/SPR writes invalidate by generation. */
    if (start > UINT32_MAX - 3u) return 0;
    u64 cursor = ((u64)start + 3u) & ~3ull;
    const u64 limit = (u64)end & ~3ull;
    if (cursor >= limit) return 0;

    enum { FIND_RAM, FIND_IOP_RAM, FIND_SPR };
    static const struct { u64 begin, end; u32 phys_begin; int kind; } regions[] = {
        /* Kernel low memory is excluded from user/KUSEG aliases but remains visible
           through KSEG0/KSEG1, including the syscall table at physical 0x11F80. */
        { 0x00100000ull, 0x02000000ull, 0x00100000u, FIND_RAM },
        { 0x1C000000ull, 0x1C200000ull, 0x00000000u, FIND_IOP_RAM },
        { 0x1C200000ull, 0x1C400000ull, 0x00000000u, FIND_IOP_RAM },
        { 0x1C400000ull, 0x1C600000ull, 0x00000000u, FIND_IOP_RAM },
        { 0x1C600000ull, 0x1C800000ull, 0x00000000u, FIND_IOP_RAM },
        { 0x20100000ull, 0x22000000ull, 0x00100000u, FIND_RAM },
        { 0x30100000ull, 0x32000000ull, 0x00100000u, FIND_RAM },
        { 0x70000000ull, 0x70004000ull, 0x00000000u, FIND_SPR },
        { 0x80000000ull, 0x82000000ull, 0x00000000u, FIND_RAM },
        { 0xA0000000ull, 0xA2000000ull, 0x00000000u, FIND_RAM },
    };
    Ps2FindAddressIndex* index = ps2_findaddress_index(target);
    if (!index) return 0;

    for (size_t r = 0; r < sizeof(regions) / sizeof(regions[0]) && cursor < limit; ++r) {
        if (cursor >= regions[r].end) continue;
        if (cursor < regions[r].begin) cursor = regions[r].begin;
        const u64 stop = limit < regions[r].end ? limit : regions[r].end;
        if (cursor >= stop) continue;
        const u64 phys_begin = (u64)regions[r].phys_begin + (cursor - regions[r].begin);
        const u64 phys_end = phys_begin + (stop - cursor);
        const u32* offsets = regions[r].kind == FIND_IOP_RAM ? index->iop_offsets :
                             regions[r].kind == FIND_SPR ? index->spr_offsets : index->offsets;
        const size_t count = regions[r].kind == FIND_IOP_RAM ? index->iop_count :
                             regions[r].kind == FIND_SPR ? index->spr_count : index->count;
        const size_t found = ps2_findaddress_lower_bound(offsets, count, phys_begin);
        if (found < count && (u64)offsets[found] < phys_end)
            return (u32)(regions[r].begin + ((u64)offsets[found] - regions[r].phys_begin));
        cursor = stop;
    }
    return 0;
}
u32 ps2_runtime_get_heap_base(void) { return g_heap_base; }
u32 ps2_runtime_get_heap_limit(void) { return g_heap_limit; }
u32 ps2_runtime_get_main_stack_pointer(void) { return g_main_stack_pointer; }

static s32 ps2_setup_main_thread(Ctx* c) {
    /* PS2SDK RFU060 / SetupThread(gp, stack, stack_size, args, root_func).
       A stack value of -1 asks the kernel to place it at the top of EE RAM. */
    const u32 gp = (u32)c->r[4].lo;
    const u32 stack_arg = (u32)c->r[5].lo;
    const u32 stack_size = (u32)c->r[6].lo;
    const u32 args = (u32)c->r[7].lo;
    const u32 root_func = (u32)c->r[8].lo;

    if (stack_size == 0u || stack_size > PS2_RAM_SIZE)
        return -22; /* -EINVAL */

    u32 stack_base;
    u32 stack_alias = 0;
    if (stack_arg == UINT32_MAX) {
        stack_base = PS2_RAM_SIZE - stack_size;
    } else {
        stack_base = PS2_PHYS(stack_arg);
        stack_alias = stack_arg & 0xE0000000u;
    }
    const u64 stack_end64 = (u64)stack_base + (u64)stack_size;
    if (stack_end64 > (u64)PS2_RAM_SIZE)
        return -22;

    const u32 stack_top_phys = (u32)stack_end64;
    const u32 stack_top = stack_alias | stack_top_phys;

    Ps2Thread* main_thread = ps2_find_thread(1u);
    if (!main_thread) {
        for (int i = 0; i < 64; ++i) {
            if (!g_threads[i].used) {
                main_thread = &g_threads[i];
                break;
            }
        }
    }
    if (!main_thread)
        return -11; /* -EAGAIN */

    memset(main_thread, 0, sizeof(*main_thread));
    main_thread->used = 1;
    main_thread->id = 1u;
    main_thread->func = root_func;
    main_thread->stack = stack_top;
    main_thread->stack_size = stack_size;
    main_thread->gp = gp;
    main_thread->priority = 0u;
    main_thread->status = 1u; /* RUNNING */
    main_thread->args = args;
    g_current_tid = 1u;
    if (g_next_tid < 2u) g_next_tid = 2u;
    g_main_stack_base = stack_base;
    g_main_stack_pointer = stack_top_phys;
    c->r[28].lo = gp;
    return (s32)stack_top;
}

static s32 ps2_setup_heap(Ctx* c, u32 heap_start, u32 heap_size) {
    /* SetupHeap(base, -1) uses the main thread's stack pointer as heap limit. */
    const u32 base_phys = PS2_PHYS(heap_start);
    if (base_phys >= PS2_RAM_SIZE)
        return -22;
    const u32 aligned_base = (base_phys + 15u) & ~15u;
    u32 limit;
    if (heap_size == UINT32_MAX || heap_size == 0u) {
        u32 stack_pointer = g_main_stack_pointer;
        if (stack_pointer == 0u)
            stack_pointer = PS2_PHYS((u32)c->r[29].lo);
        if (stack_pointer == 0u || stack_pointer > PS2_RAM_SIZE)
            stack_pointer = PS2_RAM_SIZE;
        limit = stack_pointer & ~15u;
    } else {
        const u64 candidate = (u64)aligned_base + (u64)heap_size;
        limit = candidate > PS2_RAM_SIZE ? PS2_RAM_SIZE : (u32)candidate;
        limit &= ~15u;
    }
    if (limit <= aligned_base)
        return -22;
    g_heap_base = aligned_base;
    g_heap_limit = limit;
    return 0;
}

static void ps2_syscall_unhandled(Ctx* c, u32 n) {
    char msg[96];
    snprintf(msg, sizeof(msg), "unsupported EE syscall %u", n);
    c->r[2].lo = (u64)(s64)-38; /* -ENOSYS */
    ps2_runtime_error(msg, n, 0);
}

void ps2_syscall(Ctx* c) {
    /* EE syscall number is carried in v1 ($3). Keep signed numbers intact;
       the interrupt-safe aliases are negative values in ps2sdk. */
    s32 nr = (s32)c->r[3].lo;
    u32 n = (u32)(nr < 0 ? -(s64)nr : nr);
    u32 a0 = (u32)c->r[4].lo;
    u32 a1 = (u32)c->r[5].lo;
    u32 a2 = (u32)c->r[6].lo;
    s32 result = 0;
    const u32 syscall_pc = c->pc;
    ps2_trace_syscall(c, nr, n, "enter");

    /* Copy and GetEntryAddress have stable PS2SDK semantics. They are often
       replaced by tiny runtime-copied kernel stubs, so provide equivalent HLE
       instead of attempting to call code that was copied after static analysis. */
    if (n == 90u) { /* Copy(dest, src, size) */
        u8 *destination = NULL, *source = NULL;
        if (ps2_mem_span(a0, (u32)c->r[6].lo, &destination) &&
            ps2_mem_span(a1, (u32)c->r[6].lo, &source)) {
            const u32 bytes = (u32)c->r[6].lo;
            memmove(destination, source, bytes);
            ps2_mark_guest_write(destination, bytes);
            result = 0;
        } else result = -22;
        c->r[2].lo = (u64)(s64)result;
        ps2_trace_syscall(c, nr, n, "exit");
        return;
    }
    if (n == 91u) { /* GetEntryAddress(syscall_number) */
        result = (s32)ps2_osd_get_entry_address(a0, a1);
        c->r[2].lo = (u64)(s64)result;
        ps2_trace_syscall(c, nr, n, "exit");
        return;
    }

    /* HLE implementations below intentionally supersede copied OSD/kernel
       stubs when those stubs are registered in the guest syscall table. */
    const int hle_builtin =
        n == 18u || n == 19u || n == 74u || n == 75u ||
        n == 90u || n == 91u || n == 94u || n == 95u ||
        n == 100u || n == 107u || n == 110u || n == 111u ||
        n == 116u || (n >= 118u && n <= 122u);

    /* SetSyscall entries are indexed by the signed syscall number, as in the
       EE kernel table. Preserve interrupt-safe negative syscall aliases. */
    if (!hle_builtin) {
        const u32 guest_handler = ps2_syscall_handler_get(nr);
        if (guest_handler != 0u) {
            ps2_call(c, guest_handler);
            c->pc = syscall_pc;
            ps2_trace_syscall(c, nr, n, "exit");
            return;
        }
    }

    switch (n) {
    case 60: /* RFU060 / SetupThread(gp, stack, stack_size, args, root_func) */
        result = ps2_setup_main_thread(c); break;
    case 61: /* RFU061 / SetupHeap(heap_start, heap_size) */
        result = ps2_setup_heap(c, a0, a1); break;
    case 62: /* EndOfHeap */
        result = (s32)g_heap_limit; break;
    case 1: /* ResetEE */
        g_intc_mask = 0; g_dmac_mask = 0; g_ee_intc_stat = 0u; g_ee_intc_mask = 0u; result = 0; break;
    case 2: /* SetGsCrt */
        result = 0; break;
    case 4: /* KExit */
        g_exit_requested = 1; result = 0; break;
    case 20: case 26: g_intc_mask = 1; result = 0; break; /* _EnableIntc / _iEnableIntc */
    case 21: case 27: g_intc_mask = 0; result = 0; break; /* _DisableIntc / _iDisableIntc */
    case 22: case 28: g_dmac_mask = 1; result = 0; break; /* _EnableDmac / _iEnableDmac */
    case 23: case 29: g_dmac_mask = 0; result = 0; break; /* _DisableDmac / _iDisableDmac */
    case 32: /* CreateThread */
        result = ps2_create_thread(a0); break;
    case 33: { /* DeleteThread */
        Ps2Thread* t = ps2_find_thread(a0);
        if (!t || t->status == 1u) result = -1;
        else { t->used = 0; result = 0; }
        break;
    }
    case 34: { /* StartThread: record READY state; scheduler deliberately not faked */
        Ps2Thread* t = ps2_find_thread(a0);
        if (!t || t->status != 0x10u) result = -1;
        else {
            /* Do not report READY: execution cannot be scheduled without an EE context switch. */
            result = -38;
        }
        (void)a1;
        break;
    }
    case 35: /* ExitThread */
    case 36: /* ExitDeleteThread */
        if (g_current_tid == 1u) g_exit_requested = 1;
        result = 0;
        break;
    case 37: case 38: { /* TerminateThread / iTerminateThread */
        Ps2Thread* t = ps2_find_thread(a0);
        if (!t) result = -1; else { t->status = 0x10u; result = 0; }
        break;
    }
    case 39: case 40: /* Disable/Enable dispatch: placeholder state-free no-op */
        result = 0; break;
    case 41: case 42: { /* ChangeThreadPriority / iChangeThreadPriority */
        Ps2Thread* t = ps2_find_thread(a0);
        if (!t) result = -1; else { t->priority = (u32)c->r[5].lo; result = 0; }
        break;
    }
    case 47: result = (s32)g_current_tid; break; /* GetThreadId */
    case 18: { /* AddDmacHandler / AddDmacHandler2 */
        if (a0 >= 16u || a1 == 0u) { result = -1; break; }
        int slot = -1;
        for (int i = 0; i < 32; ++i) if (!g_dmac_handlers[i].used) { slot = i; break; }
        if (slot < 0) { result = -1; break; }
        Ps2DmacHandler* h = &g_dmac_handlers[slot];
        h->id = g_next_dmac_handler_id++;
        if (h->id == 0u) h->id = g_next_dmac_handler_id++;
        h->channel = (int)a0; h->handler = a1; h->arg = (u32)c->r[7].lo;
        h->used = 1; h->enabled = 1;
        result = (s32)h->id;
        break;
    }
    case 19: { /* RemoveDmacHandler */
        result = -1;
        for (int i = 0; i < 32; ++i) {
            Ps2DmacHandler* h = &g_dmac_handlers[i];
            if (h->used && h->channel == (int)a0 && h->id == a1) {
                h->used = 0; result = 0; break;
            }
        }
        break;
    }
    case 74: { /* SetOsdConfigParam(ConfigParam*) */
        u8* src = NULL;
        if (!ps2_mem_span(a0, 4u, &src)) result = -22;
        else { memcpy(&g_osd_config_param, src, 4u); result = 0; }
        break;
    }
    case 75: { /* GetOsdConfigParam(ConfigParam*) */
        u8* dst = NULL;
        if (!ps2_mem_span(a0, 4u, &dst)) result = -22;
        else { memcpy(dst, &g_osd_config_param, 4u); ps2_mark_guest_write(dst, 4u); result = 0; }
        break;
    }
    case 94: case 95: { /* EnableDmacHandler / DisableDmacHandler */
        int found = 0;
        for (int i = 0; i < 32; ++i) if (g_dmac_handlers[i].used && g_dmac_handlers[i].channel == (int)a0) {
            g_dmac_handlers[i].enabled = n == 94u; found = 1;
        }
        result = found ? 0 : -1;
        break;
    }
    case 100: /* FlushCache (0x64) */
        result = 0; break;
    case 107: /* SifStopDma: stop EE channel 5 and disable SIF0 receive chaining. */
        sif_set_dchain(&g_sif, 0);
        ps2_ee_sif_dma_write(0x1000C000u, 0u, 4, 0x1000C000u);
        result = 0;
        break;
    case 110: { /* SetOsdConfigParam2(config, size, offset) */
        const u32 size = a1, offset = a2;
        u8* src = NULL;
        if (offset > sizeof(g_osd_config2) || size > sizeof(g_osd_config2) - offset ||
            !ps2_mem_span(a0, size, &src)) result = -22;
        else { memcpy(g_osd_config2 + offset, src, size); result = 0; }
        break;
    }
    case 111: { /* GetOsdConfigParam2(config, size, offset) */
        const u32 size = a1, offset = a2;
        u8* dst = NULL;
        if (offset > sizeof(g_osd_config2) || size > sizeof(g_osd_config2) - offset ||
            !ps2_mem_span(a0, size, &dst)) result = -22;
        else { memcpy(dst, g_osd_config2 + offset, size); ps2_mark_guest_write(dst, size); result = 0; }
        break;
    }
    case 116: { /* SetSyscall(s32 syscall_number, handler) */
        result = ps2_syscall_handler_set((s32)a0, a1) ? 0 : -22;
        break;
    }
    case 118: /* SifDmaStat */
        result = sif_dma_status(&g_sif, a0); break;
    case 119: { /* SifSetDma: EE->IOP SIF1 destination-chain transfer. */
        if (a1 == 0u || a1 > SIF_MAX_DMA_TRANSFERS) { result = 0; break; }
        const u64 descriptor_bytes = (u64)a1 * sizeof(SIFDmaTransfer);
        u8* raw = NULL;
        if (descriptor_bytes > UINT32_MAX ||
            !ps2_mem_span(a0, (u32)descriptor_bytes, &raw)) { result = 0; break; }

        /* This HLE path represents one IOP DMA10 chain at a time. Do not
           append a second END-terminated chain behind a still-pending one. */
        int transfer_pending = 0;
        for (u32 i = 0u; i < SIF_DMA_HISTORY; ++i) {
            if (g_sif.dma_history[i].used && g_sif.dma_history[i].status >= 0) {
                transfer_pending = 1;
                break;
            }
        }
        if (transfer_pending) {
            result = 0; /* SifSetDma returns zero when no transfer ID is available. */
            break;
        }

        SIFDmaTransfer transfers[SIF_MAX_DMA_TRANSFERS];
        u8* sources[SIF_MAX_DMA_TRANSFERS];
        u8* destinations[SIF_MAX_DMA_TRANSFERS];
        u64 wire_bytes = 0u;
        memcpy(transfers, raw, (size_t)descriptor_bytes);
        int valid = 1;
        for (u32 i = 0u; i < a1; ++i) {
            if (transfers[i].size == 0u || (transfers[i].size & 3u) != 0u ||
                transfers[i].size / 4u > 0x00FFFFFFu ||
                !ps2_mem_span(transfers[i].src, transfers[i].size, &sources[i]) ||
                !ps2_iop_is_ee_ram_span(sources[i], transfers[i].size) ||
                !(destinations[i] = ps2_iop_sif_set_dma_destination(&transfers[i]))) {
                valid = 0;
                break;
            }
            wire_bytes += 8u + transfers[i].size;
        }
        if (!valid) { result = 0; break; }
        if (wire_bytes > SIF_FIFO_CAPACITY - sif_fifo_available(&g_sif, 0)) {
            result = 0; /* FIFO cannot accept the complete chain atomically. */
            break;
        }

        /* A stale error from an earlier, already-stopped DMA10 transfer
           must not poison this new queued chain. An active receiver keeps
           its current state and will report its own completion/error. */
        if ((g_iop_dma.sif1.chcr & (1u << 24)) == 0u)
            g_iop_dma.sif1.error = 0u;
        u32 transfer_id = 0u;
        if (sif_dma_begin(&g_sif, &transfer_id) != SIF_OK) {
            result = 0;
            break;
        }
        int send_ok = 1;
        for (u32 i = 0u; i < a1; ++i) {
            const uintptr_t destination_offset =
                (uintptr_t)destinations[i] - (uintptr_t)g_sif.iop_ram;
            u32 tag[2] = {
                (u32)destination_offset,
                transfers[i].size / 4u | (i + 1u == a1 ? 0x80000000u : 0u)
            };
            if (sif_ee_send(&g_sif, tag, sizeof(tag)) != SIF_OK ||
                sif_ee_send(&g_sif, sources[i], transfers[i].size) != SIF_OK) {
                sif_dma_set_status(&g_sif, transfer_id, -2);
                send_ok = 0;
                break;
            }
        }
        if (!send_ok) { result = 0; break; }

        iop_dma_service(&g_iop_dma);
        if (g_iop_dma.sif1.error != 0u)
            sif_dma_fail_pending(&g_sif);
        else if ((g_iop_dma.sif1.chcr & (1u << 24)) != 0u ||
                 g_iop_dma.sif1.busy != 0u)
            sif_dma_mark_in_progress(&g_sif);
        else if (sif_fifo_available(&g_sif, 0) == 0u)
            sif_dma_complete_pending(&g_sif);
        if (g_iop_trace)
            fprintf(stderr,
                "[ee:sifsetdma-chain] id=%u descriptors=%u bytes=%llu "
                "iop_dma10_chcr=%08X fifo=%u status=%d\n",
                transfer_id, a1, (unsigned long long)(wire_bytes - (u64)a1 * 8u),
                g_iop_dma.sif1.chcr, sif_fifo_available(&g_sif, 0),
                sif_dma_status(&g_sif, transfer_id));
        result = (s32)transfer_id;
        break;
    }
    case 120: { /* SifSetDChain: QWC=0, then arm EE SIF0 as CHAIN|TIE|STR (0x184). */
        sif_set_dchain(&g_sif, 1);
        ps2_ee_sif_dma_write(0x1000C000u, 0u, 4, 0x1000C000u);
        ps2_ee_sif_dma_write(0x1000C020u, 0u, 4, 0x1000C000u);
        ps2_ee_sif_dma_write(0x1000C000u, 0x184u, 4, 0x1000C000u);
        result = 0;
        break;
    }
    case 121: /* SifSetReg */
        result = sif_set_reg(&g_sif, a0, a1) == SIF_OK ? 0 : -22;
        ++g_ee_sif_reg_write_count;
        if (g_ee_sif_reg_write_count <= 64u)
            fprintf(stderr, "[ee:sif-setreg] n=%llu reg=%08X value=%08X result=%d\n",
                (unsigned long long)g_ee_sif_reg_write_count, a0, a1, result);
        break;
    case 122: /* SifGetReg */
        result = (s32)sif_get_reg(&g_sif, a0);
        ++g_sif_getreg_calls;
        g_sif_getreg_last_index = a0;
        g_sif_getreg_last_value = (u32)result;
        if (a0 == SIF_LEGACY_REG_SMFLAG) ++g_sif_smflag_polls;
        /* Capture the EE side of the early IOPBOOT handshake.  In particular,
           the retail BIOS currently polls SMFLAG while IOPBOOT waits on the
           low IOP-RAM handoff word at address 0x4. */
        if (g_sif_getreg_calls <= 16u) {
            u32 iop_word4 = 0u, iop_word58 = 0u;
            memcpy(&iop_word4, g_sif.iop_ram + 0x04u, sizeof(iop_word4));
            memcpy(&iop_word58, g_sif.iop_ram + 0x58u, sizeof(iop_word58));
            fprintf(stderr,
                "[ee:sif-getreg] n=%llu pc=%08X ra=%08X index=%08X value=%08X "
                "SMFLAG=%08X MSFLAG=%08X IOP[4]=%08X IOP[58]=%08X\\n",
                (unsigned long long)g_sif_getreg_calls, syscall_pc,
                (u32)c->r[31].lo, a0, (u32)result,
                sif_get_reg(&g_sif, SIF_LEGACY_REG_SMFLAG),
                sif_get_reg(&g_sif, SIF_LEGACY_REG_MSFLAG),
                iop_word4, iop_word58);
        }
        break;
    case 131: { /* FindAddress: a0=start, a1=end, a2=word to find; return matching address or 0 */
        const u32 target = (u32)c->r[6].lo;
        const u32 found = ps2_find_address(a0, a1, target);
        ps2_trace_find_address(c, a0, a1, target, found);
        result = (s32)found;
        break;
    }
    case 50: /* SleepThread requires a scheduler */
    case 51: /* WakeupThread */
    case 53: /* CancelWakeupThread */
    case 55: /* SuspendThread */
    case 57: /* ResumeThread */
        result = -38; break;
    case 64: { /* CreateSema: struct {count,max,init,wait,attr,option} */
        s32 count = (s32)ps2_mem_read32(a0);
        s32 maxc = (s32)ps2_mem_read32(a0 + 4u);
        s32 initc = (s32)ps2_mem_read32(a0 + 8u);
        if (maxc <= 0 || initc < 0 || initc > maxc || count < 0) { result = -1; break; }
        int i; for (i = 0; i < 64 && g_semas[i].used; ++i) {}
        if (i == 64) { result = -1; break; }
        g_semas[i].used = 1; g_semas[i].count = initc; g_semas[i].max_count = maxc;
        result = i + 1; break;
    }
    case 65: { /* DeleteSema */
        if (a0 == 0 || a0 > 64 || !g_semas[a0 - 1].used) result = -1;
        else { g_semas[a0 - 1].used = 0; result = 0; }
        break;
    }
    case 66: { /* SignalSema */
        if (a0 == 0 || a0 > 64 || !g_semas[a0 - 1].used) result = -1;
        else if (g_semas[a0 - 1].count >= g_semas[a0 - 1].max_count) result = -1;
        else { ++g_semas[a0 - 1].count; result = 0; }
        break;
    }
    case 68: /* WaitSema: no blocking scheduler yet */
    case 69: { /* PollSema */
        if (a0 == 0 || a0 > 64 || !g_semas[a0 - 1].used) result = -1;
        else if (g_semas[a0 - 1].count > 0) { --g_semas[a0 - 1].count; result = 0; }
        else result = -38;
        break;
    }
    default:
        ps2_syscall_unhandled(c, n);
        ps2_trace_syscall(c, nr, n, "exit");
        return;
    }
    c->r[2].lo = (u64)(s64)result;
    ps2_trace_syscall(c, nr, n, "exit");
}

static u32 d2_chcr, d2_madr, d2_qwc, d2_tadr;

static void dma2_start(void) {
    if (((d2_chcr >> 2) & 3) == 0) {
        for (u32 i = 0; i < d2_qwc; i++) {
            R128 q = rd128(d2_madr + i * 16);
            gs_gif_write(&q);
        }
    } else {
        u32 tadr = d2_tadr;
        for (int guard = 0; guard < 1000000; guard++) {
            R128 tag = rd128(tadr);
            u32 qwc = (u32)(tag.lo & 0xFFFFu);
            u32 id  = (u32)((tag.lo >> 28) & 7u);
            u32 addr = (u32)(tag.lo >> 32) & 0x7FFFFFFFu;
            u32 src = 0, next = 0;
            int end = 0;
            switch (id) {
            case 0: src = addr; end = 1; break;
            case 1: src = tadr + 16; next = src + qwc * 16; break;
            case 2: src = tadr + 16; next = addr; break;
            case 3: case 4: src = addr; next = tadr + 16; break;
            case 7: src = tadr + 16; end = 1; break;
            default: fprintf(stderr, "[dma2] tag id %u unsupported\n", id); return;
            }
            for (u32 i = 0; i < qwc; i++) {
                R128 q = rd128(src + i * 16);
                gs_gif_write(&q);
            }
            if (end) break;
            tadr = next;
        }
    }
    d2_chcr &= ~0x100u;
}

static u64 hw_shadow_read(u32 addr, int size) {
    u64 value = 0;
    for (int b = 0; b < size; ++b) {
        u32 a = addr + (u32)b;
        HwShadowByte* slot = &g_hw_shadow[a % 4096u];
        u8 byte = (slot->used && slot->addr == a) ? slot->value : 0;
        value |= (u64)byte << (8 * b);
    }
    return value;
}
static void hw_shadow_write(u32 addr, int size, u64 value) {
    for (int b = 0; b < size; ++b) {
        u32 a = addr + (u32)b;
        HwShadowByte* slot = &g_hw_shadow[a % 4096u];
        slot->used = 1; slot->addr = a; slot->value = (u8)(value >> (8 * b));
    }
}

#define EE_DMA_D5_CHCR 0x1000C000u
#define EE_DMA_D5_MADR 0x1000C010u
#define EE_DMA_D5_QWC  0x1000C020u
#define EE_DMA_D5_TADR 0x1000C030u
#define EE_DMA_D6_CHCR 0x1000C400u
#define EE_DMA_D6_MADR 0x1000C410u
#define EE_DMA_D6_QWC  0x1000C420u
#define EE_DMA_D6_TADR 0x1000C430u
#define EE_DMA_D_CTRL  0x1000E000u
#define EE_DMA_D_STAT  0x1000E010u
#define EE_INTC_STAT   0x1000F000u
#define EE_INTC_MASK   0x1000F010u
#define EE_DMA_STR        0x00000100u
#define EE_DMA_MOD_MASK   0x0000000Cu
#define EE_DMA_MOD_CHAIN  0x00000004u
#define EE_DMA_TIE        0x00000080u
#define EE_DMA_DSTAT_BUSERR (1u << 15)
static void ps2_ee_sif_dma_service(void);
static u32 ps2_ee_sif_dma_read(u32 address, int size, u32 base);
static void ps2_ee_sif_dma_write(u32 address, u64 value, int size, u32 base);

static u64 mmio_read32_part(u32 base, u32 addr, int size, u32 reg) {
    u32 shift = (addr - base) * 8u;
    u64 mask = size >= 4 ? 0xFFFFFFFFull : ((1ull << (size * 8)) - 1ull);
    return ((u64)reg >> shift) & mask;
}
static u32 mmio_merge32_part(u32 base, u32 addr, int size, u32 oldv, u64 value) {
    u32 shift = (addr - base) * 8u;
    u32 mask = size >= 4 ? 0xFFFFFFFFu : ((1u << (size * 8)) - 1u);
    if (shift >= 32u) return oldv;
    mask <<= shift;
    return (oldv & ~mask) | (((u32)value << shift) & mask);
}
static u32 mmio_lane_value(u32 addr, int size, u64 value) {
    u32 shift = (addr & 3u) * 8u;
    u32 mask = size >= 4 ? 0xFFFFFFFFu : ((1u << (size * 8)) - 1u);
    return ((u32)value & mask) << shift;
}

u64 hw_read(u32 a, int size) {
    u8* mem = NULL; u64 v = 0;
    if (size <= 0 || size > 8) { ps2_runtime_error("invalid hardware read width", a, (u32)size); return 0; }
    if (PS2_IS_SPR(a)) {
        u32 off = a & 0x3FFFu;
        if ((u64)off + (u32)size > PS2_SPR_SIZE) { ps2_runtime_error("scratchpad read out of range", a, (u32)size); return 0; }
        memcpy(&v, ps2_spr + off, (size_t)size); return v;
    }
    if (ps2_mem_span(a, (u32)size, &mem)) { memcpy(&v, mem, (size_t)size); return v; }
    u32 p = PS2_PHYS(a);
    if (p >= EE_INTC_STAT && p < EE_INTC_STAT + 4u)
        return mmio_read32_part(EE_INTC_STAT, p, size, g_ee_intc_stat);
    if (p >= EE_INTC_MASK && p < EE_INTC_MASK + 4u)
        return mmio_read32_part(EE_INTC_MASK, p, size, g_ee_intc_mask);
    if (p >= EE_DMA_D5_CHCR && p <= EE_DMA_D5_TADR + 4u)
        return ps2_ee_sif_dma_read(p, size, EE_DMA_D5_CHCR);
    if (p >= EE_DMA_D6_CHCR && p <= EE_DMA_D6_TADR + 4u)
        return ps2_ee_sif_dma_read(p, size, EE_DMA_D6_CHCR);
    if (p >= EE_DMA_D_CTRL && p < EE_DMA_D_CTRL + 4u)
        return mmio_read32_part(EE_DMA_D_CTRL, p, size, g_ee_d_ctrl);
    if (p >= EE_DMA_D_STAT && p < EE_DMA_D_STAT + 4u)
        return mmio_read32_part(EE_DMA_D_STAT, p, size, g_ee_d_stat);
    if (p >= SIF_EE_REG_BASE && p <= SIF_EE_REG_BASE + SIF_REG_BD6) {
        u32 base = SIF_EE_REG_BASE + ((p - SIF_EE_REG_BASE) & ~3u);
        u32 value = sif_read_ee_reg(&g_sif, base);
        return mmio_read32_part(base, p, size, value);
    }
    if (p >= 0x12001000u && p < 0x12001004u) {
        static u32 n;
        g_gs_csr ^= 8u;
        if ((++n & 63u) == 0) gs_vsync();
        return mmio_read32_part(0x12001000u, p, size, g_gs_csr);
    }
    if (p >= 0x10003C00u && p < 0x10003D00u) {
        ps2_vu1_runtime_init();
        u32 base = 0x10003C00u + ((p - 0x10003C00u) & ~3u);
        u32 off = base - 0x10003C00u;
        return mmio_read32_part(base, p, size, vif1_read_reg(&g_vif1, off));
    }
    if (p >= 0x10009000u && p < 0x10009084u) {
        ps2_vu1_runtime_init();
        u32 base = 0x10009000u + ((p - 0x10009000u) & ~3u);
        u32 off = base - 0x10009000u;
        return mmio_read32_part(base, p, size, dma1_read_reg(&g_dma1, off));
    }
    if (p >= 0x10008000u && p < 0x10008084u) {
        ps2_vu0_runtime_init();
        u32 base = 0x10008000u + ((p - 0x10008000u) & ~3u);
        u32 off = base - 0x10008000u;
        u32 reg = dma0_read_reg(&g_dma0, off);
        return mmio_read32_part(base, p, size, reg);
    }
    if (p >= 0x1000A000u && p < 0x1000A004u) return mmio_read32_part(0x1000A000u,p,size,d2_chcr);
    if (p >= 0x1000A010u && p < 0x1000A014u) return mmio_read32_part(0x1000A010u,p,size,d2_madr);
    if (p >= 0x1000A020u && p < 0x1000A024u) return mmio_read32_part(0x1000A020u,p,size,d2_qwc);
    if (p >= 0x1000A030u && p < 0x1000A034u) return mmio_read32_part(0x1000A030u,p,size,d2_tadr);
    if (p >= 0x1000F180u && p < 0x1000F184u) return 0;
    ++g_hw_unmapped_count;
    if (g_strict_mode) ps2_runtime_error("unmapped hardware read", p, (u32)size);
    u64 shadow_value = hw_shadow_read(p, size);
    ps2_trace_unmapped_mmio("read", p, size, shadow_value);
    if (g_hw_unmapped_count <= 64) fprintf(stderr, "[hw] unmapped read%d 0x%08X (shadow fallback)\n", size * 8, p);
    return shadow_value;
}

void hw_write(u32 a, u64 v, int size) {
    u8* mem = NULL;
    if (size <= 0 || size > 8) { ps2_runtime_error("invalid hardware write width", a, (u32)size); return; }
    if (PS2_IS_SPR(a)) {
        u32 off = a & 0x3FFFu;
        if ((u64)off + (u32)size > PS2_SPR_SIZE) { ps2_runtime_error("scratchpad write out of range", a, (u32)size); return; }
        memcpy(ps2_spr + off, &v, (size_t)size); ps2_spr_write_mark(); return;
    }
    if (ps2_mem_span(a, (u32)size, &mem)) {
        const uintptr_t dst = (uintptr_t)mem;
        const uintptr_t ram_begin = (uintptr_t)ps2_ram;
        const uintptr_t iop_begin = (uintptr_t)g_sif.iop_ram;
        memcpy(mem, &v, (size_t)size);
        if (dst >= ram_begin && dst + (uintptr_t)size <= ram_begin + PS2_RAM_SIZE)
            ps2_ram_write_mark((u32)(dst - ram_begin), (size_t)size);
        else if (dst >= iop_begin && dst + (uintptr_t)size <= iop_begin + sizeof(g_sif.iop_ram)) {
            const u32 offset = (u32)(dst - iop_begin);
            ++g_ee_iop_ram_write_count;
            if (g_ee_iop_ram_write_count <= 64u || ((offset <= 0x58u && offset + (u32)size > 0x58u) && (g_ee_iop_ram_write_count % 65536u) == 0u))
                fprintf(stderr, "[ee:iop-ram-write] n=%llu addr=%08X offset=%08X size=%d value=%016llX\n",
                    (unsigned long long)g_ee_iop_ram_write_count, a, offset, size,
                    (unsigned long long)v);
            ps2_iop_ram_write_mark();
        }
        return;
    }
    u32 p = PS2_PHYS(a);
    if (p >= EE_INTC_STAT && p < EE_INTC_STAT + 4u) {
        const u32 written = (u32)mmio_lane_value(p, size, v);
        g_ee_intc_stat &= ~written; /* INTC_STAT is write-one-to-clear. */
        return;
    }
    if (p >= EE_INTC_MASK && p < EE_INTC_MASK + 4u) {
        const u32 written = (u32)mmio_lane_value(p, size, v);
        g_ee_intc_mask ^= written; /* INTC_MASK bits toggle when written as one. */
        return;
    }
    if (p >= EE_DMA_D5_CHCR && p <= EE_DMA_D5_TADR + 4u) {
        ps2_ee_sif_dma_write(p, v, size, EE_DMA_D5_CHCR);
        return;
    }
    if (p >= EE_DMA_D6_CHCR && p <= EE_DMA_D6_TADR + 4u) {
        ps2_ee_sif_dma_write(p, v, size, EE_DMA_D6_CHCR);
        return;
    }
    if (p >= EE_DMA_D_CTRL && p < EE_DMA_D_CTRL + 4u) {
        const u32 previous = g_ee_d_ctrl;
        g_ee_d_ctrl = mmio_merge32_part(EE_DMA_D_CTRL, p, size, g_ee_d_ctrl, v);
        if ((previous & 1u) == 0u && (g_ee_d_ctrl & 1u) != 0u)
            ps2_ee_sif_dma_service();
        return;
    }
    if (p >= EE_DMA_D_STAT && p < EE_DMA_D_STAT + 4u) {
        u32 written = (u32)mmio_lane_value(p, size, v);
        g_ee_d_stat &= ~(written & 0x0000E3FFu); /* Channel, stall, MFIFO and BUSERR flags are W1C. */
        g_ee_d_stat ^= (written & 0x63FF0000u); /* Channel, stall and MFIFO masks toggle on write-one. */
        return;
    }
    if (p >= SIF_EE_REG_BASE && p <= SIF_EE_REG_BASE + SIF_REG_BD6) {
        u32 base = SIF_EE_REG_BASE + ((p - SIF_EE_REG_BASE) & ~3u);
        u32 oldv = sif_read_ee_reg(&g_sif, base);
        u32 offset = base - SIF_EE_REG_BASE;
        u32 value = (offset == SIF_REG_MSFLAG || offset == SIF_REG_SMFLAG)
            ? mmio_lane_value(p, size, v)
            : mmio_merge32_part(base, p, size, oldv, v);
        const u32 before = oldv;
        if (sif_write_ee_reg(&g_sif, base, value) != SIF_OK)
            ps2_runtime_error("SIF register write failed", base, value);
        ++g_ee_sif_reg_write_count;
        if (g_ee_sif_reg_write_count <= 64u)
            fprintf(stderr, "[ee:sif-mmio-write] n=%llu addr=%08X reg=%02X before=%08X value=%08X after=%08X\n",
                (unsigned long long)g_ee_sif_reg_write_count, a, offset, before, value,
                sif_read_ee_reg(&g_sif, base));
        return;
    }
    if (p >= 0x12001000u && p < 0x12001004u) {
        u32 clear = (u32)mmio_read32_part(0x12001000u, p, size, (u32)v);
        g_gs_csr &= ~clear; return;
    }
    if (p >= 0x1000F180u && p < 0x1000F184u) { putchar((int)(v & 0xFFu)); fflush(stdout); return; }
    if (p >= 0x10003C00u && p < 0x10003D00u) {
        ps2_vu1_runtime_init();
        u32 base = 0x10003C00u + ((p - 0x10003C00u) & ~3u);
        u32 off = base - 0x10003C00u;
        u32 oldv = vif1_read_reg(&g_vif1, off);
        u32 merged = mmio_merge32_part(base, p, size, oldv, v);
        VIF1Result vr = vif1_write_reg(&g_vif1, off, merged);
        if (vr != VIF1_OK) ps2_runtime_error("VIF1 register write failed", off, (u32)vr);
        return;
    }
    if (p >= 0x10009000u && p < 0x10009084u) {
        ps2_vu1_runtime_init();
        u32 base = 0x10009000u + ((p - 0x10009000u) & ~3u);
        u32 off = base - 0x10009000u;
        u32 oldv = dma1_read_reg(&g_dma1, off);
        u32 merged = mmio_merge32_part(base, p, size, oldv, v);
        DMA1Result dr = dma1_write_reg(&g_dma1, off, merged);
        if (dr == DMA1_OK && off == 0u && (merged & DMA1_CHCR_STR)) {
            dr = dma1_start(&g_dma1, 0x100000u);
            if (dr != DMA1_OK) ps2_runtime_error("DMA1 transfer failed", (u32)dr, g_dma1.last_error);
        } else if (dr != DMA1_OK) {
            ps2_runtime_error("DMA1 register write failed", off, (u32)dr);
        }
        return;
    }
    if (p >= 0x10008000u && p < 0x10008084u) {
        ps2_vu0_runtime_init();
        u32 base = 0x10008000u + ((p - 0x10008000u) & ~3u);
        u32 off = base - 0x10008000u;
        u32 oldv = dma0_read_reg(&g_dma0, off);
        u32 merged = mmio_merge32_part(base, p, size, oldv, v);
        DMA0Result dr = dma0_write_reg(&g_dma0, off, merged);
        if (dr == DMA0_OK && off == 0u && (merged & DMA0_CHCR_STR)) {
            dr = dma0_start(&g_dma0, 0x100000u);
            if (dr != DMA0_OK) ps2_runtime_error("DMA0 transfer failed", (u32)dr, g_dma0.last_error);
        }
        return;
    }
    if (p >= 0x1000A010u && p < 0x1000A014u) { d2_madr = mmio_merge32_part(0x1000A010u,p,size,d2_madr,v); return; }
    if (p >= 0x1000A020u && p < 0x1000A024u) { d2_qwc = mmio_merge32_part(0x1000A020u,p,size,d2_qwc,v); return; }
    if (p >= 0x1000A030u && p < 0x1000A034u) { d2_tadr = mmio_merge32_part(0x1000A030u,p,size,d2_tadr,v); return; }
    if (p >= 0x1000A000u && p < 0x1000A004u) {
        d2_chcr = mmio_merge32_part(0x1000A000u,p,size,d2_chcr,v);
        if (d2_chcr & 0x100u) dma2_start();
        return;
    }
    ++g_hw_unmapped_count;
    if (g_strict_mode) ps2_runtime_error("unmapped hardware write", p, (u32)size);
    ps2_trace_unmapped_mmio("write", p, size, v);
    hw_shadow_write(p, size, v);
    if (g_hw_unmapped_count <= 64) fprintf(stderr, "[hw] unmapped write%d 0x%08X = 0x%llX (shadowed)\n", size * 8, p, (unsigned long long)v);
}

R128 hw_read128(u32 a) {
    R128 r = {0, 0};
    if (PS2_IS_SPR(a)) {
        u32 off = a & 0x3FFFu;
        if ((u64)off + 16 <= PS2_SPR_SIZE) memcpy(&r, ps2_spr + off, 16);
        else ps2_runtime_error("scratchpad 128-bit read out of range", a, 16);
        return r;
    }
    r.lo = hw_read(a, 8);
    r.hi = hw_read(a + 8u, 8);
    return r;
}

void hw_write128(u32 a, R128 v) {
    if (PS2_IS_SPR(a)) {
        u32 off = a & 0x3FFFu;
        if ((u64)off + 16 <= PS2_SPR_SIZE) { memcpy(ps2_spr + off, &v, 16); ps2_spr_write_mark(); }
        else ps2_runtime_error("scratchpad 128-bit write out of range", a, 16);
        return;
    }
    u32 p = PS2_PHYS(a);
    if (p >= 0x10006000u && p < 0x10008000u) { gs_gif_write(&v); return; }
    hw_write(a, v.lo, 8);
    hw_write(a + 8u, v.hi, 8);
}

int ps2_iop_set_root(const char* root) {
    if (!root || !*root) return -1;
    size_t n = strlen(root);
    if (n >= sizeof(g_iop_root)) return -1;
    memcpy(g_iop_root, root, n + 1);
    return 0;
}

static int ps2_iop_make_path(const char* input, char* output, size_t cap) {
    if (!input || !*input || !output || cap < 4) return 0;
    const char* rel = input;
    const char* colon = strchr(input, ':');
    if (colon) rel = colon + 1; /* cdrom0:, host:, mass: all map into mounted root */
    while (*rel == '/' || *rel == '\\') ++rel;
    char norm[768]; size_t n = 0;
    for (; *rel && n + 1 < sizeof(norm); ++rel) {
        char ch = (*rel == '\\') ? '/' : *rel;
        if ((unsigned char)ch < 0x20 || ch == ':') return 0;
        norm[n++] = ch;
    }
    norm[n] = 0;
    if (!n) return 0;
    const char* q = norm;
    while (*q) {
        while (*q == '/') ++q;
        const char* b = q;
        while (*q && *q != '/') ++q;
        size_t len = (size_t)(q - b);
        if (len == 2 && b[0] == '.' && b[1] == '.') return 0;
    }
    int w = snprintf(output, cap, "%s/%s", g_iop_root, norm);
    return w > 0 && (size_t)w < cap;
}

int ps2_iop_open(const char* path, int mode) {
    char full[1280];
    if (mode < 0 || mode > 3 || !ps2_iop_make_path(path, full, sizeof(full))) return -1;
    const char* m = mode == 0 ? "rb" : mode == 1 ? "wb" : mode == 2 ? "ab" : "r+b";
    FILE* f = fopen(full, m);
    if (!f && mode == 3) f = fopen(full, "w+b");
    if (!f) return -1;
    for (int i = 0; i < IOP_FILE_SLOTS; ++i) if (!g_iop_files[i]) { g_iop_files[i] = f; return i + 3; }
    fclose(f); return -1;
}
int ps2_iop_read(int fd, void* dst, u32 bytes) {
    if (fd < 3 || fd >= IOP_FILE_SLOTS + 3 || !g_iop_files[fd - 3] || (!dst && bytes)) return -1;
    size_t n = fread(dst, 1, bytes, g_iop_files[fd - 3]);
    if (n == 0 && ferror(g_iop_files[fd - 3])) return -1;
    return n > INT_MAX ? INT_MAX : (int)n;
}
int ps2_iop_write(int fd, const void* src, u32 bytes) {
    if (fd < 3 || fd >= IOP_FILE_SLOTS + 3 || !g_iop_files[fd - 3] || (!src && bytes)) return -1;
    size_t n = fwrite(src, 1, bytes, g_iop_files[fd - 3]);
    if (n == 0 && bytes) return -1;
    return n > INT_MAX ? INT_MAX : (int)n;
}
s64 ps2_iop_seek(int fd, s64 offset, int origin) {
    if (fd < 3 || fd >= IOP_FILE_SLOTS + 3 || !g_iop_files[fd - 3]) return -1;
    if (offset > (s64)LONG_MAX || offset < (s64)LONG_MIN) return -1;
    if (fseek(g_iop_files[fd - 3], (long)offset, origin) != 0) return -1;
    long pos = ftell(g_iop_files[fd - 3]);
    return pos < 0 ? -1 : (s64)pos;
}
int ps2_iop_close(int fd) {
    if (fd < 3 || fd >= IOP_FILE_SLOTS + 3 || !g_iop_files[fd - 3]) return -1;
    int rc = fclose(g_iop_files[fd - 3]); g_iop_files[fd - 3] = NULL; return rc == 0 ? 0 : -1;
}

static u32 ps2_iop_physical_bus_address(u32 address) {
    if (address >= 0x80000000u && address < 0xC0000000u)
        return address & 0x1FFFFFFFu;
    return address;
}

static u8* ps2_iop_dma_memory_span(u32 address, size_t bytes,
                                         u32* physical) {
    if (!physical || bytes == 0u || bytes > UINT32_MAX) return NULL;
    /* Share the canonical decoder with the IOP CPU/SIF RAM API. The 2 MiB
       IOP RAM is mirrored in the 8 MiB physical aperture. */
    u8* memory = sif_iop_memory(&g_sif, address, bytes);
    if (!memory) return NULL;
    const uintptr_t pointer = (uintptr_t)memory;
    const uintptr_t begin = (uintptr_t)g_sif.iop_ram;
    if (pointer < begin || pointer - begin > sizeof(g_sif.iop_ram) ||
        bytes > sizeof(g_sif.iop_ram) - (pointer - begin)) return NULL;
    *physical = (u32)(pointer - begin);
    return memory;
}

static int ps2_iop_dma_read_memory(void* opaque, u32 address, void* destination, size_t bytes) {
    (void)opaque;
    u32 physical = 0u;
    u8* source = ps2_iop_dma_memory_span(address, bytes, &physical);
    if (!destination || !source) return 0;
    (void)physical;
    memcpy(destination, source, bytes);
    return 1;
}
static int ps2_iop_dma_write_memory(void* opaque, u32 address, const void* source, size_t bytes) {
    (void)opaque;
    u32 physical = 0u;
    u8* destination = ps2_iop_dma_memory_span(address, bytes, &physical);
    if (!source || !destination) return 0;
    memcpy(destination, source, bytes);
    ps2_iop_trace_memory_write("dma", address, destination, bytes);
    ps2_iop_ram_write_mark();
    return 1;
}
static void ps2_iop_dma_raise_irq(void* opaque, u32 source_mask) {
    (void)opaque;
    iop_cpu_set_irq(&g_iop_cpu, source_mask);
}

static void ps2_iop_config_read_trace(void* opaque, u32 pc,
                                      u32 virtual_address, u32 physical_address,
                                      unsigned width, u32 value, const u32* gpr) {
    (void)opaque;
    static u32 emitted = 0u;
    if (!gpr || emitted >= 256u || pc < 0x00000450u || pc > 0x000005A0u)
        return;
    ++emitted;
    fprintf(stderr,
        "[iop:config-read] n=%u pc=%08X va=%08X phys=%08X width=%u value=%08X",
        emitted, pc, virtual_address, physical_address, width, value);
    for (u32 reg = 0u; reg < 32u; ++reg)
        fprintf(stderr, " r%02u=%08X", reg, gpr[reg]);
    const u32 start = physical_address >= 8u ? physical_address - 8u : 0u;
    u32 end = physical_address + width + 8u;
    if (end > sizeof(g_sif.iop_ram)) end = (u32)sizeof(g_sif.iop_ram);
    fprintf(stderr, " bytes=");
    for (u32 offset = start; offset < end; ++offset)
        fprintf(stderr, "%02X", g_sif.iop_ram[offset]);
    fprintf(stderr, " ascii=\"");
    for (u32 offset = start; offset < end; ++offset) {
        const u8 ch = g_sif.iop_ram[offset];
        fputc(ch >= 0x20u && ch <= 0x7Eu ? (int)ch : '.', stderr);
    }
    fprintf(stderr, "\"\\n");
}

static void ps2_iop_config_write_trace(void* opaque, u32 pc,
                                       u32 virtual_address, u32 physical_address,
                                       unsigned width, u32 value, const u32* gpr) {
    (void)opaque;
    static u32 emitted = 0u;
    const int loadcore_wait_code = physical_address >= 0x500u && physical_address < 0x600u;
    const int module_manager = physical_address >= 0x1C60u && physical_address < 0x1CE0u;
    const int config_buffer = physical_address >= 0x20000u && physical_address < 0x20100u;
    if (!g_iop_trace || !gpr || emitted >= 512u ||
        (!loadcore_wait_code && !module_manager && !config_buffer)) return;
    ++emitted;
    fprintf(stderr,
        "[iop:config-write] n=%u pc=%08X va=%08X phys=%08X width=%u value=%08X",
        emitted, pc, virtual_address, physical_address, width, value);
    for (u32 reg = 0u; reg < 32u; ++reg)
        fprintf(stderr, " r%02u=%08X", reg, gpr[reg]);
    fputc('\n', stderr);
}

static void ps2_iop_trace_sif_access(int is_write, u32 address, u32 reg_offset, u32 value) {
    if (!g_iop_trace) return;
    u32* count = is_write ? &g_iop_sif_trace_writes : &g_iop_sif_trace_reads;
    ++*count;
    if (*count <= 32u || (*count % 4096u) == 0u) {
        fprintf(stderr,
            "[iop:sif-%s] #%u pc=%08X addr=%08X reg=%02X value=%08X SMFLAG=%08X MSFLAG=%08X\\n",
            is_write ? "write" : "read", *count, g_iop_cpu.pc, address, reg_offset, value,
            sif_get_reg(&g_sif, SIF_LEGACY_REG_SMFLAG),
            sif_get_reg(&g_sif, SIF_LEGACY_REG_MSFLAG));
    }
}

static int ps2_iop_bus_read(void* opaque, u32 address, unsigned width, u32* value) {
    (void)opaque;
    if (!value) return 0;
    u32 physical = ps2_iop_physical_bus_address(address);
    if (physical >= SIF_IOP_REG_BASE && physical <= SIF_IOP_REG_BASE + SIF_REG_BD6) {
        u32 base = SIF_IOP_REG_BASE + ((physical - SIF_IOP_REG_BASE) & ~3u);
        u32 reg = sif_read_iop_reg(&g_sif, base);
        *value = (u32)mmio_read32_part(base, physical, (int)width, reg);
        ps2_iop_trace_sif_access(0, address, base - SIF_IOP_REG_BASE, *value);
        return 1;
    }
    if (iop_dma_read_register(&g_iop_dma, physical, width, value)) return 1;
    return 0;
}

static int ps2_iop_bus_write(void* opaque, u32 address, unsigned width, u32 value) {
    (void)opaque;
    u32 physical = ps2_iop_physical_bus_address(address);
    if (physical >= SIF_IOP_REG_BASE && physical <= SIF_IOP_REG_BASE + SIF_REG_BD6) {
        u32 base = SIF_IOP_REG_BASE + ((physical - SIF_IOP_REG_BASE) & ~3u);
        u32 oldv = sif_read_iop_reg(&g_sif, base);
        u32 offset = base - SIF_IOP_REG_BASE;
        u32 written = (offset == SIF_REG_MSFLAG || offset == SIF_REG_SMFLAG)
            ? mmio_lane_value(physical, (int)width, value)
            : mmio_merge32_part(base, physical, (int)width, oldv, value);
        const int ok = sif_write_iop_reg(&g_sif, base, written) == SIF_OK;
        ps2_iop_trace_sif_access(1, address, offset, written);
        return ok;
    }
    const int iop_sif1_chcr_write =
        (physical & ~3u) == IOP_DMA_D10_BASE + 8u;
    const int iop_sif1_start = iop_sif1_chcr_write &&
        (value & (1u << 24)) != 0u;
    if (iop_dma_write_register(&g_iop_dma, physical, width, value)) {
        if (iop_sif1_chcr_write && g_iop_dma.sif1.error != 0u)
            sif_dma_fail_pending(&g_sif);
        else if (iop_sif1_start &&
                 ((g_iop_dma.sif1.chcr & (1u << 24)) != 0u ||
                  g_iop_dma.sif1.busy != 0u))
            sif_dma_mark_in_progress(&g_sif);
        else if (iop_sif1_start && sif_fifo_available(&g_sif, 0) == 0u)
            sif_dma_complete_pending(&g_sif);
        /* An IOP DMA write can make SIF0 FIFO data available to a waiting EE receiver. */
        ps2_ee_sif_dma_service();
        return 1;
    }
    return 0;
}


static void ps2_ee_dma_complete(Ps2EeSifDma* channel, u32 dstat_bit) {
    channel->active = 0;
    channel->chcr &= ~EE_DMA_STR;
    /* D_STAT channel completion is an INT1/DMAC source, not an INTC IRQ bit. */
    g_ee_d_stat |= 1u << dstat_bit;
    if (g_iop_trace) {
        fprintf(stderr,
            "[ee:sif-dma-complete] dstat_flag_bit=%u madr=%08X qwc=%08X tadr=%08X "
            "error=%d D_STAT=%08X FIFO(EE-to-IOP=%u IOP-to-EE=%u)\n",
            dstat_bit, channel->madr, channel->qwc, channel->tadr,
            channel->error, g_ee_d_stat,
            sif_fifo_available(&g_sif, 0), sif_fifo_available(&g_sif, 1));
    }
}

static void ps2_ee_sif0_chain_fail(const char* reason) {
    Ps2EeSifDma* channel = &g_ee_sif0;
    channel->error = 1;
    channel->active = 0;
    channel->chcr &= ~EE_DMA_STR;
    channel->chain_tag_active = 0u;
    g_ee_d_stat |= EE_DMA_DSTAT_BUSERR;
    if (g_iop_trace)
        fprintf(stderr,
            "[ee:sif0-chain-error] reason=%s madr=%08X qwc=%08X chcr=%08X "
            "fifo=%u D_STAT=%08X\n",
            reason ? reason : "unknown", channel->madr, channel->qwc,
            channel->chcr, sif_fifo_available(&g_sif, 1), g_ee_d_stat);
}

/* EE SIF0 is a destination-chain receiver. Its DMAtags arrive in the SIF0
   FIFO as 64-bit headers (the IOP SIF0 DMA TTE payload), not from TADR. */
static void ps2_ee_sif0_chain_service(void) {
    Ps2EeSifDma* channel = &g_ee_sif0;
    u32 tags_processed = 0u;

    while (channel->active && (channel->chcr & EE_DMA_STR) != 0u) {
        if (!channel->chain_tag_active) {
            u32 tag[2] = {0u, 0u};
            if (sif_fifo_available(&g_sif, 1) < sizeof(tag)) return;
            if (sif_ee_receive(&g_sif, tag, sizeof(tag)) != SIF_OK) return;

            const u32 qwc = tag[0] & 0xFFFFu;
            const u32 tag_id = (tag[0] >> 28) & 7u;
            const u32 irq = tag[0] >> 31;
            const u32 address = tag[1] & 0x7FFFFFFFu;
            const u32 scratchpad = tag[1] >> 31;
            if (tag_id != 0u && tag_id != 1u && tag_id != 7u) {
                ps2_ee_sif0_chain_fail("unsupported destination DMAtag ID");
                return;
            }
            if ((address & 0xFu) != 0u) {
                ps2_ee_sif0_chain_fail("unaligned destination DMAtag address");
                return;
            }

            channel->madr = address;
            channel->qwc = qwc;
            channel->chain_tag_active = 1u;
            channel->chain_tag_end = tag_id == 7u;
            channel->chain_tag_irq = irq;
            channel->chain_tag_spr = scratchpad;
            if (g_iop_trace)
                fprintf(stderr,
                    "[ee:sif0-chain-tag] id=%u irq=%u qwc=%u address=%08X spr=%u "
                    "TIE=%u fifo=%u\n",
                    tag_id, irq, qwc, address, scratchpad,
                    (channel->chcr & EE_DMA_TIE) != 0u,
                    sif_fifo_available(&g_sif, 1));

            if (channel->qwc == 0u) {
                const int stop = channel->chain_tag_end ||
                    (channel->chain_tag_irq && (channel->chcr & EE_DMA_TIE) != 0u);
                channel->chain_tag_active = 0u;
                ++tags_processed;
                if (stop) {
                    ps2_ee_dma_complete(channel, 5u);
                    return;
                }
                if (tags_processed >= 128u) return;
                continue;
            }
        }

        const u32 available_words = sif_fifo_available(&g_sif, 1) / 16u;
        if (available_words == 0u) return;
        u32 words = channel->qwc;
        if (words > 256u) words = 256u;
        if (words > available_words) words = available_words;
        const u32 bytes = words * 16u;
        u8* destination = NULL;
        if (channel->chain_tag_spr) {
            const u32 offset = channel->madr & (PS2_SPR_SIZE - 1u);
            if ((u64)offset + bytes > PS2_SPR_SIZE) {
                ps2_ee_sif0_chain_fail("scratchpad DMAtag range overflow");
                return;
            }
            destination = ps2_spr + offset;
        } else if (!ps2_mem_span(channel->madr, bytes, &destination)) {
            ps2_ee_sif0_chain_fail("EE destination DMAtag outside mapped memory");
            return;
        }

        if (sif_ee_receive(&g_sif, destination, bytes) != SIF_OK) return;
        ps2_mark_guest_write(destination, bytes);
        channel->madr += bytes;
        channel->qwc -= words;

        if (channel->qwc == 0u) {
            const int stop = channel->chain_tag_end ||
                (channel->chain_tag_irq && (channel->chcr & EE_DMA_TIE) != 0u);
            channel->chain_tag_active = 0u;
            channel->chain_tag_end = 0u;
            channel->chain_tag_irq = 0u;
            channel->chain_tag_spr = 0u;
            ++tags_processed;
            if (stop) {
                ps2_ee_dma_complete(channel, 5u);
                return;
            }
            if (tags_processed >= 128u) return;
        }
    }
}

static void ps2_ee_sif_dma_service(void) {
    if ((g_ee_d_ctrl & 1u) == 0u) return;
    if (g_ee_sif1.active) {
        while (g_ee_sif1.qwc != 0u) {
            u32 free_words = (SIF_FIFO_CAPACITY - sif_fifo_available(&g_sif, 0)) / 16u;
            if (free_words == 0u) break;
            u32 words = g_ee_sif1.qwc;
            if (words > 256u) words = 256u;
            if (words > free_words) words = free_words;
            u32 bytes = words * 16u;
            u8* source = NULL;
            if (!ps2_mem_span(g_ee_sif1.madr, bytes, &source)) {
                g_ee_sif1.error = 1;
                g_ee_sif1.active = 0;
                g_ee_sif1.chcr &= ~EE_DMA_STR;
                g_ee_d_stat |= (1u << 15); /* EE DMAC BUSERR. */
                if (g_iop_trace)
                    fprintf(stderr, "[ee:sif-dma-error] channel=SIF1 direction=EE-to-IOP madr=%08X bytes=%u qwc=%08X fifo=%u\n",
                        g_ee_sif1.madr, bytes, g_ee_sif1.qwc,
                        sif_fifo_available(&g_sif, 0));
                break;
            }
            if (sif_ee_send(&g_sif, source, bytes) != SIF_OK) break;
            g_ee_sif1.madr += bytes;
            g_ee_sif1.qwc -= words;
            iop_dma_service(&g_iop_dma);
            if (g_iop_dma.sif1.error != 0u)
                sif_dma_fail_pending(&g_sif);
            else if ((g_iop_dma.sif1.chcr & (1u << 24)) != 0u ||
                     g_iop_dma.sif1.busy != 0u)
                sif_dma_mark_in_progress(&g_sif);
            else if (sif_fifo_available(&g_sif, 0) == 0u)
                sif_dma_complete_pending(&g_sif);
        }
        if (g_ee_sif1.qwc == 0u && g_ee_sif1.active)
            ps2_ee_dma_complete(&g_ee_sif1, 6u);
    }

    if (g_ee_sif0.active &&
        (g_ee_sif0.chcr & EE_DMA_MOD_MASK) == EE_DMA_MOD_CHAIN) {
        ps2_ee_sif0_chain_service();
    } else if (g_ee_sif0.active) {
        while (g_ee_sif0.qwc != 0u) {
            u32 available_words = sif_fifo_available(&g_sif, 1) / 16u;
            if (available_words == 0u) break;
            u32 words = g_ee_sif0.qwc;
            if (words > 256u) words = 256u;
            if (words > available_words) words = available_words;
            u32 bytes = words * 16u;
            u8* destination = NULL;
            if (!ps2_mem_span(g_ee_sif0.madr, bytes, &destination)) {
                g_ee_sif0.error = 1;
                g_ee_sif0.active = 0;
                g_ee_sif0.chcr &= ~EE_DMA_STR;
                g_ee_d_stat |= (1u << 15); /* EE DMAC BUSERR. */
                if (g_iop_trace)
                    fprintf(stderr, "[ee:sif-dma-error] channel=SIF0 direction=IOP-to-EE madr=%08X bytes=%u qwc=%08X fifo=%u\n",
                        g_ee_sif0.madr, bytes, g_ee_sif0.qwc,
                        sif_fifo_available(&g_sif, 1));
                break;
            }
            if (sif_ee_receive(&g_sif, destination, bytes) != SIF_OK) break;
            const uintptr_t dst = (uintptr_t)destination, ram_begin = (uintptr_t)ps2_ram;
            if (dst >= ram_begin && dst + bytes <= ram_begin + PS2_RAM_SIZE)
                ps2_ram_write_mark((u32)(dst - ram_begin), bytes);
            else {
                const uintptr_t iop_begin = (uintptr_t)g_sif.iop_ram;
                const uintptr_t spr_begin = (uintptr_t)ps2_spr;
                if (dst >= iop_begin && dst + bytes <= iop_begin + sizeof(g_sif.iop_ram))
                    ps2_iop_ram_write_mark();
                else if (dst >= spr_begin && dst + bytes <= spr_begin + PS2_SPR_SIZE)
                    ps2_spr_write_mark();
            }
            g_ee_sif0.madr += bytes;
            g_ee_sif0.qwc -= words;
            iop_dma_service(&g_iop_dma);
        }
        if (g_ee_sif0.qwc == 0u && g_ee_sif0.active)
            ps2_ee_dma_complete(&g_ee_sif0, 5u);
    }
}

static u32 ps2_ee_sif_dma_read(u32 address, int size, u32 base) {
    Ps2EeSifDma* ch = base == EE_DMA_D5_CHCR ? &g_ee_sif0 : &g_ee_sif1;
    u32 offset = address - base;
    u32 value = offset == 0u ? ch->chcr :
                offset == 0x10u ? ch->madr :
                offset == 0x20u ? ch->qwc :
                offset == 0x30u ? ch->tadr : 0u;
    return (u32)mmio_read32_part(base + offset, address, size, value);
}

static void ps2_ee_sif_dma_write(u32 address, u64 value, int size, u32 base) {
    Ps2EeSifDma* ch = base == EE_DMA_D5_CHCR ? &g_ee_sif0 : &g_ee_sif1;
    u32 offset = address - base;
    if (offset == 0u) ch->chcr = mmio_merge32_part(base, address, size, ch->chcr, value);
    else if (offset == 0x10u) ch->madr = mmio_merge32_part(base + offset, address, size, ch->madr, value);
    else if (offset == 0x20u) ch->qwc = mmio_merge32_part(base + offset, address, size, ch->qwc, value);
    else if (offset == 0x30u) ch->tadr = mmio_merge32_part(base + offset, address, size, ch->tadr, value);
    if (offset == 0u && (ch->chcr & EE_DMA_STR) == 0u) {
        const int was_active = ch->active;
        ch->active = 0;
        ch->chain_tag_active = 0u;
        ch->chain_tag_end = 0u;
        ch->chain_tag_irq = 0u;
        ch->chain_tag_spr = 0u;
        if (was_active && g_iop_trace)
            fprintf(stderr, "[ee:sif-dma-stop] channel=%s chcr=%08X madr=%08X qwc=%08X\n",
                    ch == &g_ee_sif1 ? "SIF1" : "SIF0",
                    ch->chcr, ch->madr, ch->qwc);
    }
    if (offset == 0u && (ch->chcr & EE_DMA_STR)) {
        const int chain_mode = (ch->chcr & EE_DMA_MOD_MASK) == EE_DMA_MOD_CHAIN;
        if (!ch->active) {
            ch->chain_tag_active = 0u;
            ch->chain_tag_end = 0u;
            ch->chain_tag_irq = 0u;
            ch->chain_tag_spr = 0u;
        }
        ch->active = 1;
        ch->error = 0;
        if (!chain_mode) {
            ch->chain_tag_active = 0u;
            ch->chain_tag_end = 0u;
            ch->chain_tag_irq = 0u;
            ch->chain_tag_spr = 0u;
        }
        if (g_iop_trace) {
            fprintf(stderr,
                "[ee:sif-dma-start] channel=%s chcr=%08X madr=%08X qwc=%08X tadr=%08X "
                "D_CTRL=%08X FIFO(EE-to-IOP=%u IOP-to-EE=%u)\n",
                ch == &g_ee_sif1 ? "SIF1" : "SIF0", ch->chcr,
                ch->madr, ch->qwc, ch->tadr, g_ee_d_ctrl,
                sif_fifo_available(&g_sif, 0), sif_fifo_available(&g_sif, 1));
        }
        ps2_ee_sif_dma_service();
        if (g_iop_trace && ch->active && ch->error)
            fprintf(stderr, "[ee:sif-dma-stalled] channel=%s madr=%08X qwc=%08X chcr=%08X\n",
                ch == &g_ee_sif1 ? "SIF1" : "SIF0", ch->madr, ch->qwc, ch->chcr);
    }
}

void ps2_runtime_sif_dma_test_init(void) {
    IOPDmaBus bus;
    memset(&g_sif, 0, sizeof(g_sif));
    sif_init(&g_sif);
    memset(&g_ee_sif0, 0, sizeof(g_ee_sif0));
    memset(&g_ee_sif1, 0, sizeof(g_ee_sif1));
    g_ee_d_ctrl = 1u;
    g_ee_d_stat = 0u;
    bus.opaque = NULL;
    bus.read_memory = ps2_iop_dma_read_memory;
    bus.write_memory = ps2_iop_dma_write_memory;
    bus.raise_irq = ps2_iop_dma_raise_irq;
    iop_dma_init(&g_iop_dma, &g_sif, &bus);
}
int ps2_runtime_iop_dma_test_write(u32 address, u32 value) {
    const int written = iop_dma_write_register(&g_iop_dma, address, 4u, value);
    if (written) ps2_ee_sif_dma_service();
    return written;
}
int ps2_runtime_iop_dma_test_read(u32 address, u32* value) {
    return iop_dma_read_register(&g_iop_dma, address, 4u, value);
}
u8* ps2_runtime_iop_ram_test_ptr(void) { return g_sif.iop_ram; }

static int ps2_iop_read_file(const char* path, u8** bytes, size_t* size) {
    FILE* f = fopen(path, "rb");
    long length;
    u8* buffer;
    if (!f) { perror(path); return 0; }
    if (fseek(f, 0, SEEK_END) != 0 || (length = ftell(f)) <= 0 ||
        length > 16L * 1024L * 1024L || fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "[iop] invalid image length: %s\\n", path);
        fclose(f);
        return 0;
    }
    buffer = (u8*)malloc((size_t)length);
    if (!buffer) { fclose(f); return 0; }
    if (fread(buffer, 1, (size_t)length, f) != (size_t)length) {
        fprintf(stderr, "[iop] short read: %s\\n", path);
        free(buffer);
        fclose(f);
        return 0;
    }
    fclose(f);
    *bytes = buffer;
    *size = (size_t)length;
    return 1;
}

static u32 ps2_iop_rom_read_le32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

/* Locate a file in the BIOS ROMDIR. ROM files are concatenated in entry order;
   the first RESET entry's size must land exactly on the ROMDIR table. */
static int ps2_iop_bios_find_rom_file(const char* wanted, u32* file_offset, u32* file_size) {
    static const u8 reset_name[6] = { 'R', 'E', 'S', 'E', 'T', 0u };
    const u8* romdir = NULL;
    if (!g_iop_bios || g_iop_bios_size < 16u || !wanted || !*wanted ||
        !file_offset || !file_size) return 0;
    for (size_t i = 0u; i + sizeof(reset_name) <= g_iop_bios_size; ++i) {
        if (memcmp(g_iop_bios + i, reset_name, sizeof(reset_name)) == 0) {
            romdir = g_iop_bios + i;
            break;
        }
    }
    if (!romdir) return 0;
    const u32 romdir_offset = (u32)(romdir - g_iop_bios);
    u64 data_offset = 0u;
    for (u32 index = 0u; index < 4096u; ++index) {
        const u8* entry = romdir + (size_t)index * 16u;
        if ((u64)(entry - g_iop_bios) + 16u > g_iop_bios_size) return 0;
        if (entry[0] == 0u) break;
        char name[11];
        memcpy(name, entry, 10u);
        name[10] = '\0';
        const u32 size = ps2_iop_rom_read_le32(entry + 12u);
        if (data_offset + size > g_iop_bios_size) return 0;
        if (index == 0u && (strcmp(name, "RESET") != 0 || size != romdir_offset))
            return 0;
        if (strcmp(name, wanted) == 0) {
            *file_offset = (u32)data_offset;
            *file_size = size;
            return size != 0u;
        }
        data_offset = (data_offset + (u64)size + 15u) & ~(u64)15u;
    }
    return 0;
}

static u32 ps2_iop_count_boot_modules(const u8* config, u32 size) {
    u32 count = 0u;
    u32 cursor = 0u;
    if (!config) return 0u;
    while (cursor < size) {
        u32 end = cursor;
        while (end < size && config[end] != '\n' && config[end] != 0u) ++end;
        u32 first = cursor;
        while (first < end && (config[first] == ' ' || config[first] == '\t' || config[first] == '\r'))
            ++first;
        if (first < end && config[first] >= 'A' && config[first] <= 'Z')
            ++count;
        cursor = end + 1u;
    }
    return count;
}

/* SYSMEM is the first module named by the retail IOPBTCONF (@800).
   IOPBOOT's first validation reads the export-table magic at 0x800. In this
   headless bootstrap path the BIOS loader has not populated that address yet,
   so stage the real ROM0 SYSMEM IRX there using the same ELF/relocation code
   used by the runtime IRX loader. This is not a synthetic export-table patch:
   the complete module image and its export table are loaded from ROM0. */
static int ps2_iop_stage_boot_sysmem(void) {
    u32 offset = 0u, size = 0u, next_cursor = 0u;
    IOPElfImage image;
    IOPElfResult result;
    if (!ps2_iop_bios_find_rom_file("SYSMEM", &offset, &size)) {
        fprintf(stderr, "[iop:boot-module] SYSMEM missing from BIOS ROMDIR\\n");
        return 0;
    }
    if (g_iop_module_count != 0u) {
        fprintf(stderr, "[iop:boot-module] refusing duplicate SYSMEM staging modules=%u\\n",
                g_iop_module_count);
        return 0;
    }
    result = iop_elf_load(g_iop_bios + offset, size, g_sif.iop_ram,
                         sizeof(g_sif.iop_ram), 0x00000800u,
                         NULL, NULL, &image);
    if (result != IOP_ELF_OK) {
        fprintf(stderr, "[iop:boot-module] SYSMEM ELF load failed rom=%08X size=%u: %s\\n",
                offset, size, iop_elf_result_string(result));
        return 0;
    }
    if (!iop_elf_align_module_address(image.load_end, &next_cursor)) {
        fprintf(stderr, "[iop:boot-module] SYSMEM next-module address overflow end=%08X\\n",
                image.load_end);
        return 0;
    }
    result = (IOPElfResult)iop_irx_register_exports(g_sif.iop_ram,
        sizeof(g_sif.iop_ram), &image, &g_iop_exports);
    if (result != IOP_ELF_OK) {
        fprintf(stderr, "[iop:boot-module] SYSMEM export registration failed: %s\\n",
                iop_elf_result_string(result));
        return 0;
    }
    g_iop_modules[g_iop_module_count++] = image;
    g_iop_module_cursor = next_cursor;
    ps2_iop_ram_write_mark();
    u32 export_magic = 0u;
    memcpy(&export_magic, g_sif.iop_ram + 0x800u, sizeof(export_magic));
    fprintf(stderr,
        "[iop:boot-module] staged SYSMEM rom=%08X size=%u entry=%08X gp=%08X "
        "load=%08X..%08X next-module=%08X export-magic=%08X exports=%u\\n",
        offset, size, image.entry, image.gp, image.load_begin, image.load_end,
        next_cursor, export_magic, g_iop_exports.count);
    return export_magic == 0x41C00000u;
}

/* The retail IOPBOOT entry receives the IOPBTCONF buffer at 0x20020 and
   polls the adjacent module-count word at RAM offset 0x58 before parsing it.
   Reproduce the EE BIOS ROM-to-IOP staging transfer from the actual ROMDIR. */
static int ps2_iop_stage_boot_config(void) {
    u32 offset = 0u, size = 0u;
    const u32 config_address = 0x00020020u;
    if (!ps2_iop_bios_find_rom_file("IOPBTCONF", &offset, &size)) {
        fprintf(stderr, "[iop:boot-config] IOPBTCONF not found in BIOS ROMDIR\\n");
        return 0;
    }
    const u32 module_count = ps2_iop_count_boot_modules(g_iop_bios + offset, size);
    if (size < 17u || module_count < 17u ||
        (u64)config_address + size > sizeof(g_sif.iop_ram) ||
        (u64)0x58u + sizeof(module_count) > sizeof(g_sif.iop_ram)) {
        fprintf(stderr, "[iop:boot-config] invalid IOPBTCONF range offset=%08X size=%08X modules=%u\\n",
                offset, size, module_count);
        return 0;
    }
    memcpy(g_sif.iop_ram + config_address, g_iop_bios + offset, size);
    if (memcmp(g_sif.iop_ram + config_address, g_iop_bios + offset, size) != 0) {
        fprintf(stderr, "[iop:boot-config] byte-for-byte ROM-to-RAM copy verification failed\\n");
        return 0;
    }
    memcpy(g_sif.iop_ram + 0x58u, &module_count, sizeof(module_count));
    ps2_iop_ram_write_mark();
    if (g_iop_trace) {
        u32 first_nul = UINT32_MAX, cr_count = 0u, lf_count = 0u;
        for (u32 i = 0u; i < size; ++i) {
            if (g_sif.iop_ram[config_address + i] == 0u && first_nul == UINT32_MAX)
                first_nul = i;
            if (g_sif.iop_ram[config_address + i] == '\r') ++cr_count;
            if (g_sif.iop_ram[config_address + i] == '\n') ++lf_count;
        }
        fprintf(stderr,
            "[iop:boot-config-copy] rom=%08X size=%08X dest=%08X end=%08X "
            "modules=%u first-nul=%08X CR=%u LF=%u exact=1\\n",
            offset, size, config_address, config_address + size,
            module_count, first_nul, cr_count, lf_count);
    }
    fprintf(stderr, "[iop:boot-config] staged IOPBTCONF rom=%08X size=%u modules=%u at=%08X count-word=00000058\\n",
            offset, size, module_count, config_address);
    if (!ps2_iop_stage_boot_sysmem()) {
        fprintf(stderr, "[iop:boot-config] SYSMEM bootstrap staging failed\\n");
        return 0;
    }
    return 1;
}

int ps2_iop_boot(const char* bios_path) {
    IOPBus bus;
    if (!bios_path || !*bios_path) return -1;
    free(g_iop_bios);
    g_iop_bios = NULL;
    g_iop_bios_size = 0u;
    if (!ps2_iop_read_file(bios_path, &g_iop_bios, &g_iop_bios_size)) return -1;
    if (g_iop_bios_size != 4u * 1024u * 1024u)
        fprintf(stderr, "[iop] warning: BIOS size is %zu bytes (common dump is 4 MiB)\\n", g_iop_bios_size);
    memset(&g_iop_exports, 0, sizeof(g_iop_exports));
    memset(g_iop_modules, 0, sizeof(g_iop_modules));
    g_iop_module_count = 0u;
    g_iop_module_cursor = 0x00010000u;
    g_iop_boot_config_staged = 0;
    g_iop_config_read_trace_armed = 0;
    bus.opaque = NULL;
    bus.read = ps2_iop_bus_read;
    bus.write = ps2_iop_bus_write;
    iop_cpu_init(&g_iop_cpu, g_sif.iop_ram, sizeof(g_sif.iop_ram),
                 g_iop_bios, g_iop_bios_size, &bus);
    iop_cpu_set_memory_write_trace(&g_iop_cpu, ps2_iop_config_write_trace,
                                   NULL, 0x500u, 0x20100u, 32768u);
    IOPDmaBus dma_bus;
    dma_bus.opaque = NULL;
    dma_bus.read_memory = ps2_iop_dma_read_memory;
    dma_bus.write_memory = ps2_iop_dma_write_memory;
    dma_bus.raise_irq = ps2_iop_dma_raise_irq;
    iop_dma_init(&g_iop_dma, &g_sif, &dma_bus);
    g_iop_initialized = 1;
    g_iop_scheduler_accumulator = 0u;
    g_iop_scheduler_logged = 0;
    fprintf(stderr, "[iop] BIOS loaded: %zu bytes, reset PC=%08X\\n",
            g_iop_bios_size, g_iop_cpu.pc);
    return 0;
}

static void ps2_iop_dump_pc_state(const char* phase) {
    const u32 bus_pc = g_iop_cpu.pc & 0x1FFFFFFFu;
    if (bus_pc >= 0x00800000u) return;
    const u32 pc_offset = bus_pc & (SIF_IOP_RAM_SIZE - 1u);
    /* Early reset/exception failures need the complete bootstrap prologue,
       not only the few words surrounding the current vector PC. */
    const int early_boot = pc_offset < 0x1000u;
    const u32 start = early_boot ? 0u :
        ((pc_offset >= 0x20u ? pc_offset - 0x20u : 0u) & ~3u);
    const u32 end = early_boot
        ? (0x200u < SIF_IOP_RAM_SIZE ? 0x200u : SIF_IOP_RAM_SIZE)
        : ((start + 0x60u < SIF_IOP_RAM_SIZE) ? start + 0x60u : SIF_IOP_RAM_SIZE);
    u32 wait_count = 0u, wait_flag = 0u;
    memcpy(&wait_count, g_sif.iop_ram + 0x58u, sizeof(wait_count));
    memcpy(&wait_flag, g_sif.iop_ram + 0x1CC0u, sizeof(wait_flag));
    if (g_iop_trace) {
        fprintf(stderr, "[iop:low-memory-dump] phase=%s range=00000000..0000007F\n",
                phase ? phase : "run");
        for (u32 offset = 0u; offset < 0x80u; offset += 4u) {
            u32 value = 0u;
            memcpy(&value, g_sif.iop_ram + offset, sizeof(value));
            fprintf(stderr, "[iop:low-memory-word] %08X: %08X\n", offset, value);
        }
        fprintf(stderr, "[iop:config-buffer] range=00020000..000200FF\n");
        for (u32 offset = 0x20000u; offset < 0x20100u; offset += 4u) {
            u32 value = 0u;
            memcpy(&value, g_sif.iop_ram + offset, sizeof(value));
            fprintf(stderr, "[iop:config-buffer] %08X: %08X\n", offset, value);
        }
    }
    fprintf(stderr,
        "[iop:pc-state] phase=%s pc=%08X next=%08X sp=%08X fp=%08X ra=%08X v0=%08X a0=%08X a1=%08X "
        "SMFLAG=%08X MSFLAG=%08X wait58=%08X flag1CC0=%08X sif-reads=%u sif-writes=%u "
        "v1=%08X a2=%08X t0=%08X t1=%08X t2=%08X t3=%08X "
        "s0=%08X s1=%08X s2=%08X s3=%08X s4=%08X s5=%08X t8=%08X t9=%08X "
        "status=%08X cause=%08X istat=%08X imask=%08X ictrl=%08X\n",
        phase ? phase : "run", g_iop_cpu.pc, g_iop_cpu.next_pc,
        g_iop_cpu.r[29], g_iop_cpu.r[30], g_iop_cpu.r[31],
        g_iop_cpu.r[2], g_iop_cpu.r[4], g_iop_cpu.r[5],
        sif_get_reg(&g_sif, SIF_LEGACY_REG_SMFLAG),
        sif_get_reg(&g_sif, SIF_LEGACY_REG_MSFLAG),
        wait_count, wait_flag, g_iop_sif_trace_reads, g_iop_sif_trace_writes,
        g_iop_cpu.r[3], g_iop_cpu.r[6],
        g_iop_cpu.r[8], g_iop_cpu.r[9], g_iop_cpu.r[10], g_iop_cpu.r[11],
        g_iop_cpu.r[16], g_iop_cpu.r[17], g_iop_cpu.r[18], g_iop_cpu.r[19],
        g_iop_cpu.r[20], g_iop_cpu.r[21], g_iop_cpu.r[24], g_iop_cpu.r[25],
        g_iop_cpu.cp0[12], g_iop_cpu.cp0[13], g_iop_cpu.i_stat,
        g_iop_cpu.i_mask, g_iop_cpu.i_ctrl);
    {
        u32 handoff_pointer = 0u;
        memcpy(&handoff_pointer, g_sif.iop_ram + 0x04u, sizeof(handoff_pointer));
        if (handoff_pointer != 0u &&
            (u64)handoff_pointer + 0x80u <= sizeof(g_sif.iop_ram)) {
            const u32 dump_start = handoff_pointer >= 0x20u
                ? handoff_pointer - 0x20u : 0u;
            const u32 dump_end = handoff_pointer + 0x80u;
            fprintf(stderr,
                "[iop:handoff-object] phase=%s pointer=%08X range=%08X..%08X\\n",
                phase ? phase : "run", handoff_pointer, dump_start, dump_end);
            for (u32 address = dump_start; address < dump_end; address += 4u) {
                u32 value = 0u;
                memcpy(&value, g_sif.iop_ram + address, sizeof(value));
                fprintf(stderr, "[iop:handoff-object-word] %08X: %08X\\n",
                        address, value);
            }
        } else {
            fprintf(stderr, "[iop:handoff-object] phase=%s pointer=%08X invalid-or-null\\n",
                    phase ? phase : "run", handoff_pointer);
        }
    }
    {
        const IOPDmaChannel *d9 = &g_iop_dma.sif0;
        const IOPDmaChannel *d10 = &g_iop_dma.sif1;
        fprintf(stderr,
            "[iop:dma-state] phase=%s "
            "D9(madr=%08X bcr=%08X chcr=%08X tadr=%08X busy=%u error=%u rem=%u) "
            "D10(madr=%08X bcr=%08X chcr=%08X tadr=%08X busy=%u error=%u rem=%u) "
            "DPCR2=%08X DICR2=%08X DMACEN=%08X "
            "EE-SIF0(active=%d chcr=%08X madr=%08X qwc=%08X tadr=%08X error=%d) "
            "EE-SIF1(active=%d chcr=%08X madr=%08X qwc=%08X tadr=%08X error=%d) "
            "FIFO(EE-to-IOP=%u IOP-to-EE=%u) transfers=%u dma-errors=%u\\n",
            phase ? phase : "run",
            d9->madr, d9->bcr, d9->chcr, d9->tadr, d9->busy, d9->error,
            d9->remaining_words,
            d10->madr, d10->bcr, d10->chcr, d10->tadr, d10->busy, d10->error,
            d10->remaining_words,
            g_iop_dma.dpcr2, g_iop_dma.dicr2, g_iop_dma.dmacen,
            g_ee_sif0.active, g_ee_sif0.chcr, g_ee_sif0.madr,
            g_ee_sif0.qwc, g_ee_sif0.tadr, g_ee_sif0.error,
            g_ee_sif1.active, g_ee_sif1.chcr, g_ee_sif1.madr,
            g_ee_sif1.qwc, g_ee_sif1.tadr, g_ee_sif1.error,
            sif_fifo_available(&g_sif, 0), sif_fifo_available(&g_sif, 1),
            g_iop_dma.transfer_count, g_iop_dma.error_count);
    }
    for (u32 timer = 0u; timer < 6u; ++timer) {
        fprintf(stderr, "[iop:timer] t%u count=%08X mode=%08X target=%08X\n",
            timer, g_iop_cpu.timer_count[timer], g_iop_cpu.timer_mode[timer],
            g_iop_cpu.timer_target[timer]);
    }
    for (u32 offset = start; offset < end; offset += 4u) {
        u32 word = 0u;
        memcpy(&word, g_sif.iop_ram + offset, sizeof(word));
        fprintf(stderr, "[iop:code] %08X: %08X\n", offset, word);
    }
    if (early_boot && pc_offset >= 0x200u) {
        const u32 pc_code_start = pc_offset >= 0x80u ? pc_offset - 0x80u : 0u;
        const u32 pc_code_end = pc_code_start + 0x120u < SIF_IOP_RAM_SIZE
            ? pc_code_start + 0x120u : SIF_IOP_RAM_SIZE;
        fprintf(stderr, "[iop:pc-code] pc=%08X range=%08X..%08X\n",
                g_iop_cpu.pc, pc_code_start, pc_code_end);
        for (u32 offset = pc_code_start; offset < pc_code_end; offset += 4u) {
            u32 word = 0u;
            memcpy(&word, g_sif.iop_ram + offset, sizeof(word));
            fprintf(stderr, "[iop:pc-code] %08X: %08X\n", offset, word);
        }
    }
    /* The BIOS's early SIF bring-up helper is called from the 0x124 wait loop. */
    for (u32 offset = 0x600u; offset < 0x680u; offset += 4u) {
        u32 word = 0u;
        memcpy(&word, g_sif.iop_ram + offset, sizeof(word));
        fprintf(stderr, "[iop:boot-helper] %08X: %08X\n", offset, word);
    }
    const u32 ra = g_iop_cpu.r[31];
    if (ra >= 0xBFC00000u && (u64)(ra - 0xBFC00000u) + 0x40u <= g_iop_bios_size) {
        const u32 rom_start = (ra - 0xBFC00000u) >= 0x20u
            ? (ra - 0xBFC00000u) - 0x20u : 0u;
        fprintf(stderr, "[iop:rom] RA=%08X offset=%08X\n", ra, rom_start);
        for (u32 offset = rom_start; offset < rom_start + 0x60u && offset + 4u <= g_iop_bios_size; offset += 4u) {
            u32 word = 0u;
            memcpy(&word, g_iop_bios + offset, sizeof(word));
            fprintf(stderr, "[iop:rom-code] %08X: %08X\n", 0xBFC00000u + offset, word);
        }
    }
}
u64 ps2_iop_run_steps(u64 instruction_budget, const char* phase) {
    u64 executed = 0u;
    u32 exceptions = 0u;
    const int interleaved = phase && strcmp(phase, "interleaved") == 0;
    if (!g_iop_initialized || instruction_budget == 0u) return 0u;
    if (g_iop_trace && !interleaved) {
        u32 initial_word4 = 0u;
        memcpy(&initial_word4, g_sif.iop_ram + 0x04u, sizeof(initial_word4));
        fprintf(stderr, "[iop:boot-lowmem-word4-snapshot] phase=%s word4=%08X\\n",
                phase ? phase : "run", initial_word4);
    }
    while (executed < instruction_budget) {
        u32 pc = g_iop_cpu.pc;
        if (g_iop_trace && !g_iop_config_read_trace_armed &&
            pc >= 0x00000450u && pc <= 0x000005A0u) {
            iop_cpu_set_memory_read_trace(&g_iop_cpu, ps2_iop_config_read_trace,
                NULL, 0u, (u32)sizeof(g_sif.iop_ram), 256u);
            g_iop_config_read_trace_armed = 1;
            fprintf(stderr, "[iop:config-read-trace] armed pc=%08X range=00000000..%08X limit=256\\n",
                    pc, (u32)sizeof(g_sif.iop_ram));
        } else if (g_iop_config_read_trace_armed &&
                   (pc < 0x00000450u || pc > 0x000005A0u)) {
            iop_cpu_set_memory_read_trace(&g_iop_cpu, NULL, NULL, 0u, 0u, 0u);
            g_iop_config_read_trace_armed = 0;
            fprintf(stderr, "[iop:config-read-trace] disarmed pc=%08X\\n", pc);
        }
        u32 pre_regs[32];
        u32 word4_before_instruction = 0u;
        memcpy(&word4_before_instruction, g_sif.iop_ram + 0x04u,
               sizeof(word4_before_instruction));
        if (g_iop_trace) memcpy(pre_regs, g_iop_cpu.r, sizeof(pre_regs));
        /* This headless path HLEs only the EE-side ROM-to-IOP config copy:
           wait until the BIOS-built low-memory boot-config pointer is present,
           then copy the exact ROMDIR payload before IOPBOOT scans the text. */
        if (!g_iop_boot_config_staged && g_iop_cpu.pc == 0x00000124u) {
            u32 config_pointer = 0u;
            memcpy(&config_pointer, g_sif.iop_ram + 0x54u, sizeof(config_pointer));
            if (g_iop_trace) {
                fprintf(stderr, "[iop:boot-lowmem-before-stage] sp=%08X", g_iop_cpu.r[29]);
                for (u32 offset = 0u; offset < 0x20u; offset += 4u) {
                    u32 word = 0u;
                    memcpy(&word, g_sif.iop_ram + offset, sizeof(word));
                    fprintf(stderr, " m%02X=%08X", offset, word);
                }
                fputc('\n', stderr);
            }
            if (config_pointer == 0x00020020u) {
                const u32 before_stage = word4_before_instruction;
                g_iop_boot_config_staged = ps2_iop_stage_boot_config();
                u32 after_stage = 0u;
                memcpy(&after_stage, g_sif.iop_ram + 0x04u, sizeof(after_stage));
                if (g_iop_trace && before_stage != after_stage)
                    fprintf(stderr, "[iop:config-stage-word4-change] before=%08X after=%08X staged=%d\\n",
                            before_stage, after_stage, g_iop_boot_config_staged);
                word4_before_instruction = after_stage;
            }
        }
        IOPStepResult result = iop_cpu_step(&g_iop_cpu);
        ++executed;
        /* Focused BIOS boot-path trace: expose register/branch evolution while
           IOPBOOT parses IOPBTCONF and enters module loading. */
        if (g_iop_trace && pc >= 0x00001800u && pc < 0x00001C00u) {
            static u32 iop_boot_helper_trace = 0u;
            if (iop_boot_helper_trace < 160u) {
                const u32 ins = g_iop_cpu.last_instruction;
                fprintf(stderr,
                    "[iop:boot-helper-path] n=%llu pc=%08X ins=%08X next=%08X result=%u "
                    "v0=%08X v1=%08X a0=%08X a1=%08X a2=%08X a3=%08X "
                    "t0=%08X t1=%08X s0=%08X s1=%08X sp=%08X ra=%08X "
                    "pre-a0=%08X pre-a1=%08X pre-a2=%08X pre-a3=%08X\\n",
                    (unsigned long long)executed, pc, ins, g_iop_cpu.next_pc,
                    (unsigned)result, g_iop_cpu.r[2], g_iop_cpu.r[3],
                    g_iop_cpu.r[4], g_iop_cpu.r[5], g_iop_cpu.r[6], g_iop_cpu.r[7],
                    g_iop_cpu.r[8], g_iop_cpu.r[9], g_iop_cpu.r[16], g_iop_cpu.r[17],
                    g_iop_cpu.r[29], g_iop_cpu.r[31], pre_regs[4], pre_regs[5],
                    pre_regs[6], pre_regs[7]);
                ++iop_boot_helper_trace;
            }
        }
        /* Trace the IOPBOOT configuration-text scan window. The bounded data
           read callback above records effective addresses and every GPR. */
        if (g_iop_trace && pc >= 0x00000450u && pc <= 0x000005A0u) {
            static u32 iop_boot_window_trace = 0u;
            if (iop_boot_window_trace < 256u) {
                u32 s0_word = 0u, stack58 = 0u;
                const u32 s0_phys = pre_regs[16] & 0x1FFFFFFFu;
                const u32 stack_phys = (pre_regs[29] + 0x58u) & 0x1FFFFFFFu;
                if (s0_phys <= sizeof(g_sif.iop_ram) - 4u)
                    memcpy(&s0_word, g_sif.iop_ram + s0_phys, sizeof(s0_word));
                if (stack_phys <= sizeof(g_sif.iop_ram) - 4u)
                    memcpy(&stack58, g_sif.iop_ram + stack_phys, sizeof(stack58));
                fprintf(stderr,
                    "[iop:boot-window] n=%u pc=%08X ins=%08X next=%08X "
                    "v0=%08X v1=%08X a0=%08X a1=%08X a2=%08X a3=%08X "
                    "s0=%08X s1=%08X s2=%08X s3=%08X sp=%08X ra=%08X "
                    "mem-s0=%08X stack58=%08X\\n",
                    iop_boot_window_trace++, pc, g_iop_cpu.last_instruction,
                    g_iop_cpu.next_pc, g_iop_cpu.r[2], g_iop_cpu.r[3],
                    g_iop_cpu.r[4], g_iop_cpu.r[5], g_iop_cpu.r[6],
                    g_iop_cpu.r[7], pre_regs[16], pre_regs[17], pre_regs[18],
                    pre_regs[19], pre_regs[29], g_iop_cpu.r[31],
                    s0_word, stack58);
            }
        }
        if (g_iop_trace && pc >= 0x00000600u && pc < 0x00000D00u &&
            g_iop_boot_loop_trace < 128u) {
            const u32 ins = g_iop_cpu.last_instruction;
            fprintf(stderr,
                "[iop:boot-path] n=%llu pc=%08X ins=%08X next=%08X result=%u "
                "v0=%08X v1=%08X a0=%08X a1=%08X a2=%08X a3=%08X "
                "t0=%08X t1=%08X s0=%08X s1=%08X sp=%08X ra=%08X "
                "pre-a0=%08X pre-a1=%08X pre-t9=%08X\\n",
                (unsigned long long)executed, pc, ins, g_iop_cpu.next_pc,
                (unsigned)result, g_iop_cpu.r[2], g_iop_cpu.r[3],
                g_iop_cpu.r[4], g_iop_cpu.r[5], g_iop_cpu.r[6], g_iop_cpu.r[7],
                g_iop_cpu.r[8], g_iop_cpu.r[9], g_iop_cpu.r[16], g_iop_cpu.r[17],
                g_iop_cpu.r[29], g_iop_cpu.r[31], pre_regs[4], pre_regs[5], pre_regs[25]);
        }
        if (g_iop_trace) {
            const u32 ins = g_iop_cpu.last_instruction;
            const unsigned op = ins >> 26;
            if (op == 0x28u || op == 0x29u || op == 0x2Bu ||
                op == 0x2Au || op == 0x2Eu) {
                const unsigned rs = (ins >> 21) & 31u;
                const unsigned rt = (ins >> 16) & 31u;
                const u32 signed_imm = (ins & 0x8000u) ? (ins | 0xFFFF0000u) : (ins & 0xFFFFu);
                const u32 ea = pre_regs[rs] + signed_imm;
                const u32 bus_physical = ea & 0x1FFFFFFFu;
                const u32 ram_offset = bus_physical < 0x00800000u
                    ? bus_physical & (SIF_IOP_RAM_SIZE - 1u) : 0xFFFFFFFFu;
                if (ram_offset <= 0x1Cu || ram_offset == 0x58u || ram_offset == 0x1CC0u) {
                    static u64 watched_store_count = 0u;
                    ++watched_store_count;
                    /* The BIOS wait loop repeatedly writes the same two words.
                       Keep the trace bounded while preserving its first events
                       and periodic samples for long-running diagnostics. */
                    if (watched_store_count <= 16u || (watched_store_count % 65536u) == 0u) {
                        u32 observed = 0u;
                        memcpy(&observed, g_sif.iop_ram + ram_offset, sizeof(observed));
                        fprintf(stderr,
                            "[iop:watched-store] n=%llu pc=%08X ins=%08X ea=%08X phys=%08X offset=%08X "
                            "base=%08X rt=%u value=%08X memory=%08X\n",
                            (unsigned long long)watched_store_count, pc, ins, ea, ram_offset,
                            ram_offset, pre_regs[rs], rt, pre_regs[rt], observed);
                    }
                }
            }
        }
        if (g_iop_trace && pc >= 0x00000100u && pc < 0x00000200u &&
            g_iop_boot_loop_trace < 128u) {
            u32 mem58 = 0u, flag1cc0 = 0u;
            memcpy(&mem58, g_sif.iop_ram + 0x58u, sizeof(mem58));
            memcpy(&flag1cc0, g_sif.iop_ram + 0x1CC0u, sizeof(flag1cc0));
            fprintf(stderr,
                "[iop:boot-loop] n=%u pc=%08X instr=%08X next=%08X v0=%08X v1=%08X "
                "a0=%08X a1=%08X a2=%08X a3=%08X t0=%08X t1=%08X s0=%08X s1=%08X "
                "sp=%08X fp=%08X mem58=%08X flag1CC0=%08X result=%u\\n",
                g_iop_boot_loop_trace++, pc, g_iop_cpu.last_instruction,
                g_iop_cpu.next_pc, g_iop_cpu.r[2], g_iop_cpu.r[3],
                g_iop_cpu.r[4], g_iop_cpu.r[5], g_iop_cpu.r[6], g_iop_cpu.r[7],
                g_iop_cpu.r[8], g_iop_cpu.r[9], g_iop_cpu.r[16], g_iop_cpu.r[17],
                g_iop_cpu.r[29], g_iop_cpu.r[30], mem58, flag1cc0, (unsigned)result);
        }
        if (g_iop_trace && !interleaved && executed <= 160u) {
            fprintf(stderr,
                "[iop:step] n=%llu pc=%08X instr=%08X result=%u sp=%08X fp=%08X ra=%08X v0=%08X a0=%08X a1=%08X status=%08X cause=%08X\n",
                (unsigned long long)executed, pc, g_iop_cpu.last_instruction,
                (unsigned)result, g_iop_cpu.r[29], g_iop_cpu.r[30],
                g_iop_cpu.r[31], g_iop_cpu.r[2], g_iop_cpu.r[4],
                g_iop_cpu.r[5], g_iop_cpu.cp0[12], g_iop_cpu.cp0[13]);
        }
        /* The interleaved scheduler batches eight IOP instructions per
           64 EE instructions. Service DMA once per batch, while standalone
           pre/post phases retain per-instruction servicing. */
        if (!interleaved || (executed & 7u) == 0u) {
            iop_dma_service(&g_iop_dma);
            ps2_ee_sif_dma_service();
        }
        if (g_iop_trace && !interleaved) {
            u32 word4_after_instruction = 0u;
            memcpy(&word4_after_instruction, g_sif.iop_ram + 0x04u,
                   sizeof(word4_after_instruction));
            if (word4_after_instruction != word4_before_instruction) {
                fprintf(stderr,
                    "[iop:boot-lowmem-word4-change] n=%llu pc=%08X ins=%08X before=%08X after=%08X "
                    "v0=%08X v1=%08X a0=%08X a1=%08X s0=%08X sp=%08X\\n",
                    (unsigned long long)executed, pc, g_iop_cpu.last_instruction,
                    word4_before_instruction, word4_after_instruction,
                    g_iop_cpu.r[2], g_iop_cpu.r[3], g_iop_cpu.r[4],
                    g_iop_cpu.r[5], g_iop_cpu.r[16], g_iop_cpu.r[29]);
            }
        }
        if (result == IOP_STEP_OK) continue;
        if (result == IOP_STEP_EXCEPTION) {
            ++exceptions;
            {
                /* Keep a stable exception signature across tiny interleaved
                   scheduler slices. Repeated BIOS vector faults are counted,
                   not printed once per IOP instruction. */
                const u32 code = g_iop_cpu.last_exception;
                const u32 instruction = g_iop_cpu.last_instruction;
                const u32 bad = g_iop_cpu.last_bad_vaddr;
                const u32 cause = g_iop_cpu.cp0[13];
                const u32 status_reg = g_iop_cpu.cp0[12];
                const int should_trace = g_iop_trace ||
                    ((!interleaved) && (code == 6u || code == 7u) && exceptions <= 8u);
                const int same = code == g_iop_exc_last_code && pc == g_iop_exc_last_pc &&
                    instruction == g_iop_exc_last_instruction && bad == g_iop_exc_last_bad &&
                    cause == g_iop_exc_last_cause && status_reg == g_iop_exc_last_status;
                if (same) {
                    ++g_iop_exc_repeated;
                } else {
                    if (g_iop_exc_repeated != 0u && !interleaved && should_trace) {
                        fprintf(stderr, "[iop:exception-repeat] phase=%s code=%u pc=%08X instr=%08X badvaddr=%08X repeats=%llu\n",
                            phase ? phase : "run", g_iop_exc_last_code, g_iop_exc_last_pc,
                            g_iop_exc_last_instruction, g_iop_exc_last_bad, (unsigned long long)g_iop_exc_repeated);
                    }
                    g_iop_exc_repeated = 0u;
                    g_iop_exc_last_code = code;
                    g_iop_exc_last_pc = pc;
                    g_iop_exc_last_instruction = instruction;
                    g_iop_exc_last_bad = bad;
                    g_iop_exc_last_cause = cause;
                    g_iop_exc_last_status = status_reg;
                    g_iop_exc_last_emitted = 0;
                }
                if (should_trace && !g_iop_exc_last_emitted) {
                    if (g_iop_exc_unique_emitted < 32u) {
                        const unsigned op = instruction >> 26;
                        const unsigned rs = (instruction >> 21) & 31u;
                        const unsigned rt = (instruction >> 16) & 31u;
                        const unsigned imm = instruction & 0xFFFFu;
                        const u32 signed_imm = (imm & 0x8000u) ? (imm | 0xFFFF0000u) : imm;
                        const u32 effective = g_iop_cpu.r[rs] + signed_imm;
                        fprintf(stderr,
                            "[iop:exception] phase=%s code=%u pc=%08X instr=%08X op=%02X rs=%u rt=%u imm=%04X base=%08X ea=%08X rtval=%08X epc=%08X cause=%08X status=%08X badvaddr=%08X vector=%08X delay=%u\n",
                            phase ? phase : "run", code, pc, instruction, op, rs, rt, imm,
                            g_iop_cpu.r[rs], effective, g_iop_cpu.r[rt], g_iop_cpu.cp0[14],
                            cause, status_reg, bad, g_iop_cpu.pc,
                            (cause >> 31) & 1u);
                        ++g_iop_exc_unique_emitted;
                        g_iop_exc_last_emitted = 1;
                    } else if (!g_iop_exc_suppression_reported) {
                        fprintf(stderr, "[iop:exception] further unique exception signatures suppressed (counting continues)\n");
                        g_iop_exc_suppression_reported = 1;
                    }
                }
            }
            if (exceptions >= 128u) {
                fprintf(stderr, "[iop] stopping after %u exceptions phase=%s pc=%08X\n",
                    exceptions, phase ? phase : "run", g_iop_cpu.pc);
                break;
            }
            continue;
        }
        fprintf(stderr, "[iop] step failure result=%u phase=%s pc=%08X instr=%08X\n",
            (unsigned)result, phase ? phase : "run", pc, g_iop_cpu.last_instruction);
        break;
    }
    if (!interleaved && g_iop_exc_repeated != 0u) {
        fprintf(stderr, "[iop:exception-repeat] phase=%s code=%u pc=%08X instr=%08X badvaddr=%08X repeats=%llu\n",
            phase ? phase : "run", g_iop_exc_last_code, g_iop_exc_last_pc,
            g_iop_exc_last_instruction, g_iop_exc_last_bad,
            (unsigned long long)g_iop_exc_repeated);
        g_iop_exc_repeated = 0u;
    }
    if (interleaved && (executed & 7u) != 0u) {
        iop_dma_service(&g_iop_dma);
        ps2_ee_sif_dma_service();
    }
    if (!interleaved) {
        fprintf(stderr, "[iop] phase=%s executed=%llu exceptions=%u pc=%08X next=%08X cycles=%u\n",
            phase ? phase : "run", (unsigned long long)executed, exceptions,
            g_iop_cpu.pc, g_iop_cpu.next_pc, g_iop_cpu.cycles);
        fprintf(stderr, "[iop:sif] phase=%s CTRL=%08X EE-CTRL=%08X SMFLAG=%08X MSFLAG=%08X raw-sm=%08X raw-ms=%08X\n",
            phase ? phase : "run",
            sif_read_iop_reg(&g_sif, SIF_IOP_REG_BASE + SIF_REG_CTRL),
            sif_read_ee_reg(&g_sif, SIF_EE_REG_BASE + SIF_REG_CTRL),
            sif_get_reg(&g_sif, SIF_LEGACY_REG_SMFLAG),
            sif_get_reg(&g_sif, SIF_LEGACY_REG_MSFLAG),
            sif_read_iop_reg(&g_sif, SIF_IOP_REG_BASE + SIF_REG_SMFLAG),
            sif_read_iop_reg(&g_sif, SIF_IOP_REG_BASE + SIF_REG_MSFLAG));
        ps2_iop_dump_pc_state(phase);
    }
    return executed;
}

int ps2_iop_load_irx(const char* module_path) {
    u8* file = NULL;
    size_t file_size = 0u;
    u32 next_cursor = 0u;
    IOPElfImage image;
    IOPElfResult result;
    if (!g_iop_initialized || !module_path || !*module_path) return -1;
    if (g_iop_module_count >= IOP_IRX_MAX_MODULES) return -1;
    if (!ps2_iop_read_file(module_path, &file, &file_size)) return -1;
    result = iop_elf_load(file, file_size, g_sif.iop_ram, sizeof(g_sif.iop_ram),
                         g_iop_module_cursor, NULL, NULL, &image);
    if (result == IOP_ELF_OK &&
        !iop_elf_align_module_address(image.load_end, &next_cursor))
        result = IOP_ELF_ERR_BOUNDS;
    free(file);
    if (result != IOP_ELF_OK) {
        fprintf(stderr, "[iop] IRX load failed: %s (%s)\\n",
                module_path, iop_elf_result_string(result));
        return -1;
    }
    if (iop_irx_register_exports(g_sif.iop_ram, sizeof(g_sif.iop_ram),
                                &image, &g_iop_exports) != IOP_ELF_OK) {
        fprintf(stderr, "[iop] IRX export registration failed: %s\\n", module_path);
        return -1;
    }
    g_iop_modules[g_iop_module_count++] = image;
    g_iop_module_cursor = next_cursor;
    fprintf(stderr, "[iop] IRX loaded: %s name=%s entry=%08X gp=%08X\\n",
            module_path, image.module_name, image.entry, image.gp);
    return 0;
}

int ps2_iop_link_irx_imports(void) {
    int errors = 0;
    for (u32 i = 0; i < g_iop_module_count; ++i) {
        IOPElfResult result = iop_irx_resolve_imports(g_sif.iop_ram,
            sizeof(g_sif.iop_ram), &g_iop_modules[i], &g_iop_exports);
        if (result != IOP_ELF_OK) {
            ++errors;
            fprintf(stderr, "[iop] IRX import link failed module=%u: %s\\n",
                i, iop_elf_result_string(result));
        }
    }
    fprintf(stderr, "[iop] IRX modules=%u exports=%u link-errors=%d\\n",
        g_iop_module_count, g_iop_exports.count, errors);
    return errors == 0 ? 0 : -1;
}

u16 ps2_pad_read(u32 port) { return gs_pad_read(port); }

#ifdef PS2_NO_GS
void gs_init(void) {}
void gs_gif_write(const R128* q) { (void)q; }
void gs_vsync(void) { g_ee_intc_stat |= (1u << 2); }
void gs_shutdown(void) {}
u16 gs_pad_read(u32 port) { (void)port; return 0xFFFFu; }
#endif

#ifndef PS2_RUNTIME_NO_MAIN
static int load_elf(const char* path, u32* entry) {
    FILE* f = fopen(path, "rb");
    if (!f) { perror(path); return 0; }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long file_size = ftell(f);
    if (file_size < 52) { fprintf(stderr, "invalid ELF: file too small\n"); fclose(f); return 0; }
    rewind(f);
    size_t sz = (size_t)file_size;
    u8* d = (u8*)malloc(sz);
    if (!d) { fclose(f); return 0; }
    if (fread(d, 1, sz, f) != sz) { free(d); fclose(f); return 0; }
    fclose(f);

    if (memcmp(d, "\x7f""ELF", 4) != 0 || d[4] != 1 || d[5] != 1) {
        fprintf(stderr, "invalid ELF: expected 32-bit little-endian file\n"); free(d); return 0;
    }
    u16 machine = 0, phentsize = 0, phnum = 0;
    u32 phoff = 0;
    memcpy(&machine, d + 18, 2);
    memcpy(entry, d + 24, 4);
    memcpy(&phoff, d + 28, 4);
    memcpy(&phentsize, d + 42, 2);
    memcpy(&phnum, d + 44, 2);
    if (machine != 8) { fprintf(stderr, "invalid ELF: not MIPS (machine=%u)\n", (unsigned)machine); free(d); return 0; }
    if (phnum != 0 && (phentsize < 32 || (u64)phoff + (u64)phentsize * phnum > (u64)sz)) {
        fprintf(stderr, "invalid ELF: program-header table out of bounds\n"); free(d); return 0;
    }

    for (u32 i = 0; i < phnum; ++i) {
        u32 ph[8];
        size_t base = (size_t)phoff + (size_t)i * phentsize;
        memcpy(ph, d + base, sizeof(ph));
        if (ph[0] != 1u) continue;
        u32 off = ph[1], va = ph[2], fsz = ph[4], msz = ph[5];
        if ((u64)off + fsz > (u64)sz || msz < fsz) {
            fprintf(stderr, "invalid ELF: segment file/memory size is invalid\n"); free(d); return 0;
        }
        if (PS2_IS_SPR(va)) {
            u32 spr_off = va & 0x3FFFu;
            if ((u64)spr_off + msz > PS2_SPR_SIZE) { fprintf(stderr, "segment outside scratchpad\n"); free(d); return 0; }
            memcpy(ps2_spr + spr_off, d + off, fsz);
            memset(ps2_spr + spr_off + fsz, 0, msz - fsz);
        } else {
            u32 phys = PS2_PHYS(va);
            if ((u64)phys + msz > PS2_RAM_SIZE) { fprintf(stderr, "segment outside RAM\n"); free(d); return 0; }
            memcpy(ps2_ram + phys, d + off, fsz);
            memset(ps2_ram + phys + fsz, 0, msz - fsz);
        }
    }
    free(d);
    if (PS2_IS_SPR(*entry)) {
        u32 off = *entry & 0x3FFFu;
        if ((u64)off + 4u > PS2_SPR_SIZE) { fprintf(stderr, "ELF entry outside scratchpad\n"); return 0; }
    } else {
        u32 phys = PS2_PHYS(*entry);
        if ((u64)phys + 4u > PS2_RAM_SIZE) { fprintf(stderr, "ELF entry outside RAM\n"); return 0; }
    }
    return 1;
}

static int ps2_env_enabled(const char* name) {
    const char* value = getenv(name);
    return value && *value && strcmp(value, "0") != 0;
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s game.elf [--strict] [--iop-root DIR] [--iop-bios BIOS] [--iop-module FILE] [--iop-steps N] [--iop-trace] [--trace-syscalls] [--trace-exceptions] [--trace-mmio]\\n", argv[0]); return 2; }
    const char* elf_path = argv[1];
    const char* iop_bios_path = NULL;
    const char* iop_module_paths[IOP_IRX_MAX_MODULES];
    u32 iop_module_count = 0u;
    u64 iop_step_budget = 100000u;
    int trace_syscalls = ps2_env_enabled("PS2_TRACE_SYSCALLS");
    int trace_exceptions = ps2_env_enabled("PS2_TRACE_EXCEPTIONS");
    int trace_mmio = ps2_env_enabled("PS2_TRACE_MMIO");
    for (int i = 2; i < argc; ++i) {
        if (strcmp(argv[i], "--strict") == 0) g_strict_mode = 1;
        else if (strcmp(argv[i], "--trace-syscalls") == 0) trace_syscalls = 1;
        else if (strcmp(argv[i], "--trace-exceptions") == 0) trace_exceptions = 1;
        else if (strcmp(argv[i], "--trace-mmio") == 0) trace_mmio = 1;
        else if (strcmp(argv[i], "--iop-trace") == 0) g_iop_trace = 1;
        else if (strcmp(argv[i], "--iop-root") == 0 && i + 1 < argc) {
            if (ps2_iop_set_root(argv[++i]) != 0) { fprintf(stderr, "invalid IOP root\\n"); return 2; }
        } else if (strcmp(argv[i], "--iop-bios") == 0 && i + 1 < argc) {
            iop_bios_path = argv[++i];
        } else if (strcmp(argv[i], "--iop-module") == 0 && i + 1 < argc) {
            if (iop_module_count >= IOP_IRX_MAX_MODULES) { fprintf(stderr, "too many IOP modules\\n"); return 2; }
            iop_module_paths[iop_module_count++] = argv[++i];
        } else if (strcmp(argv[i], "--iop-steps") == 0 && i + 1 < argc) {
            char* end = NULL;
            errno = 0;
            unsigned long long value = strtoull(argv[++i], &end, 0);
            if (errno || !end || *end || value == 0u) { fprintf(stderr, "invalid IOP step budget\\n"); return 2; }
            iop_step_budget = (u64)value;
        } else { fprintf(stderr, "unknown runner option: %s\\n", argv[i]); return 2; }
    }
    const char* loop_budget_env = getenv("PS2_EE_LOOP_BUDGET");
    if (loop_budget_env && *loop_budget_env) {
        char* budget_end = NULL;
        errno = 0;
        unsigned long long budget = strtoull(loop_budget_env, &budget_end, 0);
        if (errno || !budget_end || *budget_end || budget == 0u) {
            fprintf(stderr, "invalid PS2_EE_LOOP_BUDGET\\n");
            return 2;
        }
        g_ee_loop_budget = (u64)budget;
        fprintf(stderr, "[ps2] EE loop budget=%llu\\n", budget);
    }
    const char* instruction_budget_env = getenv("PS2_EE_INSTRUCTION_BUDGET");
    if (instruction_budget_env && *instruction_budget_env) {
        char* budget_end = NULL;
        errno = 0;
        unsigned long long budget = strtoull(instruction_budget_env, &budget_end, 0);
        if (errno || !budget_end || *budget_end || budget == 0u) {
            fprintf(stderr, "invalid PS2_EE_INSTRUCTION_BUDGET\\n");
            return 2;
        }
        g_ee_instruction_budget = (u64)budget;
        g_ee_instruction_count = 0u;
        fprintf(stderr, "[ps2] EE instruction budget=%llu\\n", budget);
    }
    ps2_runtime_set_trace(trace_syscalls, trace_exceptions, trace_mmio);
    sif_init(&g_sif);
    const char* env_root = getenv("PS2_IOP_ROOT");
    if (env_root && *env_root) (void)ps2_iop_set_root(env_root);
    u32 entry = 0;
    if (!load_elf(elf_path, &entry)) return 1;
    if (entry != ps2_entry_point)
        fprintf(stderr, "[warn] ELF entry 0x%08X differs from recompiled entry 0x%08X\\n", entry, ps2_entry_point);
    if (iop_bios_path) {
        if (ps2_iop_boot(iop_bios_path) != 0) return 1;
        ps2_iop_run_steps(iop_step_budget, "pre-ee");
        for (u32 i = 0; i < iop_module_count; ++i)
            (void)ps2_iop_load_irx(iop_module_paths[i]);
        if (iop_module_count) (void)ps2_iop_link_irx_imports();
    } else if (iop_module_count) {
        fprintf(stderr, "[iop] --iop-module requires --iop-bios to initialize IOP RAM\\n");
        return 2;
    }
    static Ctx c;
    c.r[29].lo = 0x01FFF000u;
    c.vu_q = 1.0f;
    c.vu_i = 1.0f;
    ps2_vu0_runtime_init();
    gs_init();
    if (!g_exit_requested) ps2_call(&c, entry);
    ps2_ee_sif_dma_service();
    if (g_iop_initialized) ps2_iop_run_steps(iop_step_budget, "post-ee");
    fprintf(stderr, "[ps2] final-v0=%016llX\\n", (unsigned long long)c.r[2].lo);
    gs_shutdown();
    fprintf(stderr, "[ps2] SIF GetReg calls=%llu SMFLAG polls=%llu last-index=%u last-value=%08X current-SMFLAG=%08X\n",
            (unsigned long long)g_sif_getreg_calls,
            (unsigned long long)g_sif_smflag_polls,
            g_sif_getreg_last_index, g_sif_getreg_last_value,
            sif_get_reg(&g_sif, SIF_LEGACY_REG_SMFLAG));
    { u32 word58 = 0u; memcpy(&word58, g_sif.iop_ram + 0x58u, sizeof(word58));
      fprintf(stderr, "[ps2] EE writes into IOP RAM=%llu word58=%08X EE-SIF-writes=%llu MSFLAG=%08X SMFLAG=%08X\n",
            (unsigned long long)g_ee_iop_ram_write_count, word58,
            (unsigned long long)g_ee_sif_reg_write_count,
            sif_read_ee_reg(&g_sif, SIF_EE_REG_BASE + SIF_REG_MSFLAG),
            sif_read_ee_reg(&g_sif, SIF_EE_REG_BASE + SIF_REG_SMFLAG)); }
    fprintf(stderr, "[ps2] run finished: unimplemented=%u unmapped-mmio=%u strict=%d syscalls=%u exceptions=%u traced-mmio=%u\n",
            g_unimpl_count, g_hw_unmapped_count, g_strict_mode,
            g_syscall_count, g_exception_count, g_mmio_trace_count);
    fprintf(stderr, "[ps2] findaddress-index builds=%llu hits=%llu iop-gen=%llu spr-gen=%llu\n",
            (unsigned long long)g_findaddress_cache_builds,
            (unsigned long long)g_findaddress_cache_hits,
            (unsigned long long)g_findaddress_iop_generation,
            (unsigned long long)g_findaddress_spr_generation);
    ps2_trace_mmio_hotspots();
    free(g_iop_bios);
    g_iop_bios = NULL;
    g_iop_initialized = 0;
    return 0;
}
#endif /* PS2_RUNTIME_NO_MAIN */
)";

static const char* GS_D3D11_CPP = R"GS_SRC(#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <vector>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "ps2_runtime.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "user32.lib")

static const int SCREEN_W = 640, SCREEN_H = 448;
static const size_t GS_VRAM_SIZE = 4u * 1024u * 1024u;
struct Vtx { float x, y, z, r, g, b, a, u, v, textured; };

static HWND g_hwnd = nullptr;
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static ID3D11Texture2D* g_depthTex = nullptr;
static ID3D11DepthStencilView* g_dsv = nullptr;
static ID3D11DepthStencilState* g_depthStates[4][2] = {{nullptr}};
static ID3D11DepthStencilState* g_depthOff = nullptr;
static ID3D11VertexShader* g_vs = nullptr;
static ID3D11PixelShader* g_ps = nullptr;
static ID3D11InputLayout* g_il = nullptr;
static ID3D11Buffer* g_vb = nullptr;
static ID3D11SamplerState* g_sampler = nullptr;
static ID3D11Texture2D* g_tex = nullptr;
static ID3D11ShaderResourceView* g_texSrv = nullptr;
static const UINT MAX_VERTS = 1u << 16;
static std::vector<Vtx> g_batch;
static std::vector<u8> g_vram(GS_VRAM_SIZE, 0);
static bool g_quit = false;
static bool g_zwrite = true;
static bool g_ztest = true;
static unsigned g_ztst = 2; /* GS ZTST: 0=NEVER, 1=ALWAYS, 2=GEQUAL, 3=GREATER */
static u16 g_padPressed[2] = {0, 0};

static UINT gs_depth_compare(unsigned ztst) {
    static const UINT funcs[4] = {D3D11_COMPARISON_NEVER, D3D11_COMPARISON_ALWAYS,
                                  D3D11_COMPARISON_GREATER_EQUAL, D3D11_COMPARISON_GREATER};
    return funcs[ztst & 3u];
}
static ID3D11DepthStencilState* gs_current_depth_state(void) {
    return g_ztest ? g_depthStates[g_ztst & 3u][g_zwrite ? 1 : 0] : g_depthOff;
}

static const char* kHLSL = R"(
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);
struct VSIn  { float3 p : POSITION; float4 c : COLOR; float3 t : TEXCOORD0; };
struct VSOut { float4 p : SV_POSITION; float4 c : COLOR; float3 t : TEXCOORD0; };
VSOut VS(VSIn i) { VSOut o; o.p = float4(i.p, 1); o.c = i.c; o.t = i.t; return o; }
float4 PS(VSOut i) : SV_TARGET {
    float4 c = i.c;
    if (i.t.z > 0.5) c *= tex0.Sample(samp0, i.t.xy);
    return c;
}
)";

static void set_key(WPARAM key, bool down) {
    u16 bit = 0;
    switch (key) {
    case VK_BACK: bit = 0x0001; break; /* Select */
    case VK_RETURN: bit = 0x0008; break; /* Start */
    case VK_UP: bit = 0x0010; break; case VK_RIGHT: bit = 0x0020; break;
    case VK_DOWN: bit = 0x0040; break; case VK_LEFT: bit = 0x0080; break;
    case '1': bit = 0x0100; break; case '2': bit = 0x0200; break;
    case 'Q': bit = 0x0400; break; case 'E': bit = 0x0800; break;
    case 'V': bit = 0x1000; break; case 'C': bit = 0x2000; break;
    case 'X': bit = 0x4000; break; case 'Z': bit = 0x8000; break;
    default: break;
    }
    if (bit) {
        if (down) g_padPressed[0] |= bit;
        else g_padPressed[0] &= (u16)~bit;
    }
}
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_DESTROY || m == WM_CLOSE) { g_quit = true; return 0; }
    if (m == WM_KEYDOWN) { set_key(w, true); return 0; }
    if (m == WM_KEYUP) { set_key(w, false); return 0; }
    if (m == WM_KILLFOCUS) { g_padPressed[0] = 0; g_padPressed[1] = 0; }
    return DefWindowProc(h, m, w, l);
}
extern "C" u16 gs_pad_read(u32 port) { return port < 2 ? (u16)~g_padPressed[port] : 0xFFFFu; }

static void release_texture(void) {
    if (g_texSrv) { g_texSrv->Release(); g_texSrv = nullptr; }
    if (g_tex) { g_tex->Release(); g_tex = nullptr; }
}
static bool upload_gs_texture(u64 tex0) {
    release_texture();
    if (!g_dev) return false;
    unsigned tbp = (unsigned)(tex0 & 0x3FFFu);
    unsigned tbw = (unsigned)((tex0 >> 14) & 0x3Fu);
    unsigned psm = (unsigned)((tex0 >> 20) & 0x3Fu);
    unsigned tw = (unsigned)((tex0 >> 26) & 0xFu);
    unsigned th = (unsigned)((tex0 >> 30) & 0xFu);
    /* First renderer milestone: linear PSMCT32 texture pages only.
       PS2 page/block swizzling and indexed PSM formats are not emulated here. */
    if (psm != 0 || tw > 10 || th > 10) return false;
    UINT width = 1u << tw, height = 1u << th;
    UINT pitch = std::max(64u, tbw * 64u);
    size_t base = ((size_t)tbp * 256u) % GS_VRAM_SIZE;
    std::vector<u32> pixels((size_t)width * height, 0xFFFFFFFFu);
    for (UINT y = 0; y < height; ++y) {
        for (UINT x = 0; x < width; ++x) {
            size_t off = (base + ((size_t)y * pitch + x) * 4u) % GS_VRAM_SIZE;
            u32 px = 0;
            for (unsigned b = 0; b < 4; ++b) ((u8*)&px)[b] = g_vram[(off + b) % GS_VRAM_SIZE];
            pixels[(size_t)y * width + x] = px;
        }
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = width; td.Height = height; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = pixels.data(); init.SysMemPitch = width * sizeof(u32);
    if (FAILED(g_dev->CreateTexture2D(&td, &init, &g_tex))) return false;
    if (FAILED(g_dev->CreateShaderResourceView(g_tex, nullptr, &g_texSrv))) { release_texture(); return false; }
    return true;
}

extern "C" void gs_init(void) {
    WNDCLASSA wc = {};
    wc.lpfnWndProc = WndProc; wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "PS2RecompGSv9"; wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    RegisterClassA(&wc);
    RECT rc = {0, 0, SCREEN_W * 2, SCREEN_H * 2};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    g_hwnd = CreateWindowA("PS2RecompGSv9", "PS2 Recompiler v9 - GS prototype", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        100, 100, rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
    if (!g_hwnd) { fprintf(stderr, "GS window creation failed\n"); return; }

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1; sd.BufferDesc.Width = SCREEN_W * 2; sd.BufferDesc.Height = SCREEN_H * 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = g_hwnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
        D3D11_SDK_VERSION, &sd, &g_sc, &g_dev, nullptr, &g_ctx);
    if (FAILED(hr)) { fprintf(stderr, "D3D11 init failed: 0x%08lX\n", (unsigned long)hr); return; }

    ID3D11Texture2D* bb = nullptr;
    if (SUCCEEDED(g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) && bb) {
        g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv); bb->Release();
    }
    D3D11_TEXTURE2D_DESC dd = {};
    dd.Width = SCREEN_W * 2; dd.Height = SCREEN_H * 2; dd.MipLevels = 1; dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT; dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (SUCCEEDED(g_dev->CreateTexture2D(&dd, nullptr, &g_depthTex)))
        g_dev->CreateDepthStencilView(g_depthTex, nullptr, &g_dsv);
    D3D11_DEPTH_STENCIL_DESC dsd = {};
    dsd.DepthEnable = TRUE;
    for (UINT zf = 0; zf < 4; ++zf) for (UINT zw = 0; zw < 2; ++zw) {
        dsd.DepthWriteMask = zw ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dsd.DepthFunc = gs_depth_compare(zf);
        g_dev->CreateDepthStencilState(&dsd, &g_depthStates[zf][zw]);
    }
    dsd.DepthEnable = FALSE; dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    g_dev->CreateDepthStencilState(&dsd, &g_depthOff);

    ID3DBlob *vsb = nullptr, *psb = nullptr, *err = nullptr;
    hr = D3DCompile(kHLSL, strlen(kHLSL), nullptr, nullptr, nullptr, "VS", "vs_4_0", 0, 0, &vsb, &err);
    if (FAILED(hr)) { if (err) { fprintf(stderr, "VS compile: %s\n", (const char*)err->GetBufferPointer()); err->Release(); } return; }
    if (err) { err->Release(); err = nullptr; }
    hr = D3DCompile(kHLSL, strlen(kHLSL), nullptr, nullptr, nullptr, "PS", "ps_4_0", 0, 0, &psb, &err);
    if (FAILED(hr)) { if (err) { fprintf(stderr, "PS compile: %s\n", (const char*)err->GetBufferPointer()); err->Release(); } vsb->Release(); return; }
    if (err) { err->Release(); err = nullptr; }
    g_dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &g_vs);
    g_dev->CreatePixelShader(psb->GetBufferPointer(), psb->GetBufferSize(), nullptr, &g_ps);
    D3D11_INPUT_ELEMENT_DESC ied[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    g_dev->CreateInputLayout(ied, 3, vsb->GetBufferPointer(), vsb->GetBufferSize(), &g_il);
    vsb->Release(); psb->Release();
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = MAX_VERTS * sizeof(Vtx); bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    g_dev->CreateBuffer(&bd, nullptr, &g_vb);
    D3D11_SAMPLER_DESC samp = {};
    samp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = samp.AddressV = samp.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    samp.MaxLOD = D3D11_FLOAT32_MAX;
    g_dev->CreateSamplerState(&samp, &g_sampler);
    g_batch.reserve(MAX_VERTS);
}

extern "C" void gs_vsync(void) {
    ps2_ee_intc_raise(1u << 2); /* VBLANK-start raises EE INTC IRQ2. */
    if (!g_ctx || !g_sc || !g_rtv) return;
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    if (g_quit) { PostQuitMessage(0); return; }
    const float clear[4] = {0.f, 0.f, 0.f, 1.f};
    g_ctx->OMSetRenderTargets(1, &g_rtv, g_dsv);
    g_ctx->ClearRenderTargetView(g_rtv, clear);
    /* GS Z comparison uses incoming >= stored for GEQUAL; clear to 0 for the direct Z mapping. */
    if (g_dsv) g_ctx->ClearDepthStencilView(g_dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.f, 0);
    D3D11_VIEWPORT vp = {0, 0, (float)SCREEN_W * 2, (float)SCREEN_H * 2, 0, 1};
    g_ctx->RSSetViewports(1, &vp);
    ID3D11DepthStencilState* depthState = gs_current_depth_state();
    g_ctx->OMSetDepthStencilState(depthState, 0);
    if (!g_batch.empty() && g_vb && g_il && g_vs && g_ps) {
        UINT n = (UINT)std::min<size_t>(g_batch.size(), MAX_VERTS);
        if (n) {
            D3D11_MAPPED_SUBRESOURCE ms = {};
            if (SUCCEEDED(g_ctx->Map(g_vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ms))) {
                memcpy(ms.pData, g_batch.data(), n * sizeof(Vtx)); g_ctx->Unmap(g_vb, 0);
                UINT stride = sizeof(Vtx), off = 0;
                g_ctx->IASetVertexBuffers(0, 1, &g_vb, &stride, &off);
                g_ctx->IASetInputLayout(g_il);
                g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                g_ctx->VSSetShader(g_vs, nullptr, 0); g_ctx->PSSetShader(g_ps, nullptr, 0);
                g_ctx->PSSetSamplers(0, 1, &g_sampler);
                g_ctx->PSSetShaderResources(0, 1, &g_texSrv);
                g_ctx->Draw(n, 0);
            }
        }
        g_batch.clear();
    }
    g_sc->Present(1, 0);
}

extern "C" void gs_shutdown(void) {
    release_texture();
    if (g_sampler) { g_sampler->Release(); g_sampler = nullptr; }
    if (g_vb) { g_vb->Release(); g_vb = nullptr; }
    if (g_il) { g_il->Release(); g_il = nullptr; }
    if (g_ps) { g_ps->Release(); g_ps = nullptr; }
    if (g_vs) { g_vs->Release(); g_vs = nullptr; }
    for (int zf=0; zf<4; ++zf) for (int zw=0; zw<2; ++zw)
        if (g_depthStates[zf][zw]) { g_depthStates[zf][zw]->Release(); g_depthStates[zf][zw] = nullptr; }
    if (g_depthOff) { g_depthOff->Release(); g_depthOff = nullptr; }
    if (g_dsv) { g_dsv->Release(); g_dsv = nullptr; }
    if (g_depthTex) { g_depthTex->Release(); g_depthTex = nullptr; }
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
    if (g_sc) { g_sc->Release(); g_sc = nullptr; }
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_dev) { g_dev->Release(); g_dev = nullptr; }
    if (g_hwnd) { DestroyWindow(g_hwnd); g_hwnd = nullptr; }
}

static u64 g_prim = 0, g_offX = 2048ull << 4, g_offY = 2048ull << 4;
static float g_col[4] = {1.f, 1.f, 1.f, 1.f};
static float g_s = 0.f, g_t = 0.f, g_qvalue = 1.f;
static Vtx g_q[3];
static int g_qn = 0;
static bool g_in = false;
static u64 g_nloop = 0, g_regs = 0, g_left = 0, g_k = 0;
static int g_flg = 0, g_nreg = 0;
static u64 g_tex0 = 0, g_bitbltbuf = 0, g_trxpos = 0, g_trxreg = 0, g_trxdir = 3;
static u32 g_image_index = 0;

static void emit_tri(const Vtx& a, const Vtx& b, const Vtx& c) {
    if (g_batch.size() + 3 <= MAX_VERTS) { g_batch.push_back(a); g_batch.push_back(b); g_batch.push_back(c); }
}
static void emit_line(const Vtx& a, const Vtx& b) {
    float dx = b.x - a.x, dy = b.y - a.y;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.00001f) return;
    float ox = -dy / len * (2.f / (SCREEN_W * 2.f));
    float oy = dx / len * (2.f / (SCREEN_H * 2.f));
    Vtx a0 = a, a1 = a, b0 = b, b1 = b;
    a0.x += ox; a0.y += oy; a1.x -= ox; a1.y -= oy;
    b0.x += ox; b0.y += oy; b1.x -= ox; b1.y -= oy;
    emit_tri(a0, b0, b1); emit_tri(a0, b1, a1);
}
static void emit_point(const Vtx& a) {
    float dx = 2.f / (SCREEN_W * 2.f), dy = 2.f / (SCREEN_H * 2.f);
    Vtx b=a,c=a,d=a; b.x+=dx; c.x+=dx; c.y-=dy; d.y-=dy;
    emit_tri(a,b,c); emit_tri(a,c,d);
}
static Vtx make_vertex(u32 xf, u32 yf, u32 zf) {
    Vtx v{};
    v.x = ((float)xf - (float)g_offX) / 16.f / (SCREEN_W / 2.f) - 1.f;
    v.y = 1.f - (((float)yf - (float)g_offY) / 16.f) / (SCREEN_H / 2.f);
    v.z = (float)((double)zf / 4294967295.0);
    v.r = g_col[0]; v.g = g_col[1]; v.b = g_col[2]; v.a = g_col[3];
    v.u = g_qvalue != 0.f ? g_s / g_qvalue : 0.f;
    v.v = g_qvalue != 0.f ? g_t / g_qvalue : 0.f;
    v.textured = (((g_prim >> 4) & 1u) && g_texSrv) ? 1.f : 0.f;
    return v;
}
static void push_vertex(u32 xf, u32 yf, u32 zf) {
    Vtx v = make_vertex(xf, yf, zf);
    switch (g_prim & 7u) {
    case 0: emit_point(v); break;
    case 1:
        g_q[g_qn++] = v; if (g_qn == 2) { emit_line(g_q[0], g_q[1]); g_qn = 0; }
        break;
    case 2:
        if (g_qn == 0) { g_q[0] = v; g_qn = 1; }
        else { emit_line(g_q[0], v); g_q[0] = v; }
        break;
    case 3:
        g_q[g_qn++] = v; if (g_qn == 3) { emit_tri(g_q[0], g_q[1], g_q[2]); g_qn = 0; }
        break;
    case 4:
        g_q[g_qn++] = v;
        if (g_qn == 3) { emit_tri(g_q[0], g_q[1], g_q[2]); g_q[0] = g_q[1]; g_q[1] = g_q[2]; g_qn = 2; }
        break;
    case 5:
        if (g_qn == 0) { g_q[0] = v; g_qn = 1; }
        else if (g_qn == 1) { g_q[1] = v; g_qn = 2; }
        else { emit_tri(g_q[0], g_q[1], v); g_q[1] = v; }
        break;
    case 6:
        g_q[g_qn++] = v;
        if (g_qn == 2) {
            Vtx a = g_q[0], b = g_q[1], c = b, d = a;
            c.x = b.x; c.y = a.y; d.x = a.x; d.y = b.y;
            emit_tri(a, c, b); emit_tri(a, b, d); g_qn = 0;
        }
        break;
    default: break;
    }
}
static void set_prim(u64 value) {
    g_prim = value & 0x7FFull; g_qn = 0;
    if (((g_prim >> 4) & 1u) != 0 && g_tex0) (void)upload_gs_texture(g_tex0);
}
static void set_tex0(u64 value) {
    g_tex0 = value;
    if (((g_prim >> 4) & 1u) != 0) (void)upload_gs_texture(g_tex0);
}
static void image_transfer_qword(const R128* q) {
    unsigned dbp = (unsigned)((g_bitbltbuf >> 32) & 0x3FFFu);
    unsigned dbw = (unsigned)((g_bitbltbuf >> 48) & 0x3Fu);
    unsigned dpsm = (unsigned)((g_bitbltbuf >> 56) & 0x3Fu);
    unsigned width = (unsigned)(g_trxreg & 0xFFFu);
    unsigned height = (unsigned)((g_trxreg >> 32) & 0xFFFu);
    unsigned dx = (unsigned)((g_trxpos >> 32) & 0x7FFu);
    unsigned dy = (unsigned)((g_trxpos >> 48) & 0x7FFu);
    if ((g_trxdir & 3u) != 0 || dpsm != 0 || width == 0 || height == 0) return;
    unsigned pitch = std::max(64u, dbw * 64u);
    size_t base = ((size_t)dbp * 256u) % GS_VRAM_SIZE;
    const u32 pixels[4] = {(u32)q->lo, (u32)(q->lo >> 32), (u32)q->hi, (u32)(q->hi >> 32)};
    for (unsigned i = 0; i < 4; ++i, ++g_image_index) {
        unsigned x = g_image_index % width, y = g_image_index / width;
        if (y >= height) break;
        size_t off = (base + ((size_t)(dy + y) * pitch + dx + x) * 4u) % GS_VRAM_SIZE;
        for (unsigned b = 0; b < 4; ++b) g_vram[(off + b) % GS_VRAM_SIZE] = (u8)(pixels[i] >> (8u * b));
    }
    if (g_tex0 && g_image_index >= width * height) (void)upload_gs_texture(g_tex0);
}
static void reg_ad(u32 reg, u64 d) {
    switch (reg) {
    case 0x00u: set_prim(d); break;
    case 0x01u: for (int i=0;i<4;i++) g_col[i] = ((d >> (8*i)) & 0xFFu) / 255.f; break;
    case 0x02u: memcpy(&g_s, &d, 4); { u32 tbits=(u32)(d>>32); memcpy(&g_t,&tbits,4); } break;
    case 0x03u: g_s = (float)(d & 0x3FFFu) / 16.f; g_t = (float)((d >> 16) & 0x3FFFu) / 16.f; g_qvalue = 1.f; break;
    case 0x04u: case 0x05u: push_vertex((u32)(d & 0xFFFFu), (u32)((d >> 16) & 0xFFFFu), (u32)(d >> 32)); break;
    case 0x06u: case 0x07u: set_tex0(d); break;
    case 0x18u: g_offX = d & 0xFFFFull; g_offY = (d >> 32) & 0xFFFFull; break;
    case 0x47u: case 0x48u: g_ztest = ((d >> 16) & 1u) != 0; g_ztst = (unsigned)((d >> 17) & 3u); break;
    case 0x4Eu: g_zwrite = (((d >> 32) & 1u) == 0); break;
    case 0x50u: g_bitbltbuf = d; break;
    case 0x51u: g_trxpos = d; break;
    case 0x52u: g_trxreg = d; g_image_index = 0; break;
    case 0x53u: g_trxdir = d; if ((d & 3u) == 0) g_image_index = 0; break;
    case 0x54u: { R128 q = {d, 0}; image_transfer_qword(&q); } break;
    default: break;
    }
}

extern "C" void gs_gif_write(const R128* q) {
    if (!q) return;
    if (!g_in) {
        u64 lo = q->lo;
        g_nloop = lo & 0x7FFFull;
        g_flg = (int)((lo >> 58) & 3ull);
        g_nreg = (int)((lo >> 60) & 15ull); if (!g_nreg) g_nreg = 16;
        g_regs = q->hi; g_k = 0;
        if ((lo >> 46) & 1ull) set_prim((lo >> 47) & 0x7FFull);
        g_left = g_flg == 0 ? g_nloop * (u64)g_nreg :
                 g_flg == 1 ? (g_nloop * (u64)g_nreg + 1ull) / 2ull : g_nloop;
        if (g_flg >= 2) g_image_index = 0;
        g_in = g_left > 0;
        return;
    }
    if (g_flg == 0) {
        u32 desc = (u32)((g_regs >> ((g_k % (u64)g_nreg) * 4ull)) & 15ull);
        u64 lo = q->lo, hi = q->hi;
        switch (desc) {
        case 0x0u: reg_ad(0x00u, lo); break;
        case 0x1u: /* RGBAQ: RGBA are the low 32 bits; Q occupies bits 32..63. */
            g_col[0]=(lo&0xFFu)/255.f; g_col[1]=((lo>>8)&0xFFu)/255.f;
            g_col[2]=((lo>>16)&0xFFu)/255.f; g_col[3]=((lo>>24)&0xFFu)/255.f;
            { u32 qb=(u32)(lo>>32); memcpy(&g_qvalue,&qb,4); } break;
        case 0x2u: { u32 sb=(u32)lo,tb=(u32)(lo>>32),qb=(u32)hi; memcpy(&g_s,&sb,4); memcpy(&g_t,&tb,4); memcpy(&g_qvalue,&qb,4); break; }
        case 0x3u: g_s=(float)(lo&0x3FFFu)/16.f; g_t=(float)((lo>>16)&0x3FFFu)/16.f; g_qvalue=1.f; break;
        case 0x4u: case 0x5u: push_vertex((u32)(lo&0xFFFFu),(u32)((lo>>32)&0xFFFFu),(u32)hi); break;
        case 0x6u: case 0x7u: set_tex0(lo); break;
        case 0xEu: reg_ad((u32)(hi&0xFFu),lo); break;
        case 0xFu: break;
        default: break;
        }
    } else if (g_flg == 1) {
        u64 words[2] = {q->lo,q->hi};
        u64 total = g_nloop * (u64)g_nreg;
        for (int wi=0;wi<2;wi++) {
            u64 ri=g_k*2ull+(u64)wi; if (ri>=total) break;
            u32 reg=(u32)((g_regs>>((ri%(u64)g_nreg)*4ull))&15ull);
            reg_ad(reg,words[wi]);
        }
    } else {
        image_transfer_qword(q);
    }
    ++g_k;
    if (g_left && --g_left == 0) g_in = false;
}
)GS_SRC";

// ------------------------------------------------------------------ main
static std::string shell_quote(const std::string& s) {
#ifdef _WIN32
    return "\"" + s + "\"";
#else
    std::string out = "'";
    for (char ch : s) out += (ch == '\'') ? "'\\''" : std::string(1, ch);
    return out + "'";
#endif
}

struct FuncSpan { u32 end = 0; bool fall = false; };

static int normalize_system_status(int status) {
#ifdef _WIN32
    return status;
#else
    if (status == -1) return 127;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 1;
#endif
}

static std::vector<std::string> generated_parts(const std::string& out_dir) {
    std::vector<std::string> parts;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(out_dir, ec)) {
        if (ec) break;
        if (!entry.is_regular_file()) continue;
        const std::string name = entry.path().filename().string();
        if (name.rfind("ps2_recompiled_part_", 0) == 0 && entry.path().extension() == ".c")
            parts.push_back(entry.path().string());
    }
    std::sort(parts.begin(), parts.end());
    return parts;
}

static int run_build(const std::string& out_dir, const std::string& recomp_path, const std::string& c_path, const std::string& gs_path, bool use_d3d11) {
    const auto parts = generated_parts(out_dir);
#ifdef _WIN32
    std::string exe_path = (fs::path(out_dir) / "ps2_runner.exe").string();
    std::string cmd = "cl /nologo /O2 /I" + shell_quote(out_dir) + " ";
    if (!use_d3d11) cmd += "/DPS2_NO_GS ";
    cmd += shell_quote(recomp_path) + " ";
    for (const auto& part : parts) cmd += shell_quote(part) + " ";
    cmd += shell_quote(c_path) + " ";
    if (use_d3d11) cmd += shell_quote(gs_path) + " d3d11.lib d3dcompiler.lib user32.lib ";
    cmd += "/Fe:" + shell_quote(exe_path);
    std::cout << "Building   : " << cmd << "\n";
    const int raw_status = std::system(cmd.c_str());
    const int rc = normalize_system_status(raw_status);
    if (rc != 0) std::cerr << "build failed with exit code " << rc << "\n";
    return rc;
#else
    (void)gs_path;
    if (use_d3d11) {
        std::cerr << "[warn] --d3d11 is Windows-only; building with -DPS2_NO_GS on non-Windows host.\n";
    }
    const std::string exe_path = (fs::path(out_dir) / "ps2_runner").string();
    std::vector<std::string> sources;
    sources.push_back(recomp_path);
    sources.insert(sources.end(), parts.begin(), parts.end());
    sources.push_back(c_path);
    const fs::path object_dir = fs::path(out_dir) / "build_objects";
    fs::create_directories(object_dir);
    std::vector<std::string> objects;
    for (size_t i = 0; i < sources.size(); ++i) {
        char object_name[64];
        std::snprintf(object_name, sizeof(object_name), "ps2_build_%03zu.o", i);
        const std::string object_path = (object_dir / object_name).string();
        const std::string compile_cmd = "g++ -O0 -g0 -std=c++17 -DPS2_NO_GS -I" +
            shell_quote(out_dir) + " -c " + shell_quote(sources[i]) +
            " -o " + shell_quote(object_path);
        if ((i % 10u) == 0u || i + 1u == sources.size())
            std::cout << "[build] compiling translation unit " << (i + 1u)
                      << "/" << sources.size() << ": " << sources[i] << "\n";
        const int compile_status = normalize_system_status(std::system(compile_cmd.c_str()));
        if (compile_status != 0) {
            std::cerr << "[build] compiler failed for " << sources[i]
                      << " with exit code " << compile_status << "\n";
            return compile_status;
        }
        objects.push_back(object_path);
    }
    std::string link_cmd = "g++ -Wl,--no-keep-memory ";
    for (const auto& object : objects) link_cmd += shell_quote(object) + " ";
    link_cmd += "-lm -o " + shell_quote(exe_path);
    std::cout << "[build] linking " << objects.size() << " object files\n";
    const int link_status = normalize_system_status(std::system(link_cmd.c_str()));
    if (link_status != 0) {
        std::cerr << "[build] linker failed with exit code " << link_status << "\n";
        return link_status;
    }
    std::cout << "[build] executable: " << exe_path << "\n";
    return 0;
#endif
}

static int run_exe(const std::string& out_dir, const std::string& elf_path,
                   const std::string& iop_root, const std::string& iop_bios,
                   const std::vector<std::string>& iop_modules, u64 iop_steps,
                   bool iop_trace, bool strict_runtime,
                   bool trace_syscalls, bool trace_exceptions, bool trace_mmio) {
#ifdef _WIN32
    std::string exe_path = (fs::path(out_dir) / "ps2_runner.exe").string();
#else
    std::string exe_path = (fs::path(out_dir) / "ps2_runner").string();
#endif
    std::string run_cmd = shell_quote(exe_path) + " " + shell_quote(elf_path);
    if (strict_runtime) run_cmd += " --strict";
    if (trace_syscalls) run_cmd += " --trace-syscalls";
    if (trace_exceptions) run_cmd += " --trace-exceptions";
    if (trace_mmio) run_cmd += " --trace-mmio";
    if (!iop_root.empty()) run_cmd += " --iop-root " + shell_quote(iop_root);
    if (!iop_bios.empty()) run_cmd += " --iop-bios " + shell_quote(iop_bios);
    for (const auto& module : iop_modules) run_cmd += " --iop-module " + shell_quote(module);
    if (iop_steps != 0u) run_cmd += " --iop-steps " + std::to_string(iop_steps);
    if (iop_trace) run_cmd += " --iop-trace";
    std::cout << "Running    : " << run_cmd << "\n";
    return normalize_system_status(std::system(run_cmd.c_str()));
}

static void interactive_shell(
    const Elf& elf, const std::map<u32, FuncSpan>& done, const std::map<std::string, int>& stats,
    const std::string& out_dir, const std::string& elf_path, const std::string& recomp_path,
    const std::string& c_path, const std::string& gs_path, bool use_d3d11,
    const std::string& iop_root, const std::string& iop_bios,
    const std::vector<std::string>& iop_modules, u64 iop_steps, bool iop_trace,
    bool strict_runtime, bool trace_syscalls, bool trace_exceptions, bool trace_mmio
) {
    std::cout << "\n[Interactive PS2 Recomp v16 Session]\n";
    std::cout << "Commands: summary | funcs | strings [filter] | unimpl | build | run | quit\n";
    std::string line;
    while (true) {
        std::cout << "ps2-re> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        while (!line.empty() && std::isspace((unsigned char)line.front())) line.erase(line.begin());
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        if (line.empty()) continue;

        if (line == "quit" || line == "exit") break;
        else if (line == "summary") {
            std::cout << "Entry: " << hex32(elf.entry)
                      << " | Functions: " << done.size()
                      << " | Segments: " << elf.segs.size()
                      << " | Symbols: " << elf.symbols.size()
                      << " | Strings: " << elf.strings.size() << "\n";
        } else if (line == "funcs") {
            int shown = 0;
            for (const auto& kv : done) {
                auto sit = elf.symbols.find(kv.first);
                std::cout << "  " << fname(kv.first) << " (" << hex32(kv.first) << ".." << hex32(kv.second.end) << ")";
                if (sit != elf.symbols.end()) std::cout << " [" << sit->second << "]";
                std::cout << "\n";
                if (++shown >= 40) { std::cout << "  ... (" << (done.size() - shown) << " more in re_report.txt)\n"; break; }
            }
        } else if (line == "strings" || line.rfind("strings ", 0) == 0) {
            std::string flt = (line.size() > 8) ? line.substr(8) : "";
            int shown = 0;
            for (const auto& s : elf.strings) {
                if (!flt.empty() && s.text.find(flt) == std::string::npos) continue;
                std::cout << "  " << hex32(s.addr) << ": " << s.text << "\n";
                if (++shown >= 35) break;
            }
        } else if (line == "unimpl") {
            for (const auto& kv : stats) std::cout << "  " << kv.first << ": " << kv.second << "\n";
        } else if (line == "build") {
            run_build(out_dir, recomp_path, c_path, gs_path, use_d3d11);
        } else if (line == "run") {
            if (run_build(out_dir, recomp_path, c_path, gs_path, use_d3d11) == 0)
                run_exe(out_dir, elf_path, iop_root, iop_bios, iop_modules,
                        iop_steps, iop_trace, strict_runtime,
                        trace_syscalls, trace_exceptions, trace_mmio);
        } else {
            std::cout << "Unknown command.\n";
        }
    }
}

int main(int argc, char** argv) {
    std::string elf_path, out_dir = "ps2_re_v13_out", iop_root, iop_bios;
    std::vector<std::string> iop_modules;
    u64 iop_steps = 100000u;
    bool iop_trace = false;
    bool do_build = false, do_run = false, do_interactive = false, use_d3d11 = false, strict_runtime = false;
    bool trace_syscalls = false, trace_exceptions = false, trace_mmio = false;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "-o" || arg == "--out") && i + 1 < argc) out_dir = argv[++i];
        else if (arg == "--build") do_build = true;
        else if (arg == "--run") { do_build = true; do_run = true; }
        else if (arg == "--interactive" || arg == "-i") do_interactive = true;
        else if (arg == "--d3d11") use_d3d11 = true;
        else if (arg == "--strict") strict_runtime = true;
        else if (arg == "--trace-syscalls") trace_syscalls = true;
        else if (arg == "--trace-exceptions") trace_exceptions = true;
        else if (arg == "--trace-mmio") trace_mmio = true;
        else if (arg == "--iop-trace") iop_trace = true;
        else if (arg == "--iop-root" && i + 1 < argc) iop_root = argv[++i];
        else if (arg == "--iop-bios" && i + 1 < argc) iop_bios = argv[++i];
        else if (arg == "--iop-module" && i + 1 < argc) iop_modules.emplace_back(argv[++i]);
        else if (arg == "--iop-steps" && i + 1 < argc) {
            char* parse_end = nullptr;
            errno = 0;
            unsigned long long value = std::strtoull(argv[++i], &parse_end, 0);
            if (errno || !parse_end || *parse_end || value == 0u) {
                std::cerr << "invalid IOP step budget\\n";
                return 2;
            }
            iop_steps = (u64)value;
        }
        else if (!arg.empty() && arg[0] == '-') { std::cerr << "unknown option: " << arg << "\n"; return 2; }
        else elf_path = arg;
    }

    if (elf_path.empty()) {
        std::cerr << "usage: ps2_recomp_v16 <game.elf> [-o out_dir] [--d3d11] [--strict] [--trace-syscalls] [--trace-exceptions] [--trace-mmio] [--iop-root DIR] [--iop-bios BIOS] [--iop-module IRX] [--iop-steps N] [--iop-trace] [--build] [--run] [--interactive]\\n";
        return 2;
    }

    Elf elf(elf_path);
    if (elf.segs.empty()) {
        std::cerr << "error: ELF contains no loadable PT_LOAD segments\n";
        return 1;
    }
    if (!elf.is_exec_addr(elf.entry)) {
        std::cerr << "error: ELF entry point is not inside an executable PT_LOAD segment: " << hex32(elf.entry) << "\n";
        return 1;
    }
    std::set<u32> known_funcs;
    std::queue<u32> q;
    std::deque<u32> deferred;
    std::unordered_set<u32> deferred_seen;

    auto enqueue = [&](u32 addr) {
        if (!known_funcs.count(addr) && elf.is_exec_addr(addr) && elf.has_word(addr)) {
            known_funcs.insert(addr);
            q.push(addr);
        }
    };
    auto defer = [&](u32 addr) {
        if (!known_funcs.count(addr) && elf.is_exec_addr(addr) && elf.has_word(addr) &&
            deferred_seen.insert(addr).second) {
            deferred.push_back(addr);
        }
    };

    enqueue(elf.entry);
    for (const auto& kv : elf.symbols) enqueue(kv.first);
    const std::vector<u32> callback_roots = elf.discover_callback_roots();
    for (u32 root : callback_roots) enqueue(root);

    std::map<u32, FuncSpan> done;
    while (!q.empty() || !deferred.empty()) {
        if (q.empty()) {
            u32 nxt = deferred.front();
            deferred.pop_front();
            enqueue(nxt);
            continue;
        }
        u32 s = q.front();
        q.pop();
        if (done.count(s)) continue;
        auto [end, fall] = scan_func(elf, s, known_funcs, defer);
        done[s] = {end, fall};
        for (const auto& it : collect_insns(elf, s, end)) {
            if (it.has_ctrl && (it.ctrl.kind == "br" || it.ctrl.kind == "j" || it.ctrl.kind == "bc1") && !(s <= it.ctrl.target && it.ctrl.target < end)) {
                defer(it.ctrl.target);
            }
        }
    }

    fs::create_directories(out_dir);
    std::map<std::string, int> stats;
    std::vector<std::string> re_notes;

    std::ostringstream fn_decls;
    for (u32 s : known_funcs) fn_decls << "void " << fname(s) << "(Ctx* c);\n";

    std::string h_path = (fs::path(out_dir) / "ps2_runtime.h").string();
    std::string c_path = (fs::path(out_dir) / "ps2_runtime.c").string();
    std::string gs_path = (fs::path(out_dir) / "gs_d3d11.cpp").string();
    std::string recomp_path = (fs::path(out_dir) / "ps2_recompiled.c").string();
    std::string report_path = (fs::path(out_dir) / "re_report.txt").string();
    const std::string decls_path = (fs::path(out_dir) / "ps2_recompiled_decls.h").string();
    {
        std::ofstream declarations(decls_path, std::ios::binary);
        if (!declarations) throw std::runtime_error("cannot write generated declarations header");
        declarations << "#pragma once\n#include \"ps2_runtime.h\"\n\n" << fn_decls.str();
        if (!declarations) throw std::runtime_error("failed writing generated declarations header");
    }

    // Remove stale generated chunks so the build only links the current ELF.
    for (const auto& old_part : generated_parts(out_dir)) {
        std::error_code remove_ec;
        fs::remove(old_part, remove_ec);
    }
    for (const auto& entry : fs::directory_iterator(out_dir)) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("ps2_recompiled_part_", 0) == 0 && entry.path().extension() == ".c") {
            std::error_code remove_ec;
            fs::remove(entry.path(), remove_ec);
        }
    }

    { std::ofstream f(h_path, std::ios::binary); f << RUNTIME_H; }
    { std::ofstream f(c_path, std::ios::binary); f << RUNTIME_C; }
    { std::ofstream f(gs_path, std::ios::binary); f << GS_D3D11_CPP; }
    {
        const fs::path source_dir = fs::path(__FILE__).parent_path() / "vu0_micro";
        for (const char* name : {"dma0.h", "dma0.c", "vif0.h", "vif0.c", "vu0_micro.h", "vu0_micro.c", "vu1_core.h", "vu1_core.c", "vif1.h", "vif1.c", "dma1.h", "dma1.c", "sif.h", "sif.c", "iop_cpu.h", "iop_cpu.c", "iop_elf.h", "iop_elf.c", "iop_dma.h", "iop_dma.c"}) {
            const fs::path src = source_dir / name;
            const fs::path dst = fs::path(out_dir) / name;
            if (!fs::exists(src)) throw std::runtime_error("missing PS2 coprocessor runtime module: " + src.string());
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing);
        }
    }

    /* Remove stale chunks before regenerating; otherwise a smaller rebuild
       can accidentally link functions left by an earlier ELF extraction. */
    for (const auto& entry : fs::directory_iterator(out_dir)) {
        if (!entry.is_regular_file()) continue;
        const std::string name = entry.path().filename().string();
        if (name.rfind("ps2_recompiled_part_", 0) == 0 && entry.path().extension() == ".c") {
            std::error_code remove_error;
            fs::remove(entry.path(), remove_error);
            if (remove_error) throw std::runtime_error("cannot remove stale generated part: " + entry.path().string());
        }
    }
    constexpr size_t MAX_PART_FUNCTIONS = 40;
    constexpr size_t MAX_PART_BYTES = 1u * 1024u * 1024u;
    std::string part_body;
    size_t part_functions = 0;
    size_t part_index = 0;
    size_t generated_bytes = 0;
    auto flush_part = [&]() {
        if (part_body.empty()) return;
        char part_name[64];
        std::snprintf(part_name, sizeof(part_name), "ps2_recompiled_part_%03zu.c", part_index++);
        const auto path = fs::path(out_dir) / part_name;
        std::ofstream pf(path, std::ios::binary);
        if (!pf) throw std::runtime_error("cannot write generated translation unit: " + path.string());
        pf << "/* generated by ps2_recomp_v16; split translation unit */\n#include \"ps2_recompiled_decls.h\"\n\n";
        pf << part_body;
        pf.close();
        if (!pf) throw std::runtime_error("failed writing generated translation unit: " + path.string());
        part_body.clear();
        part_functions = 0;
    };

    for (u32 s : known_funcs) {
        const auto& sp = done[s];
        std::string function = gen_function(elf, s, sp.end, sp.fall, known_funcs, stats, re_notes);
        generated_bytes += function.size();
        if (!part_body.empty() && (part_functions >= MAX_PART_FUNCTIONS ||
                part_body.size() + function.size() > MAX_PART_BYTES)) {
            flush_part();
        }
        part_body += function;
        part_body += "\n";
        ++part_functions;
    }
    flush_part();

    {
        std::ofstream f(recomp_path, std::ios::binary);
        f << "/* generated by ps2_recomp_v16 (C++) - registry and entry table */\n#include \"ps2_recompiled_decls.h\"\n\n";
        f << "const PS2FuncEntry ps2_func_table[] = {\n";
        for (u32 s : known_funcs) f << "    {" << hex32(s) << "u, " << fname(s) << "},\n";
        f << "};\n";
        f << "const int ps2_func_count = " << known_funcs.size() << ";\n";
        f << "const unsigned ps2_entry_point = " << hex32(elf.entry) << "u;\n";
    }

    {
        std::ofstream rf(report_path, std::ios::binary);
        rf << "PS2 Static Recomp & Reverse Engineering Report v16\n";
        rf << "=================================================\n";
        rf << "ELF          : " << elf_path << "\n";
        rf << "Entry Point  : " << hex32(elf.entry) << "\n";
        rf << "Segments     : " << elf.segs.size() << "\n";
        rf << "Functions    : " << done.size() << "\n";
        rf << "Callback roots: " << callback_roots.size() << "\n";
        rf << "Symbols Found: " << elf.symbols.size() << "\n";
        rf << "Strings Found: " << elf.strings.size() << "\n";
        rf << "Generated C bytes: " << generated_bytes << "\n";
        rf << "Generated C parts: " << part_index << "\n\n";
        rf << "[Symbols]\n";
        for (const auto& kv : elf.symbols) rf << "  " << hex32(kv.first) << " -> " << kv.second << "\n";
        rf << "\n[Strings Sample]\n";
        for (const auto& s : elf.strings) rf << "  " << hex32(s.addr) << ": " << s.text << "\n";
        rf << "\n[Call / Branch / Unimpl Notes]\n";
        for (const auto& note : re_notes) rf << note << "\n";
    }

    int total_unimpl = 0;
    for (const auto& kv : stats) total_unimpl += kv.second;

    std::cout << "entry      : " << hex32(elf.entry) << "\n";
    std::cout << "segments   : " << elf.segs.size() << "\n";
    std::cout << "functions  : " << done.size() << "\n";
    std::cout << "callback roots: " << callback_roots.size() << "\n";
    std::cout << "strings    : " << elf.strings.size() << "\n";
    std::cout << "unsupported: " << total_unimpl << " instruction(s)\n";
    for (const auto& kv : stats) std::cout << "   " << kv.first << ": " << kv.second << "\n";
    std::cout << "generated C: " << generated_bytes << " bytes in " << part_index << " translation unit(s)\n";
    std::cout << "written    : " << recomp_path << "\n";
    std::cout << "re report  : " << report_path << "\n";

    if (do_build) {
        if (run_build(out_dir, recomp_path, c_path, gs_path, use_d3d11) != 0) return 1;
        if (do_run) {
            int rrc = run_exe(out_dir, elf_path, iop_root, iop_bios, iop_modules,
                             iop_steps, iop_trace, strict_runtime,
                             trace_syscalls, trace_exceptions, trace_mmio);
            if (!do_interactive) return rrc;
        }
    }
    if (do_interactive) interactive_shell(elf, done, stats, out_dir, elf_path, recomp_path, c_path, gs_path,
                                          use_d3d11, iop_root, iop_bios, iop_modules,
                                          iop_steps, iop_trace, strict_runtime,
                                          trace_syscalls, trace_exceptions, trace_mmio);
    return 0;
}