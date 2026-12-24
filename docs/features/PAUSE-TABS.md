# The pause menu in tabs

One screen for the pause menu and the field's menu (`FIELD-MENU.md`), in three tabs. IE1 and IE2, every cartridge.
Settings › General › « Pause menu » (`[ui] pause_menu`): `tabs` (default) or `classic`, the frame over the game. The choice is there
until one of the two is kept.

| Tab | What it has | The game |
|---|---|---|
| Team | The game's own menu: players, inventory, formation, infos... | runs, as when X opens it |
| Game | Resume, quick saves, photo and replays, achievements, the match, restart, quit | stopped |
| Settings | Display, sound, controls, general, mods | stopped |

- **Opening.** Escape or the menu button: the Game tab. X or the « Menu » button: the Team tab. The game's L and R, or a click,
  change tab. Escape or B resumes; from the Team tab, B leaves the menu as on a DS.
- **Team is grey** when the game cannot open its menu: a match, a dialogue, a screen of the game. L and R skip it. It is not
  there with a cartridge whose menu is not read (`field_menu_exists`).
- **The first page** (`home_page`, `runtime/ui/pause_tabs.h`): the three latest quick saves in pictures, a press loads one after a
  question; then the volume, the text speed and the match difficulty. They are the same rows as in the settings' pages.
- **The left column** follows the cursor: the page of a line shows as soon as the cursor is on it; Right, A or Enter goes into
  the page, Left or B comes back. In a narrow window it keeps only its pictures.

## How it holds together

The two sides are drawn by different loops. Game and Settings are `ui::pause_menu` in `open_menu()`, which keeps the game stopped.
Team is `ui::field_menu`, drawn over the running game. Both draw the same bar (`draw_tabs`).

- From the pause to Team: `PauseAction::Team` closes the pause and holds the game's X (`g_in.team_menu`) until its menu is open.
- From Team to the pause: `team_tab_tick()` sees L or R in the menu and asks for the pause on the tab wanted
  (`ui::pause_open_on`). Closing the pause then closes the game's menu too, with its own B.
- A click on a tab of the game's menu is for the host alone (`kFieldMenuTabs`). It is not in a replay.

## The game's own settings

« Paramètres » of the cartridge is two choices, on the General page once a save is loaded (`ntr/game_settings.h`): what the
game sets its stereo sound for, speakers or headphones, and what holding B does, run or walk (without B, the other).

They are two bytes of the save data (`options`: IE1 +0x9B6 and +0x9B7, IE2 +0x9BE and +0x9BF; 0 speakers, 0 B runs), so
saving in the game keeps them. The sound also needs the game's routine, which it calls itself after a load. A change goes to the
game as an area of a page would (`kSettingsArea`), applied where the scene manager gives the buttons: it is recorded with
the frame's inputs. Tried in both games: the bytes, and the distance walked with and without B for both choices.

The look is `runtime/ui/theme.h`. The widgets of `ui.cpp` (`sk`, `toggle`, `slider`, `opt`...) have a second drawing, used while
`g_themed` is set: the pages of settings are written once.

## Where the classic menu stays

The phone layout, a second window and online, whose menu is another one.

Test: `tools/tests/cpp/pause_menu_nav_test.cpp`, part 10. `NTR_UI_PAGE=home` opens the first page in a screenshot of the menu.
