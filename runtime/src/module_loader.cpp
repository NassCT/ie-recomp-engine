// Dynamic game module manifest, bundle installer and dlopen/dlsym loader
// (roadmap 2.7.e, decision 0010).
//
// Enforces the single host application contract: game shared libraries (libie1.so, libie2.so, ...)
// carry a C ABI descriptor (NtrModuleInfo) with NTR_MODULE_FLAG_HOST_ONLY and are loaded only
// by the single host app after manifest, path, read-only and SHA-256 verification.
#include <ntr/module_loader.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <sys/stat.h>
#endif

#include <ntr/common.h>
#include <ntr/json.h>
#include <ntr/package.h>

namespace ntr {

namespace fs = std::filesystem;

namespace {

constexpr size_t kMaxManifestBytes = 256 * 1024;
constexpr size_t kMaxBundleEntries = 1024;
constexpr uint64_t kMaxBundleBytes = uint64_t(1024) << 20;  // 1 GiB uncompressed budget
constexpr char kManifestFileName[] = "module.json";

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool read_file_text(const fs::path& path, size_t max_bytes, std::string& out, std::string& error) {
    FILE* f = open_file(path, "rb");
    if (!f) {
        error = "cannot open " + utf8_string(path);
        return false;
    }
    out.clear();
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        if (out.size() + n > max_bytes) {
            std::fclose(f);
            error = "file exceeds size limit: " + utf8_string(path);
            return false;
        }
        out.append(buf, n);
    }
    const bool read_err = std::ferror(f) != 0;
    std::fclose(f);
    if (read_err) {
        error = "cannot read " + utf8_string(path);
        return false;
    }
    return true;
}

bool read_int_field(const Json& root, const char* key, uint64_t& out, std::string& error) {
    const Json& v = root.get(key);
    if (v.type() != Json::Type::Number) {
        error = std::string("module.json: ") + key + " must be a number";
        return false;
    }
    const double n = v.as_number(-1.0);
    if (!std::isfinite(n) || n < 0.0 || std::floor(n) != n || n > double(UINT32_MAX)) {
        error = std::string("module.json: ") + key + " must be a non-negative integer";
        return false;
    }
    out = uint64_t(n);
    return true;
}

bool has_library_filename(const std::string& rel) {
    const size_t slash = rel.rfind('/');
    const std::string name = slash == std::string::npos ? rel : rel.substr(slash + 1);
    if (name.size() < 7) return false;  // e.g. "liba.so"
    auto ends_with = [&](const char* suffix) {
        const size_t slen = std::strlen(suffix);
        return name.size() > slen && name.compare(name.size() - slen, slen, suffix) == 0;
    };
    if (ends_with(".so") || ends_with(".dylib")) {
        return name.rfind("lib", 0) == 0;
    }
    if (ends_with(".dll")) {
        return true;
    }
    return false;
}

bool has_valid_so_magic(const fs::path& path, const std::string& rel, std::string& error) {
    if (rel.size() < 3 || rel.compare(rel.size() - 3, 3, ".so") != 0) return true;
    FILE* f = open_file(path, "rb");
    if (!f) {
        error = "cannot open module library for ELF verification: " + utf8_string(path);
        return false;
    }
    uint8_t magic[4] = {};
    const size_t got = std::fread(magic, 1, sizeof magic, f);
    std::fclose(f);
    if (got != 4 || magic[0] != 0x7Fu || magic[1] != 'E' || magic[2] != 'L' || magic[3] != 'F') {
        error = "module library is not a valid ELF shared object: " + rel;
        return false;
    }
    return true;
}

bool is_path_within(const fs::path& base, const fs::path& candidate) {
    std::error_code ec;
    const fs::path canon_base = fs::weakly_canonical(base, ec);
    if (ec) return false;
    const fs::path canon_cand = fs::weakly_canonical(candidate, ec);
    if (ec) return false;
    auto b_it = canon_base.begin();
    auto c_it = canon_cand.begin();
    for (; b_it != canon_base.end(); ++b_it, ++c_it) {
        if (c_it == canon_cand.end() || *b_it != *c_it) return false;
    }
    return c_it != canon_cand.end();
}

bool set_file_readonly(const fs::path& path, std::string& error) {
#ifdef _WIN32
    std::error_code ec;
    fs::permissions(path, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove, ec);
    if (ec) {
        error = "cannot set read-only permissions on " + utf8_string(path) + ": " + ec.message();
        return false;
    }
    return true;
#else
    if (chmod(path.c_str(), S_IRUSR | S_IRGRP | S_IROTH) != 0) {
        error = "cannot set read-only permissions on " + utf8_string(path);
        return false;
    }
    return true;
#endif
}

bool is_file_readonly(const fs::path& path) {
#ifdef _WIN32
    std::error_code ec;
    const fs::perms p = fs::status(path, ec).permissions();
    if (ec) return false;
    return (p & fs::perms::owner_write) == fs::perms::none;
#else
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return false;
    return (st.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) == 0;
#endif
}

// Restores owner write permissions on files inside `dir` before removal so read-only
// shared libraries can be cleanly replaced during module upgrades.
void remove_tree_force_writable(const fs::path& dir) {
    std::error_code ec;
    if (!fs::exists(dir, ec)) return;
    if (fs::is_directory(dir, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(dir, ec)) {
            std::error_code perm_ec;
            fs::permissions(entry.path(), fs::perms::owner_write | fs::perms::owner_read, fs::perm_options::add,
                            perm_ec);
        }
    }
    fs::remove_all(dir, ec);
}

bool write_entry_to_file(const ModPackage& pkg, const ModPackage::Entry& e, const fs::path& dst, std::string& error) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec) {
        error = "cannot create directory for " + utf8_string(dst);
        return false;
    }
    FILE* out = open_file(dst, "wb");
    if (!out) {
        error = "cannot create " + utf8_string(dst);
        return false;
    }
    bool ok = true;
    if (const uint8_t* data = pkg.direct(e)) {
        constexpr size_t kChunk = size_t(4) << 20;
        for (uint64_t at = 0; ok && at < e.size; at += kChunk) {
            const size_t n = size_t(std::min<uint64_t>(kChunk, e.size - at));
            ok = std::fwrite(data + at, 1, n, out) == n;
        }
        if (ok && pkg.is_zip() && crc32(data, size_t(e.size)) != e.crc) {
            ok = false;
            error = "CRC-32 mismatch for " + e.path;
        }
    } else {
        std::vector<uint8_t> bytes;
        ok = pkg.read(e, bytes, error) &&
             (bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), out) == bytes.size());
    }
    if (std::fclose(out) != 0) ok = false;
    if (!ok) {
        if (error.empty()) error = "cannot write " + utf8_string(dst);
        fs::remove(dst, ec);
    }
    return ok;
}

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string& text) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    std::wstring wide(n > 0 ? size_t(n - 1) : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), n);
    return wide;
}
#endif

