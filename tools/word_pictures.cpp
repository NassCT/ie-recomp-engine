// The engine's search of words in pictures, for tools/word_pictures.py. Reads pictures (int32 w, h, then w x h RGBA) and
// writes for each: the words found (int32 count; x, y, w, h, known, colour; key) and, with "draw", the picture 8 times larger.
#include <cstdio>
#include <cstring>
#include <vector>

#include "word_picture.h"

int main(int argc, char** argv) {
    using namespace ntr;
    const bool all = argc > 1 && !std::strcmp(argv[1], "all"), draw = all || (argc > 1 && !std::strcmp(argv[1], "draw"));
    int32_t size[2];
    while (std::fread(size, 4, 2, stdin) == 2) {
        const size_t count = size_t(size[0]) * size_t(size[1]);
        std::vector<uint8_t> rgba(count * 4), alpha(count);
        if (std::fread(rgba.data(), 4, count, stdin) != count) return 1;
        std::vector<uint32_t> pixels(count);
        for (size_t i = 0; i < count; i++) {
            const uint8_t* p = &rgba[i * 4];
            alpha[i] = uint8_t(p[3] >> 3);
            pixels[i] = p[3] ? uint32_t(p[0] >> 3 | p[1] >> 3 << 5 | p[2] >> 3 << 10) : word_picture::kClear;
        }
        auto words = word_picture::find(pixels.data(), size[0], size[1]);
        const int32_t n = int32_t(words.size());
        std::fwrite(&n, 4, 1, stdout);
        std::vector<word_picture::Word> kept;
        for (auto& w : words) {
            const int32_t at[6] = {w.x, w.y, w.w, w.h, word_picture::known(w.key), int32_t(w.colour)};
            std::fwrite(at, 4, 6, stdout);
            std::fwrite(&w.key, 8, 1, stdout);
            if (all) kept.push_back(std::move(w));
        }
        if (!draw) continue;
        if (!all) kept = word_picture::find_known(pixels.data(), size[0], size[1]);
        const auto out = word_picture::draw(pixels.data(), alpha.data(), size[0], size[1], 3, kept);
        std::fwrite(out.data(), 1, out.size(), stdout);
    }
}
