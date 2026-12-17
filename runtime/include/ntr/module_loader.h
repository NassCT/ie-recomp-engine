// Dynamic game module manifest, bundle installer and dlopen/dlsym loader
// (roadmap 2.7.e, decision 0010).
//
// Used by the single Android host app (and unit-tested natively on Linux x86_64) to validate
// module.json manifests, unpack .iemod/.zip game modules into private storage with read-only
// shared libraries, verify SHA-256 digests and ABI compatibility, and invoke game modules
// (libie1.so, libie2.so, ...) exclusively from the host application.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <ntr/module_abi.h>

namespace ntr {

struct ModuleManifest {
    int format_version = int(NTR_MODULE_FORMAT_VERSION);
    uint32_t abi_version = NTR_MODULE_ABI_VERSION;
    std::string engine_version;
    std::string sdl_version;
    std::string abi;                 // e.g. "arm64-v8a", "x86_64"
    std::string module_id;           // e.g. "ie1", "ie2firestorm", "ie2blizzard"
    std::string game_id;             // e.g. "ie1", "ie2fr", "ie2en"
    std::string game_code;           // 4-char NDS game code, e.g. "YEEF", "BEEF", "BEBF"
    std::string region;              // e.g. "FRA", "EUR"
    std::vector<std::string> languages;
    std::string title;
    std::string subtitle;
    std::string library;             // relative path, e.g. "lib/arm64-v8a/libie2.so"
    std::string library_sha256;      // 64 lowercase hex characters
    std::string pak;                 // optional relative path, e.g. "game/ie2firestorm.pak"
    std::string pak_sha256;          // 64 lowercase hex characters when `pak` is non-empty
    std::string achievements;        // optional relative path to achievements.json
    std::string signer_fingerprint;  // optional 64 lowercase hex SHA-256 of the player PC cert
    std::string signature;           // optional signature payload
    bool host_only = true;           // must remain true (decision 0010)
};

struct ModuleInstallOptions {
    std::string expected_engine_version;
    std::string expected_abi;
    std::string expected_signer_fingerprint;  // if non-empty, bundle signer must match
    bool set_library_readonly = true;         // Android 14+ safer dynamic code loading
    bool require_pak = false;                 // require `pak` entry in manifest & archive
};

struct ModuleLoadOptions {
    std::string expected_host_app_id = NTR_HOST_APP_ID;
    std::string expected_engine_version;
    std::string expected_abi;
    bool verify_sha256 = true;
    bool require_readonly_library = false;
};

// Path and identifier validation helpers (never allow path traversal or absolute paths).
bool is_safe_module_id(const std::string& id);
bool is_safe_relative_path(const std::string& rel);
bool is_valid_sha256_hex(const std::string& hex);
bool module_codes_contain(const char* csv_codes, const std::string& code);

// Parses, loads, serializes and validates module.json metadata.
bool parse_module_manifest(const std::string& json_text, ModuleManifest& out, std::string& error);
bool load_module_manifest(const std::string& path, ModuleManifest& out, std::string& error);
std::string write_module_manifest(const ModuleManifest& manifest);
bool validate_module_manifest(const ModuleManifest& manifest, const std::string& expected_engine_version,
                              const std::string& expected_abi, std::string& error);

// Validates a host context before handing control to a loaded game module.
bool validate_host_context(const NtrHostContext& host, const std::string& expected_host_app_id,
                           const std::string& expected_engine_version, std::string& error);

// Installs a .iemod/.zip game module archive into `<modules_root>/<module_id>/`, verifying
// manifest metadata, path safety, SHA-256 digests, optional signer fingerprint, and marking
// the unpacked shared library read-only when requested.
bool install_module_bundle(const std::string& bundle_path, const std::string& modules_root,
                           const ModuleInstallOptions& options, ModuleManifest& installed, std::string& error);

// Scans `<modules_root>/*/module.json` and returns valid manifests sorted by module_id.
std::vector<ModuleManifest> discover_installed_modules(const std::string& modules_root);

// RAII dynamic loader (dlopen/dlsym on POSIX/Android, LoadLibraryW/GetProcAddress on Windows)
// for a single host-loaded game module shared library (libie1.so, libie2.so, ...).
class DynamicGameModule {
public:
    DynamicGameModule() = default;
    ~DynamicGameModule();

    DynamicGameModule(const DynamicGameModule&) = delete;
    DynamicGameModule& operator=(const DynamicGameModule&) = delete;
    DynamicGameModule(DynamicGameModule&& other) noexcept;
    DynamicGameModule& operator=(DynamicGameModule&& other) noexcept;

    // Validates `<module_dir>/module.json`, checks library containment, optional read-only
    // permission and SHA-256 digest, loads the shared library and verifies its C ABI metadata
    // against both the manifest and host expectations.
    bool load_from_dir(const std::string& module_dir, const ModuleLoadOptions& options, std::string& error);

    // Direct shared library probe/load (verifies ABI version, magic, struct size, HOST_ONLY
    // flag and optional engine_version without reading module.json).
    bool load_library(const std::string& library_path, const std::string& expected_engine_version,
                      std::string& error);

    // Validates `host` and invokes ntr_module_run(&host). Returns -1 on validation error.
    int run(const NtrHostContext& host, std::string& error) const;

    void unload();

    bool is_loaded() const { return handle_ != nullptr; }
    const NtrModuleInfo* info() const { return info_; }
    const ModuleManifest& manifest() const { return manifest_; }
    bool has_manifest() const { return has_manifest_; }
    const std::string& library_path() const { return library_path_; }
    const std::string& module_dir() const { return module_dir_; }

private:
    void* handle_ = nullptr;
    NtrModuleDescribeFn describe_fn_ = nullptr;
    NtrModuleRunFn run_fn_ = nullptr;
    const NtrModuleInfo* info_ = nullptr;
    ModuleManifest manifest_{};
    bool has_manifest_ = false;
    std::string library_path_;
    std::string module_dir_;
    std::string expected_host_app_id_ = NTR_HOST_APP_ID;
};

}  // namespace ntr
