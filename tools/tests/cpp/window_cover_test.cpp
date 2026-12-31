// What is over a part of a word leaves the rest of it (window_cover.h).
#include <cassert>

#include "window_cover.h"

using namespace ntr;

// A letter three columns wide on rows 2 to 6, as the 3D gives it: outside of its ink all is said to be hidden.
static WindowGlyph letter(float x) {
    WindowGlyph g;
    g.x = x, g.y = -5;
    g.right = 2, g.top = 2, g.bottom = 6, g.columns = 3;
    for (int row = 0; row < WindowGlyph::kCell; row++) g.hidden[row] = row >= 2 && row <= 6 ? 0xFFF8 : 0xFFFF;
    return g;
}

int main() {
    using window_text::covered;
    std::vector<WindowGlyph> name = {letter(10), letter(14), letter(18)};
    // The top of a name past the screen's edge: all its letters show on the rows that are left.
    for (int row = 2; row < 5; row++)
        for (WindowGlyph& g : name) g.hidden[row] = 0xFFFF;
    for (float x = 9.5f; x < 22; x++) assert(!covered(name, x, 0.5f));
    for (float x = 9.5f; x < 22; x++) assert(covered(name, x, -1.5f));
    // Something over one letter hides that one, and nothing of the others.
    for (uint16_t& row : name[1].hidden) row = 0xFFFF;
    assert(!covered(name, 11.5f, 0.5f) && covered(name, 15.5f, 0.5f) && !covered(name, 19.5f, 0.5f));
    // Over the first column of one: only there.
    name[1] = letter(14);
    for (uint16_t& row : name[1].hidden) row |= 1;
    assert(covered(name, 14.5f, 0.5f) && !covered(name, 15.5f, 0.5f) && !covered(name, 12.5f, 0.5f));
    assert(!covered({}, 1, 1));
}
