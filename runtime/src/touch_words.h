// What the touch controls do on the screen shown now (a trial: NTR_TRIALS=1): each button of the phone layout says it under
// its letter, in the town, in a menu, in a dialogue and in a match. The buttons keep their places and their work: only the
// words change, and never the word of a button that a finger holds.
//
// Free of SDL and of the game, as touch_pad.h: host.cpp says what the game shows (TouchScene), ui.cpp draws the words.
// Tested by tools/tests/cpp/touch_words_test.cpp.
#pragma once

#include <algorithm>
#include <array>
#include <cstring>

#include "touch_pad.h"

namespace ntr::touch {

// The words by control, in English (the interface translates them); null: none, the button has its letter alone.
using Words = std::array<const char*, kControlCount>;

// What the game shows, from the nearest to the player to the farthest.
struct TouchScene {
    bool talking = false;   // a dialogue's window is open
    bool choosing = false;  // with a list of answers
    bool menu = false;      // the lists of the field's menu (the pages it opens name their buttons themselves)
    bool field = false;     // the town, and the player walks
    bool b_walks = false;   // the game's setting: B held walks, instead of running
};

// The words listed for tools/ui_lang.py.
[[maybe_unused]] constexpr const char* kTouchWords[][2] = {  // ui_lang: en=2
    {"next", "Next"}, {"choose", "Choose"}, {"back", "Back"}, {"talk", "Talk"}, {"run", "Run"}, {"walk", "Walk"}, {"menu", "Menu"},
    {"switch", "Switch"}, {"ball", "Ball"}, {"near", "Near"}, {"far", "Far"}, {"info", "Info"}, {"move", "Move"},
    {"tech", "Tech."},
};

// A hint of a match in a word that a round button has room for; the others are short already.
inline const char* short_word(const char* hint) {
    static constexpr const char* kShort[][2] = {
        {"Continue", "Next"}, {"Switch player", "Switch"}, {"Go for the ball", "Ball"}, {"Next to the ball", "Near"},
        {"Away from the ball", "Far"}, {"Team info", "Info"}, {"Move a player", "Move"},
        {"Techniques", "Tech."},
    };
    for (const auto& s : kShort)
        if (hint && std::strcmp(s[0], hint) == 0) return s[1];
    return hint;
}

// `match`: what the buttons do on the screens that playing with the buttons knows (button_play_hints), none elsewhere.
inline Words words_of(const TouchScene& scene, const Words& match) {
    Words out{};
    if (scene.talking) {
        out[kA] = scene.choosing ? "Choose" : "Next";
        return out;
    }
    if (std::any_of(match.begin(), match.end(), [](const char* w) { return w != nullptr; })) {
        std::transform(match.begin(), match.end(), out.begin(), short_word);
        return out;
    }
    if (scene.menu) {
        out[kA] = "Choose";
        out[kB] = "Back";
    } else if (scene.field) {
        out[kA] = "Talk";
        out[kB] = scene.b_walks ? "Walk" : "Run";
        out[kX] = "Menu";
    }
    return out;
}

// The control a hint of button_play_hints names, -1 for none.
inline int control_named(const char* name) {
    static constexpr struct {
        const char* name;
        Control control;
    } kNames[] = {{"A", kA}, {"B", kB}, {"X", kX}, {"Y", kY}, {"L", kL}, {"R", kR}, {"START", kStart}, {"SELECT", kSelect}};
    for (const auto& n : kNames)
        if (std::strcmp(n.name, name) == 0) return n.control;
    return -1;
}

// The words as they are drawn: a new one waits until the game has stayed there (a match changes hands many times a second), then the old
// one fades and it appears. Times in seconds, from any clock.
class ShownWords {
public:
    static constexpr double kSettle = 0.15, kFade = 0.12;
    struct Word {
        const char* text = nullptr;
        float alpha = 0;  // 0 to 1
    };

    void update(double now, const Words& wanted, const Pad& pad) {
        const float step = last_ < 0 || now < last_ ? 1.0f : float((now - last_) / kFade);
        last_ = now;
        for (int i = 0; i < kControlCount; i++) {
            One& one = all_[size_t(i)];
            if (!same(one.wanted, wanted[size_t(i)])) one.wanted = wanted[size_t(i)], one.since = now;
            if (same(one.shown.text, one.wanted)) {
                one.shown.alpha = one.shown.text ? std::min(1.0f, one.shown.alpha + step) : 0;
                continue;
            }
            if (pad.held(Control(i)) || now - one.since < kSettle) continue;
            one.shown.alpha -= step;
            if (one.shown.text && one.shown.alpha > 0) continue;
            one.shown = {one.wanted, 0};
        }
    }
    const Word& operator[](Control c) const { return all_[size_t(c)].shown; }

private:
    static bool same(const char* a, const char* b) { return a == b || (a && b && std::strcmp(a, b) == 0); }
    struct One {
        Word shown;
        const char* wanted = nullptr;
        double since = 0;
    };
    std::array<One, kControlCount> all_{};
    double last_ = -1;
};

}  // namespace ntr::touch