void* native_open_library(const std::string& path, std::string& error) {
#ifdef _WIN32
    HMODULE mod = LoadLibraryW(utf8_to_wide(path).c_str());
    if (!mod) {
        error = "LoadLibrary failed for " + path + " (code " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    return static_cast<void*>(mod);
#else
    dlerror();  // clear previous message
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* msg = dlerror();
        error = "dlopen failed for " + path + (msg ? std::string(": ") + msg : "");
        return nullptr;
    }
    return handle;
#endif
}

void* native_get_symbol(void* handle, const char* symbol, std::string& error) {
#ifdef _WIN32
    FARPROC sym = GetProcAddress(static_cast<HMODULE>(handle), symbol);
    if (!sym) {
        error = std::string("symbol ") + symbol + " unavailable in module";
        return nullptr;
    }
    return reinterpret_cast<void*>(sym);
#else
    dlerror();
    void* sym = dlsym(handle, symbol);
    const char* msg = dlerror();
    if (msg || !sym) {
        error = std::string("symbol ") + symbol + " unavailable in module" + (msg ? std::string(": ") + msg : "");
        return nullptr;
    }
    return sym;
#endif
}

void native_close_library(void* handle) {
    if (!handle) return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

bool validate_module_info_struct(const NtrModuleInfo* info, const std::string& expected_engine_version,
                                 std::string& error) {
    if (!info) {
        error = "ntr_module_describe returned null";
        return false;
    }
    if (info->magic != NTR_MODULE_MAGIC) {
        error = "invalid module ABI magic";
        return false;
    }
    if (info->struct_size < sizeof(NtrModuleInfo)) {
        error = "incompatible NtrModuleInfo struct size";
        return false;
    }
    if (info->abi_version != NTR_MODULE_ABI_VERSION) {
        error = "incompatible module ABI version " + std::to_string(info->abi_version) + " (host expects " +
                std::to_string(NTR_MODULE_ABI_VERSION) + ")";
        return false;
    }
    if ((info->flags & NTR_MODULE_FLAG_HOST_ONLY) == 0) {
        error = "module refuses host-only policy (NTR_MODULE_FLAG_HOST_ONLY required)";
        return false;
    }
    if (!info->engine_version || info->engine_version[0] == '\0') {
        error = "module engine_version is empty";
        return false;
    }
    if (!expected_engine_version.empty() && expected_engine_version != info->engine_version) {
        error = "module built for engine " + std::string(info->engine_version) + ", host requires " +
                expected_engine_version + " (rebuild the module on your PC)";
        return false;
    }
    if (!info->game_id || info->game_id[0] == '\0' || !info->lib_stem || info->lib_stem[0] == '\0' ||
        !info->title || info->title[0] == '\0' || !info->game_codes || info->game_codes[0] == '\0') {
        error = "module descriptor fields are incomplete";
        return false;
    }
    return true;
}

}  // namespace

