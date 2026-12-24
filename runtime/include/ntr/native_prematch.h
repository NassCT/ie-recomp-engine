// The two teams before a match as one page of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md), in place of the
// DS's three: the crests, then each team in its formation with "Infos" and "Suite". The DS's screen runs under it, and
// goes on or opens the Formation screen when the page is told to (runtime/src/native_prematch.cpp).
#pragma once

#include <array>
#include <string>
#include <vector>

#include <ntr/native_page.h>
#include <ntr/native_team.h>
#include <ntr/team_pitch.h>

namespace ntr {

enum PrematchArea { kPrematchShape = 0x35, kPrematchPlay = 0x36, kPrematchDuel = 0x40 };  // the last: + the duel, looked at

// One of ours and the rival who will be in front of them: their spots in each team's formation, from 0.
struct PrematchDuel {
    int ours = 0, theirs = 0;
    int wins = 0;  // 1: our player's element beats the other's; -1: the other way; 0: neither
};

struct PrematchView {
    float dark = 0;  // opening or closing, 1: black
    std::string team[2];
    TeamPlayer crest[2];  // their picture only
    std::array<TeamPlayer, team::kEleven> player[2];
    team::Formation shape[2];
    std::vector<PrematchDuel> duels;
    int duel = -1;  // the one looked at
};

// "Match time!", the last thing said before the kick-off: the player's controls (control_words.h finds the DS's card).
enum AnnounceArea { kAnnounceGoOn = 0x37 };
struct AnnounceView {
    float dark = 0;
    bool burst = false;  // the burning phase is one of the controls
};
bool native_announce_view(AnnounceView& view);  // false: it is not there
bool native_announce_clicked();                 // once a click
bool native_announce_waits();                   // black before it, or after: nothing to press yet

void native_prematch_install_hooks();  // before the native mods' (mods_apply)
bool native_prematch_view(PrematchView& view);  // false: it is not there
bool native_prematch_open();                    // it has the buttons
void native_prematch_forget();                  // a savestate was loaded

}  // namespace ntr
