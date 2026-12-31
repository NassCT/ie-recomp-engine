#include "translate.h"

#include <bit>
#include <deque>
#include <map>
#include <vector>

#include "decode.h"
#include "text_format.h"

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

std::string label(uint32_t addr) { return fmt("L_{:08x}", addr); }

std::string r(const Reg& g) { return g.n == 15 && g.pcv ? hex(g.pcv) : fmt("c.r[{}]", g.n); }
std::string r(uint32_t n) { return fmt("c.r[{}]", n); }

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

bool is_branch_without_link(uint32_t w) { return any_branch(w) && !(w & 0x01000000); }

bool alu_writes_pc(uint32_t w) {
    if (!data_processing(w)) return false;
    if ((w & 0x0FBF0FFF) == 0x010F0000 || (w & 0x0FB0FFF0) == 0x0120F000 ||
        (w & 0x0FB0F000) == 0x0320F000 || (w & 0x0FFFFFD0) == 0x012FFF10) {
        return false;
    }
    uint32_t op = field(w, 24, 21);
    return field(w, 15, 12) == 15 && !(op >= 8 && op <= 11);
}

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

bool is_switch_exit(uint32_t a, uint32_t w, uint32_t dispatch_addr) {
    if (is_branch_without_link(w)) {
        uint32_t target = a + 8 + uint32_t(int32_t(w << 8) >> 6);
        return !(target > a && target <= dispatch_addr);
    }
    return pops_pc(w) || bx(w) || (w & 0x0FFFFFFF) == 0x01A0F00E;
}

bool exits_when_above(uint32_t a, uint32_t w, uint32_t dispatch_addr) {
    uint32_t cond = w >> 28;
    return (cond == 0x8 || cond == 0xC) && is_switch_exit(a, w, dispatch_addr);
}

bool exits_when_at_least(uint32_t a, uint32_t w, uint32_t dispatch_addr) {
    uint32_t cond = w >> 28;
    return (cond == 0x2 || cond == 0xA) && is_switch_exit(a, w, dispatch_addr);
}

// ---------------------------------------------------------------------------

class Routine2Cpp {
public:
    Routine2Cpp(const Image& img, const Module& mod, const Routine& rt, Tally& tally)
        : img_(img), mod_(mod), rt_(rt), tally_(tally), blob_(rt.whole_blob()) {}

    std::string run();
    void analyze(bool verify);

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
    int case_bound(uint32_t addr, uint32_t index, bool count_branch_table) const;
    int unrolled_entries(uint32_t addr, uint32_t stride) const;
    int thumb_case_bound(uint32_t seq_start, uint32_t dispatch_addr, uint32_t rm) const;
    bool thumb_switch(uint32_t addr, uint32_t rm, std::vector<uint32_t>& targets);
    bool is_code_pc_reference(const Insn& i, uint32_t v) const;

    std::string emit(const Insn& i);
    std::string emit_alu(const Insn& i);
    std::string emit_operand(const Operand& o, bool want_carry, std::string& carry) const;
    std::string emit_offset(const Operand& o) const;
    std::string emit_load(const Insn& i);
    std::string emit_store(const Insn& i);
    std::string emit_multi(const Insn& i);
    std::string emit_dsp(const Insn& i) const;
    std::string emit_switch(uint32_t addr, uint32_t index) const;
    std::string emit_thumb_switch(uint32_t addr, const Reg& rm) const;
    std::string go(uint32_t target, bool thumb);
    std::string call(uint32_t target, bool thumb, uint32_t ret);
    std::string jump(const std::string& target) const {
        return blob_ ? leap(target) : "call_indirect(c, " + target + "); return;";
    }
    void blob_flow(const Insn& i, std::vector<uint32_t>& targets);
    bool blob_steps_aside(const Insn& i) const;
    std::string leap(const std::string& target) const;
    std::string blob_head() const;
    std::string blob_tail() const;
    std::string unhandled(uint32_t addr, const std::string& why);
    std::string callee_symbol(uint32_t target, bool thumb);
    void scan_step(const Insn& i);
    void record_go(uint32_t target, bool thumb);
    void record_callee(uint32_t target, bool thumb);
    void record_issue(const std::string& kind, const std::string& target_mod, uint32_t target, const std::string& detail);
    void verify_cfg();

    const Image& img_;
    const Module& mod_;
    const Routine& rt_;
    Tally& tally_;
    std::map<uint32_t, Step> steps_;
    std::set<uint32_t> labels_;
    std::map<uint32_t, std::vector<uint32_t>> switches_;
    std::map<uint32_t, std::vector<uint32_t>> thumb_switches_;
    const bool blob_;                // one function for a whole code blob ("whole blobs", below)
    std::set<uint32_t> landings_;    // whole blobs: where a computed jump may arrive
    bool keeps_lr_ = true;
    bool verify_ = false;
    uint32_t here_ = 0;
};

Insn Routine2Cpp::fetch(uint32_t addr) const {
    if (rt_.thumb) {
        auto h = mod_.half(addr);
        if (!h) return {};
        // Only pair a Thumb BL/BLX prefix (0xF000..0xF7FF) with a contiguous halfword inside the routine.
        if ((*h & 0xF800u) == 0xF000u && local(addr + 2)) {
            if (auto next = mod_.half(addr + 2)) return decode_thumb(addr, *h, *next, true);
        }
        return decode_thumb(addr, *h, 0, false);
    }
    auto w = mod_.word(addr);
    if (!w) return {};
    return decode_arm(addr, *w);
}

// --- control flow -----------------------------------------------------------

bool Routine2Cpp::manual_call(uint32_t addr) const {
    // "add lr, pc, #k" / "mov lr, pc" (ARM, width 4) or "mov lr, pc" (Thumb, width 2)
    // immediately before "bx rM" / "mov pc, rM" returning to the next instruction
    // (addr + width): a call written by hand in assembly code blobs.
    const uint32_t width = rt_.thumb ? 2u : 4u;
    if (addr < width || !local(addr - width)) return false;
    const uint32_t ret_addr = addr + width;
    if (rt_.thumb) {
        auto h = mod_.peek_half(addr);
        auto prev = mod_.peek_half(addr - width);
        if (!h || !prev) return false;
        // Thumb "mov lr, pc" (0x46FE) sets lr = (addr - 2) + 4 = addr + 2 == ret_addr.
        if (*prev != 0x46FEu) return false;
        const bool is_bx = (*h & 0xFF87u) == 0x4700u;
        const bool is_mov_pc = (*h & 0xFF87u) == 0x4687u;
        if (!is_bx && !is_mov_pc) return false;
        const uint32_t rm = field(*h, 6, 3);
        if (rm == 14 || rm == 15) return false;
        const uint32_t lr = (addr - width) + 4u;
        return lr == ret_addr;
    }
    auto w = mod_.peek_word(addr);
    auto prev = mod_.peek_word(addr - width);
    if (!w || !prev || !always(*w) || !always(*prev)) return false;
    const uint32_t rm = *w & 0xFu;
    const bool jumps = (bx(*w) || (*w & 0x0FFFFFF0u) == 0x01A0F000u) && rm != 14 && rm != 15;
    if (!jumps) return false;
    const uint32_t prev_pc = (addr - width) + 8u;
    uint32_t lr = 0;
    if ((*prev & 0x0FFFF000u) == 0x028FE000u) {
        lr = prev_pc + std::rotr(*prev & 0xFFu, int(field(*prev, 11, 8) * 2));
    } else if (*prev == 0xE1A0E00Fu) {
        lr = prev_pc;
    } else {
        return false;
    }
    return lr == ret_addr;
}