// --- Validation helpers ---------------------------------------------------------------

bool is_safe_module_id(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isalnum(u) || c == '_' || c == '-')) return false;
    }
    return true;
}

bool is_safe_relative_path(const std::string& rel) {
    if (rel.empty() || rel.front() == '/' || rel.back() == '/') return false;
    size_t start = 0;
    while (start <= rel.size()) {
        const size_t slash = rel.find('/', start);
        const size_t end = slash == std::string::npos ? rel.size() : slash;
        if (end == start) return false;  // empty segment ("a//b")
        const std::string seg = rel.substr(start, end - start);
        if (seg == "." || seg == "..") return false;
        for (char c : seg) {
            if (c == '\\' || c == ':' || c == '\0') return false;
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    return true;
}

bool is_valid_sha256_hex(const std::string& hex) {
    if (hex.size() != 64) return false;
    for (char c : hex) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!std::isxdigit(u)) return false;
    }
    return true;
}

bool module_codes_contain(const char* csv_codes, const std::string& code) {
    if (!csv_codes || code.empty()) return false;
    std::string list(csv_codes);
    size_t start = 0;
    while (start <= list.size()) {
        const size_t comma = list.find(',', start);
        const size_t end = comma == std::string::npos ? list.size() : comma;
        std::string item = list.substr(start, end - start);
        while (!item.empty() && item.front() == ' ') item.erase(item.begin());
        while (!item.empty() && item.back() == ' ') item.pop_back();
        if (item == code) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

// --- Manifest parsing & writing -------------------------------------------------------

bool parse_module_manifest(const std::string& json_text, ModuleManifest& out, std::string& error) {
    Json root;
    if (!json_parse(json_text, root, error)) return false;
    if (!root.is_object()) {
        error = "module.json must be a JSON object";
        return false;
    }

    ModuleManifest m;
    uint64_t fmt = 0;
    uint64_t abi_ver = 0;
    if (!read_int_field(root, "format_version", fmt, error)) return false;
    if (!read_int_field(root, "abi_version", abi_ver, error)) return false;
    m.format_version = int(fmt);
    m.abi_version = uint32_t(abi_ver);

    m.engine_version = root.get("engine_version").as_string();
    m.sdl_version = root.get("sdl_version").as_string();
    m.abi = root.get("abi").as_string();
    m.module_id = root.get("module_id").as_string();
    m.game_id = root.get("game_id").as_string();
    m.game_code = root.get("game_code").as_string();
    m.region = root.get("region").as_string();
    m.title = root.get("title").as_string();
    m.subtitle = root.get("subtitle").as_string();
    m.library = root.get("library").as_string();
    m.library_sha256 = to_lower_ascii(root.get("library_sha256").as_string());
    m.pak = root.get("pak").as_string();
    m.pak_sha256 = to_lower_ascii(root.get("pak_sha256").as_string());
    m.achievements = root.get("achievements").as_string();
    m.signer_fingerprint = to_lower_ascii(root.get("signer_fingerprint").as_string());
    m.signature = root.get("signature").as_string();

    const Json& host_only_val = root.get("host_only");
    if (host_only_val.is_null()) {
        m.host_only = false;  // must be explicitly declared true
    } else if (host_only_val.type() != Json::Type::Bool) {
        error = "module.json: host_only must be a boolean";
        return false;
    } else {
        m.host_only = host_only_val.as_bool(false);
    }

    const Json& langs = root.get("languages");
    if (!langs.is_array()) {
        error = "module.json: languages must be an array";
        return false;
    }
    for (const Json& item : langs.items()) {
        if (!item.is_string() || item.as_string().empty()) {
            error = "module.json: each language must be a non-empty string";
            return false;
        }
        m.languages.push_back(item.as_string());
    }

    out = std::move(m);
    return true;
}

bool load_module_manifest(const std::string& path, ModuleManifest& out, std::string& error) {
    std::string text;
    if (!read_file_text(fs_path(path), kMaxManifestBytes, text, error)) return false;
    return parse_module_manifest(text, out, error);
}

std::string write_module_manifest(const ModuleManifest& m) {
    Json root = Json::object();
    root.set("format_version", m.format_version);
    root.set("abi_version", int(m.abi_version));
    root.set("host_only", m.host_only);
    root.set("engine_version", m.engine_version);
    root.set("sdl_version", m.sdl_version);
    root.set("abi", m.abi);
    root.set("module_id", m.module_id);
    root.set("game_id", m.game_id);
    root.set("game_code", m.game_code);
    root.set("region", m.region);
    Json langs = Json::array();
    for (const std::string& lang : m.languages) langs.push(lang);
    root.set("languages", std::move(langs));
    root.set("title", m.title);
    if (!m.subtitle.empty()) root.set("subtitle", m.subtitle);
    root.set("library", m.library);
    root.set("library_sha256", to_lower_ascii(m.library_sha256));
    if (!m.pak.empty()) {
        root.set("pak", m.pak);
        root.set("pak_sha256", to_lower_ascii(m.pak_sha256));
    }
    if (!m.achievements.empty()) root.set("achievements", m.achievements);
    if (!m.signer_fingerprint.empty()) root.set("signer_fingerprint", to_lower_ascii(m.signer_fingerprint));
    if (!m.signature.empty()) root.set("signature", m.signature);
    return json_write(root);
}

bool validate_module_manifest(const ModuleManifest& m, const std::string& expected_engine_version,
                              const std::string& expected_abi, std::string& error) {
    if (m.format_version != int(NTR_MODULE_FORMAT_VERSION)) {
        error = "unsupported module format_version " + std::to_string(m.format_version);
        return false;
    }
    if (m.abi_version != NTR_MODULE_ABI_VERSION) {
        error = "incompatible module abi_version " + std::to_string(m.abi_version) + " (host expects " +
                std::to_string(NTR_MODULE_ABI_VERSION) + ")";
        return false;
    }
    if (!m.host_only) {
        error = "module must set host_only=true (standalone execution is disabled)";
        return false;
    }
    if (m.engine_version.empty()) {
        error = "module.json: engine_version is empty";
        return false;
    }
    if (!expected_engine_version.empty() && m.engine_version != expected_engine_version) {
        error = "module built for engine " + m.engine_version + ", host requires " + expected_engine_version +
                " (rebuild the module on your PC)";
        return false;
    }
    if (m.abi.empty()) {
        error = "module.json: abi is empty";
        return false;
    }
    if (!expected_abi.empty() && m.abi != expected_abi) {
        error = "module ABI " + m.abi + " does not match host ABI " + expected_abi;
        return false;
    }
    if (!is_safe_module_id(m.module_id)) {
        error = "module.json: invalid module_id";
        return false;
    }
    if (m.game_id.empty() || !is_safe_module_id(m.game_id)) {
        error = "module.json: invalid game_id";
        return false;
    }
    if (m.game_code.size() != 4) {
        error = "module.json: game_code must be 4 characters";
        return false;
    }
    for (char c : m.game_code) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (!(std::isupper(u) || std::isdigit(u))) {
            error = "module.json: game_code must be uppercase alphanumeric";
            return false;
        }
    }
    if (m.region.empty() || m.languages.empty() || m.title.empty()) {
        error = "module.json: region, languages and title are required";
        return false;
    }
    if (!is_safe_relative_path(m.library) || !has_library_filename(m.library)) {
        error = "module.json: invalid library path";
        return false;
    }
    if (!is_valid_sha256_hex(m.library_sha256)) {
        error = "module.json: invalid library_sha256";
        return false;
    }
    if (!m.pak.empty()) {
        if (!is_safe_relative_path(m.pak)) {
            error = "module.json: invalid pak path";
            return false;
        }
        if (!is_valid_sha256_hex(m.pak_sha256)) {
            error = "module.json: invalid pak_sha256";
            return false;
        }
    }
    if (!m.achievements.empty() && !is_safe_relative_path(m.achievements)) {
        error = "module.json: invalid achievements path";
        return false;
    }
    if (!m.signer_fingerprint.empty() && !is_valid_sha256_hex(m.signer_fingerprint)) {
        error = "module.json: invalid signer_fingerprint";
        return false;
    }
    return true;
}

bool validate_host_context(const NtrHostContext& host, const std::string& expected_host_app_id,
                           const std::string& expected_engine_version, std::string& error) {
    if (host.magic != NTR_MODULE_MAGIC) {
        error = "invalid NtrHostContext magic";
        return false;
    }
    if (host.struct_size < sizeof(NtrHostContext)) {
        error = "incompatible NtrHostContext struct size";
        return false;
    }
    if (host.abi_version != NTR_MODULE_ABI_VERSION) {
        error = "incompatible NtrHostContext ABI version";
        return false;
    }
    if (!host.host_app_id || host.host_app_id[0] == '\0') {
        error = "host_app_id is required";
        return false;
    }
    const std::string want_app = expected_host_app_id.empty() ? std::string(NTR_HOST_APP_ID) : expected_host_app_id;
    if (want_app != host.host_app_id) {
        error = "unexpected host_app_id: " + std::string(host.host_app_id);
        return false;
    }
    if (!host.engine_version || host.engine_version[0] == '\0') {
        error = "host engine_version is required";
        return false;
    }
    if (!expected_engine_version.empty() && expected_engine_version != host.engine_version) {
        error = "host engine_version " + std::string(host.engine_version) + " does not match " +
                expected_engine_version;
        return false;
    }
    if (!host.module_dir || host.module_dir[0] == '\0' || !host.data_dir || host.data_dir[0] == '\0') {
        error = "host module_dir and data_dir are required";
        return false;
    }
    if (host.argc < 0 || (host.argc > 0 && !host.argv)) {
        error = "host argc/argv are invalid";
        return false;
    }
    for (int i = 0; i < host.argc; ++i) {
        if (!host.argv[i]) {
            error = "host argv contains null entry";
            return false;
        }
    }
    if (host.game_code && host.game_code[0] != '\0') {
        const size_t len = std::strlen(host.game_code);
        if (len != 4) {
            error = "host game_code must be 4 characters";
            return false;
        }
        for (size_t i = 0; i < 4; ++i) {
            const unsigned char u = static_cast<unsigned char>(host.game_code[i]);
            if (!(std::isupper(u) || std::isdigit(u))) {
                error = "host game_code must be uppercase alphanumeric";
                return false;
            }
        }
    }
    return true;
}

// --- Bundle installation & discovery --------------------------------------------------

bool install_module_bundle(const std::string& bundle_path, const std::string& modules_root,
                           const ModuleInstallOptions& options, ModuleManifest& installed, std::string& error) {
    error.clear();
    ModPackage pkg;
    if (!pkg.open(bundle_path, error)) return false;

    if (pkg.entries().empty()) {
        error = "module bundle is empty";
        return false;
    }
    if (pkg.entries().size() > kMaxBundleEntries) {
        error = "module bundle exceeds entry count limit";
        return false;
    }
    const ModPackage::Entry* manifest_entry = nullptr;
    std::set<std::string> seen_paths;
    uint64_t total_bytes = 0;
    for (const ModPackage::Entry& e : pkg.entries()) {
        if (e.is_symlink) {
            error = "symlink entry is forbidden in module bundle: " + e.path;
            return false;
        }
        if (!is_safe_relative_path(e.path)) {
            error = "unsafe path in module bundle: " + e.path;
            return false;
        }
        if (!seen_paths.insert(e.path).second) {
            error = "duplicate entry in module bundle: " + e.path;
            return false;
        }
        if (e.size > kMaxBundleBytes || total_bytes > kMaxBundleBytes - e.size) {
            error = "module bundle exceeds uncompressed size limit";
            return false;
        }
        total_bytes += e.size;
        if (e.path == kManifestFileName) manifest_entry = &e;
    }
    if (!manifest_entry) {
        error = "module.json is absent from module bundle";
        return false;
    }
    if (manifest_entry->size > kMaxManifestBytes) {
        error = "module.json exceeds size limit";
        return false;
    }

    std::vector<uint8_t> manifest_bytes;
    if (!pkg.read(*manifest_entry, manifest_bytes, error)) return false;
    const std::string manifest_text(reinterpret_cast<const char*>(manifest_bytes.data()), manifest_bytes.size());

    ModuleManifest manifest;
    if (!parse_module_manifest(manifest_text, manifest, error)) return false;
    if (!validate_module_manifest(manifest, options.expected_engine_version, options.expected_abi, error)) {
        return false;
    }
    if (options.require_pak && manifest.pak.empty()) {
        error = "module.json must specify a data package (pak)";
        return false;
    }
    if (!options.expected_signer_fingerprint.empty()) {
        const std::string want = to_lower_ascii(options.expected_signer_fingerprint);
        if (manifest.signer_fingerprint.empty() || manifest.signer_fingerprint != want) {
            error = "module signer fingerprint does not match trusted key";
            return false;
        }
    }

    const fs::path root = fs_path(modules_root);
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) {
        error = "cannot create modules folder: " + ec.message();
        return false;
    }

    const fs::path staging = root / fs_path(".staging-" + manifest.module_id);
    remove_tree_force_writable(staging);
    fs::create_directories(staging, ec);
    if (ec) {
        error = "cannot create staging folder: " + ec.message();
        return false;
    }

    auto cleanup_staging = [&]() { remove_tree_force_writable(staging); };

    for (const ModPackage::Entry& e : pkg.entries()) {
        const fs::path dst = staging / fs_path(e.path);
        if (!is_path_within(staging, dst)) {
            cleanup_staging();
            error = "entry escapes module folder: " + e.path;
            return false;
        }
        if (!write_entry_to_file(pkg, e, dst, error)) {
            cleanup_staging();
            return false;
        }
    }

    const fs::path lib_file = staging / fs_path(manifest.library);
    if (!fs::is_regular_file(lib_file, ec)) {
        cleanup_staging();
        error = "declared module library is absent from bundle: " + manifest.library;
        return false;
    }
    if (!has_valid_so_magic(lib_file, manifest.library, error)) {
        cleanup_staging();
        return false;
    }
    const std::string actual_lib_sha = to_lower_ascii(sha256_file(utf8_string(lib_file)));
    if (actual_lib_sha != manifest.library_sha256) {
        cleanup_staging();
        error = "library SHA-256 mismatch (expected " + manifest.library_sha256 + ", got " + actual_lib_sha + ")";
        return false;
    }

    if (!manifest.pak.empty()) {
        const fs::path pak_file = staging / fs_path(manifest.pak);
        if (!fs::is_regular_file(pak_file, ec)) {
            cleanup_staging();
            error = "declared data package is absent from bundle: " + manifest.pak;
            return false;
        }
        const std::string actual_pak_sha = to_lower_ascii(sha256_file(utf8_string(pak_file)));
        if (actual_pak_sha != manifest.pak_sha256) {
            cleanup_staging();
            error = "data package SHA-256 mismatch";
            return false;
        }
    }

    if (!manifest.achievements.empty()) {
        const fs::path ach_file = staging / fs_path(manifest.achievements);
        if (!fs::is_regular_file(ach_file, ec) || !is_path_within(staging, ach_file)) {
            cleanup_staging();
            error = "declared achievements file is absent from bundle: " + manifest.achievements;
            return false;
        }
    }

    if (options.set_library_readonly) {
        if (!set_file_readonly(lib_file, error)) {
            cleanup_staging();
            return false;
        }
    }

    const fs::path target = root / fs_path(manifest.module_id);
    const fs::path backup = root / fs_path(".backup-" + manifest.module_id);
    bool moved_old = false;
    if (fs::exists(target, ec)) {
        remove_tree_force_writable(backup);
        fs::rename(target, backup, ec);
        if (ec) {
            cleanup_staging();
            error = "cannot stage previous module backup: " + ec.message();
            return false;
        }
        moved_old = true;
    }
    fs::rename(staging, target, ec);
    if (ec) {
        if (moved_old) {
            std::error_code rb_ec;
            fs::rename(backup, target, rb_ec);
        }
        cleanup_staging();
        error = "cannot finalize module install into " + utf8_string(target) + ": " + ec.message();
        return false;
    }
    if (moved_old) remove_tree_force_writable(backup);

    installed = std::move(manifest);
    return true;
}

