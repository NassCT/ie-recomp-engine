// Unit tests for the Decision 0010 dynamic game module ABI, manifest validator, .iemod/.zip
// installer, dlopen/dlsym loader (runtime/src/module_loader.cpp), host loader shim
// (android/host/host_loader.cpp) and mobile config defaults (runtime/src/config.cpp).
//
// Driven by tools/tests/test_android.py on Linux x86_64 with real compiled test shared libraries
// (libie1.so, libie2.so, libbad_abi.so, libbad_magic.so, libbad_engine.so, libstandalone.so,
// libno_symbols.so, libie_recomp_host.so) and .iemod archives. Prints "ok" on success.
#include <ntr/common.h>
#include <ntr/module_abi.h>
#include <ntr/module_loader.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifndef _WIN32
#include <dlfcn.h>
#include <sys/stat.h>
#endif

namespace ntr {
void log_printf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    std::vfprintf(stderr, fmt, args);
    va_end(args);
}
}  // namespace ntr

namespace {

namespace fs = std::filesystem;

int g_failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++g_failures;
    }
}

struct LogCapture {
    std::vector<std::string> lines;
};

void capture_log(const char* msg, void* user) {
    if (msg && user) static_cast<LogCapture*>(user)->lines.emplace_back(msg);
}

void test_manifest_validation_and_roundtrip(const std::string& engine_ver) {
    ntr::ModuleManifest m;
    m.format_version = 1;
    m.abi_version = NTR_MODULE_ABI_VERSION;
    m.host_only = true;
    m.engine_version = engine_ver;
    m.sdl_version = "3.4.18";
    m.abi = "x86_64";
    m.module_id = "ie2firestorm";
    m.game_id = "ie2fr";
    m.game_code = "BEEF";
    m.region = "FRA";
    m.languages = {"fr"};
    m.title = "Inazuma Eleven 2 - Tempête de Feu";
    m.subtitle = "Tempête de Feu";
    m.library = "lib/x86_64/libie2.so";
    m.library_sha256 = std::string(64, 'a');
    m.pak = "game/ie2firestorm.pak";
    m.pak_sha256 = std::string(64, 'b');
    m.achievements = "game/achievements/achievements.json";
    m.signer_fingerprint = std::string(64, 'c');

    const std::string text = ntr::write_module_manifest(m);
    ntr::ModuleManifest parsed;
    std::string err;
    check(ntr::parse_module_manifest(text, parsed, err), "manifest round-trip parse: " + err);
    check(ntr::validate_module_manifest(parsed, engine_ver, "x86_64", err), "manifest valid: " + err);
    check(parsed.module_id == "ie2firestorm" && parsed.game_code == "BEEF" && parsed.host_only,
          "manifest fields preserved");
    check(parsed.languages.size() == 1 && parsed.languages[0] == "fr", "manifest languages preserved");

    // Reject standalone / non-host-only modules (Decision 0010).
    {
        ntr::ModuleManifest bad = parsed;
        bad.host_only = false;
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject host_only=false");
    }
    // Reject mismatched engine version.
    {
        ntr::ModuleManifest bad = parsed;
        bad.engine_version = "0.0.1";
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject engine version mismatch");
    }
    // Reject mismatched ABI version.
    {
        ntr::ModuleManifest bad = parsed;
        bad.abi_version = 99;
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject ABI version mismatch");
    }
    // Reject mismatched CPU ABI.
    {
        ntr::ModuleManifest bad = parsed;
        bad.abi = "armeabi-v7a";
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject CPU ABI mismatch");
    }
    // Reject path traversal and unsafe module ids.
    {
        ntr::ModuleManifest bad = parsed;
        bad.library = "../libie2.so";
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject traversal in library");
    }
    {
        ntr::ModuleManifest bad = parsed;
        bad.library = "/tmp/libie2.so";
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject absolute library path");
    }
    {
        ntr::ModuleManifest bad = parsed;
        bad.module_id = "../escape";
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject traversal module_id");
    }
    {
        ntr::ModuleManifest bad = parsed;
        bad.library_sha256 = "not-a-sha256";
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject malformed library sha256");
    }
    {
        ntr::ModuleManifest bad = parsed;
        bad.pak_sha256.clear();
        check(!ntr::validate_module_manifest(bad, engine_ver, "x86_64", err), "reject pak without sha256");
    }
}

