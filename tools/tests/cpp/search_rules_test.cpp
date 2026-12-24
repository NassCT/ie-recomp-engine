// The rules of the pages where the search for new players is set (runtime/src/search_rules.h): the cursor, what is asked
// for, the buttons and the mouse.
#include <cstdio>

#include "search_rules.h"

using namespace ntr;
using namespace ntr::search;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    {  // every cell can be reached with the arrows, from every other
        for (const bool relations : {false, true}) {
            for (const int count : {0, 1, 2, 9, 10, 15, 32}) {
                Page p;
                p.relations = relations, p.count = uint8_t(count);
                for (int from = 0; from < cells(p); from++) {
                    if (!is_cell(p, from)) continue;
                    bool seen[kPlaces + kSearchPlaces] = {};
                    int queue[kPlaces + kSearchPlaces], n = 0;
                    queue[n++] = from, seen[from] = true;
                    for (int i = 0; i < n; i++) {
                        for (const auto& [x, y] : {std::pair(1, 0), {-1, 0}, {0, 1}, {0, -1}}) {
                            p.cell = uint8_t(queue[i]);
                            const int to = beside(p, x, y);
                            CHECK(is_cell(p, to));
                            if (is_cell(p, to) && !seen[to]) seen[to] = true, queue[n++] = to;
                        }
                    }
                    for (int cell = 0; cell < cells(p); cell++) CHECK(seen[cell] == is_cell(p, cell));
                }
            }
        }
        for (const int count : {1, 5, 13, 22}) {
            Page p;
            p.transfer = 1, p.count = uint8_t(count);
            for (int i = 0; i < count; i++) press(p, kDown, 0);
            for (int i = 0; i < count; i++) press(p, 0, kRight);
            CHECK(p.cell == count - 1);
            for (int i = 0; i < count; i++) press(p, 0, kUp), press(p, 0, kLeft);
            CHECK(p.cell == 0 && !press(p, kUp, 0).sound);
        }
    }
    {  // the conditions: one of each kind, given back when chosen again
        Page p;
        p.count = 3, p.places[0] = 2, p.places[1] = 5, p.places[2] = 9;
        CHECK(!any(p) && !click(p, kSearchClear).sound);
        CHECK(click(p, kSearchCell + kKinds + 1).sound == kSoundOk && p.chosen[0] == 2 && p.cell == kKinds + 1);
        CHECK(click(p, kSearchCell + kKinds + 3).sound == kSoundOk && p.chosen[0] == 4);
        CHECK(press(p, kA, 0).sound == kSoundBack && !p.chosen[0]);
        CHECK(click(p, kSearchCell + kPlaces + 1).sound == kSoundOk && p.place == 5 && any(p));
        CHECK(!click(p, kSearchCell + kPlaces + 3).sound && !click(p, kSearchCell + kRelations).sound && p.place == 5);
        CHECK(press(p, kX, 0).sound == kSoundBack && !any(p));
        CHECK(click(p, kSearchName).end == End::Name && press(p, kY, 0).end == End::Search && click(p, kSearchOk).end == End::Search);
        CHECK(press(p, kB, 0).end == End::Leave && click(p, kSearchBack).end == End::Leave);
        p.relations = 1;
        CHECK(click(p, kSearchCell + kRelations).end == End::Relations);
    }
    {  // the teams: only one that was met, once the game has said yes, then a question
        Page p;
        p.transfer = 1, p.count = 13, p.open[1] = p.open[2] = 1;
        CHECK(press(p, kA, 0).sound == kSoundNo && !press(p, kY, 0).sound && !press(p, kX, 0).sound);
        CHECK(click(p, kSearchCell + 1).check && p.cell == 1);
        CHECK(checked(p, 1).sound == kSoundNo && !p.asking && p.refused == 1);
        press(p, kRight, 0);
        CHECK(p.cell == 2 && !p.refused && press(p, kA, 0).check && checked(p, 0).sound == kSoundOk && p.asking && p.yes);
        CHECK(click(p, kSearchYes).end == End::No);  // the second of two hurried clicks
        p.quiet = 0;
        CHECK(!click(p, kSearchCell).sound && p.cell == 2);
        press(p, 0, kRight);
        CHECK(!p.yes && press(p, kA, 0).end == End::No && !p.asking);
        checked(p, 0), p.quiet = 0;
        CHECK(click(p, kSearchBack).end == End::No && !p.asking);
        checked(p, 0), p.quiet = 0;
        CHECK(click(p, kSearchYes).end == End::Search);
    }
    {  // what a savestate may hold
        Page p;
        p.cell = 200, p.count = 250, p.chosen[1] = 9, p.end = 77, p.asking = 1;
        std::fill(std::begin(p.name), std::end(p.name), uint8_t('a'));
        keep_in_range(p);
        CHECK(p.cell == 0 && p.count == kSearchPlaces && p.chosen[1] == 4 && p.end <= int(End::Relations) && !p.asking && !p.name[sizeof p.name - 1]);
    }
    return g_failed != 0;
}
