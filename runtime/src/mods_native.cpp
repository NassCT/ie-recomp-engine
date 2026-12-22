// Native mods: the manifest, the libraries and the function table of ie_mod_api.h. See
// mods_native.h and docs/mods/NATIVE-MODS.md.
#include "mods_native.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <ntr/ie_mod_api.h>
#include <ntr/common.h>
#include <ntr/guest.h>
#include <ntr/json.h>
#include <ntr/runtime.h>

#include "mod_hooks.h"
#include "game_files.h"
#include "runtime.h"

#ifndef NTR_ENGINE_VERSION
#define NTR_ENGINE_VERSION "0.0.0"
#endif

// The mod as ie_mod_api.h's opaque IeMod.
struct IeMod {
    std::string id, version, folder;
    ntr::ModKey key;
    std::vector<ntr::ModSetting> settings;
    std::vector<uint32_t> declared_slots;  // from mod.json's "hooks"
    std::vector<std::pair<IeFrameFn, void*>> frame;
    std::vector<std::pair<IeInputFn, void*>> input;
    std::string setting_value;  // what setting() returned last
    void* library = nullptr;
    IeModShutdownFn shutdown = nullptr;
    bool initialising = false;
};

namespace ntr {

namespace fs = std::filesystem;

namespace {

std::vector<std::unique_ptr<IeMod>> g_native;
std::vector<NativeDraw> g_draws;
uint64_t g_frame = 0;
uint64_t g_native_fingerprint = 0;
uint16_t g_last_buttons = 0;

// --- libraries ----------------------------------------------------------------------

#ifdef _WIN32
std::wstring wide(const std::string& text) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring out(n > 0 ? size_t(n - 1) : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), n);
    return out;
}
#endif

void* open_library(const std::string& path, std::string& error) {
#ifdef _WIN32
    HMODULE lib = LoadLibraryW(wide(path).c_str());
    if (!lib) error = "cannot load " + path + " (code " + std::to_string(GetLastError()) + ")";
    return reinterpret_cast<void*>(lib);
#else
    dlerror();
    void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char* msg = dlerror();
        error = "cannot load " + path + (msg ? std::string(": ") + msg : "");
    }
    return lib;
#endif
}

void* library_symbol(void* lib, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name));
#else
    return dlsym(lib, name);
#endif
}

void close_library(void* lib) {
    if (!lib) return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(lib));
#else
    dlclose(lib);
#endif
}

uint64_t fnv(uint64_t hash, const void* data, size_t size) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; i++) hash = (hash ^ p[i]) * 0x100000001B3ull;
    return hash;
}

uint64_t file_hash(const std::string& path, uint64_t hash) {
    FILE* f = open_file(fs_path(path), "rb");
    if (!f) return hash;
    uint8_t buf[65536];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) hash = fnv(hash, buf, n);
    std::fclose(f);
    return hash;
}

// --- the function table -------------------------------------------------------------------

Cpu* cpu_of(IeCpu* cpu) { return reinterpret_cast<Cpu*>(cpu); }

void api_log(IeMod* mod, const char* text) {
    if (!mod || !text) return;
    NTR_LOG("[mod %s] %s\n", mod->id.c_str(), text);
}

uint8_t api_read8(uint32_t a) { return rd8(a); }
uint16_t api_read16(uint32_t a) { return rd16(a); }
uint32_t api_read32(uint32_t a) { return rd32(a); }
void api_write8(uint32_t a, uint8_t v) { wr8(a, v); }
void api_write16(uint32_t a, uint16_t v) { wr16(a, v); }
void api_write32(uint32_t a, uint32_t v) { wr32(a, v); }
void api_read_block(void* dst, uint32_t a, uint32_t size) {
    if (dst && size) guest_copy_out(dst, a, size);
}
void api_write_block(uint32_t a, const void* src, uint32_t size) {
    if (src && size) guest_copy_in(a, src, size);
}

uint32_t api_reg_get(IeCpu* cpu, int reg) { return cpu && reg >= 0 && reg < 16 ? cpu_of(cpu)->r[reg] : 0; }
void api_reg_set(IeCpu* cpu, int reg, uint32_t value) {
    if (cpu && reg >= 0 && reg < 16) cpu_of(cpu)->r[reg] = value;
}

