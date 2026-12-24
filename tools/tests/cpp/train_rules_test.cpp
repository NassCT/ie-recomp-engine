// The rules of a training spot's page (runtime/src/train_rules.h): where the prices and the gains are, the buttons and
// the mouse, on a made-up team.
#include <cstdio>

#include "train_rules.h"

using namespace ntr;
using namespace ntr::train;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    // The lines of the cartridge's own tables: where each spot's gains start, and the two lines of prices.
    constexpr int kFirst[kSpots + 1] = {0, 1, 4, 7, 10, 13, 16, 19, 23, 26, 29, 32, 35, 38, 41};
    for (int spot = 1; spot <= kSpots; spot++) {
        for (int luck = 0; luck < 3; luck++) CHECK(gain_at(spot, 0, luck) == (kFirst[spot] + luck) * 20);
        CHECK(price_at(spot, 3) == (spot > 7 ? 0x370 / 2 : 0) + 3);
        CHECK(is_spot(spot) && stat_of(spot) == (spot - 1) % 7);
    }
    CHECK(!is_spot(0) && !is_spot(15));
    CHECK(price_at(1, 250) == 19 && gain_at(1, 250, 0) == 39);  // no further than the list
    CHECK(luck_of(0) == 0 && luck_of(69) == 0 && luck_of(70) == 1 && luck_of(89) == 1 && luck_of(90) == 2 && luck_of(99) == 2);

    Facts f;
    f.money = 100;
    for (int i = 0; i < 5; i++) f.players[i] = uint16_t(10 + i), f.price[i] = i == 1 ? 101 : 100;
    Page p;
    p.can = 0b11011;
    CHECK(why(p, f, 0) == TrainWhy::Fine && why(p, f, 1) == TrainWhy::Money && why(p, f, 2) == TrainWhy::Full);
    {  // the arrows stay on the team
        press(p, f, kLeft, 0), press(p, f, kUp, 0);
        CHECK(p.player == 0);
        press(p, f, kDown, 0), press(p, f, 0, kDown);
        CHECK(p.player == 4);
        CHECK(press(p, f, kRight, 0).sound == 0 && press(p, f, kDown, 0).sound == 0 && p.player == 4);
        press(p, f, kUp, 0), press(p, f, kRight, 0);
        CHECK(p.player == 3);
    }
    {  // asked first; no is back to the team
        CHECK(!press(p, f, kA, 0).leave && mode_of(p) == TrainMode::Sure && p.yes);
        press(p, f, kRight, 0);
        CHECK(!p.yes && !press(p, f, kA, 0).train && mode_of(p) == TrainMode::List && p.quiet);
        CHECK(!click(p, f, kTrainPick).sound && mode_of(p) == TrainMode::List);  // the second of two hurried clicks
        p.quiet = 0;
        click(p, f, kTrainPick);
        CHECK(mode_of(p) == TrainMode::Sure && p.player == 0 && !click(p, f, kTrainYes).leave && mode_of(p) == TrainMode::Sure);
        p.quiet = 0;
        CHECK(!click(p, f, kTrainPick + 3).sound && p.player == 0);
        const Result r = click(p, f, kTrainYes);
        CHECK(r.train == 10 && r.leave);
    }
    {  // refused: too dear, or nothing left to gain
        set(p, TrainMode::List);
        CHECK(click(p, f, kTrainPick + 1).sound == kSoundNo && mode_of(p) == TrainMode::List && p.player == 1);
        CHECK(click(p, f, kTrainPick + 2).sound == kSoundNo && mode_of(p) == TrainMode::List);
        CHECK(!click(p, f, kTrainPick + 5).sound && p.player == 2);  // nobody there
        set(p, TrainMode::Sure);
        keep_in_range(p, f);
        CHECK(mode_of(p) == TrainMode::List);
        const Result r = press(p, f, kB, 0);
        CHECK(r.leave && !r.train);
    }
    {  // what it gave: any of the two buttons, nothing else
        set(p, TrainMode::Done);
        CHECK(!press(p, f, kDown, 0).sound && press(p, f, kA, 0).leave && press(p, f, kB, 0).leave && click(p, f, kTrainOk).leave);
        CHECK(!click(p, f, kTrainPick).leave && !click(p, f, kTrainYes).train);
    }
    std::printf("%d failed\n", g_failed);
    return g_failed != 0;
}
