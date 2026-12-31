// The guest program as the translator sees it: the modules of the manifest (main binary,
// overlays), their bytes, and the functions found in them by tools/analyze.py.
//
// Manifest lines (tab separated):
//   module  <name> <base> <binary file>
//   section <start> <end> <kind>
//   func    <addr> <size> <arm|thumb> <name>
//   entry   <addr> <arm|thumb> <name>     an entry point inside another function
//   hle     <function name> <hook id>      the function is replaced by ntr::hle_<id>
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace xlat {

struct Routine {
    uint32_t addr = 0;
    uint32_t end = 0;        // first byte after the body this entry may run through
    bool thumb = false;
    bool inner = false;      // entry inside another routine (shares its body)
    std::string name;
    std::string hook;        // HLE hook id, or empty
    uint32_t slot = 0;       // index in the native mod hook table (ntr::g_mod_hook_flags)

    // A hooked code blob: hand-written ARM whose parts jump to each other through tables and return
    // addresses made by hand. It becomes one function (translate.cpp, "whole blobs"), not one per part.
    bool whole_blob() const { return !inner && !thumb && !hook.empty() && name.rfind("blob_", 0) == 0; }
};

struct Section {
    uint32_t start = 0;
    uint32_t end = 0;
    std::string kind;
};

class Module {
public:
    std::string name;
    uint32_t base = 0;
    std::vector<uint8_t> bytes;
    std::vector<Section> sections;
    std::vector<Routine> routines;  // kept sorted by address

    bool overlay() const { return name.size() > 2 && name.compare(0, 2, "ov") == 0; }
    bool holds(uint32_t addr, uint32_t n = 1) const {
        return addr >= base && addr - base <= bytes.size() && bytes.size() - (addr - base) >= n;
    }
    // True if [addr, addr + n) overlaps any mutable section ("data" or "bss").
    bool is_mutable(uint32_t addr, uint32_t n = 4) const;

    // Reads record the bytes the generated code is made from (see code_spans).
    std::optional<uint32_t> word(uint32_t addr) const;
    std::optional<uint16_t> half(uint32_t addr) const;
    std::optional<uint8_t> byte(uint32_t addr) const;
    // Non-recording reads for speculative analysis checks (do not expand code_spans).
    std::optional<uint32_t> peek_word(uint32_t addr) const;
    std::optional<uint16_t> peek_half(uint32_t addr) const;

    const Routine* routine_at(uint32_t addr) const;
    // Adds an inner entry at `addr` if some routine body encloses it. False when the
    // address already has an entry or lies outside every routine.
    bool add_inner_entry(uint32_t addr, bool thumb);
    void sort_routines();

    // Sorted, merged [start, end) spans: routine bodies and every byte read while translating.
    std::vector<std::pair<uint32_t, uint32_t>> code_spans() const;

private:
    void touch(uint32_t addr, uint32_t n) const;
    mutable std::vector<bool> used_;
};

class Image {
public:
    std::vector<Module> modules;

    static Image load(const std::string& manifest);

    // The routine a direct branch from `from` reaches: one of its own, or one of a module
    // that is always loaded. Overlays never call into other overlays directly.
    std::pair<const Module*, const Routine*> callee(const Module& from, uint32_t addr) const;
};

std::string symbol(const Module& m, const Routine& r);
std::string hex(uint32_t v);

}  // namespace xlat
