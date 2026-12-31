// The player's own controls in the words and the pictures of the game (roadmap 4.8, IE1 and IE2,
// docs/features/CONTROL-WORDS.md). The two games speak of a stylus, a touch screen and the A, B, X and Y
// of a DS; played with a keyboard or a gamepad (button_play.h), these words are wrong. Always on:
//  - a dialogue that names them is replaced by a sentence of ours as the game starts to show it;
//  - a picture that shows them (a tutorial, "Sortez votre stylet !", the round A B X Y and the L and R of
//    the menus) is covered, on the picture going to the window, by one of ours.
// Both are recognised by a fingerprint of the original (control_words_data.h: no text or picture of the
// game), so a mod or a translation that changes one is never covered. Nothing is written in the game's
// data. While the stylus (mouse, touch) is the last device used, the originals show.
//
// The pictures' part is free of SDL and of the rest of the runtime: tools/tests/cpp/control_words_test.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ntr {

// What is found on a screen: a button's letter, a message, or one of our cards.
enum class ControlPicture : uint8_t {
    None, A, B, X, Y, L, R,
    // Messages: a part of the screen.
    Kick, CancelPass, Hand, Loading, Saving, LoadFailed, SaveFailed, RunButton, Settings,
    // Cards: the whole screen.
    Announce, Move, Intercept, Pass, PassAndGo, Plan, Shoot, Force, Sprint, Special, TimeOut, Walk, Menu, Talk,
    Recap, Swap, LongShot, LongShotS, Burst,  // LongShotS: the cartridges where the sign is an S, not a T
    AnnounceAuto,                             // Announce where the burning phase starts by itself (IE1 Japan)
};

struct ControlMark {
    ControlPicture what = ControlPicture::None;
    uint8_t page = 0, pages = 0;     // the "1/6" of a tutorial, 0 without
    int16_t x = 0, y = 0, w = 0, h = 0;  // in the DS screen's 256 x 192 pixels
    uint16_t ground = 0;             // L, R and the messages: the colour behind (RGB15)
    float light = 1;                 // 0 (black) to 1: the original as shown (a grey button, a fade)
    float shown = 1;                 // 0 to 1: how much of the original is in the picture (it appears or goes)
};

// One screen's picture (RGB15, before the master brightness). Finds the marks in it.
void control_marks_in(const uint16_t* pixels, std::vector<ControlMark>& out);
// A picture of the game (RGB15, 0xFFFFFFFF where it is clear) that holds a card or a message of ours to come: it must
// reach the screen as the game drew it, or it is not found there.
bool control_picture_in(const uint32_t* pixels, int w, int h);

// The fingerprint of a w x h part of a picture `stride` pixels wide: its colours numbered in the order they
// appear, so a fade or another palette gives the same one (tools/control_words.py makes the same).
uint64_t control_fingerprint(const uint16_t* pixels, int stride, int w, int h);
uint64_t control_text_fingerprint(const uint8_t* text, size_t size);

// From gpu2d.cpp: the lines of the two engines, then the end of the frame (engine A on the top screen?).
// `plain`: the same line with the pixels that the engine mixes with what is under them left whole, and `weight`
// their part in the mix (16: all); nullptr when nothing is mixed. `dimmed`: how much darker (of 16) the engine's
// effects make the whole line, a fade that `plain` is without.
void control_words_line(bool engine_a, uint32_t line, const uint16_t* pixels, const uint16_t* plain, const uint8_t* weight,
                        uint16_t master_bright, uint8_t dimmed = 0);
// Or the line is as it was in the last frame (kept_2d.h). `plain`: control_words_line was given one.
void control_words_same_line(bool engine_a, uint32_t line, bool plain, uint16_t master_bright);
// Or the line was not put together, as nobody reads it: no mark is looked for on that screen in this frame. Only while
// control_words_wanted is false.
void control_words_no_line(bool engine_a);
bool control_words_wanted();
void control_words_vblank(bool a_on_top);
// The marks of the frame shown now: 0 the top screen, 1 the bottom one.
const std::vector<ControlMark>& control_marks(int screen);

// Before the native mods' hooks (mods_apply), as button_play_install_hooks.
void control_words_install_hooks();
// The host: our words are for this player (never while the stylus is the last device used or the inputs are
// recorded ones), and the name of a DS button ("A", "L", "MOVE" for the directions) as the player has it,
// in UTF-8, "" when nothing is bound to it.
extern bool (*g_control_words_on)();
// `language` is the sentence's: "fr", "en", "it", "ja".
extern std::string (*g_control_word)(const char* button, const char* language);

// Our sentence with its {A}, {MOVE}... replaced; "" when one of them has no name. For tests too.
std::string control_sentence(const char* text, const char* language, std::string (*word)(const char*, const char*));
// UTF-8 in the bytes of the game's European fonts, "" when they lack a letter.
std::string control_game_bytes(const std::string& utf8);
// The same for the Japanese cartridge (Shift-JIS). Its sentences also have [kanji|furigana] and spaces where a row
// may be cut: both stay, for control_line.
std::string control_japanese_bytes(const std::string& utf8);
// A Japanese message as the game takes it: its letters, and beside them the furigana by the letter they start at.
struct ControlLine {
    struct Ruby {
        int at = 0, letters = 0;
        std::string text;
    };
    std::string text;
    std::vector<Ruby> rubies;
    int letters = 0;  // without the ends of rows and of pages
};
ControlLine control_line(const std::string& marked);
// Our sentence for this original, in its language; nullptr when it is not one we know.
const char* control_text_for(uint64_t fingerprint, const char** language = nullptr);

}  // namespace ntr