int Routine2Cpp::case_bound(uint32_t addr, uint32_t index, bool count_branch_table) const {
    // A "cmp rIndex, #bound" shortly before the dispatch gives the number of cases, if the
    // index is not changed in between and the comparison guards the dispatch:
    // - inclusive upper bound (0..bound): exit on HI/GT or dispatch on LS/LE;
    // - exclusive upper bound (0..bound-1): exit on HS(CS)/GE or dispatch on LO(CC)/LT.
    uint32_t dispatch = mod_.word(addr).value_or(0) >> 28;
    for (uint32_t back = 4; back <= 24; back += 4) {
        if (addr < back) break;
        auto cmp = mod_.word(addr - back);
        if (!cmp) break;
        if ((*cmp & 0x0FF0F000) != 0x03500000 || field(*cmp, 19, 16) != index) continue;
        bool flags_ok = true, guarded_inc = false, guarded_exc = false, index_ok = true;
        for (uint32_t a = addr - back + 4; a < addr; a += 4) {
            uint32_t w = mod_.word(a).value_or(0);
            if (exits_when_above(a, w, addr)) {
                guarded_inc = guarded_inc || flags_ok;
                continue;
            }
            if (exits_when_at_least(a, w, addr)) {
                guarded_exc = guarded_exc || flags_ok;
                continue;
            }
            if (writes_reg(w, index)) index_ok = false;
            if (!leaves_flags(w)) flags_ok = false;
        }
        if (!index_ok) continue;
        uint32_t imm = std::rotr(*cmp & 0xFF, int(field(*cmp, 11, 8) * 2));
        if (imm >= 0x80000000u) continue;
        if (guarded_inc || (flags_ok && (dispatch == 0x9 || dispatch == 0xD))) {
            return int(imm);
        }
        if (guarded_exc || (flags_ok && (dispatch == 0x3 || dispatch == 0xB))) {
            if (imm == 0) continue;
            return int(imm - 1);
        }
    }
    if (!count_branch_table) return -1;
    // No bound: count the table, one instruction per entry that does not fall through
    // ("b case", an unconditional pop of pc or "bx lr" for a case that only returns).
    int entries = 0;
    for (; entries < 256; entries++) {
        uint32_t slot = addr + 8 + 4 * uint32_t(entries);
        if (mod_.is_mutable(slot, 4)) break;
        auto w = mod_.word(slot);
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
        auto word = mod_.word(a);
        if (!word) return -1;
        uint32_t w = *word;
        bool loads_pc = single_transfer(w) && (w & 0x00100000) && field(w, 15, 12) == 15 &&
                        (w & 0x02000010) != 0x02000010;
        bool exits = bx(w) || is_branch_without_link(w) || pops_pc(w) || alu_writes_pc(w) || loads_pc;
        if (!exits) continue;
        if (!always(w) || a == addr + 8) return -1;
        return int((a - (addr + 8)) / stride);
    }
    return -1;
}