void test_mobile_config_defaults() {
    ntr::config_set_mobile_defaults(true, true);
    check(ntr::config_default("video", "layout") == "phone", "mobile default layout is phone");
    check(ntr::config_default("video", "resolution_3d") == "1", "mobile default resolution_3d is 1");
    check(ntr::config_default("game", "suspend_state") == "true", "mobile default suspend_state is true");
    check(ntr::config_default("touch", "controls") == "auto", "mobile default touch controls is auto");
}

void test_bad_libraries(const fs::path& libs_dir, const std::string& engine_ver) {
    struct Case {
        const char* file;
        const char* label;
    };
    const Case cases[] = {
        {"libbad_abi.so", "wrong ABI version"},
        {"libbad_magic.so", "wrong ABI magic"},
        {"libbad_engine.so", "wrong engine version"},
        {"libstandalone.so", "missing NTR_MODULE_FLAG_HOST_ONLY"},
        {"libno_symbols.so", "missing exported ABI symbols"},
    };
    for (const Case& c : cases) {
        ntr::DynamicGameModule mod;
        std::string err;
        const bool loaded = mod.load_library((libs_dir / c.file).string(), engine_ver, err);
        check(!loaded && !mod.is_loaded(), std::string("reject ") + c.label + " (err=" + err + ")");
    }
}

