#include "translate.h"

#include <bit>
#include <deque>
#include <format>
#include <map>
#include <vector>

#include "decode.h"

namespace xlat {

namespace {

const char* condition(uint8_t cond) {
    static constexpr const char* kText[14] = {
        "c.z", "!c.z", "c.c", "!c.c", "c.n", "!c.n", "c.v", "!c.v",
        "(c.c && !c.z)", "(!c.c || c.z)", "(c.n == c.v)", "(c.n != c.v)",
        "(!c.z && c.n == c.v)", "(c.z || c.n != c.v)",
    };
    return kText[cond];
}

std::string label(uint32_t addr) { return std::format("L_{:08x}", addr); }

std::string r(const Reg& g) { return g.n == 15 && g.pcv ? hex(g.pcv) : std::format("c.r[{}]", g.n); }
std::string r(uint32_t n) { return std::format("c.r[{}]", n); }

bool logical(uint8_t op) { return op == AND || op == EOR || op == TST || op == TEQ || op >= ORR; }
bool compare(uint8_t op) { return op >= TST && op <= CMN; }

// ---------------------------------------------------------------------------
// Raw ARM word predicates used by the control flow heuristics.

uint32_t field(uint32_t w, int hi, int lo) { return (w >> lo) & ((1u << (hi - lo + 1)) - 1); }
bool always(uint32_t w) { return (w >> 28) == 0xE; }
bool data_processing(uint32_t w) { return (w & 0x0C000000) == 0 && (w & 0x0E000090) != 0x00000090; }
bool halfword_transfer(uint32_t w) { return (w & 0x0E000090) == 0x00000090 && (w & 0x60); }
bool single_transfer(uint32_t w) { return (w & 0x0C000000) == 0x04000000; }
bool any_branch(uint32_t w) { return (w & 0x0E000000) == 0x0A000000; }
bool pops_pc(uint32_t w) { return (w & 0x0E108000) == 0x08108000; }
bool bx(uint32_t w) { return (w & 0x0FFFFFF0) == 0x012FFF10; }

bool writes_reg(uint32_t w, uint32_t reg) {
    uint32_t op = field(w, 24, 21);
    bool test = op >= 8 && op <= 11;
    bool load = (w & 0x0C100000) == 0x04100000 || (halfword_transfer(w) && (w & 0x00100000));
    return ((data_processing(w) && !test) || load) && field(w, 15, 12) == reg;
}

bool leaves_flags(uint32_t w) {
    if (data_processing(w)) return !(w & 0x00100000);
    return single_transfer(w) || halfword_transfer(w);
}

bool exits_when_above(uint32_t w) {
    uint32_t cond = w >> 28;
    return (cond == 0x8 || cond == 0xC) && (any_branch(w) || pops_pc(w));
}

// ---------------------------------------------------------------------------

class Routine2Cpp {
public:
    Routine2Cpp(const Image& img, const Module& mod, const Routine& rt, Tally& tally)
        : img_(img), mod_(mod), rt_(rt), tally_(tally) {}

    std::string run();

private:
    struct Step {
        Insn insn;
        bool falls = true;
    };

    bool local(uint32_t a) const { return a >= rt_.addr && a < rt_.end; }
    Insn fetch(uint32_t addr) const;
    void explore();
    bool flow(const Insn& i, std::vector<uint32_t>& targets);
    bool flow_arm(const Insn& i, std::vector<uint32_t>& targets);
    bool flow_thumb(const Insn& i, std::vector<uint32_t>& targets);
    bool manual_call(uint32_t addr) const;
    int case_bound(uint32_t addr, uint32_t index) const;
    int unrolled_entries(uint32_t addr, uint32_t stride) const;

    std::string emit(const Insn& i);
    std::string emit_alu(const Insn& i);
    std::string emit_operand(const Operand& o, bool want_carry, std::string& carry) const;
    std::string emit_offset(const Operand& o) const;
    std::string emit_load(const Insn& i);
    std::string emit_store(const Insn& i);
    std::string emit_multi(const Insn& i);
    std::string emit_dsp(const Insn& i) const;
    std::string emit_switch(uint32_t addr, uint32_t index) const;
    std::string go(uint32_t target, bool thumb);
    std::string call(uint32_t target, bool thumb, uint32_t ret);
    static std::string jump(const std::string& target) { return "call_indirect(c, " + target + "); return;"; }
    std::string unhandled(uint32_t addr, const std::string& why);
    std::string callee_symbol(uint32_t target, bool thumb);

