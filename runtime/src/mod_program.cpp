// The main program's data as changed by a mod (mod_program.h).
#include "mod_program.h"

#include <algorithm>
#include <cstdio>

#include <ntr/common.h>
#include <ntr/package.h>

namespace ntr {

namespace {

constexpr uint32_t kStartArea = 0x1000;  // secure area, start code, module parameters

bool is_function(const ModuleEntry& module, uint32_t address) {
    const FuncEntry* end = module.funcs + module.count;
    const FuncEntry* f = std::lower_bound(module.funcs, end, address,
                                          [](const FuncEntry& entry, uint32_t at) { return entry.addr < at; });
    return f != end && f->addr == address;
}

}  // namespace

bool mod_program_patch(const NitroProgram& original, const std::vector<uint8_t>& patch, const ModuleEntry* modules,
                       uint32_t module_count, std::vector<uint8_t>& image, std::string& error) {
    image.clear();
    const std::vector<uint8_t>& before = original.image;
    const ModuleEntry* main = nullptr;
    for (uint32_t i = 0; i < module_count; ++i) {
        if (std::string(modules[i].name) == "main") main = &modules[i];
    }
    if (before.empty() || !main) {
        error = std::string(": ") + L("could not read ") + "arm9.bin";
        return false;
    }
    // The sizes first: a hostile patch may ask for hundreds of megabytes.
    uint64_t source_size = 0, target_size = 0;
    if (patch.size() > kProgramPatchMaxSize || !bps_sizes(patch, source_size, target_size)) {
        error = std::string(": ") + L("not a valid BPS patch");
        return false;
    }
    if (source_size == before.size() && target_size != before.size()) {
        error = L(": the main program must keep its size");
        return false;
    }
    std::vector<uint8_t> after;
    if (!bps_apply(patch, before.data(), before.size(), after, error)) {
        error = ": " + error;
        return false;
    }

    const uint32_t ram = original.ram_address;
    const uint32_t size = uint32_t(before.size());
    uint32_t changed_at = size;  // the first byte that must stay the game's and does not
    const auto keep = [&](uint32_t begin, uint32_t end) {
        end = std::min(end, changed_at);
        for (uint32_t i = begin; i < end; ++i) {
            if (after[i] == before[i]) continue;
            changed_at = i;
            return;
        }
    };
    keep(0, kStartArea);
    keep(original.data_end, size);
    for (uint32_t r = 0; r < main->code_count; ++r) {
        const uint32_t begin = main->code[2 * r], end = main->code[2 * r + 1];
        if (begin >= ram && end > begin) keep(begin - ram, end - ram);
    }
    for (uint32_t at = 0; at + 4 <= changed_at; at += 4) {
        const uint32_t word = load32(&before[at]);
        if (word == 0 || load32(&after[at]) == word) continue;
        for (uint32_t i = 0; i < module_count; ++i) {
            if (!is_function(modules[i], word & ~1u)) continue;
            changed_at = at;
            break;
        }
    }
    if (changed_at < size) {
        char address[16];
        std::snprintf(address, sizeof address, "0x%08X", unsigned(ram + changed_at));
        error = std::string(L(" changes the game's code at ")) + address + L(" (only the main program's data can change)");
        return false;
    }
    store32(&after[original.packed_end_at], 0);  // nothing left for the start code to decompress
    image = std::move(after);
    return true;
}

}  // namespace ntr
