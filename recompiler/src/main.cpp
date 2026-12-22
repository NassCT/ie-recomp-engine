// ntr-recomp: translates the ARM9 code listed in a manifest into C++.
//
//   ntr-recomp <manifest.tsv> <output dir>
//   ntr-recomp --verify <manifest.tsv>
//   ntr-recomp extract <cartridge.nds> <output dir> [dsprot.tsv [code_variants.tsv]]
//
// "--verify" runs entry discovery and CFG invariant checks without writing any files.
// "extract" writes the code modules the manifest names (cartridge.h), the same for every
// version of the game listed in code_variants.tsv.
// Writes into the output directory:
//   funcs.h           a declaration for every translated routine and HLE hook
//   <module>_<n>.cpp  the translated routines, a few hundred per file for parallel builds
//   registry.cpp      per-module routine tables (indirect calls) and code spans (mods)
//   stats.txt         counts, and the instructions that could not be translated
// Files whose contents do not change are left alone, so rebuilds stay incremental.
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include "cartridge.h"
#include "image.h"
#include "translate.h"

namespace fs = std::filesystem;
using namespace xlat;

namespace {

constexpr size_t kRoutinesPerFile = 400;

std::string path_utf8(const fs::path& p) {
    auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

fs::path fs_path(const std::string& utf8) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

void save(const fs::path& path, const std::string& text) {
    {
        std::ifstream in(path, std::ios::binary);
        if (in) {
            std::string existing((std::istreambuf_iterator<char>(in)), {});
            if (!in.bad() && existing == text) return;
        }
    }
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot open for writing: " + path_utf8(path));
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        out.close();
        if (!out) {
            std::error_code ec;
            fs::remove(tmp, ec);
            throw std::runtime_error("write failed: " + path_utf8(path));
        }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(tmp, rm_ec);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot open for writing: " + path_utf8(path));
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        out.close();
        if (!out) throw std::runtime_error("write failed: " + path_utf8(path));
    }
}

// Command line in UTF-8 (on Windows, argv uses the ANSI code page).
std::vector<std::string> command_line(int argc, char** argv) {
#ifdef _WIN32
    (void)argv;
    std::vector<std::string> out;
    LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 0; wide && i < argc; i++) {
        int n = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s(n > 0 ? n - 1 : 0, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, s.data(), n, nullptr, nullptr);
        out.push_back(s);
    }
    LocalFree(wide);
    return out;
#else
    return {argv, argv + argc};
#endif
}

// Code blobs (hand-written assembly the analyzer only knows by its start) find their own
// routines through pc-relative addresses.
bool inside_blob(const Module& m, uint32_t addr) {
    for (const Routine& r : m.routines) {
        if (!r.inner && r.name.rfind("blob_", 0) == 0 && addr > r.addr && addr < r.end) return true;
    }
    return false;
}

struct DiscoveryResult {
    int rounds = 0;
    size_t added_total = 0;
    bool converged = true;
};

// Lightweight CFG analysis reveals branches into the middle of routines; each becomes an
// entry, and the new entries may reveal more. Round 1 scans all manifest routines; later
// rounds only scan newly added entries, since adding inner entries never alters existing CFGs.
DiscoveryResult discover_entries(Image& img, bool quiet = false) {
    constexpr int kMaxRounds = 64;
    DiscoveryResult result;
    std::vector<std::pair<size_t, uint32_t>> frontier;
    for (int round = 1; round <= kMaxRounds; round++) {
        Tally probe;
        if (round == 1) {
            for (const Module& m : img.modules) {
                for (const Routine& r : m.routines) analyze(img, m, r, probe);
            }
        } else {
            for (const auto& [mi, addr] : frontier) {
                const Module& m = img.modules[mi];
                if (const Routine* r = m.routine_at(addr)) analyze(img, m, *r, probe);
            }
        }
        frontier.clear();
        auto add = [&](const std::string& module, uint32_t target, bool blob_only) {
            for (size_t mi = 0; mi < img.modules.size(); mi++) {
                Module& m = img.modules[mi];
                if (m.name != module || (blob_only && !inside_blob(m, target))) continue;
                uint32_t aligned = target & ~1u;
                if (m.add_inner_entry(aligned, (target & 1u) != 0)) {
                    frontier.emplace_back(mi, aligned);
                }
            }
        };
        for (const auto& [module, target] : probe.missing_entries) add(module, target, false);
        for (const auto& [module, target] : probe.pc_references) add(module, target, true);
        if (frontier.empty()) {
            result.rounds = round - 1;
            result.converged = true;
            return result;
        }
        result.rounds = round;
        result.added_total += frontier.size();
        if (!quiet) std::printf("pass %d: %zu entries found inside functions\n", round, frontier.size());
    }
    result.converged = false;
    return result;
}

bool enclosed_by_outer_routine(const Module& m, uint32_t addr) {
    for (const Routine& r : m.routines) {
        if (!r.inner && r.addr < addr && addr < r.end) return true;
    }
    return false;
}

