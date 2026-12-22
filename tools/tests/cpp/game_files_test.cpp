// FilePlacer (runtime/src/game_files.h): where the game's file layer maps replaced files.
// Built and run by tools/tests/test_game_files.py; prints "ok" when every check passes.
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "game_files.h"

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    g_failures++;
}

std::vector<uint8_t> fat_of(const std::vector<std::pair<uint32_t, uint32_t>>& entries) {
    std::vector<uint8_t> fat(entries.size() * 8);
    for (size_t i = 0; i < entries.size(); i++) {
        ntr::store32(&fat[i * 8], entries[i].first);
        ntr::store32(&fat[i * 8 + 4], entries[i].second);
    }
    return fat;
}

}  // namespace

int main() {
    using ntr::FilePlacer;
    const std::vector<uint8_t> fat = fat_of({{0x4000, 0x4100}, {0x4200, 0x4300}, {0x4400, 0x4410}});

    {
        // The first file goes at the image's size rounded up to 0x200, the next one after it, aligned.
        FilePlacer p(fat, 0x10001);
        const auto a = p.place(1, 0x301);
        check(a && *a == 0x10200, "first file past the image, aligned");
        check(ntr::load32(&p.fat()[8]) == 0x10200 && ntr::load32(&p.fat()[12]) == 0x10501, "FAT entry 1 points at it");
        const auto b = p.place(0, 0x10);
        check(b && *b == 0x10600, "second file aligned after the first");
        check(ntr::load32(&p.fat()[16]) == 0x4400 && ntr::load32(&p.fat()[20]) == 0x4410, "other entries unchanged");
        check(p.entries() == 3, "three entries");
    }
    {
        // An image already aligned starts there; an empty file takes no room.
        FilePlacer p(fat, 0x20000);
        const auto a = p.place(2, 0);
        check(a && *a == 0x20000, "aligned image: first offset is its size");
        const auto b = p.place(0, 4);
        check(b && *b == 0x20000, "an empty file takes no room");
    }
    {
        // Ids past the table and the 4 GiB limit are refused, the FAT left as it was.
        FilePlacer p(fat, 0xFFFFF000ull);
        check(!p.place(3, 4), "id past the table refused");
        check(!p.place(0, 0x2000), "past 4 GiB refused");
        check(p.fat() == fat, "FAT unchanged after refusals");
        const auto c = p.place(0, 0x100);
        check(c && *c == 0xFFFFF000u, "what still fits is placed");
    }
    if (g_failures) return EXIT_FAILURE;
    std::printf("ok\n");
    return EXIT_SUCCESS;
}
