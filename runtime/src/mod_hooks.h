// Function hooks of native mods (docs/mods/NATIVE-MODS.md): which recompiled routine a mod
// wraps or replaces, and the dispatcher the routine's entry calls while it is hooked
// (NTR_HOOK_GATE, ntr/guest.h).
//
// Every routine written by ntr-recomp has a slot (FuncEntry::slot) and a byte in
// g_mod_hook_flags. The byte is non-zero only while some mod hooks that routine, so the game
// pays one byte test per call when no mod is loaded. Hooks are only added while the mods
// initialise (before the game runs): the tables never change under running guest code, which
// may switch fibers in the middle of a hooked call.
//
// Free of SDL and of the rest of the runtime but the recompiled module tables, so it is
// tested on its own (tools/tests/cpp/mod_hooks_test.cpp).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/ie_mod_api.h>
#include <ntr/guest.h>

namespace ntr::modhooks {

// A recompiled routine a hook can name.
struct Target {
    uint32_t slot = 0;
    uint32_t address = 0;  // bit 0 set for Thumb
    int32_t overlay = -1;  // -1: a module that is always loaded (main, itcm...)
    const char* name = nullptr;
};

// "Bag_SetPlace" (a routine's name), "func_0209b438" or "0x0209b438" (an address in the main
// program, or in the only overlay that has a routine there), "ov000:0x021058ec" (an address
// in that overlay). False with a message for the mod's author.
bool resolve(const std::string& text, Target& out, std::string& error);

// Adds a hook of `owner` (a mod; only used to remove a mod's hooks). Returns its id, or a
// negative IE_ERR_*. Refused once lock() was called.
int32_t add(const void* owner, const Target& target, int32_t kind, IeHookFn fn, void* user);
// Drops every hook of `owner` (its init failed). Before lock() only.
void remove_owner(const void* owner);
void set_enabled(int32_t id, bool on);
bool owns(const void* owner, int32_t id);
// No more hooks: from now on the tables are read-only.
void lock();
bool locked();
size_t count();  // hooks registered
// Back to no hook at all (tests).
void reset();

// For ie_mod_api: the hooked routine runs as the game would (the next replacement, else the
// routine itself).
void call_original(IeHookCall* call);

// A word the runtime's own hooks keep from before the routine to after it (0 at first). It is on the call's
// stack, which a savestate keeps.
uint32_t& memo(IeHookCall* call);

// The dispatcher installed for NTR_HOOK_GATE (dispatch.cpp's mod_hook_dispatch).
void dispatch(Cpu& c, uint32_t slot, GuestFn inner);

}  // namespace ntr::modhooks