int verify_image(const std::string& manifest_path) {
    Image img = Image::load(manifest_path);
    DiscoveryResult disc = discover_entries(img, /*quiet=*/true);

    Tally tally;
    if (!disc.converged) {
        tally.cfg_issues.push_back(CfgIssue{"", 0, "", 0, "discovery_non_convergent",
                                            "entry discovery exceeded maximum passes (" + std::to_string(disc.rounds) + ")"});
    }

    for (const Module& m : img.modules) {
        for (size_t k = 1; k < m.routines.size(); k++) {
            const Routine& prev = m.routines[k - 1];
            const Routine& cur = m.routines[k];
            if (cur.addr < prev.addr) {
                tally.cfg_issues.push_back(CfgIssue{m.name, cur.addr, m.name, prev.addr, "unsorted_routines",
                                                    "routine table is not sorted by ascending address"});
            } else if (cur.addr == prev.addr && cur.thumb != prev.thumb) {
                tally.cfg_issues.push_back(CfgIssue{m.name, cur.addr, m.name, prev.addr, "conflicting_routine_mode",
                                                    "conflicting ARM/Thumb entries at same address (" + prev.name + ", " +
                                                        cur.name + ")"});
            }
        }
        for (const Routine& r : m.routines) analyze(img, m, r, tally, /*verify=*/true);
    }

    // After convergence, no direct branch target inside an existing routine body should remain unresolved.
    for (const auto& [mod_name, target] : tally.missing_entries) {
        const uint32_t aligned = target & ~1u;
        for (const Module& m : img.modules) {
            if (m.name != mod_name) continue;
            if (enclosed_by_outer_routine(m, aligned) && !m.routine_at(aligned)) {
                tally.cfg_issues.push_back(CfgIssue{mod_name, 0, mod_name, aligned, "unresolved_inner_entry",
                                                    "direct target lies inside a routine body after discovery converged"});
            }
        }
    }

    const size_t issue_count = tally.cfg_issues.size();
    std::printf("verify %s\n", issue_count == 0 ? "ok" : "fail");
    std::printf("modules %zu\n", img.modules.size());
    std::printf("functions %llu\n", static_cast<unsigned long long>(tally.functions));
    std::printf("instructions %llu\n", static_cast<unsigned long long>(tally.instructions));
    std::printf("switches_arm %llu\n", static_cast<unsigned long long>(tally.switches_arm));
    std::printf("switches_thumb %llu\n", static_cast<unsigned long long>(tally.switches_thumb));
    std::printf("unhandled %llu\n", static_cast<unsigned long long>(tally.unhandled));
    std::printf("hle %zu\n", tally.hooks.size());
    std::printf("discovery_rounds %d\n", disc.rounds);
    std::printf("discovered_entries %zu\n", disc.added_total);
    std::printf("cfg_issues %zu\n", issue_count);
    for (const auto& [why, n] : tally.unhandled_kinds) {
        std::printf("  %llu  %s\n", static_cast<unsigned long long>(n), why.c_str());
    }
    if (issue_count > 0) {
        constexpr size_t kMaxShown = 50;
        for (size_t k = 0; k < issue_count && k < kMaxShown; k++) {
            const CfgIssue& iss = tally.cfg_issues[k];
            std::fprintf(stderr, "cfg_issue [%s] %s:%08x -> %s:%08x: %s\n",
                         iss.kind.c_str(), iss.module.c_str(), iss.from,
                         iss.target_module.c_str(), iss.target, iss.detail.c_str());
        }
        if (issue_count > kMaxShown) {
            std::fprintf(stderr, "... and %zu more CFG issue(s)\n", issue_count - kMaxShown);
        }
        return 1;
    }
    return 0;
}

std::string header(const Image& img, const Tally& tally) {
    std::string h = "// Generated by ntr-recomp. Do not edit.\n#pragma once\n#include <ntr/guest.h>\n\nnamespace ntr {\n";
    for (const auto& id : tally.hooks) h += "void hle_" + id + "(Cpu& c, GuestFn orig);\n";
    h += "}  // namespace ntr\n\n";
    for (const Module& m : img.modules) {
        for (const Routine& r : m.routines) {
            h += "void " + symbol(m, r) + "(ntr::Cpu& c);\n";
            h += "void " + std::string(r.hook.empty() ? "body_" : "hle_") + symbol(m, r) + "(ntr::Cpu& c);\n";
            if (!r.hook.empty()) h += "void orig_" + symbol(m, r) + "(ntr::Cpu& c);\n";
        }
    }
    return h;
}

