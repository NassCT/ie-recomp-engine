// The words of the game's pictures (word_picture.h), on a made-up button: « ll » with a grey shadow to the left.
#include <cassert>

#include "word_picture.h"

using namespace ntr;

int main() {
    constexpr int w = 32, h = 16, shift = 3;
    constexpr uint32_t ground = 7 | 7 << 5 | 7 << 10, soft = 14 | 14 << 5 | 14 << 10, white = 0x7FFF;
    std::vector<uint32_t> pixels(size_t(w) * h, ground);
    std::vector<uint8_t> alpha(pixels.size(), 31);
    for (int x = 0; x < w; x++) pixels[size_t(x)] = word_picture::kClear, alpha[size_t(x)] = 0;
    for (const int x : {8, 11, 14, 17, 20})
        for (int y = 4; y < 12; y++) pixels[size_t(y) * w + x] = white, pixels[size_t(y) * w + x - 1] = soft;

    const auto words = word_picture::find(pixels.data(), w, h);
    const word_picture::Word* found = nullptr;
    for (const auto& word : words)
        if (word.colour == white) found = &word;
    assert(found && found->x == 8 && found->y == 4 && found->w == 13 && found->h == 8);
    assert(!word_picture::known(found->key));

    // The same shape elsewhere and in another colour is the same word.
    std::vector<uint32_t> other(pixels.size(), ground);
    for (int y = 0; y < h - 1; y++)
        for (int x = 0; x < w - 3; x++)
            if (pixels[size_t(y) * w + x] == white) other[size_t(y + 1) * w + x + 3] = 31;
    const auto again = word_picture::find(other.data(), w, h);
    assert(again.size() == 1 && again[0].key == found->key && again[0].x == 11);

    const auto out = word_picture::draw(pixels.data(), alpha.data(), w, h, shift, {*found});
    assert(out.size() == pixels.size() * 4 << (2 * shift));
    const auto at = [&](int x, int y) { return &out[(size_t(y) * (w << shift) + size_t(x)) * 4]; };
    assert(at(8 * 8 + 4, 8 * 8)[0] == 31);                                // the stroke
    assert(at(7 * 8 + 4, 8 * 8)[0] == 7 && at(10 * 8 + 3, 5 * 8)[0] == 7);  // no shadow left
    assert(at(3, 3)[3] == 0 && at(3, 10)[3] == 31);                       // what was clear stays so
    // Nothing to draw: the picture as it was, larger.
    const auto plain = word_picture::draw(pixels.data(), alpha.data(), w, h, 1, {});
    assert(plain[(size_t(8 * 2) * (w << 1) + 7 * 2) * 4] == 14);
}
