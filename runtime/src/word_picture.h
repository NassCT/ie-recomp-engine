// The words the game's pictures hold (« Retour », « OK » on its buttons, docs/graphics/REDRAWN-2D.md): their strokes are
// drawn as lines (traced_letter.h) in a larger copy of the picture, without the grey dots that soften them on a DS.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ntr::word_picture {

// A colour of a picture: 5 bits each, blue on top; kClear where there is none.
constexpr uint32_t kClear = 0xFFFFFFFF;

struct Word {
    int x = 0, y = 0, w = 0, h = 0;
    uint32_t colour = 0;
    uint64_t key = 0;            // of its shape alone, whatever its colour
    std::vector<uint8_t> ink;    // w x h
};

// What looks like a word: letters of one colour side by side. Not all are: known() says which.
std::vector<Word> find(const uint32_t* pixels, int w, int h);
// The words seen in the games' pictures (word_pictures.inc, made by tools/word_pictures.py).
bool known(uint64_t key);
// Those of the picture that are words, without the shapes of their shadow or outline at the same place.
std::vector<Word> find_known(const uint32_t* pixels, int w, int h);
// The picture 2^shift times larger, RGBA with 5 bits a channel, with those words drawn. `alpha` is each pixel's.
std::vector<uint8_t> draw(const uint32_t* pixels, const uint8_t* alpha, int w, int h, int shift, const std::vector<Word>& words);

}  // namespace ntr::word_picture
