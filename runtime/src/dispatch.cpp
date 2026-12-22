// Calls whose target is only known at run time, and which overlay occupies each part of
// main RAM (several overlays share addresses; only the loaded one may run there).
#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include <ntr/registry.h>

#include "cpu_state.h"
#include "game.h"  // NTR_SCREEN_NAMES
#include "runtime.h"

namespace ntr {

namespace {

// "ov12" -> 12; the static modules (main, itcm...) -> -1.
int overlay_number(const ModuleEntry& m) {
    if (!m.name || std::strncmp(m.name, "ov", 2) != 0 || m.name[2] < '0' || m.name[2] > '9') return -1;
    uint32_t value = 0;
    for (const char* p = m.name + 2; *p; ++p) {
        if (*p < '0' || *p > '9') return -1;
        value = value * 10u + uint32_t(*p - '0');
        if (value >= 0xFFFFu) return -1;
    }
    return int(value);
}

constexpr uint32_t kMaxOverlays = 256;
bool g_tables_ready = false;
const ModuleEntry* g_overlay_by_id[kMaxOverlays] = {};
std::vector<const ModuleEntry*> g_static_modules;
std::vector<const ModuleEntry*> g_extra_overlays;

void init_module_tables() {
    if (g_tables_ready) return;
    g_tables_ready = true;
    for (uint32_t i = 0; i < kRecompModuleCount; i++) {
        const ModuleEntry& m = kRecompModules[i];
        const int ov = overlay_number(m);
        if (ov < 0) {
            g_static_modules.push_back(&m);
        } else if (uint32_t(ov) < kMaxOverlays) {
            g_overlay_by_id[ov] = &m;
        } else {
            g_extra_overlays.push_back(&m);
        }
    }
}

const ModuleEntry* overlay_module(uint32_t id) {
    if (id < kMaxOverlays) return g_overlay_by_id[id];
    for (const ModuleEntry* m : g_extra_overlays) {
        if (overlay_number(*m) == int(id)) return m;
    }
    return nullptr;
}

const FuncEntry* entry_at(const ModuleEntry& m, uint32_t addr) {
    if (m.count == 0 || !m.funcs) return nullptr;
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
    init_module_tables();
    const ModuleEntry* m = overlay_module(id);
    if (!m) {
        NTR_LOG("[ovl] overlay %u was not recompiled\n", id);
        return;
    }
    if (id >= 0xFFFFu) return;
    const uint16_t own = uint16_t(id + 1);
    const uint32_t step = 1u << CpuShadow::kBlockShift;
    if (m->size > 0) {
        const uint64_t end = uint64_t(m->base) + m->size;
        for (uint64_t a = m->base & ~(step - 1); a < end; a += step) {
            uint16_t& slot = g_cpu_shadow.overlay_of_block[ram_block(uint32_t(a))];
            if (active) slot = own;
            else if (slot == own) slot = 0;
        }
    }
    NTR_LOG("[ovl] overlay %u %s\n", id, active ? "active" : "inactive");
    if (active) {
        if (const char* name = screen_name(id)) session_event("screen: %s", name);
        discord_overlay_loaded();
    }
}

int overlay_at(uint32_t addr) { return int(g_cpu_shadow.overlay_of_block[ram_block(addr)]) - 1; }

bool overlay_active_at(uint32_t id, uint32_t addr) {
    return id < 0xFFFFu && g_cpu_shadow.overlay_of_block[ram_block(addr)] == id + 1;
}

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
    init_module_tables();
    const uint32_t addr = target & ~1u;
    for (const ModuleEntry* m : g_static_modules) {
        if (addr < m->base || addr - m->base >= m->size) continue;
        if (const FuncEntry* f = entry_at(*m, addr)) {
            f->fn(c);
            return;
        }
        NTR_LOG("[cpu] %08X is inside %s but not a function entry\n", addr, m->name);
        unhandled(c, target, "indirect call to unknown address");
    }
    const int ov = overlay_at(addr);
    if (ov >= 0) {
        const ModuleEntry* m = overlay_module(uint32_t(ov));
        if (m && addr >= m->base && addr - m->base < m->size) {
            if (const FuncEntry* f = entry_at(*m, addr)) {
                f->fn(c);
                return;
            }
            NTR_LOG("[cpu] %08X is inside %s but not a function entry\n", addr, m->name);
        }
    }
    unhandled(c, target, "indirect call to unknown address");
}

void call_indirect(Cpu& c, uint32_t target) { call_address(c, target); }

// The entry of a routine that a native mod hooks (NTR_HOOK_GATE): the mods' dispatcher
// (mod_hooks.cpp) when one is installed, else the routine as is.
using ModHookDispatcher = void (*)(Cpu& c, uint32_t slot, GuestFn inner);
ModHookDispatcher g_mod_hook_dispatcher = nullptr;

void mod_hook_dispatch(Cpu& c, uint32_t slot, GuestFn inner) {
    if (g_mod_hook_dispatcher) g_mod_hook_dispatcher(c, slot, inner);
    else inner(c);
}

}  // namespace ntr
