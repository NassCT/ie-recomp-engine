// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
// Real DS settings parser/saver, with no game or SDL.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include <ntr/common.h>

namespace ntr {
void log_printf(const char*, ...) {}
static const GameVersion kTestVersion{"TEST", "test", "Test", "Test", "", "", "en"};
const GameVersion& game_version() { return kTestVersion; }
}

static void trials(bool on) {
#ifdef _WIN32
    _putenv_s("NTR_TRIALS", on ? "1" : "");
#else
    if (on) setenv("NTR_TRIALS", "1", 1);
    else unsetenv("NTR_TRIALS");
#endif
}

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr,"CHECK %s at %d\n",#c,__LINE__); return 1; } } while (0)

int main(int argc, char** argv) {
    CHECK(argc == 2);
    const auto path = std::filesystem::path(argv[1]) / "settings.ini";
    const auto saved = std::filesystem::path(argv[1]) / "saved.ini";
    trials(false);
    CHECK(ntr::config_default("touch","left_handed") == "false");
    {
        std::ofstream out(path);
        out << "[touch]\nleft_handed = true\ncontrols = auto\n";
    }
    ntr::Config cfg;
    CHECK(ntr::config_load(path.string(),cfg));
    CHECK(!cfg.get_bool("touch","left_handed") && cfg.get("touch","controls")=="auto");
    trials(true);
    CHECK(ntr::config_load(path.string(),cfg));
    CHECK(cfg.get_bool("touch","left_handed"));
    CHECK(ntr::config_save(saved.string(),cfg));
    ntr::Config restored;
    CHECK(ntr::config_load(saved.string(),restored));
    CHECK(restored.get_bool("touch","left_handed") && restored.get("touch","controls")=="auto");
    trials(false);
    CHECK(ntr::config_load(saved.string(),restored));
    CHECK(!restored.get_bool("touch","left_handed"));
    {
        std::ofstream out(path);
        out << "[touch]\nleft_handed = invalid\n";
    }
    trials(true);
    CHECK(ntr::config_load(path.string(),restored));
    CHECK(!restored.get_bool("touch","left_handed"));
    trials(false);
    // The changed rules of a match: in no default text, yet a saved file keeps them where they are read.
    {
        std::ofstream out(path);
        out << "[game]\nmatch_rules = luck 0, elements 200\n[touch]\ncontrols = auto\n";
    }
    CHECK(ntr::config_load(path.string(),cfg));
    CHECK(ntr::config_save(saved.string(),cfg));
    ntr::Config kept;
    CHECK(ntr::config_load(saved.string(),kept));
    CHECK(kept.get("game","match_rules")=="luck 0, elements 200" && kept.get("touch","controls")=="auto");
    std::puts("ok");
}
