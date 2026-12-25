// Runs the phone's compiler from a command line, for tests: the same calls as the app, in one
// process. Several files are compiled one after the other, or `-j n` at a time.
//
//   phone-cc compile [-j n] <folder of .c> <folder for .o> <clang's arguments...>
//   phone-cc link <ld.lld's arguments...>
//   phone-cc prepare [-j n] <pack> <cartridge.nds> <work folder>      the whole game (prepare.h)
#include "prepare.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static int show(void *, int step, int done) {
    static const char *const names[] = {"read", "translate", "compile", "link", "finish"};
    static int last = -1;
    if (const int now = step * 100 + done / 10; now != last) {
        last = now;
        std::printf("%s %d%%\n", names[step], done / 10);
        std::fflush(stdout);
    }
    return 0;
}

int main(int argc, char **argv) {
    std::vector<const char *> args(argv + 1, argv + argc);
    if (args.size() >= 2 && !std::strcmp(args[0], "link")) {
        std::vector<char> said(1 << 16);
        int code = ie_cc_link(args.data() + 1, int(args.size()) - 1, said.data(), said.size());
        std::fputs(said.data(), stderr);
        return code;
    }
    unsigned jobs = 1;
    if (args.size() >= 3 && !std::strcmp(args[1], "-j")) {
        jobs = unsigned(std::atoi(args[2]));
        args.erase(args.begin() + 1, args.begin() + 3);
    }
    if (args.size() == 4 && jobs >= 1 && !std::strcmp(args[0], "prepare")) {
        const IePrepare what{args[1], args[2], -1, args[3], int(jobs), show, nullptr};
        char said[4096];
        const int code = ie_prepare(&what, said, sizeof said);
        if (code) std::fprintf(stderr, "code %d: %s\n", code, said);
        return code;
    }
    if (args.size() < 3 || std::strcmp(args[0], "compile") || jobs < 1) {
        std::fputs("usage: phone-cc compile [-j n] <in> <out> <clang args...> | link <ld.lld args...>"
                   " | prepare [-j n] <pack> <cartridge> <work>\n", stderr);
        return 2;
    }
    std::vector<fs::path> files;
    for (const auto &entry : fs::directory_iterator(args[1]))
        if (entry.path().extension() == ".c") files.push_back(entry.path());
    std::atomic<size_t> next{0};
    std::atomic<int> failed{0};
    std::vector<std::thread> workers;
    for (unsigned i = 0; i < jobs; i++) workers.emplace_back([&] {
        for (size_t k; (k = next++) < files.size();) {
            std::string in = files[k].string();
            std::string out = (fs::path(args[2]) / files[k].stem()).string() + ".o";
            std::vector<const char *> one(args.begin() + 3, args.end());
            for (const char *more : {"-c", in.c_str(), "-o", out.c_str()}) one.push_back(more);
            char said[4096];
            if (ie_cc_compile(one.data(), int(one.size()), said, sizeof said)) {
                std::fprintf(stderr, "%s: %s\n", in.c_str(), said);
                failed++;
            }
        }
    });
    for (auto &w : workers) w.join();
    return failed ? 1 : 0;
}