uint32_t api_find_function(const char* target, int32_t* overlay) {
    modhooks::Target t;
    std::string error;
    if (!target || !modhooks::resolve(target, t, error)) {
        if (overlay) *overlay = -1;
        return 0;
    }
    if (overlay) *overlay = t.overlay;
    return t.address;
}

int32_t api_hook(IeMod* mod, const char* target, int32_t kind, IeHookFn fn, void* user) {
    if (!mod || !target || !fn) return IE_ERR_ARGUMENT;
    if (!mod->initialising || modhooks::locked()) return IE_ERR_TOO_LATE;
    modhooks::Target t;
    std::string error;
    if (!modhooks::resolve(target, t, error)) {
        NTR_LOG("[mod %s] hook %s: %s\n", mod->id.c_str(), target, error.c_str());
        return IE_ERR_NOT_FOUND;
    }
    if (std::find(mod->declared_slots.begin(), mod->declared_slots.end(), t.slot) == mod->declared_slots.end()) {
        NTR_LOG("[mod %s] hook %s: not listed in the \"hooks\" of mod.json\n", mod->id.c_str(), target);
        return IE_ERR_UNDECLARED;
    }
    const int32_t id = modhooks::add(mod, t, kind, fn, user);
    if (id >= 0) {
        static const char* const kKinds[] = {"pre", "post", "replace"};
        NTR_LOG("[mod %s] %s hook on %s (%08X%s%s)\n", mod->id.c_str(), kKinds[kind], target, t.address,
                t.overlay >= 0 ? ", overlay " : "", t.overlay >= 0 ? std::to_string(t.overlay).c_str() : "");
    }
    return id;
}

void api_hook_enable(IeMod* mod, int32_t id, int32_t on) {
    if (mod && modhooks::owns(mod, id)) modhooks::set_enabled(id, on != 0);
}

void api_call_original(IeHookCall* call) { modhooks::call_original(call); }

uint32_t api_call_guest(IeCpu* cpu, uint32_t address, const uint32_t* args, int32_t count) {
    if (!cpu || count < 0 || count > 4 || (count > 0 && !args)) return 0;
    Cpu& c = *cpu_of(cpu);
    const Cpu saved = c;
    for (int32_t i = 0; i < count; i++) c.r[i] = args[i];
    c.r[14] = 0;  // the generated code returns to its C++ caller, not to lr
    call_address(c, address);
    const uint32_t result = c.r[0];
    c = saved;
    return result;
}

void api_on_frame(IeMod* mod, IeFrameFn fn, void* user) {
    if (mod && fn) mod->frame.emplace_back(fn, user);
}

void api_on_input(IeMod* mod, IeInputFn fn, void* user) {
    if (mod && fn) mod->input.emplace_back(fn, user);
}

constexpr size_t kMaxDraws = 4096;

void api_draw_text(IeMod* mod, float x, float y, uint32_t rgba, const char* text) {
    if (!mod || !text || g_draws.size() >= kMaxDraws) return;
    NativeDraw d;
    d.x = x;
    d.y = y;
    d.rgba = rgba;
    d.text.assign(text, strnlen(text, 512));
    g_draws.push_back(std::move(d));
}

void api_draw_rect(IeMod* mod, float x, float y, float w, float h, uint32_t rgba) {
    if (!mod || g_draws.size() >= kMaxDraws) return;
    NativeDraw d;
    d.rect = true;
    d.x = x;
    d.y = y;
    d.w = w;
    d.h = h;
    d.rgba = rgba;
    g_draws.push_back(std::move(d));
}

const char* api_setting(IeMod* mod, const char* option, const char* fallback) {
    if (!mod || !option) return fallback;
    for (const ModSetting& s : mod->settings) {
        if (s.id != option) continue;
        mod->setting_value = mod_setting_get(host_config(), mod->key, s);
        return mod->setting_value.c_str();
    }
    return fallback;
}

uint64_t api_frame() { return g_frame; }
int32_t api_overlay_at(uint32_t address) { return overlay_at(address); }

