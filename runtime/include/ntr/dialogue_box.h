// The story's dialogue box (docs/features/DIALOGUE-BOX.md): ours, drawn over the window. The game always runs its own;
// only what is drawn changes.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ntr {

// A picture of the game: RGBA, with what is not drawn transparent. `id` changes with the picture.
struct DialoguePicture {
    uint64_t id = 0;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    int zoom = 1;         // how many times larger than the game's it is
    bool smooth = false;  // drawn again or a mod's; false: the game's own dots, shown as they are
};

// One letter of the line, in Unicode, with the game's colour for it, and where the game puts it: DS pixels from the
// first letter of the page.
struct DialogueLetter {
    char32_t c = 0;
    uint32_t rgb = 0xFFFFFF;
    float x = 0, y = 0, w = 0;
};

// A piece of the cartridge's box, as its 3D engine was about to draw it.
struct DialoguePiece {
    enum Kind : uint8_t { Frame, Tab, Name, Arrow, Face, Letters, Answers, Label };  // Label: a picture put where the name goes
    Kind kind = Frame;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // DS pixels of the 4:3 part
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0;  // in the picture, 0 to 1; u0 > u1 in a mirrored one
    const DialoguePicture* picture = nullptr;
    uint32_t rgb = 0xFFFFFF;  // tints the picture
    float alpha = 1;
};

// What the box says now. The rows are cut by the game: a page is what the player turns with a button.
struct DialogueView {
    std::string name;                               // who speaks, "" for nobody or when only its picture is known
    std::vector<std::vector<DialogueLetter>> rows;  // the whole page, also the letters still to come
    int shown = 0;                                  // letters shown so far, spaces included
    bool waiting = false;                           // a button goes on: the game shows its little ball
    float beat = 0;                                 // and how bright the ball is as it blinks, 1 to 0
    const DialoguePicture* face = nullptr;          // who speaks
    const DialoguePicture* name_picture = nullptr;  // the name as the game drew it, when `name` is not known
    std::vector<std::string> answers;               // empty: nothing to choose, or answers that are only a picture
    const DialoguePicture* answers_picture = nullptr;  // the answers one under the other, in this part of the picture:
    float answers_u0 = 0, answers_v0 = 0, answers_u1 = 1, answers_v1 = 1;
    int answer_count = 0, chosen = 0;
    float text_x = 0, text_y = 0;       // where the first letter goes, in DS pixels
    std::vector<DialoguePiece> pieces;  // from the back to the front
    float open = 1;   // how far the box has slid in from the left, as on the DS
    float light = 1;  // the screen's own fade: 0 when the game's picture is all black or white
};

// Whose box is drawn over the window: nobody's (the game's own picture), the game's drawn again, or ours.
enum class DialogueStyle : uint8_t { None, Sharp, Ours };

// The reader (dialogue_view.cpp), told once a frame of the game: with a style, the pieces of the box are left out of
// the game's picture. `jumped`: a savestate was just loaded.
void dialogue_view_frame(DialogueStyle style, bool jumped, bool redrawn);
std::pair<int, int> sprite_picture_size(uint32_t part);  // of the texture of a part of a sprite (96 bytes), 0 when it has none
void dialogue_view_install_hooks();  // with the native mods', before the game runs
// What the box shows in the last 3D picture; false when it is closed, or its layout is not known (another game).
// The pictures belong to the reader, until the next call. `page`: the box is drawn over one of our pages, where the game
// draws neither the name nor the letters: they are read from its memory alone.
bool dialogue_view(DialogueView& out, bool page = false);
// For the tests (NTR_INTERFACE_AUDIT): how many pieces of the game's own box are in the picture on screen while ours
// takes its place. Told by where its pictures were in the last half second, not by what was left out. -1 when that picture cannot be looked at.
int dialogue_left_to_the_game();
bool dialogue_open();  // in the game's memory, with or without a window

}  // namespace ntr
