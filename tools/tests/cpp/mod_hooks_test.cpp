// Native mod hooks (runtime/src/mod_hooks.cpp) and manifests (runtime/src/mods_native_manifest.cpp),
// on a fake set of recompiled routines written the way ntr-recomp writes them: each entry tests
// its byte of g_mod_hook_flags (NTR_HOOK_GATE) before running its body.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <ntr/registry.h>

#include "mod_hooks.h"
#include "mods_native.h"

namespace ntr {

using ModHookDispatcher = void (*)(Cpu& c, uint32_t slot, GuestFn inner);
ModHookDispatcher g_mod_hook_dispatcher = nullptr;
// As in runtime/src/dispatch.cpp.
void mod_hook_dispatch(Cpu& c, uint32_t slot, GuestFn inner) {
    if (g_mod_hook_dispatcher) g_mod_hook_dispatcher(c, slot, inner);
    else inner(c);
}

}  // namespace ntr

namespace {

int g_body_runs = 0;
int g_dispatches = 0;

// r0 = r0 + r1 (main 0x02000100, "Add"); r0 = r0 * 2 (ov003 0x02100000); r0 = 7 (ov004 0x02100000).
void body_add(ntr::Cpu& c) {
    g_body_runs++;
    c.r[0] = c.r[0] + c.r[1];
    c.r[1] = 0xDEAD;  // clobbers an argument, as real code does
}
void fn_add(ntr::Cpu& c) {
    NTR_HOOK_GATE(0u, body_add);
    body_add(c);
}
void body_double(ntr::Cpu& c) { c.r[0] *= 2; }
void fn_double(ntr::Cpu& c) {
    NTR_HOOK_GATE(1u, body_double);
    body_double(c);
}
void body_seven(ntr::Cpu& c) { c.r[0] = 7; }
void fn_seven(ntr::Cpu& c) {
    NTR_HOOK_GATE(2u, body_seven);
    body_seven(c);
}
void (*g_inside)() = nullptr;
void body_unnamed(ntr::Cpu& c) {
    c.r[0] = 1;
    if (g_inside) g_inside();
}
void fn_unnamed(ntr::Cpu& c) {
    NTR_HOOK_GATE(3u, body_unnamed);
    body_unnamed(c);
}

const ntr::FuncEntry kMain[] = {{0x02000100u, 0, &fn_add, 0u, "Add"}, {0x02000200u, 1, &fn_unnamed, 3u, nullptr}};
const ntr::FuncEntry kOv3[] = {{0x02100000u, 0, &fn_double, 1u, "Double"}};
const ntr::FuncEntry kOv4[] = {{0x02100000u, 0, &fn_seven, 2u, nullptr}};
const uint32_t kNoCode[] = {0, 0};

int g_failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                    \
        }                                                                    \
    } while (0)

ntr::Cpu cpu_with(uint32_t r0, uint32_t r1) {
    ntr::Cpu c{};
    c.r[0] = r0;
    c.r[1] = r1;
    c.r[14] = 0x02001234u;
    return c;
}

const IeHookCall* g_seen_pre = nullptr;
uint32_t g_pre_args[2] = {};
uint32_t g_post_r0 = 0, g_post_arg1 = 0;

int pre_record(IeHookCall* call, void*) {
    g_dispatches++;
    g_pre_args[0] = call->args[0];
    g_pre_args[1] = call->args[1];
    g_seen_pre = call;
    CHECK(call->return_address == 0x02001234u);
    CHECK(call->overlay == -1);
    return IE_HOOK_CONTINUE;
}
int post_record(IeHookCall* call, void*) {
    g_post_r0 = reinterpret_cast<ntr::Cpu*>(call->cpu)->r[0];
    g_post_arg1 = call->args[1];  // the argument as it came, though the body clobbered r1
    return 0;
}
int pre_skip(IeHookCall* call, void* user) {
    reinterpret_cast<ntr::Cpu*>(call->cpu)->r[0] = *static_cast<uint32_t*>(user);
    return IE_HOOK_SKIP;
}
// Replace: runs the original, then adds 100.
int replace_plus100(IeHookCall* call, void*) {
    ntr::modhooks::call_original(call);
    reinterpret_cast<ntr::Cpu*>(call->cpu)->r[0] += 100;
    return 0;
}
// Replace: doubles what the next one gives.
int replace_times2(IeHookCall* call, void*) {
    ntr::modhooks::call_original(call);
    reinterpret_cast<ntr::Cpu*>(call->cpu)->r[0] *= 2;
    return 0;
}

void test_resolve() {
    using ntr::modhooks::resolve;
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("Add", t, error) && t.slot == 0 && t.address == 0x02000100u && t.overlay == -1);
    CHECK(ntr::modhooks::resolve("Double", t, error) && t.slot == 1 && t.overlay == 3);
    CHECK(ntr::modhooks::resolve("0x02000100", t, error) && t.slot == 0);
    CHECK(ntr::modhooks::resolve("func_02000200", t, error) && t.slot == 3 && t.address == 0x02000201u);  // Thumb
    CHECK(ntr::modhooks::resolve("ov004:0x02100000", t, error) && t.slot == 2 && t.overlay == 4);
    CHECK(ntr::modhooks::resolve("ov3:0x02100000", t, error) && t.slot == 1);
    CHECK(!resolve("0x02100000", t, error) && error.find("several overlays") != std::string::npos);
    CHECK(!resolve("Nope", t, error));
    CHECK(!resolve("0x02000104", t, error));
    CHECK(!resolve("ov9:0x02100000", t, error));
    CHECK(!resolve("", t, error));
}