// The game's files (game_files.h): read as the game will read them, replaced during ie_mod_init.
int64_t api_file_size(const char* path) {
    const NitroFile* f = path ? game_file_find(path) : nullptr;
    return f ? game_file_current_size(f->id) : -1;
}

int64_t api_file_read(const char* path, void* dst, uint32_t capacity) {
    const NitroFile* f = path ? game_file_find(path) : nullptr;
    if (!f) return -1;
    const std::vector<uint8_t> bytes = game_file_current(f->id);
    if (dst && capacity) std::memcpy(dst, bytes.data(), std::min<size_t>(capacity, bytes.size()));
    return int64_t(bytes.size());
}

int32_t api_file_replace(IeMod* mod, const char* path, const void* data, uint32_t size) {
    if (!mod || !path || (!data && size) || size > kGameFileMaxSize) return IE_ERR_ARGUMENT;
    if (!mod->initialising) return IE_ERR_TOO_LATE;
    const NitroFile* f = game_file_find(path);
    if (!f) return IE_ERR_NOT_FOUND;
    auto bytes = std::make_shared<std::vector<uint8_t>>(static_cast<const uint8_t*>(data),
                                                        static_cast<const uint8_t*>(data) + size);
    if (!game_file_replace(f->id, size, [bytes] { return bytes->data(); }, "native:" + mod->id)) return IE_ERR_TOO_LATE;
    return IE_OK;
}

const IeModApi& api_table() {
    static std::string game_id;
    static const IeModApi api = [] {
#ifdef NTR_GAME_ID
        game_id = NTR_GAME_ID;
#else
        game_id = exe_stem();
#endif
        IeModApi a{};
        a.struct_size = uint32_t(sizeof(IeModApi));
        a.api_version = IE_MOD_API_VERSION;
        a.engine_version = NTR_ENGINE_VERSION;
        a.game_id = game_id.c_str();
        a.game_code = game_version().game_code;
        a.log = api_log;
        a.read8 = api_read8;
        a.read16 = api_read16;
        a.read32 = api_read32;
        a.write8 = api_write8;
        a.write16 = api_write16;
        a.write32 = api_write32;
        a.read_block = api_read_block;
        a.write_block = api_write_block;
        a.reg_get = api_reg_get;
        a.reg_set = api_reg_set;
        a.find_function = api_find_function;
        a.hook = api_hook;
        a.hook_enable = api_hook_enable;
        a.call_original = api_call_original;
        a.call_guest = api_call_guest;
        a.on_frame = api_on_frame;
        a.on_input = api_on_input;
        a.draw_text = api_draw_text;
        a.draw_rect = api_draw_rect;
        a.setting = api_setting;
        a.frame = api_frame;
        a.overlay_at = api_overlay_at;
        a.file_size = api_file_size;
        a.file_read = api_file_read;
        a.file_replace = api_file_replace;
        return a;
    }();
    return api;
}

}  // namespace

