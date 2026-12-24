// The crest of the multiplayer's team ("Nom et écusson") as one page of the window (native_page.h): all the crests at
// once, then the question that keeps the name and the crest. The game's side is native_emblem.cpp, the drawing
// runtime/ui/emblem_page.h.
#pragma once

#include <string>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kEmblems = 24, kEmblemColumns = 6;

enum EmblemArea : int { kEmblemBack = 1, kEmblemOk, kEmblemYes, kEmblemNo, kEmblemFirst = 0x10 };  // + its place

struct EmblemView {
    bool ready = false;
    float dark = 0;
    std::string name;              // the team's
    TeamPlayer crests[kEmblems];   // their picture only; none: not unpacked yet
    int chosen = 0;
    bool asking = false, yes = false;
    std::string question;          // the game's own words; empty: the first question, which is ours
};

bool native_emblem_view(EmblemView& out);

}  // namespace ntr
