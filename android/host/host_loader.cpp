// Single Android host application's native game module loader (roadmap 2.7.e, decision 0010).
//
// Shipped inside the signed IE Recomp host APK as libie_recomp_host.so with NO game code and
// NO game data. GameActivity (an unexported SDLActivity running in android:process=":game")
// invokes ntr_android_host_main(argc, argv), which validates the selected module directory,
// dlopen()s the read-only game library (libie1.so, libie2.so, ...), checks its C module ABI
// and engine version, and hands control to ntr_module_run().
#include <ntr/module_abi.h>
#include <ntr/module_loader.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace {

void host_log_info(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "IERecompHost", "%s", buf);
#else
    std::fprintf(stdout, "%s\n", buf);
#endif
}

void host_log_error(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "IERecompHost", "%s", buf);
#else
    std::fprintf(stderr, "%s\n", buf);
#endif
}

void module_log_sink(const char* message, void*) {
    if (message && message[0] != '\0') host_log_info("[module] %s", message);
}

bool parse_bool_flag(const char* value, bool fallback) {
    if (!value) return fallback;
    if (std::strcmp(value, "1") == 0 || std::strcmp(value, "true") == 0 || std::strcmp(value, "on") == 0) return true;
    if (std::strcmp(value, "0") == 0 || std::strcmp(value, "false") == 0 || std::strcmp(value, "off") == 0) return false;
    return fallback;
}

bool is_path_within(const std::filesystem::path& base, const std::filesystem::path& candidate) {
    std::error_code ec;
    const std::filesystem::path canon_base = std::filesystem::weakly_canonical(base, ec);
    if (ec) return false;
    const std::filesystem::path canon_cand = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) return false;
    auto b_it = canon_base.begin();
    auto c_it = canon_cand.begin();
    for (; b_it != canon_base.end(); ++b_it, ++c_it) {
        if (c_it == canon_cand.end() || *b_it != *c_it) return false;
    }
    return c_it != canon_cand.end();
}

}  // namespace

namespace ntr {

// Minimal log_printf definition when libie_recomp_host.so links only ntr-common (without diag.cpp).
void log_printf(const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "IERecompHost", "%s", buf);
#else
    std::fputs(buf, stderr);
#endif
}

}  // namespace ntr

