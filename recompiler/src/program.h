// The translation of a whole game, from its manifest to the source files: what the ntr-recomp
// command does, and the Android app (android/compiler/prepare.cpp).
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>

#include "image.h"

namespace xlat {

struct DiscoveryResult {
    int rounds = 0;
    size_t added_total = 0;
    bool converged = true;
};

// Finds the entries inside routines, and adds them to the image.
DiscoveryResult discover_entries(Image& img, bool quiet = false);

// Writes the translated game into `out` (the files are listed in main.cpp) and returns the text of
// stats.txt. per_file 0: the usual number of routines per file. Throws std::runtime_error.
std::string write_program(const std::string& manifest, const std::filesystem::path& out, bool emit_c,
                          size_t per_file = 0, bool quiet = false);

}  // namespace xlat
