// A small file the program rewrites, damaged or missing (runtime/src/safe_file.h). Run by tools/tests/test_safe_file.py.
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "safe_file.h"

namespace fs = std::filesystem;
using safe_file::State;

static void check(bool ok, int line) {
    if (ok) return;
    std::printf("line %d\n", line);
    std::exit(1);
}
#define CHECK(x) check((x), __LINE__)

int main(int, char** argv) {
    const fs::path dir = argv[1], file = dir / "game.ini", copy = dir / "game.ini.bak", aside = dir / "game.ini.damaged";
    std::string text;
    const auto load = [&](bool keep = true) { return safe_file::load(file, text, safe_file::whole_ini, keep); };
    const auto put = [](const fs::path& to, const std::string& what) { std::ofstream(to, std::ios::binary) << what; };
    CHECK(load() == State::Missing && !fs::exists(copy));
    put(file, "");  // never written: nothing to give back
    CHECK(load() == State::Good && !fs::exists(aside));
    const std::string good = "[ui]\nlanguage = fr\n";
    CHECK(safe_file::write(file, good) && !fs::exists(dir / "game.ini.tmp"));
    CHECK(load(false) == State::Good && !fs::exists(copy));
    CHECK(load() == State::Good && text == good && fs::exists(copy) && !fs::exists(aside));
    // what a power cut leaves: the right size and not one byte of it, or nothing at all
    for (const std::string& damaged : {std::string(64, '\0'), std::string()}) {
        put(file, damaged);
        CHECK(load() == State::Repaired && text == good);
        CHECK(safe_file::read(aside, text) && text == damaged);
        CHECK(load() == State::Good && text == good);
    }
    const std::string later = "[ui]\nlanguage = it\n";
    put(file, later), safe_file::keep_copy(file, safe_file::whole_ini);
    put(file, ""), safe_file::keep_copy(file, safe_file::whole_ini);  // never the copy of a damaged one
    CHECK(load() == State::Repaired && text == later);
    fs::remove(file), fs::create_directory(file);  // there, but it cannot be read
    CHECK(load() == State::Good && text == later);
    fs::remove(file);  // by the player, to start afresh
    CHECK(load() == State::Missing);
    put(file, std::string(64, '\0')), put(copy, std::string(64, '\0'));
    CHECK(load() == State::Lost);
    CHECK(safe_file::write_both(file, good) && safe_file::read(copy, text) && text == good);
    CHECK(safe_file::room_in(dir) && !fs::exists(dir / "write-test"));
    put(dir / "a file", "");  // no folder can be there, for root either
    CHECK(!safe_file::room_in(dir / "a file") && !safe_file::write(dir / "a file" / "game.ini", good));
    std::puts("ok");
}