std::string registry(const Image& img) {
    // Emits FuncEntry tables ({addr, thumb, &fn}) and code_spans per non-empty module.
    // FuncEntry::thumb stores the routine's ISA mode (1 = Thumb, 0 = ARM) as metadata;
    // modules with no routines (e.g. data-only overlays) are omitted from kRecompModules.
    std::string s = "// Generated by ntr-recomp. Do not edit.\n#include \"funcs.h\"\n#include <ntr/registry.h>\n\nnamespace {\n";
    std::string table = "const ntr::ModuleEntry ntr::kRecompModules[] = {\n";
    size_t used = 0;
    for (const Module& m : img.modules) {
        if (m.routines.empty()) continue;
        s += "const ntr::FuncEntry kFuncs_" + m.name + "[] = {\n";
        for (const Routine& r : m.routines) {
            // Named routines carry their name, for native mods that hook them by name
            // (the func_<address> names of ds-decomp are found by their address instead).
            char generic[16];
            std::snprintf(generic, sizeof generic, "func_%08x", r.addr);
            const bool plain = r.name.find_first_of("\"\\") == std::string::npos;
            const std::string name = r.name.empty() || r.name == generic || !plain ? "nullptr" : "\"" + r.name + "\"";
            s += "    {" + hex(r.addr) + ", " + (r.thumb ? "1" : "0") + ", &" + symbol(m, r) + ", " +
                 std::to_string(r.slot) + "u, " + name + "},\n";
        }
        s += "};\nconst uint32_t kCode_" + m.name + "[] = {";
        auto spans = m.code_spans();
        for (size_t k = 0; k < spans.size(); k++) {
            s += (k % 6 ? " " : "\n    ") + hex(spans[k].first) + ", " + hex(spans[k].second) + ",";
        }
        s += "\n};\n";
        table += "    {\"" + m.name + "\", " + hex(m.base) + ", " + hex(uint32_t(m.bytes.size())) + ", kFuncs_" + m.name +
                 ", " + std::to_string(m.routines.size()) + ", kCode_" + m.name + ", " + std::to_string(spans.size()) + "},\n";
        used++;
    }
    size_t slots = 0;
    for (const Module& m : img.modules) slots += m.routines.size();
    // One byte per routine: non-zero while a native mod hooks it (runtime/src/mod_hooks.cpp).
    return s + "}  // namespace\n\n" + table + "};\nconst uint32_t ntr::kRecompModuleCount = " + std::to_string(used) +
           ";\nuint8_t ntr::g_mod_hook_flags[" + std::to_string(slots + 1) + "] = {};\nconst uint32_t ntr::kModHookSlots = " +
           std::to_string(slots) + ";\n";
}

}  // namespace

int main(int argc, char** argv) {
    auto args = command_line(argc, argv);
    if (args.size() >= 4 && args.size() <= 6 && args[1] == "extract") {
        try {
            extract_cartridge(fs_path(args[2]), fs_path(args[3]), args.size() >= 5 ? fs_path(args[4]) : fs::path(),
                              args.size() == 6 ? fs_path(args[5]) : fs::path());
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s\n", e.what());
            return 1;
        }
        return 0;
    }
    if (args.size() == 3 && (args[1] == "--verify" || args[2] == "--verify")) {
        try {
            const std::string& manifest = args[1] == "--verify" ? args[2] : args[1];
            return verify_image(manifest);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "error: %s\n", e.what());
            return 1;
        }
    }
    if (args.size() != 3) {
        std::fprintf(stderr, "usage: ntr-recomp <manifest.tsv> <output dir>\n"
                             "       ntr-recomp --verify <manifest.tsv>\n"
                             "       ntr-recomp extract <cartridge.nds> <output dir> [dsprot.tsv [code_variants.tsv]]\n");
        return 2;
    }
    try {
        Image img = Image::load(args[1]);
        fs::path out = fs_path(args[2]);
        fs::create_directories(out);
        if (DiscoveryResult disc = discover_entries(img); !disc.converged) {
            throw std::runtime_error("entry discovery did not converge within " + std::to_string(disc.rounds) + " passes");
        }

        // Every routine gets its slot in the native mod hook table, in a stable order.
        uint32_t slot = 0;
        for (Module& m : img.modules) {
            for (Routine& r : m.routines) r.slot = slot++;
        }

        Tally tally;
        std::set<std::string> kept;
        for (const Module& m : img.modules) {
            std::string body;
            size_t in_file = 0, files = 0;
            auto flush = [&] {
                if (!in_file) return;
                std::string name = m.name + "_" + std::to_string(files++) + ".cpp";
                save(out / name, "// Generated by ntr-recomp. Do not edit.\n#include \"funcs.h\"\n\n" + body);
                kept.insert(name);
                body.clear();
                in_file = 0;
            };
            for (const Routine& r : m.routines) {
                body += translate(img, m, r, tally);
                if (++in_file == kRoutinesPerFile) flush();
            }
            flush();
        }
        save(out / "funcs.h", header(img, tally));
        save(out / "registry.cpp", registry(img));
        kept.insert("registry.cpp");
        // Files left from an earlier run with more routines.
        for (const auto& e : fs::directory_iterator(out)) {
            if (e.path().extension() == ".cpp" && !kept.count(path_utf8(e.path().filename()))) fs::remove(e.path());
        }

        std::string st = "functions " + std::to_string(tally.functions) + "\ninstructions " +
                         std::to_string(tally.instructions) + "\nunhandled " + std::to_string(tally.unhandled) +
                         "\nhle " + std::to_string(tally.hooks.size()) + "\n";
        for (const auto& [why, n] : tally.unhandled_kinds) st += "  " + std::to_string(n) + "  " + why + "\n";
        save(out / "stats.txt", st);
        std::fputs(st.c_str(), stdout);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
