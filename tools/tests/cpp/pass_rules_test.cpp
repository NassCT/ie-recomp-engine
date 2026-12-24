// The rules of the page where a technique is passed on (runtime/src/pass_rules.h): the prices, what is refused, the
// buttons and the mouse, on a made-up team.
#include <cstdio>

#include "pass_rules.h"

using namespace ntr;
using namespace ntr::pass;

int g_failed = 0;
#define CHECK(x) ((x) ? void() : void((std::printf("line %d: %s\n", __LINE__, #x), g_failed++)))

int main() {
    CHECK(price_of(0) == 2000 && price_of(1200) == 1200 && price_of(1230) == 1200 && price_of(1239) == 1200 && price_of(1240) == 1300 && price_of(1290) == 1300);

    // Player 0 has two to give, 1 none, 2 one of the basics, 3 the second place only.
    Facts f;
    f.money = 1000, f.count = 4;
    for (int i = 0; i < 4; i++) f.players[i] = uint16_t(10 + i);
    f.learned[0][0] = 50, f.learned[0][1] = 60, f.learned[2][0] = 4, f.learned[3][1] = 70;
    f.price[0] = 1000, f.price[1] = 1001;
    CHECK(gives(f, 0) && !gives(f, 1) && !gives(f, 2) && gives(f, 3));

    Page p;
    {  // the team turns; who has nothing cannot give, and nobody gives to themselves
        CHECK(press(p, f, kLeft, 0).sound == kSoundMove && p.player == 3);
        press(p, f, kR, 0), press(p, f, 0, kRight);
        CHECK(p.player == 1 && press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == PassMode::Giver);
        press(p, f, kLeft, 0), press(p, f, kA, 0);
        CHECK(mode_of(p) == PassMode::Receiver && p.giver == 0 && press(p, f, kA, 0).sound == kSoundNo);
        press(p, f, kRight, 0);
        CHECK(press(p, f, kA, 0).pair && mode_of(p) == PassMode::Technique && p.receiver == 1 && p.technique == 0);
    }
    {  // refused, in the order of the game
        CHECK(why(p, f, 0) == PassWhy::Fine && why(p, f, 1) == PassWhy::Money);
        f.never[0] = f.never[1] = true;
        CHECK(why(p, f, 0) == PassWhy::Never && why(p, f, 1) == PassWhy::Money);
        f.never[0] = f.never[1] = false;
        f.known[2] = 60;
        CHECK(why(p, f, 1) == PassWhy::Known);
        press(p, f, kDown, 0);
        CHECK(p.technique == 1 && press(p, f, kDown, 0).sound == 0 && press(p, f, kA, 0).sound == kSoundNo && mode_of(p) == PassMode::Technique);
        press(p, f, kUp, 0);
    }
    {  // the free place first; asked, then done
        f.known[4] = 90;
        press(p, f, kA, 0);
        CHECK(mode_of(p) == PassMode::Place && p.to == 1);
        press(p, f, kUp, 0), press(p, f, kA, 0);
        CHECK(mode_of(p) == PassMode::Sure && p.yes && p.to == 0);
        press(p, f, kRight, 0);
        CHECK(!p.yes && !press(p, f, kA, 0).pass && mode_of(p) == PassMode::Place && p.quiet);
        CHECK(!click(p, f, kPassPlace + 1).sound && mode_of(p) == PassMode::Place);  // the second of two hurried clicks
        p.quiet = 0;
        click(p, f, kPassPlace + 1), p.quiet = 0;
        CHECK(!click(p, f, kPassPlayer + 3).sound && !click(p, f, kPassOk).pass && mode_of(p) == PassMode::Sure && p.to == 1);
        const Result r = click(p, f, kPassYes);
        CHECK(r.pass && r.leave && r.sound == kSoundLearn && p.technique == 0 && p.to == 1);
        p.quiet = 0;
    }
    {  // the mouse: another receiver or technique until the question; then all the way back
        CHECK(click(p, f, kPassPlayer).sound == kSoundNo && mode_of(p) == PassMode::Place);
        CHECK(click(p, f, kPassPlayer + 3).pair && p.receiver == 3 && mode_of(p) == PassMode::Technique);
        CHECK(!click(p, f, kPassPlace).sound && !click(p, f, kPassNext).sound);
        CHECK(click(p, f, kPassGive + 1).sound == kSoundNo && click(p, f, kPassGive).sound == kSoundOk && mode_of(p) == PassMode::Place);
        press(p, f, kB, 0);
        CHECK(mode_of(p) == PassMode::Technique && !press(p, f, kB, 0).leave && mode_of(p) == PassMode::Receiver && p.player == 3);
        CHECK(!press(p, f, kB, 0).leave && mode_of(p) == PassMode::Giver && p.player == 0 && press(p, f, kB, 0).leave);
    }
    {  // the second one alone; another form, but not of who gives
        press(p, f, kLeft, 0), press(p, f, kA, 0);
        f.form[3] = f.form[0] = true;
        CHECK(!press(p, f, kX, 0).form && press(p, f, kX, 0).sound == kSoundNo);
        press(p, f, kRight, 0);
        CHECK(press(p, f, kX, 0).form && press(p, f, kA, 0).pair && p.technique == 1 && !press(p, f, kUp, 0).sound);
        CHECK(!press(p, f, kX, 0).form);
    }
    {  // a state that no longer holds
        Page q = p;
        f.learned[3][1] = 0;
        keep_in_range(q, f);
        CHECK(mode_of(q) == PassMode::Giver);
        q = p, q.mode = 200, q.player = 99, q.giver = q.receiver = 99, q.technique = q.to = 9;
        f.learned[3][1] = 70;
        keep_in_range(q, f);
        CHECK(q.player == 3 && mode_of(q) == PassMode::Receiver && q.technique == 1);
        f = {};
        keep_in_range(q, f);
        CHECK(!press(q, f, kRight, 0).sound && press(q, f, kA, 0).sound == kSoundNo);
    }
    if (!g_failed) std::printf("ok\n");
    return g_failed != 0;
}
