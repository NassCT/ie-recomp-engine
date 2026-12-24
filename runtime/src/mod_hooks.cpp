// Function hooks of native mods: see mod_hooks.h.
#include "mod_hooks.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>

#include <ntr/registry.h>

namespace ntr {

// Installed by modhooks::add for the gate of the generated code (dispatch.cpp).
using ModHookDispatcher = void (*)(Cpu& c, uint32_t slot, GuestFn inner);
extern ModHookDispatcher g_mod_hook_dispatcher;

namespace modhooks {

namespace {

struct Hook {
    const void* owner = nullptr;
    int32_t kind = IE_HOOK_PRE;
    IeHookFn fn = nullptr;
    void* user = nullptr;
    bool on = true;
    uint32_t slot = 0;
};

struct Slot {
    Target target;
    std::vector<Hook*> pre, post, replace;
};

std::vector<std::unique_ptr<Hook>> g_hooks;  // index = hook id; null once removed
std::vector<std::unique_ptr<Slot>> g_slots;  // index = slot, sized kModHookSlots on the first hook
bool g_locked = false;

// What call_original needs, on the stack of the hooked call. That stack is part of the savestates, which another run
// of the game loads: nothing on it points into the heap (savestate.cpp), the slot is found again after each call.
struct CallState {
    Cpu* cpu;
    uint32_t slot;
    GuestFn inner;
    size_t next_replace;
    uint32_t memo = 0;  // the runtime's own hooks: from before the routine to after it
};

int overlay_of(const ModuleEntry& m) {
    if (!m.name || std::strncmp(m.name, "ov", 2) != 0 || !std::isdigit(static_cast<unsigned char>(m.name[2]))) return -1;
    return std::atoi(m.name + 2);
}

const FuncEntry* entry_in(const ModuleEntry& m, uint32_t addr) {
    for (uint32_t i = 0; i < m.count; i++) {
        if (m.funcs[i].addr == addr) return &m.funcs[i];
    }
    return nullptr;
}

Target target_of(const ModuleEntry& m, const FuncEntry& f) {
    Target t;
    t.slot = f.slot;
    t.address = f.addr | (f.thumb ? 1u : 0u);
    t.overlay = overlay_of(m);
    t.name = f.name;
    return t;
}

bool parse_address(const std::string& text, uint32_t& out) {
    std::string s = text;
    if (s.rfind("func_", 0) == 0) s = s.substr(5);
    else if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0) s = s.substr(2);
    else return false;
    if (s.empty() || s.size() > 8) return false;
    for (char ch : s) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) return false;
    }
    out = uint32_t(std::strtoul(s.c_str(), nullptr, 16)) & ~1u;
    return true;
}

void update_flag(uint32_t slot) {
    const Slot* s = slot < g_slots.size() ? g_slots[slot].get() : nullptr;
    bool any = false;
    if (s) {
        for (const auto* list : {&s->pre, &s->post, &s->replace}) {
            for (const Hook* h : *list) any = any || h->on;
        }
    }
    g_mod_hook_flags[slot] = any ? 1 : 0;
}

Slot* slot_at(uint32_t slot) { return slot < g_slots.size() ? g_slots[slot].get() : nullptr; }

void run_replacements(IeHookCall& call, CallState& state) {
    const Slot* s = slot_at(state.slot);
    while (s && state.next_replace < s->replace.size()) {
        Hook* h = s->replace[state.next_replace++];
        if (!h->on) continue;
        h->fn(&call, h->user);
        return;
    }
    state.inner(*state.cpu);
}

}  // namespace

bool resolve(const std::string& text, Target& out, std::string& error) {
    if (text.empty()) {
        error = "empty function name";
        return false;
    }
    // ovNNN:<address>
    if (text.size() > 3 && text.compare(0, 2, "ov") == 0 && text.find(':') != std::string::npos) {
        const size_t colon = text.find(':');
        const std::string ov = text.substr(2, colon - 2);
        uint32_t addr = 0;
        if (ov.empty() || ov.find_first_not_of("0123456789") != std::string::npos || !parse_address(text.substr(colon + 1), addr)) {
            error = "bad target \"" + text + "\" (expected ovNNN:0xADDRESS)";
            return false;
        }
        const int want = std::atoi(ov.c_str());
        for (uint32_t i = 0; i < kRecompModuleCount; i++) {
            const ModuleEntry& m = kRecompModules[i];
            if (overlay_of(m) != want) continue;
            if (const FuncEntry* f = entry_in(m, addr)) {
                out = target_of(m, *f);
                return true;
            }
        }
        error = "no recompiled function at " + text;
        return false;
    }
    uint32_t addr = 0;
    if (parse_address(text, addr)) {
        const Target* found = nullptr;
        Target first;
        int matches = 0;
        for (uint32_t i = 0; i < kRecompModuleCount; i++) {
            const ModuleEntry& m = kRecompModules[i];
            if (const FuncEntry* f = entry_in(m, addr)) {
                if (overlay_of(m) < 0) {  // the always-loaded code wins
                    out = target_of(m, *f);
                    return true;
                }
                if (!matches++) first = target_of(m, *f);
                found = &first;
            }
        }
        if (matches == 1 && found) {
            out = *found;
            return true;
        }
        error = matches ? "several overlays have a function at " + text + ": write ovNNN:" + text
                        : "no recompiled function at " + text;
        return false;
    }
    for (uint32_t i = 0; i < kRecompModuleCount; i++) {
        const ModuleEntry& m = kRecompModules[i];
        for (uint32_t k = 0; k < m.count; k++) {
            if (m.funcs[k].name && text == m.funcs[k].name) {
                out = target_of(m, m.funcs[k]);
                return true;
            }
        }
    }
    error = "no recompiled function named " + text;
    return false;
}