void test_bundle_install_and_dynamic_load(const fs::path& work, const std::string& engine_ver,
                                          const std::string& ie1_bundle, const std::string& ie2_bundle,
                                          const std::string& traversal_bundle, const std::string& bad_sha_bundle,
                                          const std::string& symlink_bundle, const std::string& dup_bundle,
                                          const std::string& non_elf_bundle, const std::string& signer_fp,
                                          const std::string& host_lib) {
    const fs::path modules_root = work / "private" / "modules";
    const fs::path data_root = work / "private" / "data";
    std::string err;

    // 1. Reject traversal, bad SHA-256, symlink, duplicate-entry & non-ELF bundles before touching modules_root.
    {
        ntr::ModuleInstallOptions opts;
        opts.expected_engine_version = engine_ver;
        opts.expected_abi = "x86_64";
        ntr::ModuleManifest out;
        check(!ntr::install_module_bundle(traversal_bundle, modules_root.string(), opts, out, err),
              "reject Zip Slip traversal bundle");
        check(!ntr::install_module_bundle(bad_sha_bundle, modules_root.string(), opts, out, err),
              "reject bad SHA-256 bundle");
        check(!ntr::install_module_bundle(symlink_bundle, modules_root.string(), opts, out, err),
              "reject ZIP symlink bundle");
        check(!ntr::install_module_bundle(dup_bundle, modules_root.string(), opts, out, err),
              "reject duplicate-entry bundle");
        check(!ntr::install_module_bundle(non_elf_bundle, modules_root.string(), opts, out, err),
              "reject non-ELF .so bundle even with matching SHA-256");
    }

    // 2. Reject untrusted signer fingerprint when pinned to another key.
    {
        ntr::ModuleInstallOptions opts;
        opts.expected_engine_version = engine_ver;
        opts.expected_abi = "x86_64";
        opts.expected_signer_fingerprint = std::string(64, 'f');
        ntr::ModuleManifest out;
        check(!ntr::install_module_bundle(ie2_bundle, modules_root.string(), opts, out, err),
              "reject mismatched signer fingerprint");
    }

    // 3. Install IE1 and IE2 bundles with read-only libraries.
    ntr::ModuleInstallOptions opts;
    opts.expected_engine_version = engine_ver;
    opts.expected_abi = "x86_64";
    opts.set_library_readonly = true;

    ntr::ModuleManifest ie1_manifest;
    check(ntr::install_module_bundle(ie1_bundle, modules_root.string(), opts, ie1_manifest, err),
          "install IE1 .iemod bundle: " + err);
    check(ie1_manifest.module_id == "ie1" && ie1_manifest.game_code == "YEEF", "IE1 manifest id & code");

    opts.expected_signer_fingerprint = signer_fp;
    opts.require_pak = true;
    ntr::ModuleManifest ie2_manifest;
    check(ntr::install_module_bundle(ie2_bundle, modules_root.string(), opts, ie2_manifest, err),
          "install IE2 .iemod bundle: " + err);
    check(ie2_manifest.module_id == "ie2firestorm" && ie2_manifest.game_code == "BEEF", "IE2 manifest id & code");

    // Re-installing over an existing read-only library must succeed cleanly.
    check(ntr::install_module_bundle(ie2_bundle, modules_root.string(), opts, ie2_manifest, err),
          "re-install IE2 .iemod over read-only library: " + err);

    // 4. Discover installed modules (multiple games inside the single host app!).
    const std::vector<ntr::ModuleManifest> installed = ntr::discover_installed_modules(modules_root.string());
    check(installed.size() == 2, "discovered 2 installed modules");
    if (installed.size() == 2) {
        check(installed[0].module_id == "ie1" && installed[1].module_id == "ie2firestorm",
              "discovered modules sorted by module_id");
    }

    // 5. Verify read-only permission on extracted .so (Android 14+ W^X safety).
#ifndef _WIN32
    const fs::path ie2_so = modules_root / "ie2firestorm" / ie2_manifest.library;
    struct stat st{};
    check(stat(ie2_so.c_str(), &st) == 0 && (st.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0,
          "extracted libie2.so is read-only");
#endif

    // 6. Load and execute both IE1 and IE2 modules via DynamicGameModule (dlopen/dlsym).
    ntr::ModuleLoadOptions load_opts;
    load_opts.expected_host_app_id = NTR_HOST_APP_ID;
    load_opts.expected_engine_version = engine_ver;
    load_opts.expected_abi = "x86_64";
    load_opts.verify_sha256 = true;
    load_opts.require_readonly_library = true;

    {
        ntr::DynamicGameModule ie1;
        check(ie1.load_from_dir((modules_root / "ie1").string(), load_opts, err), "load IE1 module: " + err);
        check(ie1.is_loaded() && ie1.info() != nullptr, "IE1 module loaded");
        if (ie1.is_loaded()) {
            check(std::strcmp(ie1.info()->game_id, "ie1") == 0, "IE1 info game_id");
            check(std::strcmp(ie1.info()->lib_stem, "ie1") == 0, "IE1 info lib_stem");
            LogCapture logs;
            NtrHostContext ctx{};
            ctx.magic = NTR_MODULE_MAGIC;
            ctx.struct_size = sizeof(NtrHostContext);
            ctx.abi_version = NTR_MODULE_ABI_VERSION;
            ctx.flags = NTR_HOST_FLAG_SUSPEND_STATE | NTR_HOST_FLAG_PHONE_LAYOUT;
            ctx.host_app_id = NTR_HOST_APP_ID;
            ctx.engine_version = engine_ver.c_str();
            const std::string mdir = (modules_root / "ie1").string();
            const std::string ddir = (data_root / "ie1").string();
            ctx.module_dir = mdir.c_str();
            ctx.data_dir = ddir.c_str();
            ctx.game_code = "YEEF";
            ctx.on_log = &capture_log;
            ctx.user_data = &logs;
            const int rc = ie1.run(ctx, err);
            check(rc == 11 && err.empty(), "IE1 module run returned 11: " + err);
            check(!logs.lines.empty() && logs.lines[0].find("ie1") != std::string::npos, "IE1 log callback called");
        }
    }

    {
        ntr::DynamicGameModule ie2;
        check(ie2.load_from_dir((modules_root / "ie2firestorm").string(), load_opts, err),
              "load IE2 module: " + err);
        check(ie2.is_loaded() && ie2.info() != nullptr, "IE2 module loaded");
        if (ie2.is_loaded()) {
            const std::string mdir = (modules_root / "ie2firestorm").string();
            const std::string ddir = (data_root / "ie2firestorm").string();
            const std::string pak = (modules_root / "ie2firestorm" / ie2_manifest.pak).string();
            LogCapture logs;
            NtrHostContext ctx{};
            ctx.magic = NTR_MODULE_MAGIC;
            ctx.struct_size = sizeof(NtrHostContext);
            ctx.abi_version = NTR_MODULE_ABI_VERSION;
            ctx.flags = NTR_HOST_FLAG_SUSPEND_STATE | NTR_HOST_FLAG_PHONE_LAYOUT;
            ctx.host_app_id = NTR_HOST_APP_ID;
            ctx.engine_version = engine_ver.c_str();
            ctx.module_dir = mdir.c_str();
            ctx.data_dir = ddir.c_str();
            ctx.pak_path = pak.c_str();
            ctx.game_code = "BEEF";
            ctx.on_log = &capture_log;
            ctx.user_data = &logs;

            // Reject foreign host app id (Decision 0010).
            NtrHostContext bad_host = ctx;
            bad_host.host_app_id = "com.example.unauthorized";
            check(ie2.run(bad_host, err) == -1, "reject foreign host_app_id");

            // Reject wrong host ABI version.
            NtrHostContext bad_abi = ctx;
            bad_abi.abi_version = 77;
            check(ie2.run(bad_abi, err) == -1, "reject wrong host ABI version");

            // Reject truncated struct_size, invalid argc/argv, null argv entry, and malformed game_code.
            NtrHostContext trunc_ctx = ctx;
            trunc_ctx.struct_size = sizeof(NtrHostContext) - 8;
            check(ie2.run(trunc_ctx, err) == -1, "reject truncated NtrHostContext struct_size");

            NtrHostContext bad_argc = ctx;
            bad_argc.argc = -1;
            check(ie2.run(bad_argc, err) == -1, "reject negative host argc");

            NtrHostContext null_argv = ctx;
            null_argv.argc = 1;
            null_argv.argv = nullptr;
            check(ie2.run(null_argv, err) == -1, "reject argc > 0 with null argv");

            char* argv_with_null[] = {nullptr};
            NtrHostContext null_elem = ctx;
            null_elem.argc = 1;
            null_elem.argv = argv_with_null;
            check(ie2.run(null_elem, err) == -1, "reject null argv element");

            NtrHostContext bad_code = ctx;
            bad_code.game_code = "beef";
            check(ie2.run(bad_code, err) == -1, "reject lowercase game_code in host context");

            // Valid host launch succeeds and receives suspend_state + phone_layout flags.
            err.clear();
            const int rc = ie2.run(ctx, err);
            check(rc == 42 && err.empty(), "IE2 module run returned 42: " + err);
            check(!logs.lines.empty() && logs.lines[0].find("suspend=1 phone=1") != std::string::npos,
                  "IE2 received suspend_state and phone_layout defaults");
        }
    }

    // 7. End-to-end test of libie_recomp_host.so (ntr_android_host_main).
#ifndef _WIN32
    {
        void* h = dlopen(host_lib.c_str(), RTLD_NOW | RTLD_LOCAL);
        check(h != nullptr, std::string("dlopen libie_recomp_host.so: ") + (dlerror() ? dlerror() : ""));
        if (h) {
            using HostMainFn = int (*)(int, char**);
            auto host_main = reinterpret_cast<HostMainFn>(dlsym(h, "ntr_android_host_main"));
            check(host_main != nullptr, "dlsym ntr_android_host_main");
            if (host_main) {
                std::string mdir = (modules_root / "ie2firestorm").string();
                std::string ddir = (data_root / "ie2firestorm").string();
                std::string pak = (modules_root / "ie2firestorm" / ie2_manifest.pak).string();
                std::string a0 = "ie_recomp_host";
                std::string a1 = "--host-app-id";
                std::string a2 = NTR_HOST_APP_ID;
                std::string a3 = "--engine-version";
                std::string a4 = engine_ver;
                std::string a5 = "--abi";
                std::string a6 = "x86_64";
                std::string a7 = "--module-dir";
                std::string a8 = mdir;
                std::string a9 = "--data-dir";
                std::string a10 = ddir;
                std::string a11 = "--pak";
                std::string a12 = pak;
                std::string a13 = "--game-code";
                std::string a14 = "BEEF";
                std::string a15 = "--suspend-state";
                std::string a16 = "true";
                std::string a17 = "--touch-layout";
                std::string a18 = "phone";
                std::string a19 = "--require-readonly";
                std::string a20 = "true";
                char* argv[] = {a0.data(),  a1.data(),  a2.data(),  a3.data(),  a4.data(),  a5.data(),  a6.data(),
                                a7.data(),  a8.data(),  a9.data(),  a10.data(), a11.data(), a12.data(), a13.data(),
                                a14.data(), a15.data(), a16.data(), a17.data(), a18.data(), a19.data(), a20.data()};
                const int rc = host_main(21, argv);
                check(rc == 42, "libie_recomp_host.so end-to-end launch returned 42 (got " + std::to_string(rc) + ")");

                // Foreign host app id rejected by host loader shim too.
                std::string foreign = "com.example.rogue";
                argv[2] = foreign.data();
                const int bad_rc = host_main(21, argv);
                check(bad_rc == 4, "libie_recomp_host.so rejected foreign host_app_id (got " + std::to_string(bad_rc) + ")");
                argv[2] = a2.data();

                // Unsupported game_code rejected by host loader shim.
                std::string bad_code_arg = "ZZZZ";
                argv[14] = bad_code_arg.data();
                const int bad_code_rc = host_main(21, argv);
                check(bad_code_rc == 4,
                      "libie_recomp_host.so rejected unsupported --game-code (got " + std::to_string(bad_code_rc) + ")");
                argv[14] = a14.data();

                // --pak escaping --module-dir rejected by host loader shim.
                const fs::path outside_pak = work / "outside.pak";
                {
                    FILE* pf = std::fopen(outside_pak.c_str(), "wb");
                    if (pf) {
                        std::fwrite("NTRPAK", 1, 6, pf);
                        std::fclose(pf);
                    }
                }
                std::string outside_pak_s = outside_pak.string();
                argv[12] = outside_pak_s.data();
                const int bad_pak_rc = host_main(21, argv);
                check(bad_pak_rc == 3,
                      "libie_recomp_host.so rejected escaping --pak (got " + std::to_string(bad_pak_rc) + ")");
                argv[12] = a12.data();
            }
            dlclose(h);
        }
    }

    // 8. Writable .so rejected when require_readonly_library=true; corrupted .so rejected by SHA-256.
    {
        check(chmod(ie2_so.c_str(), S_IRUSR | S_IWUSR) == 0, "chmod writable for negative test");
        ntr::DynamicGameModule mod;
        check(!mod.load_from_dir((modules_root / "ie2firestorm").string(), load_opts, err),
              "reject writable .so when require_readonly_library=true");

        // Append a byte to tamper the .so, make read-only again, confirm SHA-256 catches it.
        FILE* f = std::fopen(ie2_so.c_str(), "ab");
        check(f != nullptr, "open .so for tamper test");
        if (f) {
            std::fputc(0x55, f);
            std::fclose(f);
        }
        check(chmod(ie2_so.c_str(), S_IRUSR | S_IRGRP | S_IROTH) == 0, "chmod read-only after tamper");
        check(!mod.load_from_dir((modules_root / "ie2firestorm").string(), load_opts, err),
              "reject tampered .so via SHA-256");
    }
#endif
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 12) {
        std::printf("usage: %s <work_dir> <libs_dir> <engine_ver> <ie1.iemod> <ie2.iemod> <traversal.iemod> <bad_sha.iemod> <symlink.iemod> <dup.iemod> <non_elf.iemod> <signer_fp> <libie_recomp_host.so>\n",
                    argv[0]);
        return 2;
    }
    const fs::path work = argv[1];
    const fs::path libs = argv[2];
    const std::string engine_ver = argv[3];
    const std::string ie1_bundle = argv[4];
    const std::string ie2_bundle = argv[5];
    const std::string traversal_bundle = argv[6];
    const std::string bad_sha_bundle = argv[7];
    const std::string symlink_bundle = argv[8];
    const std::string dup_bundle = argv[9];
    const std::string non_elf_bundle = argv[10];
    const std::string signer_fp = argv[11];
    const std::string host_lib = argv[12];

    test_manifest_validation_and_roundtrip(engine_ver);
    test_mobile_config_defaults();
    test_bad_libraries(libs, engine_ver);
    test_bundle_install_and_dynamic_load(work, engine_ver, ie1_bundle, ie2_bundle, traversal_bundle, bad_sha_bundle,
                                         symlink_bundle, dup_bundle, non_elf_bundle, signer_fp, host_lib);

    if (g_failures > 0) {
        std::printf("%d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