size_t mods_native_load(const std::vector<NativeModSpec>& mods, bool online) {
    if (mods.empty()) return 0;
    if (online) {
        NTR_LOG("[mods] native mods are off online (fair play): %zu not loaded\n", mods.size());
        modhooks::lock();
        return 0;
    }
#ifdef __ANDROID__
    NTR_LOG("[mods] native mods are not supported on Android yet: %zu not loaded\n", mods.size());
    modhooks::lock();
    return 0;
#endif
    const IeModApi& api = api_table();
    uint64_t fingerprint = 0xCBF29CE484222325ull;
    for (const NativeModSpec& spec : mods) {
        const NativeManifest& m = spec.manifest;
        bool deps_ok = true;
        for (const NativeDependency& dep : m.dependencies) {
            const auto it = std::find_if(g_native.begin(), g_native.end(), [&](const auto& n) { return n->id == dep.id; });
            if (it == g_native.end() || !native_version_at_least((*it)->version, dep.min_version)) {
                NTR_LOG("[mods] %s: needs the native mod %s%s%s, enabled and loaded before it\n", spec.folder.c_str(),
                        dep.id.c_str(), dep.min_version.empty() ? "" : " ", dep.min_version.c_str());
                deps_ok = false;
            }
        }
        if (!deps_ok) continue;
        auto mod = std::make_unique<IeMod>();
        mod->id = m.id;
        mod->version = m.version;
        mod->folder = spec.folder;
        mod->key = spec.key;
        mod->settings = spec.settings;
        bool hooks_ok = true;
        for (const std::string& h : m.hooks_for(game_version().game_code)) {
            modhooks::Target t;
            std::string error;
            if (!modhooks::resolve(h, t, error)) {
                NTR_LOG("[mods] %s: mod.json hooks %s: %s\n", spec.folder.c_str(), h.c_str(), error.c_str());
                hooks_ok = false;
            } else {
                mod->declared_slots.push_back(t.slot);
            }
        }
        if (!hooks_ok) continue;
        const std::string path = spec.dir + m.library;
        std::string error;
        mod->library = open_library(path, error);
        if (!mod->library) {
            NTR_LOG("[mods] %s: %s\n", spec.folder.c_str(), error.c_str());
            continue;
        }
        auto init = reinterpret_cast<IeModInitFn>(library_symbol(mod->library, IE_MOD_INIT_SYMBOL));
        mod->shutdown = reinterpret_cast<IeModShutdownFn>(library_symbol(mod->library, IE_MOD_SHUTDOWN_SYMBOL));
        if (!init) {
            NTR_LOG("[mods] %s: the library has no %s\n", spec.folder.c_str(), IE_MOD_INIT_SYMBOL);
            close_library(mod->library);
            continue;
        }
        mod->initialising = true;
        const int result = init(&api, mod.get());
        mod->initialising = false;
        if (result != 0) {
            NTR_LOG("[mods] %s: %s returned %d; the mod is off\n", spec.folder.c_str(), IE_MOD_INIT_SYMBOL, result);
            modhooks::remove_owner(mod.get());
            close_library(mod->library);
            continue;
        }
        fingerprint = fnv(fingerprint, m.id.data(), m.id.size());
        fingerprint = fnv(fingerprint, m.version.data(), m.version.size());
        fingerprint = file_hash(path, fingerprint);
        NTR_LOG("[mods] %s: native mod %s %s loaded (%s)\n", spec.folder.c_str(), m.id.c_str(), m.version.c_str(),
                m.library.c_str());
        g_native.push_back(std::move(mod));
    }
    modhooks::lock();
    if (!g_native.empty()) {
        g_native_fingerprint = fingerprint ? fingerprint : 1;
        NTR_LOG("[mods] %zu native mods, %zu hooks\n", g_native.size(), modhooks::count());
    }
    return g_native.size();
}

bool mods_native_active() { return !g_native.empty(); }

uint64_t mods_native_fingerprint() { return g_native_fingerprint; }

std::vector<std::string> mods_native_loaded() {
    std::vector<std::string> out;
    for (const auto& m : g_native) out.push_back(m->id + " " + m->version);
    return out;
}

void mods_native_frame(uint64_t frame) {
    g_frame = frame;
    if (g_native.empty()) return;
    g_draws.clear();
    for (const auto& m : g_native) {
        for (const auto& [fn, user] : m->frame) fn(frame, user);
    }
}

bool mods_native_input(uint16_t& buttons, bool& touching, int& x, int& y) {
    if (g_native.empty()) return false;
    IeInput in{};
    in.buttons = buttons;
    in.pressed = uint16_t(buttons & ~g_last_buttons);
    in.touching = touching ? 1 : 0;
    in.touch_x = x;
    in.touch_y = y;
    g_last_buttons = buttons;
    bool any = false;
    for (const auto& m : g_native) {
        for (const auto& [fn, user] : m->input) {
            fn(&in, user);
            any = true;
        }
    }
    if (!any) return false;
    buttons = uint16_t(in.buttons & 0x0FFF);
    touching = in.touching != 0;
    x = std::clamp(int(in.touch_x), 0, 255);
    y = std::clamp(int(in.touch_y), 0, 191);
    return true;
}

const std::vector<NativeDraw>& mods_native_draws() { return g_draws; }

void mods_native_shutdown() {
    for (auto it = g_native.rbegin(); it != g_native.rend(); ++it) {
        if ((*it)->shutdown) (*it)->shutdown();
    }
    // The libraries stay mapped: guest fiber stacks may still hold return addresses into them
    // while the process ends.
}

}  // namespace ntr