bool Routine2Cpp::flow_arm(const Insn& i, std::vector<uint32_t>& targets) {
    if (i.kind == Kind::Undefined) return i.cond != 14;
    uint32_t w = i.raw, addr = i.addr;
    bool cond_always = always(w);
    if ((w >> 28) == 0xF) return i.kind == Kind::Branch || i.kind == Kind::Pld;
    if (any_branch(w)) {
        if (w & 0x01000000) return true;  // BL comes back
        uint32_t target = i.target;
        if (local(target)) targets.push_back(target);
        return !cond_always;
    }
    if (bx(w)) {
        if ((w & 0xF) == 15 && local(addr + 8)) targets.push_back(addr + 8);
        return !cond_always || manual_call(addr);
    }
    if (alu_writes_pc(w)) {
        if (manual_call(addr)) return true;
        // add pc, pc, rM, lsl #2 (branch table) or lsl #2/#3 into unrolled code
        uint32_t op = field(w, 24, 21);
        uint32_t amount = field(w, 11, 7);
        if (!i.s && op == 4 && field(w, 19, 16) == 15 && !(w & 0x02000000) && (w & 0x70) == 0 &&
            (amount == 2 || amount == 3)) {
            uint32_t stride = 1u << amount;
            int n = amount == 2 ? case_bound(addr, w & 0xF, true) : -1;
            if (n < 0) n = unrolled_entries(addr, stride);
            if (n >= 0) {
                std::vector<uint32_t> cases;
                for (int k = 0; k <= n && local(addr + 8 + stride * uint32_t(k)); k++) {
                    cases.push_back(addr + 8 + stride * uint32_t(k));
                }
                switches_[addr] = cases;
                targets.insert(targets.end(), cases.begin(), cases.end());
            }
        }
        return !cond_always;
    }
    if ((w & 0x0C100000) == 0x04100000 && field(w, 15, 12) == 15) {
        // ldr pc, [pc, rM, lsl #2]: a table of absolute addresses after the default slot
        if ((w & 0x0FFFFFF0) == 0x079FF100) {
            int n = case_bound(addr, w & 0xF, false);
            if (n >= 0) {
                std::vector<uint32_t> cases;
                for (int k = 0; k <= n; k++) {
                    uint32_t slot = addr + 8 + 4 * uint32_t(k);
                    if (mod_.is_mutable(slot, 4)) {
                        cases.clear();
                        break;
                    }
                    auto t = mod_.word(slot);
                    if (!t || (*t & 3) != 0 || !local(*t)) {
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

int Routine2Cpp::thumb_case_bound(uint32_t seq_start, uint32_t dispatch_addr, uint32_t rm) const {
    if (rm >= 8) return -1;
    auto h_at = [&](uint32_t a) -> std::optional<uint16_t> {
        return local(a) ? mod_.peek_half(a) : std::nullopt;
    };
    auto cond_branch_target = [](uint32_t a, uint16_t h) -> uint32_t {
        return a + 4u + uint32_t(int32_t(int8_t(h & 0xFFu)) * 2);
    };
    auto uncond_branch_target = [](uint32_t a, uint16_t h) -> uint32_t {
        int32_t off = int32_t(uint32_t(h & 0x7FFu) << 21) >> 20;
        return a + 4u + uint32_t(off);
    };
    auto exits_dispatch = [&](uint32_t target) { return target < seq_start || target > dispatch_addr; };

    // Guard 1: "cmp rM, #bound; b<HI|GT|HS|GE> default" immediately before seq_start.
    if (seq_start >= 4) {
        auto h_br = h_at(seq_start - 2);
        auto h_cmp = h_at(seq_start - 4);
        if (h_br && h_cmp && (*h_br & 0xF000u) == 0xD000u && (*h_cmp & 0xFF00u) == (0x2800u | (rm << 8))) {
            uint32_t cond = field(*h_br, 11, 8);
            uint32_t bound = *h_cmp & 0xFFu;
            if (cond < 0xE && exits_dispatch(cond_branch_target(seq_start - 2, *h_br))) {
                if (cond == 0x8 || cond == 0xC) return int(bound);
                if ((cond == 0x2 || cond == 0xA) && bound > 0) return int(bound - 1);
            }
        }
    }
    // Guard 2: "cmp rM, #bound; b<LS|LE|LO|LT> seq_start; b default".
    if (seq_start >= 6) {
        auto h_bdef = h_at(seq_start - 2);
        auto h_br = h_at(seq_start - 4);
        auto h_cmp = h_at(seq_start - 6);
        if (h_bdef && h_br && h_cmp && (*h_bdef & 0xF800u) == 0xE000u &&
            (*h_br & 0xF000u) == 0xD000u && (*h_cmp & 0xFF00u) == (0x2800u | (rm << 8))) {
            uint32_t cond = field(*h_br, 11, 8);
            uint32_t bound = *h_cmp & 0xFFu;
            if (cond < 0xE && cond_branch_target(seq_start - 4, *h_br) == seq_start &&
                exits_dispatch(uncond_branch_target(seq_start - 2, *h_bdef))) {
                if (cond == 0x9 || cond == 0xD) return int(bound);
                if ((cond == 0x3 || cond == 0xB) && bound > 0) return int(bound - 1);
            }
        }
    }
    // Guard 3 (CodeWarrior signed range split):
    //   cmp rA, #hi; b<GT|GE|HI|HS> default; [mov rM, rA;] sub rM, #lo; bmi default
    //   (or sub rM, rA, #imm3; bmi default).
    if (seq_start >= 8) {
        auto h_bmi = h_at(seq_start - 2);
        auto h_sub = h_at(seq_start - 4);
        if (h_bmi && h_sub && (*h_bmi & 0xFF00u) == 0xD400u &&
            exits_dispatch(cond_branch_target(seq_start - 2, *h_bmi))) {
            uint32_t src_reg = rm;
            uint32_t lo = 0;
            uint32_t hi_br_addr = 0;
            bool matched_sub = false;
            if ((*h_sub & 0xFF00u) == (0x3800u | (rm << 8))) {  // sub rM, #imm8
                lo = *h_sub & 0xFFu;
                matched_sub = true;
                hi_br_addr = seq_start - 6;
                if (seq_start >= 10) {
                    if (auto h_mov = h_at(seq_start - 6); h_mov && (*h_mov & 0xFFC7u) == (0x1C00u | rm)) {
                        src_reg = field(*h_mov, 5, 3);
                        hi_br_addr = seq_start - 8;
                    }
                }
            } else if ((*h_sub & 0xFE07u) == (0x1E00u | rm)) {  // sub rM, rA, #imm3
                src_reg = field(*h_sub, 5, 3);
                lo = field(*h_sub, 8, 6);
                matched_sub = true;
                hi_br_addr = seq_start - 6;
            }
            if (matched_sub && hi_br_addr >= 2) {
                auto h_hi_br = h_at(hi_br_addr);
                auto h_hi_cmp = h_at(hi_br_addr - 2);
                if (h_hi_br && h_hi_cmp && (*h_hi_br & 0xF000u) == 0xD000u &&
                    (*h_hi_cmp & 0xFF00u) == (0x2800u | (src_reg << 8))) {
                    uint32_t cond = field(*h_hi_br, 11, 8);
                    uint32_t hi = *h_hi_cmp & 0xFFu;
                    if (cond < 0xE && exits_dispatch(cond_branch_target(hi_br_addr, *h_hi_br))) {
                        int hi_inc = -1;
                        if (cond == 0x8 || cond == 0xC) hi_inc = int(hi);
                        else if ((cond == 0x2 || cond == 0xA) && hi > 0) hi_inc = int(hi - 1);
                        if (hi_inc >= int(lo)) return hi_inc - int(lo);
                    }
                }
            }
        }
    }
    return -1;
}

bool Routine2Cpp::thumb_switch(uint32_t addr, uint32_t rm, std::vector<uint32_t>& targets) {
    if (rm >= 8) return false;
    auto h_at = [&](uint32_t a) -> std::optional<uint16_t> {
        return local(a) ? mod_.peek_half(a) : std::nullopt;
    };
    const uint16_t kAddSelf = uint16_t(0x1800u | (rm << 6) | (rm << 3) | rm);
    const uint16_t kLsl1 = uint16_t(0x0040u | (rm << 3) | rm);
    const uint16_t kAddPc = uint16_t(0x4478u | rm);
    const uint16_t kLsl16 = uint16_t(0x0400u | (rm << 3) | rm);
    const uint16_t kAsr16 = uint16_t(0x1400u | (rm << 3) | rm);
    const uint16_t kLsl24 = uint16_t(0x0600u | (rm << 3) | rm);
    const uint16_t kAsr24 = uint16_t(0x1600u | (rm << 3) | rm);
    const uint16_t kLdrhMask = 0xF83Fu, kLdrhVal = uint16_t(0x8800u | (rm << 3) | rm);
    const uint16_t kLdrbMask = 0xF83Fu, kLdrbVal = uint16_t(0x7800u | (rm << 3) | rm);
    auto is_double = [&](uint16_t h) { return h == kAddSelf || h == kLsl1; };

    enum class Form { None, OffsetTable, BranchTable } form = Form::None;
    uint32_t seq_start = 0;
    uint32_t table_base = 0;
    uint32_t entry_bytes = 0;
    bool signed_off = false;

    // Pattern 1 (CodeWarrior ARM9 standard):
    //   add/lsl rM; add rM, pc; ldrh rM, [rM, #imm]; lsl #16; asr #16; add pc, rM
    if (addr >= 10) {
        auto h1 = h_at(addr - 2), h2 = h_at(addr - 4), h3 = h_at(addr - 6), h4 = h_at(addr - 8), h5 = h_at(addr - 10);
        if (h1 && h2 && h3 && h4 && h5 && *h1 == kAsr16 && *h2 == kLsl16 &&
            (*h3 & kLdrhMask) == kLdrhVal && *h4 == kAddPc && is_double(*h5)) {
            form = Form::OffsetTable;
            seq_start = addr - 10;
            table_base = (addr - 8u + 4u) + field(*h3, 10, 6) * 2u;
            entry_bytes = 2;
            signed_off = true;
        }
    }
    // Pattern 2 (Unsigned halfword offset table):
    //   add/lsl rM; add rM, pc; ldrh rM, [rM, #imm]; add pc, rM
    if (form == Form::None && addr >= 6) {
        auto h1 = h_at(addr - 2), h2 = h_at(addr - 4), h3 = h_at(addr - 6);
        if (h1 && h2 && h3 && (*h1 & kLdrhMask) == kLdrhVal && *h2 == kAddPc && is_double(*h3)) {
            form = Form::OffsetTable;
            seq_start = addr - 6;
            table_base = (addr - 4u + 4u) + field(*h1, 10, 6) * 2u;
            entry_bytes = 2;
            signed_off = false;
        }
    }
    // Pattern 3a (Signed byte offset table):
    //   add rM, pc; ldrb rM, [rM, #imm]; lsl #24; asr #24; add pc, rM
    if (form == Form::None && addr >= 8) {
        auto h1 = h_at(addr - 2), h2 = h_at(addr - 4), h3 = h_at(addr - 6), h4 = h_at(addr - 8);
        if (h1 && h2 && h3 && h4 && *h1 == kAsr24 && *h2 == kLsl24 &&
            (*h3 & kLdrbMask) == kLdrbVal && *h4 == kAddPc) {
            form = Form::OffsetTable;
            seq_start = addr - 8;
            table_base = (addr - 8u + 4u) + field(*h3, 10, 6);
            entry_bytes = 1;
            signed_off = true;
        }
    }
    // Pattern 3b (Unsigned byte offset table):
    //   add rM, pc; ldrb rM, [rM, #imm]; add pc, rM
    if (form == Form::None && addr >= 4) {
        auto h1 = h_at(addr - 2), h2 = h_at(addr - 4);
        if (h1 && h2 && (*h1 & kLdrbMask) == kLdrbVal && *h2 == kAddPc) {
            form = Form::OffsetTable;
            seq_start = addr - 4;
            table_base = (addr - 4u + 4u) + field(*h1, 10, 6);
            entry_bytes = 1;
            signed_off = false;
        }
    }
    // Pattern 4 (GCC Thumb inline branch table):
    //   add/lsl rM; add pc, rM; nop; b case0; b case1; ...
    if (form == Form::None && addr >= 2) {
        auto h1 = h_at(addr - 2);
        if (h1 && is_double(*h1)) {
            form = Form::BranchTable;
            seq_start = addr - 2;
        }
    }
    if (form == Form::None) return false;

    int max_case = thumb_case_bound(seq_start, addr, rm);
    if (max_case < 0 || max_case >= 256) return false;

    std::set<uint32_t> uniq;
    if (form == Form::OffsetTable) {
        const uint32_t table_size = uint32_t(max_case + 1) * entry_bytes;
        if (!mod_.holds(table_base, table_size) || mod_.is_mutable(table_base, table_size)) return false;
        const uint32_t table_end = table_base + table_size;
        for (int k = 0; k <= max_case; k++) {
            const uint32_t slot = table_base + uint32_t(k) * entry_bytes;
            int32_t off = 0;
            if (entry_bytes == 2) {
                auto v = mod_.peek_half(slot);
                if (!v) return false;
                off = signed_off ? int32_t(int16_t(*v)) : int32_t(*v);
            } else {
                uint8_t v = mod_.bytes[slot - mod_.base];
                off = signed_off ? int32_t(int8_t(v)) : int32_t(v);
            }
            const uint32_t t = (addr + 4u + uint32_t(off)) & ~1u;
            if ((uint32_t(off) & 1u) != 0 || !local(t) || !mod_.holds(t, 2)) return false;
            if (t >= table_base && t < table_end) return false;
            uniq.insert(t);
        }
        // Only record table bytes in code_spans after every entry passes validation.
        for (int k = 0; k <= max_case; k++) {
            const uint32_t slot = table_base + uint32_t(k) * entry_bytes;
            if (entry_bytes == 2) (void)mod_.half(slot);
            else (void)mod_.byte(slot);
        }
    } else {
        for (int k = 0; k <= max_case; k++) {
            const uint32_t slot = addr + 4u + 2u * uint32_t(k);
            if (!local(slot) || mod_.is_mutable(slot, 2)) return false;
            auto h = mod_.peek_half(slot);
            if (!h) return false;
            const bool is_slot = (*h & 0xF800u) == 0xE000u || (*h & 0xFF00u) == 0xBD00u || *h == 0x4770u;
            if (!is_slot) return false;
            uniq.insert(slot);
        }
    }
    if (uniq.empty()) return false;
    std::vector<uint32_t> cases(uniq.begin(), uniq.end());
    thumb_switches_[addr] = cases;
    targets.insert(targets.end(), cases.begin(), cases.end());
    return true;
}

bool Routine2Cpp::is_code_pc_reference(const Insn& i, uint32_t v) const {
    if (!local(v) || (v & 3u) != 0 || mod_.is_mutable(v, 4)) return false;
    auto target_word = mod_.peek_word(v);
    if (!target_word) return false;
    if (decode_arm(v, *target_word).kind == Kind::Undefined) return false;
    // Reject obvious data/table pointer computations ("sub r5, pc, #off; ldr ..., [r5, ...]"
    // or two-step PC-relative calculations "add r4, pc, #lo; add r4, r4, #hi").
    for (uint32_t step = 1; step <= 2; step++) {
        uint32_t a = i.addr + 4u * step;
        if (!local(a)) break;
        auto nw = mod_.peek_word(a);
        if (!nw) break;
        Insn nx = decode_arm(a, *nw);
        if (nx.kind == Kind::Load || nx.kind == Kind::Store || nx.kind == Kind::LoadMulti ||
            nx.kind == Kind::StoreMulti || nx.kind == Kind::Swap) {
            if (nx.rn.n == i.rd.n) return false;
            if (nx.kind == Kind::Load && nx.rd.n == i.rd.n) break;
        } else if (nx.kind == Kind::Alu) {
            if (!compare(nx.op) && nx.rd.n == i.rd.n) {
                if ((nx.op == ADD || nx.op == SUB) && nx.rn.n == i.rd.n) return false;
                break;
            }
            if (!compare(nx.op) && nx.rd.n == 15) break;
        } else if (nx.kind == Kind::Branch || nx.kind == Kind::BranchReg || nx.kind == Kind::Undefined) {
            break;
        }
    }
    return true;
}

bool Routine2Cpp::flow_thumb(const Insn& i, std::vector<uint32_t>& targets) {
    if (i.kind == Kind::Undefined) return false;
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
    if ((h & 0xFF80) == 0x4700) return manual_call(i.addr);                    // bx
    if ((h & 0xFC87) == 0x4487 && field(h, 9, 8) != 1) {                      // add/mov pc, rM
        if (field(h, 9, 8) == 2) return manual_call(i.addr);                  // mov pc, rM
        thumb_switch(i.addr, field(h, 6, 3), targets);                        // add pc, rM
        return false;
    }
    if ((h & 0xFF00) == 0xBD00) return false;                                 // pop {.., pc}
    return true;
}

bool Routine2Cpp::flow(const Insn& i, std::vector<uint32_t>& targets) {
    const bool falls = rt_.thumb ? flow_thumb(i, targets) : flow_arm(i, targets);
    if (blob_) blob_flow(i, targets);
    return falls;
}

// --- whole blobs --------------------------------------------------------------
//
// The Mobiclip decoder jumps through tables of offsets ("sub r5, pc, #k; ldr r6, [r5, r1, lsl #2];
// add pc, r5, r6") and calls by putting any address in lr. No part of it is a routine of its own,
// so all of it is one function: a jump to a computed address sets `bt` and goes to the dispatcher
// at the end, a switch over the places such a jump may reach. An address the search below missed
// is not an error: blob_interpret() goes on from there, instruction by instruction, and says so.
// The function ends where the interpreter would, at the address lr held on entry, and lets time
// advance at the same jumps, so that the game sees the same thing either way.

void Routine2Cpp::blob_flow(const Insn& i, std::vector<uint32_t>& targets) {
    constexpr uint32_t kMaxTable = 256;
    auto land = [&](uint32_t a) {
        if (!local(a) || (a & 3) != 0) return false;
        landings_.insert(a);
        targets.push_back(a);
        return true;
    };
    if (i.kind == Kind::Branch && i.link) {
        if (!i.to_thumb && local(i.target)) targets.push_back(i.target);
        land(i.ret);
        return;
    }
    if (i.kind == Kind::BranchReg && i.link) {
        land(i.ret);
        return;
    }
    if (i.kind != Kind::Alu || i.rd.n == 15 || compare(i.op)) return;
    if (i.op == MOV && !i.operand.is_imm && !i.operand.by_reg && i.operand.rm.n == 15) {
        land(i.addr + 8);  // mov lr, pc
        return;
    }
    if (i.rn.n != 15 || !i.operand.is_imm || (i.op != ADD && i.op != SUB)) return;
    // A place in the blob: code, a table of offsets from itself, or, with the "add rD, rD, #hi"
    // that may follow, the lower half of one of those.
    auto place = [&](uint32_t base) {
        for (uint32_t k = 0; k < kMaxTable; k++) {
            auto offset = mod_.peek_word(base + 4 * k);
            if (!offset || (*offset & 3) != 0 || !local(base + *offset)) break;
            land(base + *offset);
        }
        auto word = local(base) && (base & 3) == 0 ? mod_.peek_word(base) : std::nullopt;
        if (word && decode_arm(base, *word).kind != Kind::Undefined) land(base);
    };
    const uint32_t v = i.op == ADD ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
    place(v);
    for (uint32_t a = i.addr + 4; a <= i.addr + 8 && local(a); a += 4) {
        const Insn next = decode_arm(a, mod_.peek_word(a).value_or(0));
        if (next.kind != Kind::Alu || next.rd.n != i.rd.n || next.rn.n != i.rd.n || !next.operand.is_imm) continue;
        if (next.op == ADD) place(v + next.operand.imm);
        if (next.op == SUB) place(v - next.operand.imm);
    }
}

// What a whole blob leaves to the interpreter: nothing of the kind is in the decoder.
bool Routine2Cpp::blob_steps_aside(const Insn& i) const {
    switch (i.kind) {
        case Kind::Undefined: case Kind::Swi: case Kind::Mcr: case Kind::Mrc: case Kind::Mrs: case Kind::Msr:
            return true;
        case Kind::LoadMulti: case Kind::StoreMulti:
            return i.user;
        case Kind::Alu:
            return i.rd.n == 15 && i.s && !compare(i.op);
        case Kind::Branch:
            return i.to_thumb;
        default:
            return false;
    }
}

// A jump to a computed address, bit 0 as it is (set, it asks for Thumb).
std::string Routine2Cpp::leap(const std::string& target) const {
    return fmt("bt = {}; bfrom = {}; goto DISPATCH;", target, hex(here_));
}

std::string Routine2Cpp::blob_head() const {
    return "    NTR_BLOB_IN(c, g);\n    const uint32_t stop = c.r[14];\n    uint32_t bt, bfrom;\n" +
           fmt("    if ((stop & ~1u) - {} < {}) {{ NTR_BLOB_OUT(c, g); blob_interpret(g, {}, stop); return; }}\n",
               hex(rt_.addr), hex(rt_.end - rt_.addr), hex(rt_.addr));
}

std::string Routine2Cpp::blob_tail() const {
    std::string s = "DISPATCH:;\n"
                    "    if (bt & 1u) [[unlikely]] {\n"
                    "        NTR_BLOB_OUT(c, g);\n"
                    "        if (bt == stop) return;\n"
                    "        unhandled(g, bfrom, \"code blob: switch to Thumb\");\n"
                    "    }\n"
                    "    bt &= ~3u;\n"
                    "    if (bt == (stop & ~1u)) { NTR_BLOB_OUT(c, g); return; }\n"
                    "    if (bt <= bfrom) NTR_BLOB_POLL(c, g);\n";
    s += fmt("    switch ((bt - {}) >> 2) {{\n", hex(rt_.addr));
    for (uint32_t a : landings_) {
        if (steps_.count(a)) s += fmt("    case {}: goto {};\n", (a - rt_.addr) >> 2, label(a));
    }
    return s + "    [[unlikely]] default: NTR_BLOB_OUT(c, g); blob_interpret(g, bt, stop); return;\n    }\n";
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
    return fmt("unhandled(c, {}, \"{}\");", hex(addr), why);
}

void Routine2Cpp::record_issue(const std::string& kind, const std::string& target_mod, uint32_t target,
                               const std::string& detail) {
    if (!verify_) return;
    tally_.cfg_issues.push_back(CfgIssue{mod_.name, here_, target_mod, target, kind, detail});
}

std::string Routine2Cpp::callee_symbol(uint32_t target, bool thumb) {
    auto [owner, callee] = img_.callee(mod_, target);
    if (callee) {
        // CFG-06: require caller's target ISA mode to match the resolved routine's Thumb mode.
        if (callee->thumb != thumb) {
            record_issue("thumb_mismatch", owner->name, target,
                         fmt("expected {} target but {} is {}", thumb ? "thumb" : "arm", callee->name,
                             callee->thumb ? "thumb" : "arm"));
            return {};
        }
        return symbol(*owner, *callee);
    }
    if (owner) tally_.missing_entries.insert({owner->name, target | (thumb ? 1u : 0u)});
    return {};
}

std::string Routine2Cpp::go(uint32_t target, bool thumb) {
    if (blob_) {
        if (thumb || !local(target) || !steps_.count(target)) return "{ " + leap(hex(target | (thumb ? 1u : 0u))) + " }";
        if (target <= here_) return fmt("{{ NTR_BLOB_POLL(c, g); goto {}; }}", label(target));
        return fmt("goto {};", label(target));
    }
    if (thumb == rt_.thumb && local(target) && steps_.count(target)) {
        // A backward branch closes a loop: let the runtime advance time.
        if (target <= here_) return fmt("{{ if (--c.budget < 0) [[unlikely]] poll(c); goto {}; }}", label(target));
        return fmt("goto {};", label(target));
    }
    std::string sym = callee_symbol(target, thumb);
    if (!sym.empty()) return fmt("{{ {}(c); return; }}", sym);
    return fmt("{{ call_indirect(c, {}); return; }}", hex(target | (thumb ? 1u : 0u)));
}

std::string Routine2Cpp::call(uint32_t target, bool thumb, uint32_t ret) {
    if (blob_) return fmt("{{ c.r[14] = {}; {} }}", hex(ret), go(target, thumb));
    std::string sym = callee_symbol(target, thumb);
    if (!sym.empty()) return fmt("{{ c.r[14] = {}; {}(c); }}", hex(ret), sym);
    return fmt("{{ c.r[14] = {}; call_indirect(c, {}); }}", hex(ret), hex(target | (thumb ? 1u : 0u)));
}

std::string Routine2Cpp::emit_switch(uint32_t addr, uint32_t index) const {
    std::string s = fmt("{{ switch (c.r[{}]) {{", index);
    const auto& cases = switches_.at(addr);
    for (size_t k = 0; k < cases.size(); k++) s += fmt(" case {}: goto {};", k, label(cases[k]));
    return s + fmt(" [[unlikely]] default: unhandled(c, {}, \"switch index out of range\"); }} }}", hex(addr));
}

std::string Routine2Cpp::emit_thumb_switch(uint32_t addr, const Reg& rm) const {
    std::string s = fmt("{{ uint32_t t = ({} + {}) & ~1u; switch (t) {{", hex(addr + 4u), r(rm));
    for (uint32_t target : thumb_switches_.at(addr)) {
        if (target <= addr) {
            s += fmt(" case {}: {{ if (--c.budget < 0) [[unlikely]] poll(c); goto {}; }}", hex(target), label(target));
        } else {
            s += fmt(" case {}: goto {};", hex(target), label(target));
        }
    }
    return s + " [[unlikely]] default: call_indirect(c, t | 1u); return; } }";
}

// Shifter operand; `carry` receives the shifter carry-out expression when one is wanted and
// the shift produces one (register shifts update c.c themselves through the *_c helpers).
std::string Routine2Cpp::emit_operand(const Operand& o, bool want_carry, std::string& carry) const {
    carry.clear();
    if (o.is_imm) {
        if (want_carry && o.imm_rotated) carry = fmt("{}u", o.imm >> 31);
        return hex(o.imm);
    }
    std::string v = r(o.rm);
    if (o.by_reg) {
        static constexpr const char* kFn[4] = {"lsl_reg", "lsr_reg", "asr_reg", "ror_reg"};
        return want_carry ? fmt("{}_c(c, {}, {})", kFn[o.shift], v, r(o.rs))
                          : fmt("{}({}, {})", kFn[o.shift], v, r(o.rs));
    }
    uint32_t n = o.amount;
    switch (o.shift) {
        case 0:
            if (want_carry && n) carry = fmt("(({} >> {}) & 1)", v, 32 - n);
            return n ? fmt("({} << {})", v, n) : v;
        case 1:
            if (want_carry) carry = n ? fmt("(({} >> {}) & 1)", v, n - 1) : fmt("({} >> 31)", v);
            return n ? fmt("({} >> {})", v, n) : "0u";
        case 2:
            if (want_carry) carry = n ? fmt("(({} >> {}) & 1)", v, n - 1) : fmt("({} >> 31)", v);
            return fmt("uint32_t(int32_t({}) >> {})", v, n ? n : 31);
        default:
            if (want_carry) carry = n ? fmt("(({} >> {}) & 1)", v, n - 1) : fmt("({} & 1)", v);
            return n ? fmt("ror32({}, {})", v, n) : fmt("((c.c << 31) | ({} >> 1))", v);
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
    if (!i.thumb && rd == 15 && !test && !blob_) {
        if (!i.s && switches_.count(i.addr)) return emit_switch(i.addr, i.raw & 0xF);
        if (!i.s && op == MOV && (i.raw & 0x02000FFF) == 0x0000000E) return "return;";  // mov pc, lr
        if (manual_call(i.addr)) return fmt("{{ call_indirect(c, c.r[{}]); }}", i.raw & 0xF);
    }
    if (!i.thumb && i.rn.n == 15 && i.operand.is_imm && !i.s && (op == ADD || op == SUB) && rd != 15) {
        uint32_t v = op == ADD ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
        if (is_code_pc_reference(i, v)) tally_.pc_references.insert({mod_.name, v});
    }
    // ARMv5 exception return (Rd==15, S==1): copies SPSR -> CPSR atomically without updating NZCV.
    const bool exc_ret = !test && rd == 15 && i.s;
    const bool flags = (!exc_ret && i.s) || test;
    std::string carry;
    // The shifter carry updates CPSR.C only for flag-setting logical operations.
    std::string b = emit_operand(i.operand, !exc_ret && i.s && logical(op), carry);
    std::string a = r(i.rn);
    std::string res;
    switch (op) {
        case AND: case TST: res = a + " & b"; break;
        case EOR: case TEQ: res = a + " ^ b"; break;
        case SUB: case CMP: res = flags ? fmt("sub_flags(c, {}, b)", a) : a + " - b"; break;
        case RSB: res = flags ? fmt("sub_flags(c, b, {})", a) : "b - " + a; break;
        case ADD: case CMN: res = flags ? fmt("add_flags(c, {}, b)", a) : a + " + b"; break;
        case ADC: res = flags ? fmt("add_flags(c, {}, b, c.c)", a) : a + " + b + c.c"; break;
        case SBC: res = flags ? fmt("sub_flags(c, {}, b, c.c)", a) : a + " - b - (c.c ^ 1)"; break;
        case RSC: res = flags ? fmt("sub_flags(c, b, {}, c.c)", a) : "b - " + a + " - (c.c ^ 1)"; break;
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
    else if (rd != 15) o += fmt(" c.r[{}] = res;", rd);
    else if (exc_ret) {
        const bool is_movs_pc_lr = op == MOV && (i.raw & 0x02000FFF) == 0x0000000E;
        o += " exception_return(c); c.r[15] = c.thumb ? (res & ~1u) : (res & ~3u);";
        if (is_movs_pc_lr) o += " return;";
        else o += " " + jump("c.thumb ? (c.r[15] | 1u) : c.r[15]");
    }
    else o += " " + jump("res & ~3u");
    return o + " }";
}

std::string Routine2Cpp::emit_load(const Insn& i) {
    // ARM "ldr rD, [pc, #imm]": bake in the literal only when it lies in non-mutable storage.
    if (!i.thumb && i.width == 4 && i.rotate && i.rn.n == 15 && i.pre && !i.writeback && i.operand.is_imm) {
        uint32_t at = i.up ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
        if ((at & 3) == 0 && !mod_.is_mutable(at, 4)) {
            auto v = mod_.word(at);
            if (v) {
                if (i.rd.n == 15) return go(*v & ~1u, *v & 1);
                return fmt("c.r[{}] = {};", i.rd.n, hex(*v));
            }
        }
    }
    if (!i.thumb && !blob_ && i.rn.n == 15 && i.rd.n == 15 && switches_.count(i.addr)) return emit_switch(i.addr, i.raw & 0xF);
    char sign = i.up ? '+' : '-';
    std::string o = fmt("{{ uint32_t base = {}; uint32_t off = {};", r(i.rn), emit_offset(i.operand));
    o += i.pre ? fmt(" uint32_t a = base {} off;", sign) : " uint32_t a = base;";
    std::string wb;
    if ((i.writeback || !i.pre) && i.rn.n != 15) {
        wb = i.pre ? fmt(" c.r[{}] = a;", i.rn.n) : fmt(" c.r[{}] = base {} off;", i.rn.n, sign);
    }
    if (i.width == 8) {
        return o + " uint32_t v0 = rd32(a), v1 = rd32(a + 4);" + wb +
               fmt(" c.r[{}] = v0; c.r[{}] = v1; }}", i.rd.n, i.rd.n + 1);
    }
    std::string value;
    if (i.width == 4) value = i.rotate ? "ldr32(a)" : "rd32(a)";
    else if (i.width == 2) value = i.sign ? "uint32_t(int32_t(int16_t(rd16(a))))" : "rd16(a)";
    else value = i.sign ? "uint32_t(int32_t(int8_t(rd8(a))))" : "rd8(a)";
    o += " uint32_t v = " + value + ";" + wb;
    if (i.rd.n == 15) o += (!blob_ && i.rn.n == 13 && !i.pre && i.up && keeps_lr_) ? " (void)v; return;" : " " + jump("v");
    else o += fmt(" c.r[{}] = v;", i.rd.n);
    return o + " }";
}

std::string Routine2Cpp::emit_store(const Insn& i) {
    char sign = i.up ? '+' : '-';
    std::string o = fmt("{{ uint32_t base = {}; uint32_t off = {};", r(i.rn), emit_offset(i.operand));
    o += i.pre ? fmt(" uint32_t a = base {} off;", sign) : " uint32_t a = base;";
    if (i.width == 8) o += fmt(" wr32(a, c.r[{}]); wr32(a + 4, c.r[{}]);", i.rd.n, i.rd.n + 1);
    else if (i.width == 4) o += fmt(" wr32(a, {});", r(i.data));
    else if (i.width == 2) o += fmt(" wr16(a, uint16_t({}));", r(i.data));
    else o += fmt(" wr8(a, uint8_t({}));", r(i.data));
    if ((i.writeback || !i.pre) && i.rn.n != 15) {
        o += i.pre ? fmt(" c.r[{}] = a;", i.rn.n) : fmt(" c.r[{}] = base {} off;", i.rn.n, sign);
    }
    return o + " }";
}

std::string Routine2Cpp::emit_multi(const Insn& i) {
    uint32_t count = uint32_t(std::popcount(i.list));
    std::string first = i.up ? (i.pre ? "base + 4" : "base")
                             : fmt("base - {}", i.pre ? 4 * count : 4 * count - 4);
    std::string wb = i.writeback ? fmt(" c.r[{}] = base {} {};", i.rn.n, i.up ? '+' : '-', 4 * count) : "";
    // User-bank LDM(2)/STM(2): base register (and any writeback) uses the current mode,
    // while r13/r14 transfer through the User/System bank (mode 0x1F).
    const bool user_bank = i.user && (i.kind == Kind::StoreMulti || !(i.list & 0x8000)) && (i.list & 0x6000);
    std::string o = fmt("{{ uint32_t base = c.r[{}]; uint32_t a = {};", i.rn.n, first);
    if (i.kind == Kind::StoreMulti) {
        if (user_bank) o += " uint32_t sm = c.mode; bool sw = sm != 0x10u && sm != 0x1Fu; if (sw) cpsr_write(c, 0x1Fu, 0x1Fu);";
        for (uint32_t k = 0; k < 16; k++) {
            if (!(i.list >> k & 1)) continue;
            Reg g{uint8_t(k), k == 15 ? i.data.pcv : 0};
            o += fmt(" wr32(a, {}); a += 4;", r(g));
        }
        if (user_bank) o += " if (sw) cpsr_write(c, sm, 0x1Fu);";
        return o + wb + " }";
    }
    o += wb;
    if (user_bank) o += " uint32_t sm = c.mode; bool sw = sm != 0x10u && sm != 0x1Fu; if (sw) cpsr_write(c, 0x1Fu, 0x1Fu);";
    for (uint32_t k = 0; k < 16; k++) {
        if (!(i.list >> k & 1)) continue;
        o += k == 15 ? " uint32_t pc = rd32(a); a += 4;" : fmt(" c.r[{}] = rd32(a); a += 4;", k);
    }
    if (user_bank) o += " if (sw) cpsr_write(c, sm, 0x1Fu);";
    if (i.list & 0x8000) {
        if (i.user) {
            o += " exception_return(c); c.r[15] = c.thumb ? (pc & ~1u) : (pc & ~3u);";
            if (i.rn.n == 13 && (keeps_lr_ || i.list != 0x8000)) o += " return;";
            else o += " " + jump("c.thumb ? (c.r[15] | 1u) : c.r[15]");
        } else if (!blob_ && i.rn.n == 13 && (keeps_lr_ || i.list != 0x8000)) {
            o += " (void)pc; return;";
        } else {
            o += " " + jump("pc");
        }
    }
    return o + " }";
}

std::string Routine2Cpp::emit_dsp(const Insn& i) const {
    auto half = [](uint32_t n, bool top) {
        return top ? fmt("int32_t(int16_t(c.r[{}] >> 16))", n) : fmt("int32_t(int16_t(c.r[{}]))", n);
    };
    std::string x = half(i.rm.n, i.op & 1), y = half(i.rs.n, i.op & 2);
    uint32_t d = i.rd.n, n = i.rn.n, m = i.rm.n;
    switch (i.kind) {
        case Kind::SmlaXY:
            return fmt("{{ int64_t s = int64_t({} * {}) + int32_t(c.r[{}]); if (s != int32_t(s)) [[unlikely]] c.q = 1; c.r[{}] = uint32_t(s); }}", x, y, n, d);
        case Kind::SmulwY:
            return fmt("c.r[{}] = uint32_t(int32_t((int64_t(int32_t(c.r[{}])) * {}) >> 16));", d, m, y);
        case Kind::SmlawY:
            return fmt("{{ int64_t s = ((int64_t(int32_t(c.r[{}])) * {}) >> 16) + int32_t(c.r[{}]); if (s != int32_t(s)) [[unlikely]] c.q = 1; c.r[{}] = uint32_t(s); }}", m, y, n, d);
        case Kind::SmlalXY:
            return fmt("{{ uint64_t acc = ((uint64_t(c.r[{0}]) << 32) | c.r[{1}]) + uint64_t(int64_t({2} * {3})); c.r[{1}] = uint32_t(acc); c.r[{0}] = uint32_t(acc >> 32); }}", d, n, x, y);
        default:
            return fmt("c.r[{}] = uint32_t({} * {});", d, x, y);
    }
}

std::string Routine2Cpp::emit(const Insn& i) {
    if (blob_ && blob_steps_aside(i)) {
        return fmt("{{ NTR_BLOB_OUT(c, g); blob_interpret(g, {}, stop); return; }}", hex(i.addr));
    }
    switch (i.kind) {
        case Kind::Alu:
            return emit_alu(i);
        case Kind::Mul: {
            std::string acc = i.accumulate ? fmt(" + c.r[{}]", i.rn.n) : "";
            return fmt("{{ uint32_t res = c.r[{}] * c.r[{}]{}; c.r[{}] = res;{} }}", i.rm.n, i.rs.n, acc, i.rd.n,
                               i.s ? " set_nz(c, res);" : "");
        }
        case Kind::MulLong: {
            std::string prod = i.sign ? fmt("uint64_t(int64_t(int32_t(c.r[{}])) * int32_t(c.r[{}]))", i.rm.n, i.rs.n)
                                      : fmt("uint64_t(c.r[{}]) * c.r[{}]", i.rm.n, i.rs.n);
            std::string acc = i.accumulate ? fmt(" + ((uint64_t(c.r[{}]) << 32) | c.r[{}])", i.rd.n, i.rn.n) : "";
            return fmt("{{ uint64_t p = {}{}; c.r[{}] = uint32_t(p); c.r[{}] = uint32_t(p >> 32);{} }}", prod, acc,
                               i.rn.n, i.rd.n, i.s ? " c.n = uint32_t(p >> 63); c.z = p == 0;" : "");
        }
        case Kind::SmlaXY: case Kind::SmulwY: case Kind::SmlawY: case Kind::SmlalXY: case Kind::SmulXY:
            return emit_dsp(i);
        case Kind::Clz:
            return fmt("c.r[{}] = clz32(c.r[{}]);", i.rd.n, i.rm.n);
        case Kind::Sat: {
            std::string m = r(i.rm.n), n = r(i.rn.n);
            std::string second = i.op & 2 ? fmt("qadd(c, {}, {})", n, n) : n;
            return fmt("c.r[{}] = {}(c, {}, {});", i.rd.n, i.op & 1 ? "qsub" : "qadd", m, second);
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
            std::string o = fmt("{{ uint32_t a = c.r[13]; c.r[13] = a + {};", 4 * count);
            for (uint32_t k = 0; k < 8; k++) {
                if (i.list >> k & 1) o += fmt(" c.r[{}] = rd32(a); a += 4;", k);
            }
            return o + " return; }";
        }
        case Kind::Swap:
            return i.width == 1
                ? fmt("{{ uint32_t a = c.r[{}]; uint32_t v = rd8(a); wr8(a, uint8_t(c.r[{}])); c.r[{}] = v; }}", i.rn.n, i.rm.n, i.rd.n)
                : fmt("{{ uint32_t a = c.r[{}]; uint32_t v = ldr32(a); wr32(a, c.r[{}]); c.r[{}] = v; }}", i.rn.n, i.rm.n, i.rd.n);
        case Kind::Branch:
            return i.link ? call(i.target, i.to_thumb, i.ret) : go(i.target, i.to_thumb);
        case Kind::BranchReg:
            if (i.link && blob_) return fmt("{{ uint32_t t = {}; c.r[14] = {}; {} }}", r(i.rm), hex(i.ret), jump("t"));
            if (i.link) return fmt("{{ uint32_t t = {}; c.r[14] = {}; call_indirect(c, t); }}", r(i.rm), hex(i.ret));
            if (blob_) return "{ " + jump(r(i.rm)) + " }";
            if (manual_call(i.addr)) return fmt("{{ call_indirect(c, {}); }}", r(i.rm));
            if (i.rm.n == 14) return i.thumb ? "return;" : "{ return; }";
            if (i.rm.n == 15 && i.rm.pcv) return go(i.rm.pcv, false);
            return "{ " + jump(r(i.rm)) + " }";
        case Kind::ThumbPcWrite: {
            if (i.absolute && i.rm.n == 14) return "return;";
            if (i.absolute && manual_call(i.addr)) return fmt("{{ call_indirect(c, {} | 1u); }}", r(i.rm));
            if (!i.absolute && thumb_switches_.count(i.addr)) return emit_thumb_switch(i.addr, i.rm);
            std::string t = i.absolute ? r(i.rm) : fmt("{} + {}", hex(i.addr + 4), r(i.rm));
            return fmt("{{ uint32_t t = {}; {} }}", t, jump("t | 1u"));
        }
        case Kind::Literal:
            return fmt("c.r[{}] = {};", i.rd.n, hex(i.value));
        case Kind::LoadAbs: {
            if (!mod_.is_mutable(i.value, 4)) {
                if (auto v = mod_.word(i.value)) return fmt("c.r[{}] = {};", i.rd.n, hex(*v));
            }
            return fmt("c.r[{}] = rd32({});", i.rd.n, hex(i.value));
        }
        case Kind::Mrs:
            return fmt("c.r[{}] = {}(c);", i.rd.n, i.spsr ? "spsr_read" : "cpsr_read");
        case Kind::Msr:
            return fmt("{}(c, {}, {});", i.spsr ? "spsr_write" : "cpsr_write",
                               i.operand.is_imm ? hex(i.operand.imm) : r(i.operand.rm.n), hex(i.value));
        case Kind::Swi:
            return fmt("swi(c, {});", i.value);
        case Kind::Mcr:
            return fmt("mcr(c, {}, {}, {}, {}, {}, {});", i.cp, i.op1, r(i.data), i.crn, i.crm, i.op2);
        case Kind::Mrc:
            if (i.rd.n == 15) {
                return fmt("{{ uint32_t v = mrc(c, {}, {}, {}, {}, {}); c.n = v >> 31; c.z = (v >> 30) & 1; c.c = (v >> 29) & 1; c.v = (v >> 28) & 1; }}",
                           i.cp, i.op1, i.crn, i.crm, i.op2);
            }
            return fmt("c.r[{}] = mrc(c, {}, {}, {}, {}, {});", i.rd.n, i.cp, i.op1, i.crn, i.crm, i.op2);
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
    std::string out = fmt("// {} ({})\n", rt_.name, rt_.thumb ? "thumb" : "arm");
    // The entry every caller uses: a native mod may hook it (NTR_HOOK_GATE, ntr/guest.h); with
    // no hook it costs one byte test, then runs the routine's own code ("body_").
    const std::string inner = (rt_.hook.empty() ? "body_" : "hle_") + sym;
    out += fmt("void {0}(ntr::Cpu& c) {{\n    NTR_HOOK_GATE({1}u, {2});\n    {2}(c);\n}}\n\n", sym, rt_.slot, inner);
    if (!rt_.hook.empty()) {
        // The hook gets the translated original, so it can wrap it rather than replace it.
        tally_.hooks.insert(rt_.hook);
        out += fmt("void {0}(ntr::Cpu& c) {{\n    ntr::hle_{1}(c, &orig_{2});\n}}\n\n", inner, rt_.hook, sym);
        sym = "orig_" + sym;
    } else {
        sym = inner;
    }
    if (blob_) {
        out += fmt("NTR_BLOB_CODE void {}(ntr::Cpu& g) {{\n    using namespace ntr;\n    NTR_ENTER({});\n", sym, hex(rt_.addr));
        out += blob_head();
    } else {
        out += fmt("void {}(ntr::Cpu& c) {{\n    using namespace ntr;\n    (void)c;\n    NTR_ENTER({});\n", sym, hex(rt_.addr));
    }
    if (rt_.end <= rt_.addr) return out + "    " + unhandled(rt_.addr, "entry outside any function") + "\n}\n\n";

    explore();
    tally_.switches_arm += switches_.size();
    tally_.switches_thumb += thumb_switches_.size();
    for (auto it = steps_.begin(); it != steps_.end(); ++it) {
        const auto& [addr, step] = *it;
        tally_.instructions++;
        here_ = addr;
        if (labels_.count(addr)) out += label(addr) + ":;\n";
        const Insn& i = step.insn;
        std::string code = emit(i);
        if (i.cond != 14) code = fmt("if ({}) {}", condition(i.cond), code);
        // Thumb BL/BLX instructions span 4 bytes (i.raw packs first | second << 16); the
        // comment shows the first halfword to keep Thumb disassembly columns uniform.
        out += rt_.thumb ? fmt("    /* {:08x}: {:04x} */ ", addr, i.raw & 0xFFFF)
                         : fmt("    /* {:08x}: {:08x} */ ", addr, i.raw);
        out += code + "\n";
        uint32_t next = addr + i.size;
        auto after = std::next(it);
        if (step.falls && (after == steps_.end() || after->first != next)) {
            if (blob_) {
                out += "    " + leap(hex(next)) + "\n";
            } else if (const Routine* n = mod_.routine_at(next); n && n->thumb == rt_.thumb) {
                out += fmt("    {}(c); return;\n", symbol(mod_, *n));
            } else {
                out += "    " + unhandled(next, "fell off function end") + "\n";
            }
        }
    }
    return out + (blob_ ? blob_tail() : "") + "}\n\n";
}

void Routine2Cpp::record_callee(uint32_t target, bool thumb) {
    auto [owner, callee] = img_.callee(mod_, target);
    if (callee) {
        if (callee->thumb != thumb) {
            record_issue("thumb_mismatch", owner->name, target,
                         fmt("expected {} target but {} is {}", thumb ? "thumb" : "arm", callee->name,
                             callee->thumb ? "thumb" : "arm"));
        }
        return;
    }
    if (owner) tally_.missing_entries.insert({owner->name, target | (thumb ? 1u : 0u)});
}

void Routine2Cpp::record_go(uint32_t target, bool thumb) {
    if (thumb == rt_.thumb && local(target) && steps_.count(target)) return;
    record_callee(target, thumb);
}

void Routine2Cpp::scan_step(const Insn& i) {
    if (blob_) return;  // it reaches everything else through the dispatcher
    switch (i.kind) {
        case Kind::Alu:
            if (!i.thumb && i.rn.n == 15 && i.operand.is_imm && !i.s && (i.op == ADD || i.op == SUB) && i.rd.n != 15) {
                uint32_t v = i.op == ADD ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
                if (is_code_pc_reference(i, v)) tally_.pc_references.insert({mod_.name, v});
            }
            return;
        case Kind::Load:
            if (!i.thumb && i.width == 4 && i.rotate && i.rn.n == 15 && i.pre && !i.writeback && i.operand.is_imm) {
                uint32_t at = i.up ? i.rn.pcv + i.operand.imm : i.rn.pcv - i.operand.imm;
                if ((at & 3) == 0 && !mod_.is_mutable(at, 4)) {
                    if (auto v = mod_.peek_word(at); v && i.rd.n == 15) record_go(*v & ~1u, *v & 1);
                }
            }
            return;
        case Kind::Branch:
            if (i.link) record_callee(i.target, i.to_thumb);
            else record_go(i.target, i.to_thumb);
            return;
        case Kind::BranchReg:
            if (!i.link && !manual_call(i.addr) && i.rm.n != 14 && i.rm.n == 15 && i.rm.pcv) {
                record_go(i.rm.pcv, false);
            }
            return;
        case Kind::Undefined:
            tally_.unhandled++;
            tally_.unhandled_kinds[i.why]++;
            return;
        default:
            return;
    }
}

void Routine2Cpp::verify_cfg() {
    const uint32_t align_mask = rt_.thumb ? 1u : 3u;
    const uint32_t min_size = rt_.thumb ? 2u : 4u;
    here_ = rt_.addr;
    if ((rt_.addr & align_mask) != 0) {
        record_issue("misaligned_entry", mod_.name, rt_.addr,
                     fmt("routine {} is misaligned for {} mode", rt_.name, rt_.thumb ? "thumb" : "arm"));
    }
    if (!mod_.holds(rt_.addr, min_size)) {
        record_issue("entry_out_of_module", mod_.name, rt_.addr,
                     fmt("routine {} lies outside module bytes", rt_.name));
    }
    for (const auto& [addr, step] : steps_) {
        here_ = addr;
        if (!local(addr) || !mod_.holds(addr, step.insn.size) || (addr & align_mask) != 0) {
            record_issue("step_out_of_range", mod_.name, addr,
                         fmt("decoded instruction in {} out of bounds or misaligned", rt_.name));
        }
        if (rt_.thumb && step.insn.size == 4 && (steps_.count(addr + 2u) || labels_.count(addr + 2u))) {
            record_issue("thumb_mid_bl_target", mod_.name, addr + 2u,
                         fmt("branch targets interior of 4-byte Thumb BL/BLX at {} in {}", hex(addr), rt_.name));
        }
    }
    for (uint32_t lbl : labels_) {
        here_ = rt_.addr;
        if (!local(lbl) || (lbl & align_mask) != 0 || !steps_.count(lbl)) {
            record_issue("dangling_label", mod_.name, lbl,
                         fmt("local label in {} is out of range or undecoded", rt_.name));
        }
    }
    auto check_switch = [&](const std::map<uint32_t, std::vector<uint32_t>>& map, const char* kind_name) {
        for (const auto& [sw_addr, cases] : map) {
            here_ = sw_addr;
            for (uint32_t t : cases) {
                if (!local(t) || (t & align_mask) != 0 || !steps_.count(t)) {
                    record_issue("switch_target_out_of_range", mod_.name, t,
                                 fmt("{} switch case in {} out of range or undecoded", kind_name, rt_.name));
                }
            }
        }
    };
    check_switch(switches_, "arm");
    check_switch(thumb_switches_, "thumb");
}

void Routine2Cpp::analyze(bool verify) {
    verify_ = verify;
    tally_.functions++;
    if (!rt_.hook.empty()) tally_.hooks.insert(rt_.hook);
    if (rt_.end <= rt_.addr) {
        here_ = rt_.addr;
        record_issue("entry_outside_function", mod_.name, rt_.addr,
                     fmt("entry {} has empty or inverted bounds", rt_.name));
        tally_.unhandled++;
        tally_.unhandled_kinds["entry outside any function"]++;
        return;
    }
    explore();
    tally_.switches_arm += switches_.size();
    tally_.switches_thumb += thumb_switches_.size();
    if (verify_) verify_cfg();
    for (auto it = steps_.begin(); it != steps_.end(); ++it) {
        const auto& [addr, step] = *it;
        tally_.instructions++;
        here_ = addr;
        scan_step(step.insn);
        uint32_t next = addr + step.insn.size;
        auto after = std::next(it);
        if (step.falls && !blob_ && (after == steps_.end() || after->first != next)) {
            const Routine* n = mod_.routine_at(next);
            if (n && n->thumb != rt_.thumb) {
                record_issue("thumb_mismatch", mod_.name, next,
                             fmt("fall-through from {} ({}) into {} ({})", rt_.name, rt_.thumb ? "thumb" : "arm",
                                 n->name, n->thumb ? "thumb" : "arm"));
                tally_.unhandled++;
                tally_.unhandled_kinds["fell off function end"]++;
            } else if (!n) {
                tally_.unhandled++;
                tally_.unhandled_kinds["fell off function end"]++;
            }
        }
    }
}

}  // namespace

void analyze(const Image& image, const Module& module, const Routine& routine, Tally& tally, bool verify) {
    Routine2Cpp(image, module, routine, tally).analyze(verify);
}

std::string translate(const Image& image, const Module& module, const Routine& routine, Tally& tally) {
    return Routine2Cpp(image, module, routine, tally).run();
}

}  // namespace xlat