    const Image& img_;
    const Module& mod_;
    const Routine& rt_;
    Tally& tally_;
    std::map<uint32_t, Step> steps_;
    std::set<uint32_t> labels_;
    std::map<uint32_t, std::vector<uint32_t>> switches_;
    bool keeps_lr_ = true;
    uint32_t here_ = 0;
};

Insn Routine2Cpp::fetch(uint32_t addr) const {
    if (rt_.thumb) {
        auto h = mod_.half(addr);
        if (!h) return {};
        return decode_thumb(addr, *h, mod_.half(addr + 2).value_or(0));
    }
    auto w = mod_.word(addr);
    if (!w) return {};
    return decode_arm(addr, *w);
}

// --- control flow -----------------------------------------------------------

bool Routine2Cpp::manual_call(uint32_t addr) const {
    // "add lr, pc, #k" or "mov lr, pc" then "bx rM" / "mov pc, rM" coming back to the next
    // instruction: a call written by hand in assembly code blobs.
    auto w = mod_.word(addr);
    auto prev = mod_.word(addr - 4);
    if (!w || !prev || !always(*w) || !always(*prev)) return false;
    bool jumps = (bx(*w) || (*w & 0x0FFFFFF0) == 0x01A0F000) && (*w & 0xF) != 14;
    if (!jumps) return false;
    uint32_t lr;
    if ((*prev & 0x0FFFF000) == 0x028FE000) lr = addr + 4 + std::rotr(*prev & 0xFF, int(field(*prev, 11, 8) * 2));
    else if (*prev == 0xE1A0E00F) lr = addr + 4;
    else return false;
    return lr == addr + 4;
}

int Routine2Cpp::case_bound(uint32_t addr, uint32_t index) const {
    // A "cmp rIndex, #max" shortly before the dispatch gives the number of cases, if the
    // index is not changed in between and the comparison guards the dispatch: either the
    // dispatch is conditional on LS/LE with the flags untouched, or an exit on HI/GT
    // follows the comparison (a second comparison may check the lower bound).
    uint32_t dispatch = mod_.word(addr).value_or(0) >> 28;
    for (uint32_t back = 4; back <= 24; back += 4) {
        auto cmp = mod_.word(addr - back);
        if (!cmp) break;
        if ((*cmp & 0x0FF0F000) != 0x03500000 || field(*cmp, 19, 16) != index) continue;
        bool flags_ok = true, guarded = false, index_ok = true;
        for (uint32_t a = addr - back + 4; a < addr; a += 4) {
            uint32_t w = mod_.word(a).value_or(0);
            if (exits_when_above(w)) {
                guarded = guarded || flags_ok;
                continue;
            }
            if (writes_reg(w, index)) index_ok = false;
            if (!leaves_flags(w)) flags_ok = false;
        }
        if (index_ok && (guarded || (flags_ok && (dispatch == 0x9 || dispatch == 0xD)))) {
            return int(std::rotr(*cmp & 0xFF, int(field(*cmp, 11, 8) * 2)));
        }
    }
    // No bound: count the table, one instruction per entry that does not fall through
    // ("b case", an unconditional pop of pc or "bx lr" for a case that only returns).
    int entries = 0;
    for (; entries < 256; entries++) {
        auto w = mod_.word(addr + 8 + 4 * entries);
        if (!w) break;
        bool entry = (*w & 0xFF000000) == 0xEA000000 || (*w & 0xFE108000) == 0xE8108000 || *w == 0xE12FFF1E;
        if (!entry) break;
    }
    return entries - 1;
}

int Routine2Cpp::unrolled_entries(uint32_t addr, uint32_t stride) const {
    // Duff's device ("rsb r3, r2, #8; add pc, pc, r3, lsl #2", stores, "bx lr"): every
    // stride bytes up to the first unconditional exit is an entry.
    for (uint32_t a = addr + 8; a < addr + 8 + 256; a += 4) {
        uint32_t w = mod_.word(a).value_or(0);
        bool exits = bx(w) || any_branch(w) || pops_pc(w) || (w & 0x0C00F000) == 0x0000F000 ||
                     (w & 0x0C10F000) == 0x0410F000;
        if (!exits) continue;
        if (!always(w) || a == addr + 8) return -1;
        return int((a - (addr + 8)) / stride);
    }
    return -1;
}

bool Routine2Cpp::flow_arm(const Insn& i, std::vector<uint32_t>& targets) {
    uint32_t w = i.raw, addr = i.addr;
    bool cond_always = always(w);
    if ((w >> 28) == 0xF) return i.kind == Kind::Branch || i.kind == Kind::Pld;
    if (any_branch(w)) {
        if (w & 0x01000000) return true;  // BL comes back
        uint32_t target = i.target;
        if (local(target)) targets.push_back(target);
        return !cond_always;
    }
    if (bx(w)) return !cond_always || manual_call(addr);
    bool alu_like = data_processing(w) && (w & 0x0FBF0FFF) != 0x010F0000 && (w & 0x0FB0FFF0) != 0x0120F000 &&
                    (w & 0x0FB0F000) != 0x0320F000 && (w & 0x0FFFFFD0) != 0x012FFF10;
    uint32_t op = field(w, 24, 21);
    if (alu_like && field(w, 15, 12) == 15 && !(op >= 8 && op <= 11)) {
        if (manual_call(addr)) return true;
        // add pc, pc, rM, lsl #2 (branch table) or lsl #2/#3 into unrolled code
        uint32_t amount = field(w, 11, 7);
        if (op == 4 && field(w, 19, 16) == 15 && !(w & 0x02000000) && (w & 0x70) == 0 && (amount == 2 || amount == 3)) {
            uint32_t stride = 1u << amount;
            int n = amount == 2 ? case_bound(addr, w & 0xF) : -1;
            if (n < 0) n = unrolled_entries(addr, stride);
            if (n >= 0) {
                std::vector<uint32_t> cases;
                for (int k = 0; k <= n && local(addr + 8 + stride * k); k++) cases.push_back(addr + 8 + stride * k);
                switches_[addr] = cases;
                targets.insert(targets.end(), cases.begin(), cases.end());
            }
        }
        return !cond_always;
    }
    if ((w & 0x0C100000) == 0x04100000 && field(w, 15, 12) == 15) {
        // ldr pc, [pc, rM, lsl #2]: a table of absolute addresses after the default slot
        if ((w & 0x0FFFFFF0) == 0x079FF100) {
            int n = case_bound(addr, w & 0xF);
            if (n >= 0) {
                std::vector<uint32_t> cases;
                for (int k = 0; k <= n; k++) {
                    auto t = mod_.word(addr + 8 + 4 * k);
                    if (!t || !local(*t)) {
                        cases.clear();
                        break;
                    }
                    cases.push_back(*t);
                }
                if (!cases.empty()) {
                    switches_[addr] = cases;
                    targets.insert(targets.end(), cases.begin(), cases.end());
                }
            }
        }
        return !cond_always;
    }
    if (pops_pc(w)) return !cond_always;
    return true;
}

bool Routine2Cpp::flow_thumb(const Insn& i, std::vector<uint32_t>& targets) {
    uint32_t h = i.raw & 0xFFFF;
    if ((h & 0xF000) == 0xD000) {
        uint32_t cond = field(h, 11, 8);
        if (cond == 0xE) return false;
        if (cond != 0xF && local(i.target)) targets.push_back(i.target);
        return true;
    }
    if ((h & 0xF800) == 0xE000) {
        if (local(i.target)) targets.push_back(i.target);
        return false;
    }
    if ((h & 0xFF80) == 0x4700) return false;                                 // bx
    if ((h & 0xFC87) == 0x4487 && field(h, 9, 8) != 1) return false;          // add/mov pc, rM
    if ((h & 0xFF00) == 0xBD00) return false;                                 // pop {.., pc}
    return true;
}

bool Routine2Cpp::flow(const Insn& i, std::vector<uint32_t>& targets) {
    return rt_.thumb ? flow_thumb(i, targets) : flow_arm(i, targets);
}

void Routine2Cpp::explore() {
    std::deque<uint32_t> work{rt_.addr};
    while (!work.empty()) {
        uint32_t addr = work.front();
        work.pop_front();
        if (steps_.count(addr) || !local(addr)) continue;
        bool readable = rt_.thumb ? mod_.holds(addr, 2) : mod_.holds(addr, 4);
        if (!readable) continue;
        Step s;
        s.insn = fetch(addr);
        std::vector<uint32_t> targets;
        s.falls = flow(s.insn, targets);
        uint32_t size = s.insn.size;
        steps_[addr] = s;
        if (s.falls) work.push_back(addr + size);
        for (uint32_t t : targets) {
            labels_.insert(t);
            work.push_back(t);
        }
    }
    // An ARM routine that never stores lr has no return address to pop: its lone
    // "ldmia sp!, {pc}" jumps to a value it pushed itself (the DS Protect gates).
    if (!rt_.thumb) {
        keeps_lr_ = false;
        for (const auto& [addr, s] : steps_) {
            uint32_t w = s.insn.raw;
            bool stm_lr = (w & 0x0E100000) == 0x08000000 && (w & 0x4000);
            bool str_lr = (w & 0x0C100000) == 0x04000000 && field(w, 15, 12) == 14;
            if (stm_lr || str_lr) keeps_lr_ = true;
        }
    }
}

// --- emission ---------------------------------------------------------------

std::string Routine2Cpp::unhandled(uint32_t addr, const std::string& why) {
    tally_.unhandled++;
    tally_.unhandled_kinds[why]++;
    return std::format("unhandled(c, {}, \"{}\");", hex(addr), why);
}

std::string Routine2Cpp::callee_symbol(uint32_t target, bool thumb) {
    auto [owner, callee] = img_.callee(mod_, target);
    if (callee) return symbol(*owner, *callee);
    if (mod_.holds(target)) tally_.missing_entries.insert({mod_.name, target | (thumb ? 1u : 0u)});
    return {};
}

std::string Routine2Cpp::go(uint32_t target, bool thumb) {
    if (local(target) && steps_.count(target)) {
        // A backward branch closes a loop: let the runtime advance time.
        if (target <= here_) return std::format("{{ if (--c.budget < 0) poll(c); goto {}; }}", label(target));
        return std::format("goto {};", label(target));
    }
    std::string sym = callee_symbol(target, thumb);
    if (!sym.empty()) return std::format("{{ {}(c); return; }}", sym);
    return std::format("{{ call_indirect(c, {}); return; }}", hex(target | (thumb ? 1u : 0u)));
}

std::string Routine2Cpp::call(uint32_t target, bool thumb, uint32_t ret) {
    std::string sym = callee_symbol(target, thumb);
    if (!sym.empty()) return std::format("{{ c.r[14] = {}; {}(c); }}", hex(ret), sym);
    return std::format("{{ c.r[14] = {}; call_indirect(c, {}); }}", hex(ret), hex(target | (thumb ? 1u : 0u)));
}

std::string Routine2Cpp::emit_switch(uint32_t addr, uint32_t index) const {
    std::string s = std::format("{{ switch (c.r[{}]) {{", index);
    const auto& cases = switches_.at(addr);
    for (size_t k = 0; k < cases.size(); k++) s += std::format(" case {}: goto {};", k, label(cases[k]));
    return s + " default: break; } }";
}

// Shifter operand; `carry` receives the shifter carry-out expression when one is wanted and
// the shift produces one (register shifts update c.c themselves through the *_c helpers).
std::string Routine2Cpp::emit_operand(const Operand& o, bool want_carry, std::string& carry) const {
    carry.clear();
    if (o.is_imm) {
        if (want_carry && o.imm_rotated) carry = std::format("{}u", o.imm >> 31);
        return hex(o.imm);
    }
    std::string v = r(o.rm);
    if (o.by_reg) {
        static constexpr const char* kFn[4] = {"lsl_reg", "lsr_reg", "asr_reg", "ror_reg"};
        return want_carry ? std::format("{}_c(c, {}, {})", kFn[o.shift], v, r(o.rs))
                          : std::format("{}({}, {})", kFn[o.shift], v, r(o.rs));
    }
    uint32_t n = o.amount;
    switch (o.shift) {
        case 0:
            if (want_carry && n) carry = std::format("(({} >> {}) & 1)", v, 32 - n);
            return n ? std::format("({} << {})", v, n) : v;
        case 1:
            if (want_carry) carry = n ? std::format("(({} >> {}) & 1)", v, n - 1) : std::format("({} >> 31)", v);
            return n ? std::format("({} >> {})", v, n) : "0u";
        case 2:
            if (want_carry) carry = n ? std::format("(({} >> {}) & 1)", v, n - 1) : std::format("({} >> 31)", v);
            return std::format("uint32_t(int32_t({}) >> {})", v, n ? n : 31);
        default:
            if (want_carry) carry = n ? std::format("(({} >> {}) & 1)", v, n - 1) : std::format("({} & 1)", v);
            return n ? std::format("ror32({}, {})", v, n) : std::format("((c.c << 31) | ({} >> 1))", v);
    }
}

std::string Routine2Cpp::emit_offset(const Operand& o) const {
    std::string unused;
    return emit_operand(o, false, unused);
}

std::string Routine2Cpp::emit_alu(const Insn& i) {
    const uint8_t op = i.op;
    const bool test = compare(op);
    const uint32_t rd = i.rd.n;
    if (!i.thumb && rd == 15 && !test) {
        if (switches_.count(i.addr)) return emit_switch(i.addr, i.raw & 0xF);
        if (!i.s && op == MOV && (i.raw & 0x02000FFF) == 0x0000000E) return "return;";  // mov pc, lr
        if (manual_call(i.addr)) return std::format("{{ call_indirect(c, c.r[{}]); }}", i.raw & 0xF);
    }
    if (!i.thumb && i.rn.n == 15 && i.operand.is_imm && !i.s && (op == ADD || op == SUB) && rd != 15) {
        uint32_t v = op == ADD ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
        if (local(v)) tally_.pc_references.insert({mod_.name, v});
    }
    const bool flags = i.s || test;
    std::string carry;
    // The shifter carry only goes to the flags with the S bit (TST/TEQ encodings without it
    // are not used by compilers; they keep the carry as before).
    std::string b = emit_operand(i.operand, i.s && logical(op), carry);
    std::string a = r(i.rn);
    std::string res;
    switch (op) {
        case AND: case TST: res = a + " & b"; break;
        case EOR: case TEQ: res = a + " ^ b"; break;
        case SUB: case CMP: res = flags ? std::format("sub_flags(c, {}, b)", a) : a + " - b"; break;
        case RSB: res = flags ? std::format("sub_flags(c, b, {})", a) : "b - " + a; break;
        case ADD: case CMN: res = flags ? std::format("add_flags(c, {}, b)", a) : a + " + b"; break;
        case ADC: res = flags ? std::format("add_flags(c, {}, b, c.c)", a) : a + " + b + c.c"; break;
        case SBC: res = flags ? std::format("sub_flags(c, {}, b, c.c)", a) : a + " - b - (c.c ^ 1)"; break;
        case RSC: res = flags ? std::format("sub_flags(c, b, {}, c.c)", a) : "b - " + a + " - (c.c ^ 1)"; break;
        case ORR: res = a + " | b"; break;
        case MOV: res = "b"; break;
        case BIC: res = a + " & ~b"; break;
        default: res = "~b"; break;
    }
    std::string o = "{ uint32_t b = " + b + ";";
    if (!carry.empty()) o += " uint32_t cout = " + carry + ";";
    o += " uint32_t res = " + res + ";";
    if (flags && logical(op)) {
        o += " set_nz(c, res);";
        if (!carry.empty()) o += " c.c = cout;";
    }
    if (test) o += " (void)res;";
    else if (rd != 15) o += std::format(" c.r[{}] = res;", rd);
    else if (i.s) o += " c.r[15] = res; exception_return(c); return;";
    else o += " " + jump("res & ~3u");
    return o + " }";
}

std::string Routine2Cpp::emit_load(const Insn& i) {
    // ARM "ldr rD, [pc, #imm]": the literal is part of the code, bake it in.
    if (!i.thumb && i.width == 4 && i.rotate && i.rn.n == 15 && i.pre && !i.writeback && i.operand.is_imm) {
        uint32_t at = i.up ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
        auto v = mod_.word(at);
        if (v && (at & 3) == 0) {
            if (i.rd.n == 15) return go(*v & ~1u, *v & 1);
            return std::format("c.r[{}] = {};", i.rd.n, hex(*v));
        }
    }
    if (!i.thumb && i.rn.n == 15 && i.rd.n == 15 && switches_.count(i.addr)) return emit_switch(i.addr, i.raw & 0xF);
    char sign = i.up ? '+' : '-';
    std::string o = std::format("{{ uint32_t base = {}; uint32_t off = {};", r(i.rn), emit_offset(i.operand));
    o += i.pre ? std::format(" uint32_t a = base {} off;", sign) : " uint32_t a = base;";
    std::string wb;
    if ((i.writeback || !i.pre) && i.rn.n != 15) {
        wb = i.pre ? std::format(" c.r[{}] = a;", i.rn.n) : std::format(" c.r[{}] = base {} off;", i.rn.n, sign);
    }
    if (i.width == 8) {
        return o + " uint32_t v0 = rd32(a), v1 = rd32(a + 4);" + wb +
               std::format(" c.r[{}] = v0; c.r[{}] = v1; }}", i.rd.n, i.rd.n + 1);
    }
    std::string value;
    if (i.width == 4) value = i.rotate ? "ldr32(a)" : "rd32(a)";
    else if (i.width == 2) value = i.sign ? "uint32_t(int32_t(int16_t(rd16(a))))" : "rd16(a)";
    else value = i.sign ? "uint32_t(int32_t(int8_t(rd8(a))))" : "rd8(a)";
    o += " uint32_t v = " + value + ";" + wb;
    if (i.rd.n == 15) o += (i.rn.n == 13 && !i.pre && i.up) ? " return;" : " " + jump("v");
    else o += std::format(" c.r[{}] = v;", i.rd.n);
    return o + " }";
}

std::string Routine2Cpp::emit_store(const Insn& i) {
    char sign = i.up ? '+' : '-';
    std::string o = std::format("{{ uint32_t base = {}; uint32_t off = {};", r(i.rn), emit_offset(i.operand));
    o += i.pre ? std::format(" uint32_t a = base {} off;", sign) : " uint32_t a = base;";
    if (i.width == 8) o += std::format(" wr32(a, c.r[{}]); wr32(a + 4, c.r[{}]);", i.rd.n, i.rd.n + 1);
    else if (i.width == 4) o += std::format(" wr32(a, {});", r(i.data));
    else if (i.width == 2) o += std::format(" wr16(a, uint16_t({}));", r(i.data));
    else o += std::format(" wr8(a, uint8_t({}));", r(i.data));
    if ((i.writeback || !i.pre) && i.rn.n != 15) {
        o += i.pre ? std::format(" c.r[{}] = a;", i.rn.n) : std::format(" c.r[{}] = base {} off;", i.rn.n, sign);
    }
    return o + " }";
}

std::string Routine2Cpp::emit_multi(const Insn& i) {
    uint32_t count = uint32_t(std::popcount(i.list));
    std::string first = i.up ? (i.pre ? "base + 4" : "base")
                             : std::format("base - {}", i.pre ? 4 * count : 4 * count - 4);
    std::string wb = i.writeback ? std::format(" c.r[{}] = base {} {};", i.rn.n, i.up ? '+' : '-', 4 * count) : "";
    std::string o = std::format("{{ uint32_t base = c.r[{}]; uint32_t a = {};", i.rn.n, first);
    if (i.kind == Kind::StoreMulti) {
        for (uint32_t k = 0; k < 16; k++) {
            if (!(i.list >> k & 1)) continue;
            Reg g{uint8_t(k), k == 15 ? i.data.pcv : 0};
            o += std::format(" wr32(a, {}); a += 4;", r(g));
        }
        return o + wb + " }";
    }
    o += wb;
    for (uint32_t k = 0; k < 16; k++) {
        if (!(i.list >> k & 1)) continue;
        o += k == 15 ? " uint32_t pc = rd32(a); a += 4;" : std::format(" c.r[{}] = rd32(a); a += 4;", k);
    }
    if (i.list & 0x8000) {
        if (i.user) o += " c.r[15] = pc; exception_return(c); return;";
        else if (i.rn.n == 13 && (keeps_lr_ || i.list != 0x8000)) o += " (void)pc; return;";
        else o += " " + jump("pc");
    }
    return o + " }";
}

std::string Routine2Cpp::emit_dsp(const Insn& i) const {
    auto half = [](uint32_t n, bool top) {
        return top ? std::format("int32_t(int16_t(c.r[{}] >> 16))", n) : std::format("int32_t(int16_t(c.r[{}]))", n);
    };
    std::string x = half(i.rm.n, i.op & 1), y = half(i.rs.n, i.op & 2);
    uint32_t d = i.rd.n, n = i.rn.n, m = i.rm.n;
    switch (i.kind) {
        case Kind::SmlaXY:
            return std::format("{{ int64_t s = int64_t({} * {}) + int32_t(c.r[{}]); if (s != int32_t(s)) c.q = 1; c.r[{}] = uint32_t(s); }}", x, y, n, d);
        case Kind::SmulwY:
            return std::format("c.r[{}] = uint32_t(int32_t((int64_t(int32_t(c.r[{}])) * {}) >> 16));", d, m, y);
        case Kind::SmlawY:
            return std::format("{{ int64_t s = ((int64_t(int32_t(c.r[{}])) * {}) >> 16) + int32_t(c.r[{}]); if (s != int32_t(s)) c.q = 1; c.r[{}] = uint32_t(s); }}", m, y, n, d);
        case Kind::SmlalXY:
            return std::format("{{ uint64_t acc = ((uint64_t(c.r[{0}]) << 32) | c.r[{1}]) + uint64_t(int64_t({2} * {3})); c.r[{1}] = uint32_t(acc); c.r[{0}] = uint32_t(acc >> 32); }}", d, n, x, y);
        default:
            return std::format("c.r[{}] = uint32_t({} * {});", d, x, y);
    }
}

std::string Routine2Cpp::emit(const Insn& i) {
    switch (i.kind) {
        case Kind::Alu:
            return emit_alu(i);
        case Kind::Mul: {
            std::string acc = i.accumulate ? std::format(" + c.r[{}]", i.rn.n) : "";
            return std::format("{{ uint32_t res = c.r[{}] * c.r[{}]{}; c.r[{}] = res;{} }}", i.rm.n, i.rs.n, acc, i.rd.n,
                               i.s ? " set_nz(c, res);" : "");
        }
        case Kind::MulLong: {
            std::string prod = i.sign ? std::format("uint64_t(int64_t(int32_t(c.r[{}])) * int32_t(c.r[{}]))", i.rm.n, i.rs.n)
                                      : std::format("uint64_t(c.r[{}]) * c.r[{}]", i.rm.n, i.rs.n);
            std::string acc = i.accumulate ? std::format(" + ((uint64_t(c.r[{}]) << 32) | c.r[{}])", i.rd.n, i.rn.n) : "";
            return std::format("{{ uint64_t p = {}{}; c.r[{}] = uint32_t(p); c.r[{}] = uint32_t(p >> 32);{} }}", prod, acc,
                               i.rn.n, i.rd.n, i.s ? " c.n = uint32_t(p >> 63); c.z = p == 0;" : "");
        }
        case Kind::SmlaXY: case Kind::SmulwY: case Kind::SmlawY: case Kind::SmlalXY: case Kind::SmulXY:
            return emit_dsp(i);
        case Kind::Clz:
            return std::format("c.r[{}] = clz32(c.r[{}]);", i.rd.n, i.rm.n);
        case Kind::Sat: {
            std::string m = r(i.rm.n), n = r(i.rn.n);
            std::string second = i.op & 2 ? std::format("qadd(c, {}, {})", n, n) : n;
            return std::format("c.r[{}] = {}(c, {}, {});", i.rd.n, i.op & 1 ? "qsub" : "qadd", m, second);
        }
        case Kind::Load:
            return emit_load(i);
        case Kind::Store:
            return emit_store(i);
        case Kind::LoadMulti:
        case Kind::StoreMulti:
            return emit_multi(i);
        case Kind::ThumbPop: {
            uint32_t count = uint32_t(std::popcount(i.list)) + 1;
            std::string o = std::format("{{ uint32_t a = c.r[13]; c.r[13] = a + {};", 4 * count);
            for (uint32_t k = 0; k < 8; k++) {
                if (i.list >> k & 1) o += std::format(" c.r[{}] = rd32(a); a += 4;", k);
            }
            return o + " return; }";
        }
        case Kind::Swap:
            return i.width == 1
                ? std::format("{{ uint32_t a = c.r[{}]; uint32_t v = rd8(a); wr8(a, uint8_t(c.r[{}])); c.r[{}] = v; }}", i.rn.n, i.rm.n, i.rd.n)
                : std::format("{{ uint32_t a = c.r[{}]; uint32_t v = ldr32(a); wr32(a, c.r[{}]); c.r[{}] = v; }}", i.rn.n, i.rm.n, i.rd.n);
        case Kind::Branch:
            return i.link ? call(i.target, i.to_thumb, i.ret) : go(i.target, i.to_thumb);
        case Kind::BranchReg:
            if (i.link) return std::format("{{ uint32_t t = {}; c.r[14] = {}; call_indirect(c, t); }}", r(i.rm), hex(i.ret));
            if (!i.thumb && manual_call(i.addr)) return std::format("{{ call_indirect(c, c.r[{}]); }}", i.rm.n);
            if (i.rm.n == 14) return i.thumb ? "return;" : "{ return; }";
            return "{ " + jump(r(i.rm)) + " }";
        case Kind::ThumbPcWrite: {
            if (i.absolute && i.rm.n == 14) return "return;";
            std::string t = i.absolute ? r(i.rm) : std::format("{} + {}", hex(i.addr + 4), r(i.rm));
            return std::format("{{ uint32_t t = {}; {} }}", t, jump("t | 1u"));
        }
        case Kind::Literal:
            return std::format("c.r[{}] = {};", i.rd.n, hex(i.value));
        case Kind::LoadAbs: {
            auto v = mod_.word(i.value);
            return v ? std::format("c.r[{}] = {};", i.rd.n, hex(*v)) : std::format("c.r[{}] = rd32({});", i.rd.n, hex(i.value));
        }
        case Kind::Mrs:
            return std::format("c.r[{}] = {}(c);", i.rd.n, i.spsr ? "spsr_read" : "cpsr_read");
        case Kind::Msr:
            return std::format("{}(c, {}, {});", i.spsr ? "spsr_write" : "cpsr_write",
                               i.operand.is_imm ? hex(i.operand.imm) : r(i.operand.rm.n), hex(i.value));
        case Kind::Swi:
            return std::format("swi(c, {});", i.value);
        case Kind::Mcr:
            return std::format("mcr(c, {}, {}, {}, {}, {}, {});", i.cp, i.op1, r(i.data), i.crn, i.crm, i.op2);
        case Kind::Mrc:
            return std::format("c.r[{}] = mrc(c, {}, {}, {}, {}, {});", i.rd.n, i.cp, i.op1, i.crn, i.crm, i.op2);
        case Kind::Pld:
            return "/* pld */";
        case Kind::Undefined:
            break;
    }
    return unhandled(i.addr, i.why);
}

std::string Routine2Cpp::run() {
    tally_.functions++;
    std::string sym = symbol(mod_, rt_);
    std::string out = std::format("// {} ({})\n", rt_.name, rt_.thumb ? "thumb" : "arm");
    if (!rt_.hook.empty()) {
        // The hook gets the translated original, so it can wrap it rather than replace it.
        tally_.hooks.insert(rt_.hook);
        out += std::format("void {0}(ntr::Cpu& c) {{\n    ntr::hle_{1}(c, &orig_{0});\n}}\n\n", sym, rt_.hook);
        sym = "orig_" + sym;
    }
    out += std::format("void {}(ntr::Cpu& c) {{\n    using namespace ntr;\n    NTR_ENTER({});\n", sym, hex(rt_.addr));
    if (rt_.end <= rt_.addr) return out + "    " + unhandled(rt_.addr, "entry outside any function") + "\n}\n\n";

    explore();
    for (auto it = steps_.begin(); it != steps_.end(); ++it) {
        const auto& [addr, step] = *it;
        tally_.instructions++;
        here_ = addr;
        if (labels_.count(addr)) out += label(addr) + ":;\n";
        const Insn& i = step.insn;
        std::string code = emit(i);
        if (i.cond != 14) code = std::format("if ({}) {}", condition(i.cond), code);
        out += rt_.thumb ? std::format("    /* {:08x}: {:04x} */ ", addr, i.raw & 0xFFFF)
                         : std::format("    /* {:08x}: {:08x} */ ", addr, i.raw);
        out += code + "\n";
        uint32_t next = addr + i.size;
        auto after = std::next(it);
        if (step.falls && (after == steps_.end() || after->first != next)) {
            if (const Routine* n = mod_.routine_at(next)) out += std::format("    {}(c); return;\n", symbol(mod_, *n));
            else out += "    " + unhandled(next, "fell off function end") + "\n";
        }
    }
    return out + "}\n\n";
}

}  // namespace

std::string translate(const Image& image, const Module& module, const Routine& routine, Tally& tally) {
    return Routine2Cpp(image, module, routine, tally).run();
}

}  // namespace xlat