extern "C" NTR_MODULE_EXPORT int ntr_android_host_main(int argc, char** argv) {
    std::string host_app_id = NTR_HOST_APP_ID;
    std::string engine_version = NTR_ENGINE_VERSION;
#ifdef __ANDROID__
    std::string expected_abi = "arm64-v8a";
    bool require_readonly = true;
#else
    std::string expected_abi;
    bool require_readonly = false;
#endif
    std::string module_dir;
    std::string data_dir;
    std::string pak_path;
    std::string game_code;
    bool suspend_state = true;
    std::string touch_layout = "phone";
    bool verify_sha256 = true;
    std::vector<char*> forward_args;
    if (argc > 0 && argv && argv[0]) forward_args.push_back(argv[0]);

    for (int i = 1; i < argc; ++i) {
        if (!argv || !argv[i]) continue;
        const char* arg = argv[i];
        auto next_value = [&]() -> const char* { return (i + 1 < argc && argv[i + 1]) ? argv[++i] : nullptr; };
        if (std::strcmp(arg, "--host-app-id") == 0) {
            if (const char* v = next_value()) host_app_id = v;
        } else if (std::strcmp(arg, "--engine-version") == 0) {
            const char* v = next_value();
#ifndef __ANDROID__
            if (v) engine_version = v;
#else
            (void)v;
#endif
        } else if (std::strcmp(arg, "--abi") == 0) {
            const char* v = next_value();
#ifndef __ANDROID__
            if (v) expected_abi = v;
#else
            (void)v;
#endif
        } else if (std::strcmp(arg, "--module-dir") == 0) {
            if (const char* v = next_value()) module_dir = v;
        } else if (std::strcmp(arg, "--data-dir") == 0) {
            if (const char* v = next_value()) data_dir = v;
        } else if (std::strcmp(arg, "--pak") == 0) {
            if (const char* v = next_value()) pak_path = v;
        } else if (std::strcmp(arg, "--game-code") == 0) {
            if (const char* v = next_value()) game_code = v;
        } else if (std::strcmp(arg, "--suspend-state") == 0) {
            suspend_state = parse_bool_flag(next_value(), true);
        } else if (std::strcmp(arg, "--touch-layout") == 0) {
            if (const char* v = next_value()) touch_layout = v;
        } else if (std::strcmp(arg, "--require-readonly") == 0) {
            const char* v = next_value();
#ifndef __ANDROID__
            require_readonly = parse_bool_flag(v, require_readonly);
#else
            (void)v;
#endif
        } else if (std::strcmp(arg, "--skip-sha256") == 0) {
#ifndef __ANDROID__
            verify_sha256 = false;
#endif
        } else {
            forward_args.push_back(argv[i]);
        }
    }

    if (module_dir.empty() || data_dir.empty()) {
        host_log_error("[host] launch requires --module-dir and --data-dir");
        return 2;
    }

    if (!pak_path.empty()) {
        std::error_code ec;
        const std::filesystem::path mdir_p(module_dir);
        const std::filesystem::path pak_p(pak_path);
        if (!std::filesystem::is_regular_file(pak_p, ec) || !is_path_within(mdir_p, pak_p)) {
            host_log_error("[host] launch rejected: --pak must reside inside --module-dir");
            return 3;
        }
    }

    ntr::ModuleLoadOptions load_opts;
    load_opts.expected_host_app_id = NTR_HOST_APP_ID;
    load_opts.expected_engine_version = engine_version;
    load_opts.expected_abi = expected_abi;
    load_opts.verify_sha256 = verify_sha256;
    load_opts.require_readonly_library = require_readonly;

    ntr::DynamicGameModule module;
    std::string err;
    if (!module.load_from_dir(module_dir, load_opts, err)) {
        host_log_error("[host] module validation rejected launch: %s", err.c_str());
        return 3;
    }

    const NtrModuleInfo* info = module.info();
    const std::string resolved_game_code = game_code.empty() ? module.manifest().game_code : game_code;
    if (!ntr::module_codes_contain(info->game_codes, resolved_game_code)) {
        host_log_error("[host] launch rejected: module does not support game_code %s", resolved_game_code.c_str());
        return 4;
    }
    host_log_info("[host] launching module %s (%s, engine %s, abi %u)", info->game_id, info->lib_stem,
                  info->engine_version, info->abi_version);

    uint32_t host_flags = NTR_HOST_FLAG_NONE;
    if (suspend_state) host_flags |= NTR_HOST_FLAG_SUSPEND_STATE;
    if (touch_layout == "phone") host_flags |= NTR_HOST_FLAG_PHONE_LAYOUT;

    NtrHostContext ctx{};
    ctx.magic = NTR_MODULE_MAGIC;
    ctx.struct_size = sizeof(NtrHostContext);
    ctx.abi_version = NTR_MODULE_ABI_VERSION;
    ctx.flags = host_flags;
    ctx.host_app_id = host_app_id.c_str();
    ctx.engine_version = engine_version.c_str();
    ctx.module_dir = module_dir.c_str();
    ctx.data_dir = data_dir.c_str();
    ctx.pak_path = pak_path.empty() ? nullptr : pak_path.c_str();
    ctx.game_code = resolved_game_code.c_str();
    ctx.argc = int(forward_args.size());
    ctx.argv = forward_args.empty() ? nullptr : forward_args.data();
    ctx.on_log = &module_log_sink;
    ctx.user_data = nullptr;

    const int rc = module.run(ctx, err);
    if (!err.empty()) {
        host_log_error("[host] module invocation rejected: %s", err.c_str());
        return 4;
    }
    return rc;
}
