// The rules of the page of the players found (runtime/src/scout_rules.h): the buttons and the mouse, on a made-up list.
#include <cstdio>

#include "scout_rules.h"

using namespace ntr;
using namespace ntr::scout;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    Page p;
    p.count = 4;
    for (int i = 0; i < 4; i++) p.found[i].uid = uint16_t(10 + i), p.price[i] = uint16_t(50 * (i + 1));
    p.members = 0b0100;
    constexpr int kPoints = 150;
    CHECK(why(p, kPoints, 0) == ScoutWhy::Fine && why(p, 99, 1) == ScoutWhy::Points && why(p, kPoints, 2) == ScoutWhy::Member && why(p, kPoints, 3) == ScoutWhy::Points);
    {  // the arrows stay on the list
        CHECK(!press(p, kPoints, kUp, 0).sound && p.line == 0);
        for (int i = 0; i < 6; i++) press(p, kPoints, 0, kDown);
        CHECK(p.line == 3 && !press(p, kPoints, kRight, 0).sound);
        CHECK(press(p, kPoints, kA, 0).sound == kSoundNo && mode_of(p) == ScoutMode::List);
        press(p, kPoints, kUp, 0);
        CHECK(press(p, kPoints, kA, 0).sound == kSoundNo && p.line == 2);
    }
    {  // asked first; no is back to the list; the second of two hurried clicks is not taken
        CHECK(click(p, kPoints, kScoutLook + 1).sound == kSoundMove && p.line == 1 && !click(p, kPoints, kScoutLook + 1).sound);
        CHECK(click(p, kPoints, kScoutTake + 1).end == End::No && mode_of(p) == ScoutMode::Sure && p.yes);
        CHECK(click(p, kPoints, kScoutYes).end == End::No && mode_of(p) == ScoutMode::Sure);
        p.quiet = 0;
        CHECK(!click(p, kPoints, kScoutLook).sound && !click(p, kPoints, kScoutChange).sound && !click(p, kPoints, kScoutOk).sound);
        press(p, kPoints, kRight, 0);
        CHECK(!p.yes && press(p, kPoints, kA, 0).end == End::No && mode_of(p) == ScoutMode::List);
        press(p, kPoints, kA, 0);
        p.quiet = 0;
        CHECK(click(p, kPoints, kScoutYes).end == End::Take && p.line == 1);
        keep_in_range(p, 0);  // no longer enough: the question goes
        CHECK(mode_of(p) == ScoutMode::List);
    }
    {  // others: asked too; the conditions: at once
        CHECK(press(p, kPoints, kY, 0).end == End::No && mode_of(p) == ScoutMode::Again);
        CHECK(press(p, kPoints, kB, 0).end == End::No && mode_of(p) == ScoutMode::List);
        press(p, kPoints, kY, 0);
        CHECK(press(p, kPoints, kA, 0).end == End::Again);
        p.mode = 0, p.quiet = 0;
        CHECK(press(p, kPoints, kX, 0).end == End::Change && click(p, kPoints, kScoutChange).end == End::Change);
        CHECK(press(p, kPoints, kB, 0).end == End::Leave && click(p, kPoints, kScoutBack).end == End::Leave);
    }
    {  // nobody found
        Page none;
        keep_in_range(none, kPoints);
        CHECK(press(none, kPoints, kA, 0).sound == kSoundNo && !press(none, kPoints, kDown, 0).sound && !click(none, kPoints, kScoutTake).sound);
        CHECK(press(none, kPoints, kY, 0).sound == kSoundOk);
    }
    std::printf("%d failed\n", g_failed);
    return g_failed != 0;
}
