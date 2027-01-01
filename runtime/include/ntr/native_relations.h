// "Relations" of the recruiting menu as one page of the window (native_page.h): the whole tree of who knows whom, those
// who can join now, and what the others wait for. What the page shows and the areas the mouse can click; the rules are
// runtime/src/relations_rules.h, the game's side native_relations.cpp, the drawing runtime/ui/relations_page.h.
#pragma once

#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>

namespace ntr {

constexpr int kRelationsWide = 768, kRelationsHigh = 576;  // the cartridge's tree: nine of its screens
constexpr float kRelationsNear = 2.1f;                     // how much larger than the whole tree the near view is

enum RelationsArea : int {
    kRelationsBack = 1, kRelationsAsk, kRelationsYes, kRelationsNo,
    kRelationsZoom = 0x10, kRelationsBefore, kRelationsAfter,  // the whole tree or a part; the last or next who can join
    kRelationsNode = 0x100,                                    // + its number
};  // and the wheel's, kPagePrevious and kPageNext

struct RelationsNode {
    enum class State : uint8_t {
        Far,      // no open link leads there: only its place is shown
        Waiting,  // something is asked first
        Free,     // a player who can join, or a gate gone through
        Member,   // in the club
    } state = State::Far;
    int x = 0, y = 0;
    bool gate = false;
    bool back = false;  // joined once, and left
    TeamPlayer who;     // near view: of a player who is reached, of the player a gate waits for
};

struct RelationsLink {
    int a = 0, b = 0;
    bool open = false;
};

struct RelationsView {
    bool ready = false;
    float dark = 0;
    PageTheme theme = PageTheme::None;  // the look, as TeamView's
    bool whole = false;  // the whole tree is shown
    std::vector<RelationsNode> nodes;
    std::vector<RelationsLink> links;
    int node = 0, free = 0;  // the chosen one; how many who never joined can now
    int friendship = 0, cost = 0;
    enum class Note : uint8_t { None, Friendship, Coming } note = Note::None;  // why the last "Recruit" was refused
    bool asking = false, yes = false;
    bool can = false;    // the chosen one can be asked to join
    std::string says;    // what the cartridge says of the chosen one
    TeamView sheet;      // of the chosen player, when `known`
    bool known = false;
};

bool native_relations_view(RelationsView& out);

}  // namespace ntr
