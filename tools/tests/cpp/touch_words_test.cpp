// Checks runtime/src/touch_words.h: what the touch buttons say in the town, a menu, a dialogue and a match, that a word never
// changes under a finger nor for a moment's change of the game, and that the buttons stay where they are. Prints "ok".
#include <cstdio>
#include <cstring>

#include "touch_words.h"

using namespace ntr::touch;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    g_failures++;
}

bool is(const char* word, const char* wanted) { return word && wanted ? std::strcmp(word, wanted) == 0 : word == wanted; }

void test_scenes() {
    const Words none{};
    TouchScene town;
    town.field = true;
    Words w = words_of(town, none);
    check(is(w[kA], "Talk") && is(w[kB], "Run") && is(w[kX], "Menu") && !w[kY] && !w[kL] && !w[kSelect], "the town");
    town.b_walks = true;
    check(is(words_of(town, none)[kB], "Walk"), "B walks when the game's setting says so");

    TouchScene menu;
    menu.menu = true;
    w = words_of(menu, none);
    check(is(w[kA], "Choose") && is(w[kB], "Back") && !w[kX], "a menu");

    Words match{};
    match[kA] = "Pass", match[kB] = "Shoot", match[kSelect] = "Time-out", match[kX] = "Switch player";
    w = words_of({}, match);
    check(is(w[kA], "Pass") && is(w[kB], "Shoot") && is(w[kSelect], "Time-out") && !w[kY], "a match says what playing with the buttons says");
    check(is(w[kX], "Switch"), "in short words");
    TouchScene talk;
    talk.talking = true;
    w = words_of(talk, match);
    check(is(w[kA], "Next") && !w[kB] && !w[kSelect], "a dialogue over a match");
    talk.choosing = true;
    check(is(words_of(talk, match)[kA], "Choose"), "its answers");
    check(words_of({}, none) == none, "a screen nobody knows: the letters alone");

    check(control_named("SELECT") == kSelect && control_named("Y") == kY && control_named("?") < 0, "the names of the hints");
}

void test_time() {
    Pad pad;
    pad.place(phone_layout(1080, 2400, Arrangement::Auto, true), 1080, 2400, 1);
    const Button* a = pad.find(kA);
    const float x = a->cx, y = a->cy;
    ShownWords shown;
    Words pass{}, chase{};
    pass[kA] = "Pass", chase[kA] = "Go for the ball";
    double now = 100;
    const auto run = [&](const Words& w, double seconds) {
        for (const double end = now + seconds; now < end; now += 1.0 / 60) shown.update(now, w, pad);
    };
    run(pass, 1);
    check(is(shown[kA].text, "Pass") && shown[kA].alpha == 1, "a word comes");
    run(chase, 0.1);
    check(is(shown[kA].text, "Pass") && shown[kA].alpha == 1, "not for a moment's change");
    run(pass, 0.05);
    check(is(shown[kA].text, "Pass") && shown[kA].alpha == 1, "which leaves nothing behind");
    run(chase, 0.2);
    check(shown[kA].alpha < 1, "the old word fades");
    run(chase, 0.5);
    check(is(shown[kA].text, "Go for the ball") && shown[kA].alpha == 1, "the new one is there");

    check(pad.down(7, x, y), "a finger on A");
    run(pass, 2);
    check(is(shown[kA].text, "Go for the ball") && shown[kA].alpha == 1, "its word stays under the finger");
    check(pad.ds_bits() == kBitA, "A is A whatever it says");
    pad.up(7);
    run(pass, 0.5);
    check(is(shown[kA].text, "Pass"), "then it changes");
    run(Words{}, 0.5);
    check(!shown[kA].text && shown[kA].alpha == 0, "nothing to say: the letter alone");
    check(pad.find(kA)->cx == x && pad.find(kA)->cy == y, "the button has not moved");

    ShownWords late;  // the controls were hidden for a while
    late.update(5, pass, pad);
    late.update(500, chase, pad);
    late.update(501, chase, pad);
    late.update(502, chase, pad);
    check(is(late[kA].text, "Go for the ball") && late[kA].alpha == 1, "after a long absence");
}

}  // namespace

int main() {
    test_scenes();
    test_time();
    if (g_failures) return 1;
    std::printf("ok\n");
    return 0;
}
