// ntr-recomp: translates the ARM9 code listed in a manifest into C++.
//
//   ntr-recomp [--emit-c] [--routines-per-file <n>] <manifest.tsv> <output dir>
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
// "--emit-c" writes the same routines in C (ntr/guest_c.h), in smaller files that declare only
// what they call, for a compiler that runs on a phone (decision 0015): <module>_<n>.c and
// registry.c, without funcs.h.
// Files whose contents do not change are left alone, so rebuilds stay incremental.
#include <cstdio>
#include <exception>
#include <filesystem>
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
#include "program.h"
#include "translate.h"

namespace fs = std::filesystem;
using namespace xlat;

namespace {

fs::path fs_path(const std::string& utf8) {
    return fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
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

}  // namespace

int main(int argc, char** argv) {
    auto args = command_line(argc, argv);
    bool emit_c = false;
    size_t per_file = 0;
    while (args.size() >= 2) {
        if (args[1] == "--emit-c") {
            emit_c = true;
            args.erase(args.begin() + 1);
        } else if (args[1] == "--routines-per-file" && args.size() >= 3) {
            const std::string& n = args[2];
            if (n.empty() || n.size() > 6 || n.find_first_not_of("0123456789") != std::string::npos || std::stoul(n) == 0) {
                std::fprintf(stderr, "error: --routines-per-file needs a number from 1 to 999999\n");
                return 2;
            }
            per_file = std::stoul(n);
            args.erase(args.begin() + 1, args.begin() + 3);
        } else {
            break;
        }
    }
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
    // An option after the manifest must not be taken for the output folder.
    const bool misplaced = args.size() == 3 && (args[1].rfind("--", 0) == 0 || args[2].rfind("--", 0) == 0);
    if (args.size() != 3 || misplaced) {
        std::fprintf(stderr, "usage: ntr-recomp [--emit-c] [--routines-per-file <n>] <manifest.tsv> <output dir>\n"
                             "       ntr-recomp --verify <manifest.tsv>\n"
                             "       ntr-recomp extract <cartridge.nds> <output dir> [dsprot.tsv [code_variants.tsv]]\n");
        return 2;
    }
    try {
        std::fputs(write_program(args[1], fs_path(args[2]), emit_c, per_file).c_str(), stdout);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