int32_t add(const void* owner, const Target& target, int32_t kind, IeHookFn fn, void* user) {
    if (g_locked) return IE_ERR_TOO_LATE;
    if (!fn || kind < IE_HOOK_PRE || kind > IE_HOOK_REPLACE) return IE_ERR_ARGUMENT;
    if (target.slot >= kModHookSlots) return IE_ERR_NOT_FOUND;
    if (g_slots.empty()) g_slots.resize(kModHookSlots);
    auto& slot = g_slots[target.slot];
    if (!slot) {
        slot = std::make_unique<Slot>();
        slot->target = target;
    }
    auto hook = std::make_unique<Hook>();
    hook->owner = owner;
    hook->kind = kind;
    hook->fn = fn;
    hook->user = user;
    hook->slot = target.slot;
    (kind == IE_HOOK_PRE ? slot->pre : kind == IE_HOOK_POST ? slot->post : slot->replace).push_back(hook.get());
    g_hooks.push_back(std::move(hook));
    g_mod_hook_dispatcher = &dispatch;
    update_flag(target.slot);
    return int32_t(g_hooks.size() - 1);
}

void remove_owner(const void* owner) {
    if (g_locked) return;
    for (auto& hook : g_hooks) {
        if (!hook || hook->owner != owner) continue;
        Slot& s = *g_slots[hook->slot];
        for (auto* list : {&s.pre, &s.post, &s.replace}) std::erase(*list, hook.get());
        const uint32_t slot = hook->slot;
        hook.reset();
        update_flag(slot);
    }
}

void set_enabled(int32_t id, bool on) {
    if (id < 0 || size_t(id) >= g_hooks.size() || !g_hooks[size_t(id)]) return;
    g_hooks[size_t(id)]->on = on;
    update_flag(g_hooks[size_t(id)]->slot);
}

bool owns(const void* owner, int32_t id) {
    return id >= 0 && size_t(id) < g_hooks.size() && g_hooks[size_t(id)] && g_hooks[size_t(id)]->owner == owner;
}

void lock() { g_locked = true; }
bool locked() { return g_locked; }

size_t count() {
    size_t n = 0;
    for (const auto& h : g_hooks) n += h ? 1 : 0;
    return n;
}

void reset() {
    for (size_t i = 0; i < g_slots.size(); i++) g_mod_hook_flags[i] = 0;
    g_hooks.clear();
    g_slots.clear();
    g_locked = false;
    g_mod_hook_dispatcher = nullptr;
}

void call_original(IeHookCall* call) {
    if (!call || !call->internal) return;
    CallState& state = *static_cast<CallState*>(call->internal);
    run_replacements(*call, state);
}

uint32_t& memo(IeHookCall* call) { return static_cast<CallState*>(call->internal)->memo; }

void dispatch(Cpu& c, uint32_t slot, GuestFn inner) {
    const Slot* s = slot_at(slot);
    if (!s) {
        inner(c);
        return;
    }
    CallState state{&c, slot, inner, 0, 0};
    IeHookCall call{};
    call.cpu = reinterpret_cast<IeCpu*>(&c);
    call.address = s->target.address;
    call.overlay = s->target.overlay;
    for (int i = 0; i < 4; i++) call.args[i] = c.r[i];
    call.return_address = c.r[14];
    call.internal = &state;
    bool skip = false;
    for (size_t i = 0; (s = slot_at(slot)) && i < s->pre.size(); i++) {
        const Hook* h = s->pre[i];
        if (h->on && h->fn(&call, h->user) == IE_HOOK_SKIP) {
            skip = true;
            break;
        }
    }
    if (!skip) run_replacements(call, state);
    for (size_t i = 0; (s = slot_at(slot)) && i < s->post.size(); i++) {
        const Hook* h = s->post[i];
        if (h->on) h->fn(&call, h->user);
    }
}

}  // namespace modhooks
}  // namespace ntr