void test_no_hook_runs_body() {
    ntr::modhooks::reset();
    ntr::Cpu c = cpu_with(2, 3);
    fn_add(c);
    CHECK(c.r[0] == 5 && g_body_runs == 1 && ntr::g_mod_hook_flags[0] == 0);
}

void test_pre_post() {
    ntr::modhooks::reset();
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("Add", t, error));
    const int owner = 0;
    CHECK(ntr::modhooks::add(&owner, t, IE_HOOK_PRE, pre_record, nullptr) == 0);
    CHECK(ntr::modhooks::add(&owner, t, IE_HOOK_POST, post_record, nullptr) == 1);
    CHECK(ntr::g_mod_hook_flags[0] == 1 && ntr::g_mod_hook_flags[1] == 0);
    ntr::Cpu c = cpu_with(10, 20);
    g_body_runs = 0;
    fn_add(c);
    CHECK(g_body_runs == 1 && c.r[0] == 30);
    CHECK(g_pre_args[0] == 10 && g_pre_args[1] == 20);
    CHECK(g_post_r0 == 30 && g_post_arg1 == 20);
    // Another routine is not touched.
    ntr::Cpu d = cpu_with(4, 0);
    fn_double(d);
    CHECK(d.r[0] == 8);
}

void test_skip() {
    ntr::modhooks::reset();
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("Add", t, error));
    uint32_t forced = 99;
    const int owner = 0;
    ntr::modhooks::add(&owner, t, IE_HOOK_PRE, pre_skip, &forced);
    ntr::modhooks::add(&owner, t, IE_HOOK_POST, post_record, nullptr);
    ntr::Cpu c = cpu_with(1, 1);
    g_body_runs = 0;
    fn_add(c);
    CHECK(g_body_runs == 0 && c.r[0] == 99 && g_post_r0 == 99);  // post hooks still run
}

void test_replace_chain_and_disable() {
    ntr::modhooks::reset();
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("Add", t, error));
    const int mod_a = 0, mod_b = 0;
    const int32_t a = ntr::modhooks::add(&mod_a, t, IE_HOOK_REPLACE, replace_plus100, nullptr);
    const int32_t b = ntr::modhooks::add(&mod_b, t, IE_HOOK_REPLACE, replace_times2, nullptr);
    ntr::Cpu c = cpu_with(1, 2);
    fn_add(c);
    CHECK(c.r[0] == (3 * 2) + 100);  // a (first loaded) wraps b, which wraps the original
    ntr::modhooks::set_enabled(a, false);
    c = cpu_with(1, 2);
    fn_add(c);
    CHECK(c.r[0] == 6);
    ntr::modhooks::set_enabled(b, false);
    CHECK(ntr::g_mod_hook_flags[0] == 0);  // every hook off: the gate is closed again
    c = cpu_with(1, 2);
    fn_add(c);
    CHECK(c.r[0] == 3);
    ntr::modhooks::set_enabled(b, true);
    CHECK(ntr::modhooks::owns(&mod_b, b) && !ntr::modhooks::owns(&mod_a, b));
    ntr::modhooks::remove_owner(&mod_b);
    CHECK(ntr::g_mod_hook_flags[0] == 0 && ntr::modhooks::count() == 1);
    ntr::modhooks::lock();
    CHECK(ntr::modhooks::add(&mod_a, t, IE_HOOK_PRE, pre_record, nullptr) == IE_ERR_TOO_LATE);
}

// A savestate can be taken inside a hooked routine and loaded by another run of the game: the stack of the call comes
// back, the hooks behind it are those of the new run, elsewhere on the heap (savestate.cpp).
void hook_unnamed() {
    ntr::modhooks::reset();
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("func_02000200", t, error));
    const int owner = 0;
    ntr::modhooks::add(&owner, t, IE_HOOK_REPLACE, replace_plus100, nullptr);
    ntr::modhooks::add(&owner, t, IE_HOOK_POST, post_record, nullptr);
}

void test_another_run_inside_a_call() {
    hook_unnamed();
    g_inside = hook_unnamed;
    g_post_r0 = 0;
    ntr::Cpu c = cpu_with(0, 0);
    fn_unnamed(c);
    g_inside = nullptr;
    CHECK(c.r[0] == 101 && g_post_r0 == 101);
}

void test_overlay_hook_is_per_overlay() {
    ntr::modhooks::reset();
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("ov4:0x02100000", t, error));
    uint32_t forced = 1234;
    const int owner = 0;
    ntr::modhooks::add(&owner, t, IE_HOOK_PRE, pre_skip, &forced);
    ntr::Cpu c = cpu_with(5, 0);
    fn_double(c);  // ov3's routine at the same address: not hooked
    CHECK(c.r[0] == 10);
    fn_seven(c);
    CHECK(c.r[0] == 1234);
}

