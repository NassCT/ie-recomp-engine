// The manifest of a native mod (mod.json): see mods_native.h. Free of the rest of the runtime,
// so it is tested on its own (tools/tests/cpp/mod_hooks_test.cpp).
#include <algorithm>
#include <cctype>

#include <ntr/ie_mod_api.h>
#include <ntr/json.h>

#include "mods_native.h"

namespace ntr {

namespace {

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char ch : id) {
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-' && ch != '_' && ch != '.') return false;
    }
    return true;
}

// A path inside the mod's folder: relative, without "..", backslashes or a drive.
bool safe_relative(const std::string& path) {
    if (path.empty() || path[0] == '/' || path.find('\\') != std::string::npos || path.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = path.find('/', start);
        const std::string part = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return true;
}

}  // namespace

const char* native_platform() {
#if defined(__ANDROID__)
    return "android";
#elif defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

bool native_version_at_least(const std::string& have, const std::string& want) {
    auto parts = [](const std::string& v) {
        std::vector<long> out;
        size_t i = 0;
        while (i < v.size()) {
            long n = 0;
            while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) n = n * 10 + (v[i++] - '0');
            out.push_back(n);
            while (i < v.size() && !std::isdigit(static_cast<unsigned char>(v[i]))) i++;
        }
        return out;
    };
    std::vector<long> a = parts(have), b = parts(want);
    const size_t n = std::max(a.size(), b.size());
    a.resize(n, 0);
    b.resize(n, 0);
    return a >= b;
}

bool native_manifest_parse(const std::string& text, const char* platform, NativeManifest& out, std::string& error) {
    Json root;
    if (!json_parse(text, root, error)) {
        error = "mod.json: " + error;
        return false;
    }
    if (!root.is_object()) {
        error = "mod.json: not a JSON object";
        return false;
    }
    out = NativeManifest{};
    out.id = root.get("id").as_string();
    if (!valid_id(out.id)) {
        error = "mod.json: \"id\" must be 1-64 letters, digits, '-', '_' or '.'";
        return false;
    }
    out.version = root.get("version").as_string();
    const double api = root.get("api_version").as_number(-1);
    if (api < 1 || api != double(uint32_t(api))) {
        error = "mod.json: \"api_version\" is missing";
        return false;
    }
    out.api_version = uint32_t(api);
    if (out.api_version > IE_MOD_API_VERSION) {
        error = "mod.json: made for a newer game (API " + std::to_string(out.api_version) + ", this game has " +
                std::to_string(IE_MOD_API_VERSION) + "): update the game";
        return false;
    }
    for (const Json& g : root.get("games").items()) {
        if (g.as_string().size() != 4) {
            error = "mod.json: \"games\" holds 4-letter cartridge codes (YEEF, BEEF...)";
            return false;
        }
        out.games.push_back(g.as_string());
    }
    const Json& lib = root.get("library");
    if (!lib.is_object()) {
        error = "mod.json: \"library\" must give the library of each platform";
        return false;
    }
    out.library = lib.get(platform).as_string();
    if (out.library.empty()) {
        error = std::string("mod.json: no library for ") + platform;
        return false;
    }
    if (!safe_relative(out.library)) {
        error = "mod.json: the library must be a path inside the mod's folder (\"native/x.dll\")";
        return false;
    }
    auto read_hooks = [&](const Json& list, std::vector<std::string>& into) {
        if (!list.is_array()) return false;
        for (const Json& h : list.items()) {
            if (!h.is_string() || h.as_string().empty()) return false;
            into.push_back(h.as_string());
        }
        return true;
    };
    const Json& hooks = root.get("hooks");
    bool hooks_ok = hooks.is_null() || read_hooks(hooks, out.hooks);
    if (hooks.is_object()) {
        hooks_ok = true;
        for (const auto& [game, list] : hooks.members()) {
            std::vector<std::string> more;
            hooks_ok = hooks_ok && (game == "*" || game.size() == 4) && read_hooks(list, game == "*" ? out.hooks : more);
            if (game != "*") out.hooks_by_game.emplace_back(game, std::move(more));
        }
    }
    if (!hooks_ok) {
        error = "mod.json: \"hooks\" holds function names or addresses (a list, or lists by cartridge code)";
        return false;
    }
    for (const Json& d : root.get("dependencies").items()) {
        NativeDependency dep;
        dep.id = d.is_string() ? d.as_string() : d.get("id").as_string();
        dep.min_version = d.is_string() ? "" : d.get("version").as_string();
        if (!valid_id(dep.id)) {
            error = "mod.json: a dependency without a valid \"id\"";
            return false;
        }
        out.dependencies.push_back(std::move(dep));
    }
    return true;
}

std::vector<std::string> NativeManifest::hooks_for(const std::string& game_code) const {
    std::vector<std::string> out = hooks;
    for (const auto& [game, list] : hooks_by_game) {
        if (game == game_code) out.insert(out.end(), list.begin(), list.end());
    }
    return out;
}

}  // namespace ntr
