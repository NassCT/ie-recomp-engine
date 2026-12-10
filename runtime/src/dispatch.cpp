// Calls whose target is only known at run time, and which overlay occupies each part of
// main RAM (several overlays share addresses; only the loaded one may run there).
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include <ntr/registry.h>

#include "cpu_state.h"
#include "game.h"  // NTR_SCREEN_NAMES
#include "runtime.h"

namespace ntr {

namespace {

// "ov12" -> 12; the static modules (main, itcm...) -> -1.
int overlay_number(const ModuleEntry& m) { return std::strncmp(m.name, "ov", 2) == 0 ? std::atoi(m.name + 2) : -1; }

const FuncEntry* entry_at(const ModuleEntry& m, uint32_t addr) {
    const FuncEntry* end = m.funcs + m.count;
    const FuncEntry* it = std::lower_bound(m.funcs, end, addr, [](const FuncEntry& f, uint32_t a) { return f.addr < a; });
    return it != end && it->addr == addr ? it : nullptr;
}

// Overlays that stand for a screen worth naming in the session log (game_<game>.h).
const char* screen_name([[maybe_unused]] uint32_t overlay) {
#ifdef NTR_SCREEN_NAMES
    struct Named {
        uint32_t overlay;
        const char* name;
    };
    static constexpr Named kNames[] = {NTR_SCREEN_NAMES};
    for (const Named& n : kNames)
        if (n.overlay == overlay) return n.name;
#endif
    return nullptr;
}

std::set<uint32_t> active_overlays() {
    std::set<uint32_t> ids;
    for (uint16_t v : g_cpu_shadow.overlay_of_block) {
        if (v) ids.insert(v - 1u);
    }
    return ids;
}

}  // namespace

void overlay_set_active(uint32_t id, bool active) {
    for (uint32_t i = 0; i < kRecompModuleCount; i++) {
        const ModuleEntry& m = kRecompModules[i];
        if (overlay_number(m) != int(id)) continue;
        const uint16_t mark = active ? uint16_t(id + 1) : uint16_t(0);
        const uint32_t step = 1u << CpuShadow::kBlockShift;
        for (uint32_t a = m.base & ~(step - 1); a < m.base + m.size; a += step) g_cpu_shadow.overlay_of_block[ram_block(a)] = mark;
        NTR_LOG("[ovl] overlay %u %s\n", id, active ? "active" : "inactive");
        if (active) {
            if (const char* name = screen_name(id)) session_event("screen: %s", name);
            discord_overlay_loaded();
        }
        return;
    }
    NTR_LOG("[ovl] overlay %u was not recompiled\n", id);
}

int overlay_at(uint32_t addr) { return int(g_cpu_shadow.overlay_of_block[ram_block(addr)]) - 1; }

bool overlay_active_at(uint32_t id, uint32_t addr) { return g_cpu_shadow.overlay_of_block[ram_block(addr)] == id + 1; }

std::string overlay_active_list() {
    std::string out;
    for (uint32_t id : active_overlays()) out += (out.empty() ? "" : " ") + std::to_string(id);
    return out.empty() ? "none" : out;
}

std::string screen_now() {
    std::string out;
    for (uint32_t id : active_overlays()) {
        if (const char* name = screen_name(id)) out += (out.empty() ? "" : ", ") + std::string(name);
    }
    return out.empty() ? "overlays " + overlay_active_list() : out;
}

void call_address(Cpu& c, uint32_t target) {
    const uint32_t addr = target & ~1u;
    for (uint32_t i = 0; i < kRecompModuleCount; i++) {
        const ModuleEntry& m = kRecompModules[i];
        if (addr < m.base || addr - m.base >= m.size) continue;
        // An overlay's code only runs where that overlay is the one loaded.
        const int ov = overlay_number(m);
        if (ov >= 0 && !overlay_active_at(uint32_t(ov), addr)) continue;
        if (const FuncEntry* f = entry_at(m, addr)) {
            f->fn(c);
            return;
        }
        NTR_LOG("[cpu] %08X is inside %s but not a function entry\n", addr, m.name);
        break;
    }
    unhandled(c, target, "indirect call to unknown address");
}

void call_indirect(Cpu& c, uint32_t target) { call_address(c, target); }

}  // namespace ntr