void test_bad_arguments() {
    ntr::modhooks::reset();
    ntr::modhooks::Target t;
    std::string error;
    CHECK(ntr::modhooks::resolve("Add", t, error));
    const int owner = 0;
    CHECK(ntr::modhooks::add(&owner, t, 7, pre_record, nullptr) == IE_ERR_ARGUMENT);
    CHECK(ntr::modhooks::add(&owner, t, IE_HOOK_PRE, nullptr, nullptr) == IE_ERR_ARGUMENT);
    t.slot = 99;
    CHECK(ntr::modhooks::add(&owner, t, IE_HOOK_PRE, pre_record, nullptr) == IE_ERR_NOT_FOUND);
}

void test_manifest() {
    ntr::NativeManifest m;
    std::string error;
    const char* good = R"({"id": "sans-tactile", "version": "1.2.0", "api_version": 1, "games": ["YEEF", "YEEP"],
        "library": {"linux": "native/libx.so", "windows": "native/x.dll"},
        "hooks": ["FieldMenu_OnTouch", "ov000:0x021058ec"], "dependencies": ["base", {"id": "lib", "version": "2.1"}]})";
    CHECK(ntr::native_manifest_parse(good, "linux", m, error));
    CHECK(m.id == "sans-tactile" && m.library == "native/libx.so" && m.games.size() == 2 && m.hooks.size() == 2);
    CHECK(m.dependencies.size() == 2 && m.dependencies[1].min_version == "2.1");
    CHECK(ntr::native_manifest_parse(good, "windows", m, error) && m.library == "native/x.dll");
    CHECK(!ntr::native_manifest_parse(good, "macos", m, error) && error.find("macos") != std::string::npos);
    CHECK(!ntr::native_manifest_parse(R"({"id": "x", "api_version": 99, "library": {"linux": "a.so"}})", "linux", m, error));
    CHECK(!ntr::native_manifest_parse(R"({"id": "a b", "api_version": 1, "library": {"linux": "a.so"}})", "linux", m, error));
    CHECK(!ntr::native_manifest_parse(R"({"id": "x", "library": {"linux": "a.so"}})", "linux", m, error));
    for (const char* path : {"../a.so", "/tmp/a.so", "native/../../a.so", "C:/a.dll", "native\\\\a.dll", "./a.so"}) {
        const std::string text = std::string(R"({"id": "x", "api_version": 1, "library": {"linux": ")") + path + "\"}}";
        CHECK(!ntr::native_manifest_parse(text, "linux", m, error));
    }
    CHECK(!ntr::native_manifest_parse(R"({"id": "x", "api_version": 1, "games": ["Y"], "library": {"linux": "a.so"}})", "linux", m, error));
    CHECK(!ntr::native_manifest_parse("not json", "linux", m, error));
    CHECK(ntr::native_manifest_parse(R"({"id": "x", "api_version": 1, "library": {"linux": "a.so"},
        "hooks": {"*": ["Add"], "YEEF": ["ov066:0x02167230"], "YEEP": ["ov066:0x02166cd0"]}})", "linux", m, error));
    CHECK(m.hooks_for("YEEF").size() == 2 && m.hooks_for("YEEF")[1] == "ov066:0x02167230" && m.hooks_for("YEES").size() == 1);
    CHECK(!ntr::native_manifest_parse(R"({"id": "x", "api_version": 1, "library": {"linux": "a.so"}, "hooks": {"Y": ["Add"]}})",
                                      "linux", m, error));
    CHECK(!ntr::native_manifest_parse(R"({"id": "x", "api_version": 1, "library": {"linux": "a.so"}, "hooks": "Add"})",
                                      "linux", m, error));
    CHECK(ntr::native_version_at_least("1.10", "1.9") && ntr::native_version_at_least("2.1", "2.1") &&
          !ntr::native_version_at_least("2.0.9", "2.1") && ntr::native_version_at_least("1.0", ""));
}

}  // namespace

namespace ntr {
const ModuleEntry kRecompModules[] = {
    {"main", 0x02000000u, 0x1000u, kMain, 2, kNoCode, 1},
    {"ov003", 0x02100000u, 0x100u, kOv3, 1, kNoCode, 1},
    {"ov004", 0x02100000u, 0x100u, kOv4, 1, kNoCode, 1},
};
const uint32_t kRecompModuleCount = 3;
const uint32_t kModHookSlots = 4;
uint8_t g_mod_hook_flags[5] = {};
}  // namespace ntr

int main() {
    test_resolve();
    test_no_hook_runs_body();
    test_pre_post();
    test_skip();
    test_replace_chain_and_disable();
    test_another_run_inside_a_call();
    test_overlay_hook_is_per_overlay();
    test_bad_arguments();
    test_manifest();
    (void)g_seen_pre;
    (void)g_dispatches;
    if (g_failures) {
        std::fprintf(stderr, "%d failure(s)\n", g_failures);
        return 1;
    }
    std::puts("mod hooks: ok");
    return 0;
}
