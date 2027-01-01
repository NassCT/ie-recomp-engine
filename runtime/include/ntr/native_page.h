// The game's screens replaced by pages of the window (roadmap 4.9, docs/features/NATIVE-SCREENS.md): what the host
// does with all of them. The pages: native_team.h.
//
// Off unless [video] interface = native or NTR_INTERFACE=new asks for them. IE1 and IE2, European cartridges only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ntr {

struct TeamPlayer;

// Before the native mods' hooks (mods_apply), as button_play_install_hooks.
void native_pages_install_hooks();
void native_pages_enable(bool on);  // off until asked; a page that is open goes back to the DS screen
// [video] theme, when native_pages_enable is off: the only pages drawn are those that have that look, the team's.
enum class PageTheme : uint8_t { None, Arcade, VictoryLight, Inazuma, VictoryDark };
void native_pages_theme(PageTheme theme);
bool native_pages_exist();          // whether this game has any
bool native_in_match();             // a match is being played

// The areas every page has: the wheel turns to the page before or after.
enum : int { kPagePrevious = 0x0B, kPageNext = 0x0C };

// The mouse on one of the areas of the open page, or a letter typed: one for each of its next frames, in order.
void native_page_press(int area);
// Once a frame, before the game's: the one it will have, -1 for none. Recorded with the frame's inputs, and played back
// with native_page_press.
int native_page_clicked();
void native_pages_forget();  // another state of the game was loaded: what waited for the page before is dropped

// The one reader of the faces and the texts, for every screen drawn from the game's data: the portrait of a roster
// entry in the shirt of one of the match's teams, and a text of one of the cartridge's files. True: this face had to be
// unpacked, a few ms; with `unpack` false such a face is left out.
enum class PageTeam { Ours, Rivals };
bool native_portrait(uint32_t entry, PageTeam team, TeamPlayer& out, bool unpack = true);
std::string native_text(const char* path, size_t offset, size_t size);

}  // namespace ntr