std::vector<ModuleManifest> discover_installed_modules(const std::string& modules_root) {
    std::vector<ModuleManifest> out;
    std::error_code ec;
    const fs::path root = fs_path(modules_root);
    if (!fs::is_directory(root, ec)) return out;
    for (const auto& entry : fs::directory_iterator(root, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string dir_name = utf8_string(entry.path().filename());
        if (!is_safe_module_id(dir_name)) continue;
        const fs::path manifest_path = entry.path() / kManifestFileName;
        if (!fs::is_regular_file(manifest_path, ec)) continue;
        ModuleManifest m;
        std::string ignore_err;
        if (load_module_manifest(utf8_string(manifest_path), m, ignore_err) && m.module_id == dir_name) {
            out.push_back(std::move(m));
        }
    }
    std::sort(out.begin(), out.end(),
              [](const ModuleManifest& a, const ModuleManifest& b) { return a.module_id < b.module_id; });
    return out;
}

// --- DynamicGameModule ----------------------------------------------------------------

DynamicGameModule::~DynamicGameModule() { unload(); }

DynamicGameModule::DynamicGameModule(DynamicGameModule&& other) noexcept
    : handle_(other.handle_),
      describe_fn_(other.describe_fn_),
      run_fn_(other.run_fn_),
      info_(other.info_),
      manifest_(std::move(other.manifest_)),
      has_manifest_(other.has_manifest_),
      library_path_(std::move(other.library_path_)),
      module_dir_(std::move(other.module_dir_)),
      expected_host_app_id_(std::move(other.expected_host_app_id_)) {
    other.handle_ = nullptr;
    other.describe_fn_ = nullptr;
    other.run_fn_ = nullptr;
    other.info_ = nullptr;
    other.has_manifest_ = false;
}

DynamicGameModule& DynamicGameModule::operator=(DynamicGameModule&& other) noexcept {
    if (this == &other) return *this;
    unload();
    handle_ = other.handle_;
    describe_fn_ = other.describe_fn_;
    run_fn_ = other.run_fn_;
    info_ = other.info_;
    manifest_ = std::move(other.manifest_);
    has_manifest_ = other.has_manifest_;
    library_path_ = std::move(other.library_path_);
    module_dir_ = std::move(other.module_dir_);
    expected_host_app_id_ = std::move(other.expected_host_app_id_);
    other.handle_ = nullptr;
    other.describe_fn_ = nullptr;
    other.run_fn_ = nullptr;
    other.info_ = nullptr;
    other.has_manifest_ = false;
    return *this;
}

void DynamicGameModule::unload() {
    if (handle_) {
        native_close_library(handle_);
        handle_ = nullptr;
    }
    describe_fn_ = nullptr;
    run_fn_ = nullptr;
    info_ = nullptr;
    has_manifest_ = false;
    manifest_ = ModuleManifest{};
    library_path_.clear();
    module_dir_.clear();
}

bool DynamicGameModule::load_library(const std::string& library_path, const std::string& expected_engine_version,
                                     std::string& error) {
    error.clear();
    unload();
    void* handle = native_open_library(library_path, error);
    if (!handle) return false;

    auto close_and_fail = [&]() {
        native_close_library(handle);
        return false;
    };

    void* desc_sym = native_get_symbol(handle, NTR_MODULE_DESCRIBE_SYMBOL, error);
    if (!desc_sym) return close_and_fail();
    void* run_sym = native_get_symbol(handle, NTR_MODULE_RUN_SYMBOL, error);
    if (!run_sym) return close_and_fail();

    auto desc_fn = reinterpret_cast<NtrModuleDescribeFn>(desc_sym);
    auto run_fn = reinterpret_cast<NtrModuleRunFn>(run_sym);

    const NtrModuleInfo* info = desc_fn();
    if (!validate_module_info_struct(info, expected_engine_version, error)) return close_and_fail();

    handle_ = handle;
    describe_fn_ = desc_fn;
    run_fn_ = run_fn;
    info_ = info;
    library_path_ = library_path;
    return true;
}

bool DynamicGameModule::load_from_dir(const std::string& module_dir, const ModuleLoadOptions& options,
                                      std::string& error) {
    error.clear();
    unload();
    const fs::path dir = fs_path(module_dir);
    ModuleManifest manifest;
    if (!load_module_manifest(utf8_string(dir / kManifestFileName), manifest, error)) return false;
    if (!validate_module_manifest(manifest, options.expected_engine_version, options.expected_abi, error)) {
        return false;
    }

    const fs::path lib_path = dir / fs_path(manifest.library);
    std::error_code ec;
    if (!fs::is_regular_file(lib_path, ec)) {
        error = "module library file is absent: " + utf8_string(lib_path);
        return false;
    }
    if (!is_path_within(dir, lib_path)) {
        error = "module library escapes module directory";
        return false;
    }
    if (options.require_readonly_library && !is_file_readonly(lib_path)) {
        error = "module library must be read-only before dynamic loading";
        return false;
    }
    if (!has_valid_so_magic(lib_path, manifest.library, error)) {
        return false;
    }
    if (!manifest.pak.empty()) {
        const fs::path pak_path = dir / fs_path(manifest.pak);
        if (!fs::is_regular_file(pak_path, ec) || !is_path_within(dir, pak_path)) {
            error = "module data package is absent or escapes module directory";
            return false;
        }
    }

    const std::string lib_utf8 = utf8_string(lib_path);
    if (options.verify_sha256) {
        const std::string actual = to_lower_ascii(sha256_file(lib_utf8));
        if (actual != manifest.library_sha256) {
            error = "module library SHA-256 verification mismatch";
            return false;
        }
    }

    const std::string expect_engine =
        options.expected_engine_version.empty() ? manifest.engine_version : options.expected_engine_version;
    if (!load_library(lib_utf8, expect_engine, error)) return false;

    // Cross-check the binary's exported NtrModuleInfo against module.json metadata.
    if (manifest.engine_version != info_->engine_version) {
        error = "module library engine_version differs from module.json";
        unload();
        return false;
    }
    if (manifest.game_id != info_->game_id) {
        error = "module library game_id (" + std::string(info_->game_id) + ") differs from module.json (" +
                manifest.game_id + ")";
        unload();
        return false;
    }
    if (!module_codes_contain(info_->game_codes, manifest.game_code)) {
        error = "module library does not declare game_code " + manifest.game_code;
        unload();
        return false;
    }

    manifest_ = std::move(manifest);
    has_manifest_ = true;
    module_dir_ = module_dir;
    expected_host_app_id_ =
        options.expected_host_app_id.empty() ? std::string(NTR_HOST_APP_ID) : options.expected_host_app_id;
    return true;
}

int DynamicGameModule::run(const NtrHostContext& host, std::string& error) const {
    error.clear();
    if (!is_loaded() || !run_fn_ || !info_) {
        error = "no game module is loaded";
        return -1;
    }
    if (!validate_host_context(host, expected_host_app_id_, info_->engine_version, error)) {
        return -1;
    }
    return run_fn_(&host);
}

}  // namespace ntr
