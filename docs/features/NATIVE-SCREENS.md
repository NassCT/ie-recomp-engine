# Native screens

A screen of the game drawn as **one page of the window**, at its real resolution, instead of two enlarged 256 × 192
pictures: the team's **Players**, **Items**, **Equipment**, **Techniques** and **Formation** screens, the **players
index**, the **blog**, the **shirts**, the **shops**, the **training spots**, the **techniques passed on**, the **players found** to recruit, the **name entry**, the **title's menu**, its **gallery** and its **extras**, the **friendly matches** and the **map to travel by** of IE1 and IE2, the **tournament** and the **friendly matches** of IE1, and the **records** and the **index of
techniques** of IE2 (European cartridges).

**Off since 2026-12-24** (owner): the games show the DS's own screens and the menu has no choice of interface any more. Our
screens are put aside, not removed: `NTR_INTERFACE=native` shows them.

| Interface | `NTR_INTERFACE` | What it shows |
|---|---|---|
| Original | `original` | the DS's own dialogues, menus and pages, in its pixels (or behind the lines of its screen); its text in the DS's letters or in a modern font |
| New | `native` | our dialogue box, map card, menu, match display and the pages below |

**Themes, since 2026-12-25** (owner; IE1 and IE2), Pause › Display, two settings that change at once:

- **Theme**, `[video] theme`: the look of the pause menu and of our menus. The launcher writes its own choice there before it starts
  the game and reads it back afterwards, so that there is only one.
- **Game menus**, `[video] game_menus`: `original` (the start: the DS's own screens) or `modern`: the game's menu and the **Players**,
  **Items**, **Equipment**, **Techniques**, **Formation**, **Shop**, **Save**, **Blog**, **Records** (IE2), **Help**, **Index**, **Index Tech.** (IE2), **Perf. Multi.**, **Performances** (IE2) and **Shirts** pages in the
  theme (`kThemed` in `scene_on`, `runtime/src/native_game.cpp`), over the DS's other screens. The pause menu has the theme either way.

A file from before, with `original`, `orange` or `white`, is read as `inazuma`, `arcade` or `victory_light`, with modern menus
for the last two; `night`, `flame` and `snow`, their names for one evening, too.
To hide both settings, set `kThemesOffered` in `runtime/src/host.cpp` to `false`: every player then has the DS's menus and the base
pause menu, and the settings file keeps what was chosen. The launcher has the same switch, `themesOffered`.

In a test, `NTR_THEME` replaces both: `original`, or a theme with the modern menus. With a second window (`second_window`), the game
keeps the DS's menu and all its screens (`theme_setting`).

**On a phone** (`[video] layout = phone`) a lying one shows the themed pages, an upright one the DS's screens (`phone_shows_pages`: the
letters would be 7 points high). One finger has the page (`page_touch`, `touch::PageFinger`): a tap is a click when it is lifted, one that
moves takes the player under it, or the list goes with it; Android's Back is B over a page, the pause menu on the field. The sheet keeps
to what the notch leaves, and its keys become buttons. `NTR_PHONE_CUT=left,top,right,bottom` makes a notch for a test. Seen on
2027-01-01 on a PC at 900 x 405, a finger simulated. Not seen: a real phone, a tablet.

The Japanese cartridge of IE1 has no page: they read the European versions' memory.

| Theme | `theme` | What it shows |
|---|---|---|
| Inazuma | `inazuma` | the start: the launcher's dark blue, its glass, lines and slanted letters; the pages are laid out as Victory's |
| Arcade | `arcade` | the DS menus' orange lines and letters (read from the cartridge, `game_font.h`) on embers, one large page: the team in two columns, the reserve beside it |
| Victory Dark | `victory_dark` | Victory Light in dark blue |
| Victory Light | `victory_light` | a light page: a card per player, the stats as a radar |

They share the rules of the pages below (`team_rules.h`; only `TeamLayout`, the shape of the lists the arrows walk through,
differs) and are drawn on a sheet of 1280 × 720 put to the window's size (`runtime/ui/themes.h`, `themed_team.h`,
`themed_menu.h`, `themed_items.h`, `themed_equipment.h`, `themed_techniques.h`, `themed_formation.h`, `themed_shop.h`,
`themed_save.h`, `themed_infos.h` for the blog and the records, `themed_help.h`, `themed_index.h`, `themed_tally.h` for Performances and Perf. Multi., `themed_shirts.h`; of the story, `themed_travel.h`, `themed_name.h`, `themed_join.h`,
`themed_train.h` with the centre, `themed_pass.h`, `themed_scout.h` with the search, `themed_relations.h`, `themed_friendly.h` with the tournament; of the title, `themed_gallery.h`; what they share is in `themed_parts.h` and, for a player's sheet, `themed_people.h`). Each is called at the top
of the page it stands for (`if (v.theme != PageTheme::None)`), takes the same view and gives the same areas, so that the keys, the mouse
and the bots know one page. They offer what the DS's screen offers and nothing more: no « Best equipment », and « Put on » in the shops of IE2
only, whose screen asks it after a purchase. The index keeps its search and « New ones only », as Players keeps its search: they only show what is there.
The DS's menu never shows between two of them: the menu goes to black with the game instead of letting it through, and the top screen is black
while it has the scene of the DS's menu (0x8D, `field_menu_hides_top`), but under a DS screen that keeps it (IE1's tournament).
A click does not count twice: for 12 of the menu's frames (0.4 s) after "Back", "Leave" takes none, nor do the answers of a question just asked (`team::kHurried`),
which is drawn away from the line that asks it. `tools/tests/test_themed_pages.py` draws them all offscreen and clicks on every place. The pause menu keeps its pages and its rules: `runtime/ui/look.h` has the colours and the shapes its
widgets take while it draws itself (`g_look`, set by `Dressed`); the high-contrast look and the online rooms keep theirs. The page notes its theme each frame, so a quick save made in one opens in another.

The text of the DS's screens has its own setting beside it, **Game font** (`text_font`): `ds` (« Original »),
the start since the owner's word of 2026-12-24 evening, keeps the DS's letters, pixel for pixel, with the words of the buttons;
`modern` (« Modern ») is another font (Barlow), at the window's resolution, with the dialogue box to match; the words that are part of a
picture stay the game's. `traced`, the game's font drawn as lines, is not a choice any more (owner, 2026-12-24: it bends the letters and
looks handwritten); its code stays, seen with `NTR_INTERFACE=original_hd` only. Pictures and textures redrawn with smooth
outlines ([`REDRAWN-2D.md`](../graphics/REDRAWN-2D.md)) left the menu the same day.

The rest of the port is there with both: controls, mouse, wide screen, pause menu,
quick saves, rewind, text speed. Nothing of the choice is in the game's save. A game without pages of ours offers only the
font. The online game and an upright phone keep the DS's screens. The environment variable `NTR_INTERFACE=original` (the DS's
letters and pictures), `original_hd` (the same screens in `traced`) or `native` (`new` too) replaces the file's choice as the game
starts; a run without a window or a settings file of its own reads the DS's.

Older files (`migrate_display` in `config.cpp`): `interface`, `native_screens`, `hd_textures` and `filter` are forgotten; a `text_font` of `game_hd` or `sharp`, which every file had while each was the start,
chosen or not, and the former choice `traced` become `ds` (a choice is written `modern`).
With the DS's screens our dialogue box, menu, map card, match display and pages
never show; what stays over the game is what has its own switch in the pause menu (achievement notices, match statistics,
speedrun timer), and with the keyboard or gamepad the marker, the framed command and the small list of keys in a match.

## What it is

The DS screen (overlays 34 and 86 in IE2, 29 and 79 in IE1) **does not run**: when the game asks for that scene, the scene manager gets a scene
number no table knows, no overlay is loaded, and the page opens in its place. It has its own rules
(`runtime/src/team_rules.h`: who may change place, the swap, the exclusion, what each button and the mouse do), keeps its
state in the game's memory (savestates and the rewind have it) and, on closing, writes the places back with the game's
own library of the roster and the team. That library is the game's, not a screen.

**Players is a page of our own, not a copy of the DS screen.** On the left the team, in the game's own order: the first four of
the list apart, because they walk with the hero and play the challenges, then the twelve others and the chosen player; on the
right the reserve with its filters. A player of the team who does not start the match has a « Bench » mark: that is not the
rank's business but the Formation page's, which has the pitch. An element is always shown by its icon,
drawn for the project (`ELEMENTS` in `tools/ui_icons.py`), not by the cartridge's.

| To | Mouse and keyboard | Buttons of the DS |
|---|---|---|
| choose a player | click | the arrows; L and R go through the reserve by nine rows |
| swap two players | drag one onto the other | A, the arrows, A |
| open the player's menu (equipment, techniques, items, exclude) | right click | Y |
| sort and filter the reserve | the line above it, or its panel | X |
| line-ups: the best team, and three of your own | the button on the title's line | Select |
| search a name | the box above, or Ctrl F; Enter, Down or Escape goes to the first one found | |
| scroll the reserve | the wheel, its bar, or a player held over its edge | the arrows |

The sorts and the filters only change how the reserve is shown, never who is where, so a player can be moved while they
are on. Two players of the team change their **rank in the list**, as on the DS's Players screen, and each keeps their own spot
in the match; one who comes among the first four walks with the hero. A player of the reserve takes the rank, the spot and the
walk of the one they replace. One put in a free place has no spot until the page closes: if they then change rank with a
starter, they take that starter's spot, as on the DS. What may be moved is still the cartridge's decision (the story's players, the team's minimum).

While a player is carried, whoever they would replace or be replaced by shows what the team would gain or lose, and the title's line
how strong each line of the team would be. **These numbers are a reckoning of our own** (`team::fitness`: the statistics weighed by the role of the
spot, less for a player whose position is another): the game has none, and does not use this one.

**Line-ups.** The panel offers the best eleven by the same reckoning (balanced, attack first, defense first; `best_team`),
three line-ups of the player's own, and the team as it was before the last one. They change the spots of the match,
never the ranks. The list shows the one under the marker,
who changes place lit in green; A puts it in place, B changes nothing. The cartridge's rules hold: who may not move stays, the
goalkeeper keeps the goal and the captain stays on the pitch; in IE1 only the team's own players are used. The player's
line-ups are a text file beside the save (`<save>.lineups.txt`: who has which spot, not the formation, which this page does
not change). A player who has left the club or may not move is counted, and the others are placed.

**IE1 lets less be moved**, and the page keeps its rule: only the team's 16 change places among themselves, never the
first one (Mark). Who is in the team is changed at a place of the story, by another screen. The line over the reserve says so.

While the page is open, the pause menu, the pause, the picture of a savestate, the screenshot shortcut and the
captures of the bot and the tests (`shot`, `NTR_SCREENSHOT`, F8) show the page, not the DS screens. Only a window draws it: run
without one (`drive.py` without `NTR_WINDOW=1`), a capture still holds the DS screens, and the log says that a page was
open.

In IE2 the story also opens it, until the player who has just joined is in the team (`0x307E` 29, +0x7A of what is asked):
the places can be changed, the player's menu is shut, as on the DS.

**The same page chooses who is in the team** where the story asks for it, at Mr Firewill's (scenes 0x72 "Composition: solo",
overlay 28 of IE1 and 33 of IE2, and 0x73 "multi.", overlays 27 and 32), with `TeamKind` in `team_rules.h`. The cartridge has two
lists, "Selection" and "All"; here they are the team's list and the reserve. Solo: the ranks change as in Players. Multi: the list is the
spots, so two who change places change them. Solo: in IE1 too, players come from the reserve and go
to it, except those that the story keeps (flags 0x5A0 in the team, 0x40 in the reserve). Multi: anybody may play, the sixteen
are the list of members 2, IE2 then keeps it as the chosen one of its three teams; Y copies the story's team, each at their spot (the
cartridge puts them in the order of its list). As on the DS screens a player only leaves for another one. A player has no menu on these two. The cartridge fills an incomplete solo team
by itself when it closes; the page leaves the places that were left empty. The roster and the lists of members are the
same as after the DS screens for the same choice (memory compared, IE2). When IE2's Mr Firewill offers them has not been
found: they were opened there by changing his lines in memory (his script 25030100), as that script does. Scene 0x70 ("Sort", overlay 38 of IE1) is never
asked for by a script.

The DS "Players" screen stays when a match opens it for another use, on an upright phone and online.
Tried on French IE1, English IE1 and French Firestorm. The other European cartridges run the same code at places that are
known (below), but nobody has played these screens on them yet, nor on Blizzard. The Japanese cartridge keeps its screens.

**The other languages.** The addresses in the code are the French cartridges'. The English, Spanish and Italian ones have
the same program: its code is at the same place, its data and every overlay lower by `NTR_BP_SHIFT`, so
`runtime/src/game_address.h` moves them (`per_game(ie1, ie2)`, or `moved(address)` for one alone). Their files are in
`logic/en`, `sp`, `it` (`NTR_LANGUAGE`). `tools/tests/test_game_address.py` finds the addresses again in the code of the six other
cartridges and compares, but for seven that no instruction names (`UNSEEN`), moved like their neighbours. On English IE1 the tools that compare a page with the DS screen (`tools/bot/*_compare.py`) found
no difference: Players (8 sequences, 96 changes), Items and Equipment (250 states), Formation (130 states).

## The match

Same switch, the European cartridges of IE1 and IE2. Seen in a real match of French Firestorm (`tools/bot/match_display.py`):
the open play, a duel, our shot, a save, a technique taken, one refused for lack of TP, a command clicked with the mouse. In
a real match of IE1 (`match_display.py ... ie1-ch11`): the open play, a duel, our shot, a technique refused for lack of TP,
and one taken once the player's TP was raised in memory; its figures are those of the DS's own screens. A save in IE1 was seen with a rival moved in memory, a block in both games with one of ours put in the way of the shot (in IE1 the game allows blocks only from some point of the story: a word of the match, +0x11918, +0x119E4 in IE2, is 0 before; it was set in memory). Not seen yet: French Blizzard, Windows. In widescreen with the small screen over the large one, a match gets a display drawn over
the field, at the window's resolution, and the small screen goes away:

- in play: the score, the clock, the half, what is left of each team's burning phase (seven flames, the game's own count),
  a small map with everyone, the ball and what the screen shows of the field, ours who are tired (the game's own word:
  under half of their FP and no burning phase, three at most), and in the lower corners our player and the one he faces (portrait, element, FP,
  TP; ours with the ball when the DS shows only its board); each faint while the ball goes behind it. The time-out and the
  shot at the goal are drawn over the DS's own two buttons, which still take the stylus, with the player's key under each. What a
  player says (« passe ! », « tire ! ») is a box over his head, in his team's colour: the DS kept its own inside its screen, away
  from a player standing in the columns beside it. The line and who says it are the game's (`kSays`), its words the cartridge's
  `livetalk.dat`; the box shows for as long as the game draws the one it replaces. So are the words the DS draws over a player
  after what he did (« Nice! », « Missed! », « Direct! », « In force! », and in IE2 a technique that has grown): one part of a
  group each, whose row in `ply_bkr01.pac` says which (`shouts_picture`);
- in a duel, a shot, a block or a save: a band at the bottom. At its ends the two players on the colour of their element,
  above it the advantage the game gives them, as a bar they pull, and whose element beats the other's; between them **every
  command at once** instead of two a page. One that cannot be taken says why, from the game's own check, and how many TP
  are short. A block also has « Let it through » (the game's back button). The cartridge's long-shot (T in French,
  S in the other European interface languages), chain (C) and blocking (B) capability marks are shown beside the
  technique's name here, in the team sheet, in Techniques and its manuals, and in the binder. They do not change
  when the game offers a command, its cost or the outcome of a match; the game's own check still decides those;
- after a command that asks for it: the power of the shot (left and right, or a click), back and OK.

- in the **3D scene** of a duel, a shot or a goal, and in the goal's replay on the field: the scene has the whole window. The DS's small screen stayed in a
  corner, over the rival's final figures (class `0x0212A048` in IE1, `0x0212AE5C` in IE2). When the DS writes what comes out
  of the duel, the display has it instead, at the bottom: both players, those who helped, both figures, the winner's larger
  and yellow. They are read from the pictures the DS draws (`scene_picture`: a digit is a place in its texture), so never
  before it shows them. « GOAL! » is a band across the picture with who scored, when, and the score between the crests; it
  waits for the game to write down the scorer, a second at most. A goal seen again has « REPLAY » at the top left instead of
  the DS's blinking word, then on the field its two buttons once A is pressed. While a technique takes its TP, a gauge at the
  top left shows what is left of them and, in red, what goes (`mbd_g01`, `mbd_g02`: their widths are out of 100);
- when a **kick-off, a corner or a free kick** waits for its target: « Choose where to send the ball » under the score. The DS
  writes it at the top of the field (picture 6 of the layout, layer 2), where the score hid all but its ends (`kick_waits`);
- at a **whistle**, the same band says what the DS's says: half-time, end of normal time, half-time of extra time, penalty
  shoot-out (state 0x29 of the play screen: which one is told by the parts the match has, `kMatch` + 0x232, `next_part`) or
  full time (0x2B). Then « Victory! », « Defeat » or « Draw », for as long as the DS draws its own (a picture of 192×64);
  the score tells which.
  When the ball is out, the score and the map stay instead of the DS's board;
- at a **penalty** and in the **shoot-out** (`kPensClass`, the same steps in a match: state 0xF): the goal in perspective with its five
  zones, taken with the direction and A or with the mouse, the shooter and the goalkeeper on their plates, and at the top
  left the kicks of both teams, scored or not. The board of the DS (`kKicksClass`) counts a goal only once the scene has faded:
  the display adds it as soon as the scene writes it, never before. The DS's goal, its zones and its board are left out
  (`hide_goal`);

- at the **placement** before a kick and at the **time-out**: the score, the map and ours who are tired as in play, what the
  game says under the score (red when the match cannot start yet: nobody near the ball, someone too close to it, or in the penalty
  area), the name and the element of everyone under his feet, ours on blue and theirs on red, in the place of the DS's
  banners of the rivals, the two buttons (« Formation » is the DS's « Menu »: it opens the Formation page) and what the
  other keys do. A player held, with R or the stylus, has a yellow name and his card.

**A small match** (four a side, challenges and random encounters) has a board of its own (`kSmallClass`): how it is won and the
time left. The display has both: the clock counts down, and the condition is written under the score (`kAsks`, a line of 80
bytes the game copies from `ClearCondition.dat`). Its placement has a third button, « Run away ». At its end « Challenge won! »
or « Challenge lost » are on the band, told by the DS's picture (`mbdn_u02.pac`), since the score does not say it. No card of
statistics follows. Seen in both games in real ones: IE1 a random encounter lost against the clock, IE2 Stickman's challenge
won; the time left was shortened in memory for both.

From one screen of a match to the next the picture fades while the game loads: the score stays meanwhile (`view_between`).

The colours, corners and plates are those of `runtime/ui/theme.h`; an element is always its icon.

**The columns beside the DS's picture** (widescreen) show the field, but the game drew nobody there: it asks one routine
whether something is on the bottom screen before it draws it (IE1 `ov015:0x021313B4`, IE2 `ov015:0x021321B4`). A hook widens its
answer by the columns shown, whether the display is on or not: the players there, their shadows and the ball are drawn, and
the arrow at the edge is only for those further out.

The match itself is the game's: the display reads its memory each picture and writes nothing. The direction, A, B or a
click choose, and the game's own button is then pressed, on its page of techniques if need be (`button_play.cpp`). What
the DS does not tell is not shown: the rival's command, the odds, a result before its scene. What stays
the DS's: everything online or in a saved goal watched again. The DS's band of crests and advantages is left out during a choice: the plates have it,
from its first picture on: the DS's screen changes its board for the two players half a second later, so the plates take them
from the game's own list of duels and shots until then.

The placement is another screen (class `0x0216A600` in IE1, `0x0216D7E0` in IE2; +8 its state: 7 the view of the two teams, 9
free; +0x14 the player held), and so is the time-out (`0x02168CD0`, `0x0216BC90`; 7 free). Their texts are pictures, told by their
numbers in the bottom screen's layout (0x11 to 0x13 the three reasons).

**The order of the shooters** is a page of its own (`native_order.cpp`, `order_page.h`; class `0x02168198` in IE1, `0x0216B118`
in IE2): the first five as large cards, the six others, who shoot only while the scores stay level, below. A or a click takes a
player and the next one changes places with him, B lets him go, the mouse can also drag him, Start begins. The page
calls the DS screen's own routines (its keys `0x02167988`, `0x0216A908`), so the order is the one the game keeps (+0x70).

`native_match.cpp` reads, `match_choice.h` knows the states, `match_hud.h` draws with the pages' kit, `match_plan.h`
places. With a window, `shot` and the tests' BMPs show the display over the field.

## Before a match

The DS shows three screens there: the crests, our eleven, theirs. One page has it all: both formations on one pitch at the
places of the cartridge's own drawings, ours on the left; each player's face, name and element; a line between those who
will meet when an element has the better of the other (green for us, red against us); what that makes; and one of these duels
with the levels. The arrows or a click choose the duel, A plays, X opens Formation, which comes back here.

**Who meets whom is our own reckoning** (`prematch_rules.h`): each of ours with the nearest rival once the two drawings face
each other, goalkeepers apart. The game has no such list, and the players move: it is a hint, not a promise. The rest is
read: teams, spots (+0xB7), formation and crest of each team (tables + 0x17C, 0x40 a team), levels from the game's library.

The DS's screen is overlay 64 of IE1, 69 of IE2; `native_prematch.cpp` answers its keys (`0x02167194`, `0x0216A118`) and gives
it the state it would have taken: 8 to play, 9 for Formation. In a wireless match, or while the story talks, it is the DS's.

Seen in French IE1 (against Occult) and French Firestorm (against Royal Academy Redux): the page, the duels, both ways out and the
return. Not seen: the other languages of the cartridges, Windows.

« Match time! », the card with the player's controls before the kick-off (« Sortez votre stylet ! » on the DS), is a page too, in
place of a 4:3 card between two black sides: each control in its square, one « Continue ». `control_words.h` finds the DS's card,
in its fades as well, and A, or a click, ends it as before. With the mouse as a stylus the DS's own card shows.

## Half time and the end of a match

One page for both: the score between the crests, the DS's three figures (shots, techniques, possession) as bars the two teams
share, and the goals in their order with who scored, the half and the time; an own goal says so, and a match with more
of them than the page holds (fourteen at half time in 4:3) shows the last ones. At half time also our four
most tired players of the field, with their FP. A goes on.

**Only what the game counts is there**: no saves, no passes, and not the technique of a goal, which it does not keep. The
figures are its own (match + 0x15C, 0x10 a team), as are the goals: a ring of 32 for each team, at the pointer match + 0xBCC (IE2 + 0xC30).

The DS's screen is overlay 62 of IE1, 67 of IE2; `native_stats.cpp` answers its keys (`0x021674CC`, `0x0216A470`) and gives it
state 8, « go on ». It is the DS's in a wireless match. The card « Match statistics » does not come up after a match whose
last page was shown.

Seen in French IE1 (against Occult) and French Firestorm (against Royal Academy Redux), at half time and at the end, with
goals and figures put in memory, the same as on the DS's screen under it; in French, German, Spanish and Japanese, from 4:3 to 21:9. Not seen: extra
time, a shoot-out, the other languages of the cartridges, Windows.

## What a match won gives

« Victory! » after a match won, in the DS's two layouts: a whole team, or the four of a small match. On one page: the score,
the experience (with what the fair play adds, when it does), the prestige and friendship points, the things found, and each
player with their level, the bar that grows (what they had in blue, what they win in green), the new level and the techniques
learned with it; after a small match, their FP and TP too. A shows everything at once, then goes on.

**The game works everything out and gives it**, as before: `native_gains.cpp` reads the DS's screen (overlay 59 of IE1, 64 of
IE2) and answers its keys (`0x0216B568` and, for four, `0x021678A4`; `0x0216E620`, `0x0216A834` in IE2). The screen has copies
of the players that take their experience little by little; the real ones have it once it goes on. The bar's ends are asked
of the game (`0x0207D378`, `0x0207EA1C`): what a player needs in all for a level.

Seen in French IE1 (against Occult) and French Firestorm (against Royal Academy Redux: every level up, one of two, one technique
learned), the same figures, levels and things as the DS's screen; in French, German and Japanese, from 4:3 to 21:9. The roster
and the save's data are the same afterwards with the page and without it, but for the play time. The page after a real
small match was seen in IE2 (Stickman's challenge). Not seen: a fair play bonus, the other
languages of the cartridges, Windows.

## The names of techniques

Same switch, IE1 and IE2, every cartridge whose letters are known; also on, without it, when the player chose an HD text font
(`docs/modding/MODS.md`). In the Techniques screen and on a match's buttons a technique's name is a small picture of the
cartridge (`data_iz/pic2d/cmd*/<language>/mbd_c.pkb`). `text_hd.cpp` marks its dots as it marks the letters the game
draws, when the game reads it, and the 2D and 3D engines then draw the name of `command.STR` in its place, with our bold
font or the mod's: the same place and colors, so the fades and the grey of a command that is not possible are the game's. A name with a letter the font lacks,
and a picture that was loaded before the switch came on or before a savestate, stay the game's. Seen in French IE1 (the
screen, a duel, a shot) and French Firestorm (the screen).

The big name over a match's 3D (« Ballon illusoire ») is written the same way, in Kanit Black Italic at the window's
resolution (`docs/modding/MODS.md`, "HD text"). Seen in a duel and a shot of French IE1 and in a shot of French Firestorm.
« Raté ! », « Blocage » and the names of the teams are other pictures, with no text in the cartridge: they stay the game's.
The cartridge has a third set, `pic2d/cmd/<language>/mbv_c.pkb` (160 x 32); no match played so far has shown it.

## Compared with the cartridge

`tools/bot/team_compare.py` makes the same random changes of the team on both, each in its own way, from the same savestate:
swaps, exclusions, the menu's screens and back; every other sequence also draws the flags that forbid to move a player. It
compares after each change who is in the 128 places, then, back on the field, the roster, the team's tables and the game's
flags byte by byte.

What always differs, page or not: the play time (`state+0x4CC`, `+0x4C8` in IE1, and its byte of the save with the header's
checksums) and a counter of the field at the end of the tables.

`tools/bot/players_page.py` is the short check, half a minute: the page opens in the place of the DS screen, its sounds
are found, B goes back to the menu; pictures of both.

## Items, Equipment, Techniques and Formation

Their DS screens (overlays 44, 41, 48 and 42 in IE1, 49, 46, 53 and 47 in IE2) do not run. The pages read the bag, the roster and the club's formations in the
game's memory, and change them with the game's own library, so its rules stay: who can take what, the two accessories
never of the same kind, the gloves of the whole team, the places the story locks.

| Page | What is seen at once | Mouse and keyboard | Buttons of the DS |
|---|---|---|---|
| **Items** | the bag by group, the whole team and what the chosen item would give back to each | click an item, then a player; right click: its menu | A chooses then gives, L and R the tabs, X heals the whole team, Y the menu (throw away one, other screens) |
| **Equipment** | the team, what the chosen player wears, their stats and what each thing would change | click a player, a place, a thing to put it on | L and R the player, up and down the place, A the list then puts on, X the best equipment, Y the menu (take off, other screens) |
| **Techniques** | the team, the chosen player's six techniques (kind, element, cost, level, partners' faces), and the manuals of the bag, greyed with the reason when this player cannot learn one | click a manual to learn it; click a technique done by several, then its partners | L and R the player, A the partners, Y the menu (learn, other screens), X the other form of the few who have two |
| **Formation** | the pitch and the plates of Players, the bench, the strength of the three lines, and the club's formations; one looked at shows on the pitch, with each player's way and what it does to the lines | drag a player onto another; click a formation | A carries and puts down, X the formations, Y the menu (key player, other screens) |

A challenge's four are laid out as the cartridge draws them (`lay_four`, IE3's too), on larger plates and without the strengths of lines.
The pages in the looks have the same sizes, margins, words and sounds as IE3's (`runtime/src/frontend/themed_*.h` in the 3DS engine): change both.

A player with two forms (IE2's Shawn) changes between them with L or R on the Formation page, as on the DS.

**What IE2 does differently** is kept: the items follow the cartridge's own list, one of the reserve opened from Players
is alone on the Equipment page, Formation's menu also goes to Players and comes back, and a team that has lost its
captain gets one as the page opens (Mark, else the goalkeeper).

**Its three teams.** The menu's "Match", "Challenge" and "Multiplayer" open the same page. A challenge has its own four
players, formations and key player, no bench, and none of the story's bans. The wireless team has its own sixteen, who can
come from the reserve; IE2 keeps three, each taken out of the save as the page opens and put back as it closes. As on the DS,
the inventory's screens do not open from a wireless team. The Formation screens before a wireless game stay those of the
cartridge.

**During a match** (placement, time-out, the page before the match) « Formation » opens the same page, in both games. What the
DS shuts then is shut and grey: Items, and in IE2 Players; Equipment and Techniques stay open. The flag « in a match » is at
tables+0x118F4 (IE1) and +0x119C0 (IE2). IE1's pages read tables+0x232 & 0x4000 for it until now, one of the parts a match
may have, so its bag opened in the middle of a match. A player can go to an empty place when the story says so (tables+0x1189E,
+0x1196A), unless his entry has +0xF0 & 0x80. Changing a player's form empties the base stats the match keeps of him
(+0xC0, five bytes) and nobody puts his own back: as on the DS.

`tools/bot/inventory_compare.py` and `tools/bot/formation_compare.py` play the same random actions on the page and on the
DS screen from one savestate, and compare the bag, the roster, the team's tables and the flags after each: 968 states of
chapters 4 and 10, no difference. With `--placement` the second starts from a savestate taken at a placement and also compares
who stands where back on the pitch: 216 states of a full match (both games) and, with `--team challenge`, 28 of a small one
(IE2), no difference. Left out: what differs without a page too (above), the match's replay, and the pointer to `i_detail.dat`
at tables+0xBC0, a file that only the DS screen opens (in IE2 two more files), and IE2's plain boots, which no list shows:
its DS screen adds a pair to the bag each time it opens.

**Two buttons of our own**, which the DS screens do not have; both say what they will do and ask first. "Heal the whole
team" gives one thing after the other to whoever is the most tired then, until every gauge is nine tenths full or nothing
is left for it: the drinks and the food before the meals, the smallest that is enough, and what gives "all" only when
nothing smaller can do and the gauge is under its half (`heal_plan` in `items_rules.h`). "Best equipment" puts on the chosen player the best of the bag for
their position, by the same reckoning as the best team; nothing is taken from another player, and a goalkeeper's gloves are
the whole team's (`offer` in `equipment_rules.h`). Both go through the game's own library, one thing at a time, as by hand.

**Learning** follows the cartridge: a manual is used up, its technique takes the fifth place, then the sixth, then the
place of one of the two, never one of the player's own four. The page always asks, and when a technique would be lost the
answer is "No" until chosen. **Partners** are kept as soon as they are chosen, where the DS screen waits for its "OK"; as
there, nothing is kept while one of the two no longer fits. `tools/bot/technique_compare.py` compares the two screens: 494
states of chapters 4, 6 and 10, no difference. Left out: with nobody chosen, the DS screen's "OK" forgets a partner who has
left the club; the page leaves them.

Each page has the same parts as Players: `items_rules.h`, `native_items.cpp`, `native_items.h` and `items_page.h`, and
the same names for `equipment`, `techniques` and `formation`; `runtime/ui/page_parts.h` has what they draw alike.

## The shops

"Buy" and "Sell" (overlays 47 and 80 in IE1, 52 and 87 in IE2) are one page: on the left what is sold, how many the bag
has and the price, on the right the team with what the chosen thing would do for each: the points a drink or a meal gives back, the
stats boots would change against those worn now, who could learn from a manual or knows its technique already. At the
bottom, what the deal leaves, or why there can be none.

| To | Mouse and keyboard | Buttons of the DS |
|---|---|---|
| choose a thing | click, the wheel | up and down |
| buy or sell it | click it again, then "Yes" | A |
| change the amount | `<` and `>` on its line | left and right (from one to the most and back), L and R by ten |
| put it on a player, when the bag has it | click the player | Y, the arrows, A |

What a shop has, the prices, at most 99 of a thing with those worn, the 999 999 points and what is bought or sold are
the cartridge's (`kShopGoods`, `kOwned`, `kBuy`, `kSell` in `native_game.h`); the shop's name and its argument are where
the event's command puts them. Putting a thing on from the shop is IE2's, which asks after each purchase; the page has it
in both games and never asks. Rules: `shop_rules.h`; page: `native_shop.cpp`, `shop_page.h`.

`tools/bot/shop_compare.py` opens shops from the field without their clerk and makes the same random deals on the page
and on the DS screens: 1196 states of chapters 4 and 10 of IE1 and 6 and 10 of IE2. After a "No" the page keeps the
amount, where the DS goes back to one.

## The training spots

A spot that trains a stat opens two screens: who trains (overlay 50 in IE1, 55 in IE2, scene 0x6C), then, after the
scene, what it gave (49 and 54, scene 0x6B). The first page shows for each of the team the spot's stat, what training can
still add to it and the price; the DS screen only has names and levels, and says that a player cannot go further once they
are chosen. The second shows the seven stats before and after: past a player's total, one stat goes up at the cost of another.

| To | Mouse and keyboard | Buttons of the DS |
|---|---|---|
| choose who trains | click, then "Yes" | the arrows, A |
| leave without training | "Leave" | B |

The spot is the scene's argument: 1 to 7 a stat each, in the sheet's order, 8 to 14 the same ones, dearer. The prices and
the gains are in `TokkunData.dat`: lines of twenty numbers, one for each time the player has trained (`train_rules.h`). The
game's library says what a player can still gain and trains them (`kStatRoom`, `kRaiseStat`); one of three gains is drawn,
at 70, 20 and 10 %. As on the DS the training is done while the second screen opens: the page keeps the two entries it
changes (the player, and their other form), puts them back when the DS screens are asked for while it is open, and the DS
screen trains in its turn. Page: `native_train.cpp`, `train_page.h`.

`tools/bot/train_compare.py` opens the two scenes from the field and trains the same random players on the page and on the
DS screens: 384 states of chapters 4 and 10 of IE1 and 6 and 10 of IE2, no difference (chapter 6 has Shawn in his second form).

## Passing a technique on

A character of the story lets a player teach another one what they learned, for points. Two screens: who gives and who
receives (overlay 54 in IE1, 59 in IE2, scene 0x6E), then which technique and where it goes (53 and 58, scene 0x6D). One
page for both, on the first scene: the team on a line, who gives on the left with their two learned techniques and the
prices, who receives on the right with their two places. The second scene is never asked for.

| To | Mouse and keyboard | Buttons of the DS |
|---|---|---|
| choose who gives, then who receives | click | left and right, A |
| choose the technique, then its place | click | up and down, A |
| change form (IE2) | "Change form" | X |
| go back, then leave | "Back", "Leave" | B |

What is refused is said on the technique itself, in the order the game looks at it: already known, too dear, a technique
of optimisation (kind 9 of its record). When the game thinks the receiver too weak (`kCanLearn`) it is said under their
places, and it can be done all the same, as on the DS. The price comes from the last manual that teaches the technique,
rounded to the hundred, 2000 when that manual is never sold (`pass_rules.h`); without a manual it is free. As it closes
the story is told 0x1C4, or 0x1C3 when nothing was passed on. When the DS screens are asked for as it closes, what was
given is taken back and paid back: they start over. Page: `native_pass.cpp`, `pass_page.h`.

`tools/bot/pass_compare.py` opens the scene from the field and passes the same random techniques on, on the page and on
the DS screens, refused or not: 384 states of chapters 4 and 10 of IE1 and 6 and 10 of IE2, no difference.

## The players found: recruiting and transfers

The two screens that list who a search found (scenes 0x86 and 0x89: overlays 35 with 75 and 19 with 70 in IE1, 40 with 82
and 19 with 75 in IE2). One page for both: up to five players with their level and what they ask for, and the whole sheet
of the one shown. What is asked of the search comes before, on the pages of the next section.

| To do | Mouse | Keys (DS buttons) |
| --- | --- | --- |
| look at a player | click | the arrows |
| recruit | click the player shown, then "Yes" | A, A |
| others, with the same conditions | "Find others", then "Yes" | Y, A |
| other conditions | "Change the search" | X |
| leave | "Leave" | B |

The game finds the players and keeps the list. As the DS screen does, the page puts them on the other side's team while it
shows them, at the level of their line in `ScoutData.dat` or `HeadhuntData.dat`, and takes them away as it closes. IE2
gives those who left our team their own level and techniques back. Whoever is recruited is paid for once the page has
closed, so the DS screens can be asked for at any time before. Page: `native_scout.cpp`, `scout_rules.h`, `scout_page.h`.

Once something is chosen, whoever found the players has a last word: the page stays, without its buttons, with our dialogue
box over it (a click goes on, like A), until the story darkens the screen as it does over the DS one. Where nobody speaks
it closes by itself after a second. The DS screens are lit under the page for that: the box is as dark as they are.

`tools/bot/scout_compare.py` makes the same searches with the same luck on the page and on the DS screens. 192 states,
no difference.

## Who to look for: the conditions and the teams

The two screens where a search is set (scenes 0x85 and 0x88: overlays 36 and 20 in IE1, 41 and 20 in IE2).

The recruiting has everything on one page, where the DS has a menu, a form, a list for each line and a separate way to look
for a name: the name, the position, the element, the quality, and the clubs of the school (IE1) or the towns (IE2) that
still have someone to find. They all count together. IE1 also goes to the "Relations" page from here. The transfers show the
teams met by their crests; the others have a lock.

| To do | Mouse | Keys (DS buttons) |
| --- | --- | --- |
| ask for something, or not any more | click | the arrows, A |
| write a name | click its box: the page of the name entry | A on it |
| ask for nothing | "Clear" | X |
| search | "Search" | Y |
| choose a team (transfers) | click, then "Yes" | A, A |
| leave | "Leave" | B |

The search is the game's, made as the button is pressed: it keeps who it found for the page above. The game says which
clubs and which teams can be asked for, and refuses a team when five of its players (four for Royal Academy) are with us in
IE1, when nobody is left to find in IE2. Both scenes are on the first screen only. While a name is typed on the game's own
entry (scene 0x5F), what else was asked for waits in the place of a second name, which that use of the entry does not have.
As on the page above, who looks for the players has a last word before the page closes. Page: `native_search.cpp`,
`search_rules.h`, `search_page.h`.

`tools/bot/search_compare.py` asks for the same things with the same luck on the page and on the DS screens, then compares
the memory, those found included. 144 states of chapters 4 and 10 of IE1 and 6 and 10 of IE2, no difference.

## The players index

"Infos", "Index" of the menu (overlays 37 and 78 in IE1, 42 and 85 in IE2). The DS screen asks for a list, then a letter
or a team, then shows ten names at a time; the page shows everything at once: the tabs (Raimon, the rival teams, and in
IE2 the places), the letters or the teams on the left, the faces, and what is known of the chosen player below.

| To | Mouse and keyboard | Buttons of the DS |
|---|---|---|
| choose a player | click | the arrows |
| go to a letter, a team, a place | click | left of the grid, then up and down |
| change the tab | click | L and R |
| see only the new ones | the last line | Y |
| search a name | Ctrl+F, or the field | X, then the keyboard |

What it says is what the cartridge says. Read in its code: `usearch.dat` lists the players (0x2A who, 0x2E the place,
0x30 the team, 0x31 bit 1 "listed", bits 2 and 3 "only once unlocked", which the game's own routine answers), `BinderData`
the order of the teams, `team.pkb` their name and shirt, `unitbase.dat` and `.STR` the player's sheet. One bit a player
says who was met, who joined, who is new; a "new" mark goes away when the player is looked at. A player only met: IE1
gives the name and the face, IE2 all but the text. A team, or a place, not met yet is a "?".

Two things more than the DS screen: the element (the colour behind the face) and the position are shown for anyone met.
One less: the player in 3D.

Its parts: `index_rules.h`, `native_index.cpp`, `native_index.h` and `index_page.h`.

## The blog

"Infos", "Blog" of the menu (overlays 17 and 68 in IE1, 17 and 73 in IE2). The DS screen shows four titles, then one post
on another screen; the page has the titles on the left and the post under the cursor on the right, with its comment. A or
Y goes to the next post not read, and the page opens on the first of them, else on the latest.

Four bytes a post at the end of the save's profile: its number, what is known of it (bit 0 not read yet, bit 1 its
comment is shown), whom it is about. The texts are `blogpost.dat` and `blogres.dat`. IE1 skips the numbers its French
version left as drafts. A post is read once the page has stopped on it for a third of a
second, or at once when its line is clicked or the next one not read is asked for: those the arrows or the bar go past stay new. The DS
screen waits for a line to be chosen.

Its parts: `blog_rules.h`, `native_blog.cpp`, `native_blog.h` and `blog_page.h`.

## The records (IE2)

"Infos", "Records" (overlay 21). The totals, the best scorers and the most used, on one page. The game counts, with the
routine its own screen calls (0x02085438). The DS label "Nombre de joueurs restant à recruter" is a mistake of the French
text: the number is that of the players recruited so far, and the page says so.

Its parts: `native_records.cpp`, `native_records.h` and `records_page.h`. Nothing is chosen there, so it has no rules file.

## The index of techniques (IE2)

"Infos", "Index Tech." (overlays 23 and 79). A tab a kind (L and R), three sorts (Y: TP, name, element), and on the right
the technique under the cursor with who knows it; A shows the next ones when they are more than ten. A technique never
seen is "?????", as on the DS screen, and each tab opens on the first known one.

`sp_binder.dat` has 268 lines of 12 bytes after a count: the technique, the manual that teaches it, its place in the three
sorts, where its text starts in `sp_binder.STR`. One bit a technique, at 0x1240 of the save's profile, says it is known.
As the DS screen does when it opens, the page marks those of the club's players and of the manuals in the bag. A player
with two forms counts for both: the page turns each one to the other form, reads it, and turns them back.

Its parts: `binder_rules.h`, `native_binder.cpp`, `native_binder.h` and `binder_page.h`.

## The tournament (IE1)

`native_bracket.cpp`, scene 0x6F, on the first screen only: the other one keeps the field's status (`Page::alone`, and
`page_open` asks nothing of it). The cartridge's screen (overlay 51) shows one ready-made picture, `tn03` to `tn12`, by
the story's variable 0x17, taken as 3 below 3. There is no list of the matches anywhere: what the ten pictures say is
written in the page. 3 to 6 are the qualifiers' four rounds, 7 to 10 the national tournament's, 11 the qualifiers won.
`tn12` shows matches the story does not have: the DS screen stays for it. The page writes nothing. Three
teams have another name in English; the Spanish and Italian pictures have not been seen, so those cartridges keep the DS
screen.

## The save

`native_save.cpp`, « Sauvegarde » of the field's menu, scene 0x60 on the first screen only (`Page::alone`). The same scene
loads a game from the title, is opened by the story and by the wireless games: what it is for is at +0x64 of the way
screens are asked for, and only 0, the field's menu, has the page; in the themes 1 too, the story's question (`0x307E` 1: the DS asks, then shows
the same card; the scene leaves nothing behind it). `0x307E` 22 asks with 5, a card without a way back: the DS screen.

- **What it writes.** Nothing itself. It calls the game's `SaveFile_Write` with the menu's own arguments (the DS screen's
  overlays 46 of IE1 and 51 of IE2), then `SaveFile_PollWrite` until the end, and then for the save's file (`card_saves_complete`, `card_saves_failed`): "saved" means written
  on the disk. Nothing can be pressed meanwhile. 1 from the first routine means that a save is being read and that nothing was started: the DS screen
  takes it for a success, the page does not.
- **What it shows.** The game being played, by the routines that fill the summary, and the summary of the save, read again
  by `SaveFile_ReadSummary` when the page opens and after each writing.
- **What it asks.** The DS asks each time before replacing. The two games are side by side here, so there is a second
  question only when the save has more play time or another player's name, or cannot be read. It takes no answer for half
  a second, so that a double click is none. A savestate does not bring the save back: after one, it is read again.
- **Compared** with `tools/bot/save_compare.py`: each save loaded and saved again on both screens, all the bytes of the
  file but the play time and its checksums, then loaded once more. IE1 5 saves, IE2 7 saves: no difference.

With the original and the old interface, the save's question asked by the story keeps the DS screen.

## The relations

`native_relations.cpp`, « Par relation » of the recruiting menu, scene 0x87 (overlays 31 of IE1, 36 of IE2): the tree of
who knows whom, and who can join for friendship points. The cartridge shows a ninth of it at a time; the page has it
whole, or 2.1 times nearer around the chosen one, with the sheet beside it. L and R go to the next one who can join.

- **The tree** is `logic/<language>/jinmyakudata.dat`: nodes (a player or a gate, a place on 768 x 576, a level, a cost,
  what is asked first), links, sentences. `relations_rules.h` reads it (`read_tree`).
- **What opens.** As the DS does when the screen opens: a gate whose condition holds is gone through for good, and a link
  opens when one of its ends is a player who joined once, or a gate gone through that leads to one. Both are written in
  the save's data, one bit each (0x9CC and 0x9D4 on IE1, 8 further on IE2), with the last node (0x9F2, 0x9FA). An open
  link makes its two ends known; whoever left the club can always be asked again.
- **The sheet** of a player who has not joined is worked out by the game: as on the DS, they are put on the other side's
  team, read, and taken away, here at once.
- **Recruiting** pays the points and starts the story's event of that player, as the DS does. The question « Terminer ? »
  is gone. On IE1 the way back is the recruiting menu; after a recruit, or on IE2, the field.
- **What stays hidden.** A node no open link leads to is only a place; when the cartridge says « ??? » the page does not
  show the face either.
- **Compared** with `tools/bot/relations_compare.py`: random players joined and random points, the same node asked on both
  screens, then the save's data, the story's events and flags and the roster compared. 160 tries on four
  saves (two of each game), 43 recruits: no difference.
- **The last node.** The page's cursor can stop on an unknown node, the DS's cannot: the save keeps the last known one.

Its parts: `relations_rules.h`, `native_relations.cpp`, `native_relations.h` and `relations_page.h`.

## The shirts

`native_shirts.cpp`, « Maillot » of the Infos (IE1) or of the Inventory (IE2), scene 0x62. The one page that does not take
the scene's place: only the cartridge's scene can draw the player in 3D, so it goes on running under the page.

- **What it reads.** The scene's object, the same in both games: where it is (+0x0C), the list (+0xA4: line, how many), the
  player (+0x15C), the shirts (+0x160), goalkeeper or not (+0x175). Worn: the team's shirt of the friendlies (+0x3A), or the
  story's when none was chosen.
- **What it does.** The buttons go to the scene as they are; a click becomes a button, and a click on a line calls the two
  routines the arrows call. So what is worn, and for which matches, stays the game's.
- **The picture.** The DS screen's texture, only where its alpha says 3D. The scene's words and buttons are sprites drawn with
  the 3D: `field_menu.cpp` leaves them out while the page is open.
- The same overlay asks for a shirt before a wireless match: the DS screen stays there.

## The friendly matches

`native_friendly.cpp`: the tree of the teams (scene 0x8A, overlay 32 of IE1, 37 of IE2) then who plays (scene 0x8E, overlays 34
and 39), on one page. As for the shirts, the cartridge's scenes go on running under it; the small screen's object (overlays 74 and
81) is there from the first to the last, so the page is over both and over the change between them.

- **Where it opens.** On the first open match not won yet, else on the first open one: the DS opens on the start of the tree, where
  there is nothing to do. Back from who plays, on the team it was on: IE2 would go to the start again.
- **What it reads.** On IE1, the tree itself in the cartridge, `PracticeGame0.dat` (Friendly matches) and `PracticeGame1.dat` (Summit
  matches), 34 lines of 92 bytes: kind and half (+0: start, match, chest), number (+2), place on the DS screen (+4, +6), team or
  first prize (+0x0A), second prize (+0x2E), four links (+0x52), condition (+0x5B, a line of `ClearCondition.dat`). The
  progress, 0x54 bytes a tree (`kProgress`): a word a number (match: rank in bits 2 to 4, 1 B, 2 A, 3 S, and the wins above;
  chest: 0x1000 and 0x800 for the prizes taken, what was reached above), then which spots are known and which can be chosen.
- **IE2** has five trees (0x020C456C: which one), in `PracticeGame0F.dat` to `4F.dat` for Firestorm and `0B.dat` to `4B.dat` for
  Blizzard, with lines of 72 bytes (second prize +0x24, links +0x3E, condition +0x47). One page draws them all, whatever their
  shape. It has three multiplayer teams: who plays has five ways (0 ours, 1 to 3 these, 4 two consoles), and two consoles
  then ask which team (mode 4).
- **What it does.** The buttons go to the scenes; a click on a team calls the stylus's routine, then turns the DS screen to
  that team's half, without which the arrows no longer work. « Leave? », « Play the match? » and « Start? » are answered at once:
  the page has a button for each.
- **What it says itself.** A prize (its OK waits for the end of the tune, as the cartridge does), a match that cannot start (its condition, the multiplayer team, fewer than eleven
  players), and the save before a match with two consoles.

On IE2, seen in the French Firestorm: the trees, a match started from M. Veteran in the caravan and the way back to him, the
prizes (with a progress written in memory) and the refusal of an empty multiplayer team. The team asked for two consoles and
the save before the match were not seen.

## The friendly matches won (IE2)

`native_tally.cpp`, scene 0x8F (overlay 38), « Performances »: the five who arrange the caravan's matches, how many of their teams are
beaten, and the teams of the chosen one, that the DS only has in the tree. IE1 has the scene too, left in Japanese, and never opens it.

- **The progress** (0x020CAD8C, 0x54 bytes each): as IE1's trees above, with a byte at +0x42 for who was met; the others are locked.
- **The matches** are the lines of kind 1 of `PracticeGame<n>F.dat` or `B.dat` (72 bytes: kind, number at +2, team at +0x0A), by the
  cartridge's version: the game's setting `IZ_TYPE`, 1 for Blizzard. A match is won when its word has a win; its place in
  the file is its number.
- **The names and faces** are those of `unitbase.dat` (1118, 1312, 1385, 1315, 1125): the DS has pictures.

Mr Veteran opens it in the caravan (« Résultats » in his list, seen there), on the first screen only: the map keeps the other one,
so the page is `alone`. With the themes each organiser also has the DS's two praises, « Bien ! » from half of their teams beaten
(the half rounded down) and « Terminé ! » for all.

Counted as the DS screen with the same progress written in memory on both (1, 4, 7, 10 and 12 wins); the known teams are those of the DS's tree.

Its parts: `native_tally.cpp`, `native_tally.h`, `tally_page.h` and, in the themes, `themed_tally.h`.

## The record of the wireless games

`native_results.cpp`, scene 0x68 (overlay 55 of IE1, 60 of IE2), « Perf. Multi. » of the menu: the team's crest, name, title, level
(« Expert » from 60) and wins. A page with the themes only: with `NTR_INTERFACE=native` the menu says it all itself. A and B both close
it, as on the DS. Opened by anything but the menu, the scene stays the DS's. It is read as the menu reads it (`ask_results`,
`read_results` of `field_menu.cpp`) and writes nothing. A team without a crest shows a shirt there, where the DS leaves a hole.

Both were seen in French IE2, and Perf. Multi. in French IE1, in the four themes: keys, mouse and gamepad, a quick save made on
one of them and loaded in the DS's screens. The roster, the team's tables, the flags and the save's data are the same after them as
after the DS's. Not seen: the other languages of the cartridges, a record with wins, Windows.

## The new member

`native_join.cpp`, scene 0x61 (overlay 45 of IE1, 50 of IE2), « Ajout de membre »: the scripts open it when a player joins (order 6
of their 0x307E). As for the shirts, the cartridge's scene goes on running under the page.

- **Who joins**, their number and level: 0x5BF4 after the game's flags (0x020D4280, 0x020D3B60). The scene puts them on the other
  side for as long as it is open, which is where their sheet is read.
- **The scene**, the same in both games: its state (+0x0C: 6 takes the buttons), what it shows (+0x10: 0 the list, 1 « exclude this
  member? », 2 « refuse the new one? », 3 its first words), the members (+0x40, 0x3C bytes each: +0x20 level, +0x24 number, +0x34 flags;
  how many at +0x3E20), the page of eight and the line (+0x3E94, +0x3F58), the two answers (+0x3F7C, +0x3FA0: 1 yes), and a byte that
  says the new member cannot be refused (+0x3E2C, the story's variable 0x28).
- **What the page does.** It writes the cursor and the answer, then gives A or B: who comes, who leaves, the techniques known and
  what the story learns are the scene's. The free place is the empty line after the last member; with a hundred members there is
  none. Who has one of the flags 0x14A0 cannot be replaced.
- **What it adds.** Everything of the new member at once (the DS has two pages of it), and their stats beside those of the member
  under the cursor. The first words of the DS screen are left out.

`tools/bot/join_compare.py` makes players join on both (add, replace, refuse, change one's mind, a member who cannot leave, a full
club with `--full`) and compares the roster, the team and the save's state.

Its parts: `native_join.cpp`, `native_join.h` and `join_page.h`.

## The name entry

`native_name.cpp`, scene 0x5F (overlay 40 of IE1, 45 of IE2): the name of a new game, the team's (multiplayer), a search. As for
the shirts, the cartridge's scene goes on running under the page, which puts its cursor on one of its keys and presses A.

- **The scene**: its state (+0x34: 4 takes the buttons, 5 leaves), what it shows (+0x38: 0 the keys, 1 « Ce texte ne peut être
  utilisé »), the cursor (+0x64: 1 a key, 0x0A OK, 0x0D back; +0x68 the key's number), the keyboard (+0x70), capitals and the
  capital of one letter (+0xA1, +0xA2), the two keyboards (+0xD4: `keyboard_normal.dat`, `keyboard_accent.dat`, 20 bytes a key).
- **The name** (0x020C5014, 0x020C4A14): its use (+4: 0 a new game, 1 a search, 2 a team without a name, 3 the team's), its length
  (+8, 11 at most) and its letters (+0x14). The game refuses a name with more than three figures, of spaces, or with a word of its
  list; the page says so under the name.
- **On a keyboard** the name is typed: every key but F1 to F12 goes to it, Enter confirms, Escape leaves. A letter the game does not
  have loses its accent. The letters shown are for a gamepad (X erases, Y the capitals, Start confirms) and the mouse, in the order
  of an AZERTY keyboard on the French cartridges.
- Before it a new game has a scene that explains what the name is for (0x0B): the page says it, and goes past that scene.

Seen in both French games, for a new game. The team's name and the search were only seen by changing the use in memory.

Its parts: `native_name.cpp`, `native_name.h` and `name_page.h`.

## The team's crest

`native_emblem.cpp`, scenes 0x64 (the choice) and 0x65 (the question after it), overlay 39 of IE1 and 44 of IE2: Multiplayer,
« Nom et écusson », after the name. The title's « Extras » page has taken the place of that menu, so it is met only where the cartridge's menu
stays (online). The cartridge shows one crest at a time with two arrows; the page shows the 24 and the
chosen one large, with the team's name.

- **The crest** is a number from 0x65 to 0x7C: beside the name being written (0x020C5073, 0x020C4A73), then in the team (+0x2D,
  the name first). The choice starts on the team's.
- **What the scenes give back**: flag 0x12C, 1 chosen and 0 left; flag 0x12D, 1 kept, 2 thrown away, 0 no.
- **Up to three questions**: use them? When another name is already kept (`0x0203E30C`, `0x0203E410`) and the name is not of
  another team, the game's own sentence asks again, and « no » there asks whether to throw them away.
- **On purpose**: the DS's question does not listen to B. The page takes it as « no ».
- **Drawn alone** (`Page::alone`): the other screen keeps the scene it had.

**Compared** with `tools/bot/crest_compare.py`: random names, crests, answers, with and without a name already kept, on both
screens; the flags, the name, the teams and the save's state are the same, the play clock aside.

Its parts: `native_emblem.cpp`, `native_emblem.h` and `emblem_page.h`.

## The title's menu

`native_title.cpp`, over two scenes of the cartridge: the menu (0x0A, overlay 3) and the files (0x0D, overlay 46 of IE1, 51 of
IE2). « Continue » shows the save at once, and the videos (the gallery on IE2) have their own line instead of being one screen
further. The page puts the cursor of these scenes on a line and presses A, so what follows is the game's.

- **The menu**: its state (+8: 4 takes the buttons), what it has (+0xC: 0 New game alone, 1 three lines, 2 a save that cannot be
  read), the line (+0x24: 4 New game, 5 Continue, 6 Multiplayer), the frames before the demonstration film (+0x30), which does not
  start while the page is shown.
- **The files**: asked for by 0x020C5064 / 0x020C4A78 (2 the wireless games, 3 Continue; the other uses are saves, which are not
  this page's). What they show (+0xC: 1 the files, 7 it loads, 8 « Chargement effectué », the others are messages), the line (+0x24
  and +0x28: 2 the save, 3 the videos). IE2 loads the save before its gallery. Anything else than 1, 7 and 8 is left to the DS
  screen, with its message. Back from the gallery the page presses B, to be on the menu again.
- **The save's card** is read from the save's file (`savedata.h`, `save_summary.h`), not with the game's routine: that one empties a
  save it finds damaged. Such a save has no card, and « Continue » brings the DS screen that says so.
- **The pictures** are the cartridge's: `MTSIni.SPF_` (below) and `STSIni.SPF_` (above), archives read by `archive_picture`. IE1's logo
  is in three parts. IE2's is painted on its ground, but every cartridge has both versions' picture: the logo is what the two have
  in common. The version is told by the colours the menu has loaded.

Its parts: `native_title.cpp`, `native_title.h` and `title_page.h`.

## The gallery

`native_gallery.cpp`, over three scenes of the cartridge: the films (0x19, overlay 3 of both games) and, for IE2, the menu of the
gallery (0x24, overlay 24) and the music (0x25, overlay 22). The page goes through that menu by itself: its two tabs are the two
lines of it. It writes the cursor of these scenes and presses A.

- **The films.** Their list is `movie_view.dat` (0x72 bytes a line: number, file at +2, the number written at +0x12, title at +0x42), in
  two rows of 11 (IE1) or 19 (IE2) on the DS; the page has them by number, which is the order of the story. IE2's numbers have
  gaps: those of the other version. The pictures are the upper screen's, `MVUP_E<number>.PAC` of `menu_MovieViewSub.SPF_`, 112 × 64;
  one is unpacked a frame. Which ones were seen is in the scene (a byte a film).
- **While a film plays** the page is not there, and the DS's other screen is hidden. The last one is the end of the game: another
  part of the cartridge plays it, and comes back to the scene.
- **The music** (`bgm_collection.bin`, 0x90 bytes a line: file, title at +0x10): 13, 11 and 15 of them, one list each instead of one tab
  each. A plays, or stops what plays; B leaves, where the DS's first one only stops. Open from the chapter 11 of the save's summary,
  as the scene's own test; before, the DS writes « ??? ».

In the themes the title's menu stays the cartridge's: its « Videos » (IE1) or « Gallery » (IE2) line, under the save, opens the page, and leaving
comes back there. Its parts: `native_gallery.cpp`, `native_gallery.h`, `gallery_page.h` and, in the themes, `themed_gallery.h`.

## The extras

`native_extras.cpp`, in the place of the title's « Multiplayer » menu (scene 0x0E, overlay 3 of both games). Of its five lines, Match,
Contact Mode, Trade and the settings need a second console or a service closed in 2014; the page keeps what still gives something
([CLOSED-SERVICES](../modding/CLOSED-SERVICES.md)): the gifts of the Nintendo Wi-Fi Connection, shown before they are asked for, and IE2's
link with its other version, once the game lists it. The DS menu is there with the original interface.

- **What it shows** is the cartridge's: the things whose gift number (`item.dat` 0x29) is 1 to 8 or 101 to 104, and the players of
  `usearch.dat` whose byte 0x31 has the bit 8. « In your save »: the four bytes of the gifts, and 0x020D4179 for the link (2).
- **« Add and save »** goes the whole way by itself: the menu's line, the download (0x14, overlay 14: 0 the question, 2 the result,
  7 « Save and quit? ») or the link (0x1B, overlay 3: 0 the question, 1 it searches, 2 found, 4 nobody, 5 cut), then the screen that
  saves (shows 4: done; state 8: it cannot). The page stays over all of them; if one fails, or waits for more than fifteen
  seconds, the DS screens come back until the menu does. A click on a part chooses it; only the button at the bottom adds.
- Online the page is not there.

Its parts: `native_extras.cpp`, `native_extras.h` and `extras_page.h`.

## The training centre: Inabikari and Osaka

`native_osaka.cpp`: overlay 30 of IE1 and 35 of IE2, the same code, hold the choice of a section (scene 139, table 0x0216A260 or
0x0216D100) and what the team gained (scene 140, table 0x0216A38C or 0x0216D22C). The scripts of the centre's floors open them
(0x307E, 17 and 18: 97130000 to 97130600 of IE1's `eve`). The scenes go on under the pages, which press their buttons.

- **Both**: the state at +0x10 (5 takes the buttons, 6 is done and waits for the script to darken the screen, 7 goes dark).
- **The choice**: six lines at +0x94 {u16 section, u8 open, u8}, their number at +0xAC, the cursor at +0xB0. A gives the script
  0x162 with the section, B 0x160. The arrows go over three columns, so the page moves the cursor with the game's own routines
  (IE2: 0x021379E0, then 0x02169DC0 that draws it) and the scene does not see them.
- **The result** has given everything when it opens: the section (+0x1C), the team (+0x28, u16, +0x48 of them), 16 values before
  (+0x4C) then those of the second stat, the same for the gains (+0xCC). The DS shows one stat after the other (+0x24: there is
  a second one); the page shows both, and clears that byte so that one press leaves.
- What each section raises (`kOsakaRaises`) is the code's: kick and body, guard, speed, body and control, guts and stamina, FP and TP.

Its parts: `native_osaka.cpp`, `native_osaka.h` and `osaka_page.h`.

## The map to travel by

`native_travel.cpp`, over one scene of the cartridge (overlay 43 of IE1, 48 of IE2, the same code): the town of IE1, Japan and its
nine regions on IE2. The cartridge's picture has the whole height of the window, each open place is a plate over it, a pin tells
where the team is. The scene goes on under the page and keeps what is its own: which places are open, how the arrows go from one to
the other, where each one leads. The page gives it the buttons; for a click it moves the scene's cursor and presses A.

- **The scene**: its state (+4: 5 takes the buttons, 6 leaves, less than 5 while a region is loaded), the cursor (+0x20), where the
  team is (+0x28, 0: not on this map; IE1 never has it, the page tells it by the field's map), the region (+0x2C, 0 Japan), the open places by their number (+0x54, a byte each; 1 to 9, 10
  the map of Japan, 11 the caravan), the list of where they are (+0x158: 24 bytes a place, the first four its left, top, width and
  height in tiles).
- **Back** goes to the map of Japan, as on the DS. Where there is none it stays where the team is, that the DS only does by choosing
  the same place again. On the map of Japan it only does so from the caravan: a region is one more map.
- **The names** are ours: IE2 has them in its pictures only. The pictures are `MGMap.SPF_` (IE1) and `MGMap_01.SPF_` to
  `MGMap_10.SPF_` (IE2), read by `archive_picture`.

Its parts: `native_travel.cpp`, `native_travel.h` and `travel_page.h`.

## The help

"Système", "Aide" (scene 0x74; overlays 24 and 76 of IE1, 29 of IE2), in both games. The twelve subjects of a tab on the left, the
one under the cursor at once on the right: A, Left and Right turn its pages, L and R change tab.

- **What it reads.** `SystemMenuOrder.dat`: a count, then for each subject its tab, the bit that gives it (0xFF: always), its
  place, its tab again, the number of its button, how many pictures, and the name of each after its length. The bits are the
  story's variables 0x22 (Controls) and 0x23 (System); a subject not given is « ? », as on the DS screen.
- **The pages** are pictures of the cartridge, words included (`pic3d/script/<language>/tt10.pac_`: LZ10, a header, 256 x 192
  bytes, 256 colours), shown larger with their outlines redrawn (`art2d.h`). One that speaks of the stylus is our card of
  CONTROL-WORDS.md instead, and a button seen in the others is covered by the player's, unless the stylus is the last thing used.
- **What each element beats** (`tt51`) is drawn by the page, with the icons used everywhere.
- **The names of the subjects** are ours, translated: the cartridge has them in pictures only.

Its parts: `native_help.cpp`, `native_help.h` and `help_page.h`.

## The parts

Shared by every screen:

| File | Role |
|---|---|
| `runtime/src/native_game.h`, `.cpp` | the list of the pages, the hooks that open one in the place of a scene, the state a page keeps in the game's memory (with a version number), calls of the game's library, faces, texts, a player's sheet |
| `runtime/include/ntr/native_page.h` | what the host and the other screens use: on or off, a click, `native_portrait`, `native_text` |
| `runtime/ui/native_kit.h` | the drawing: `KitFrame` (ground, tabs, keys of the last line), `kit_ground`, `kit_gauge`, `kit_menu`, `kit_question`, `kit_tag`, `kit_picture`, `kit_text`, `kit_zone` |
| `runtime/game/state.h` | where the data is, on each cartridge: `roster_entry`, `person`, `technique`, `shirt`... |
| `runtime/src/game_text.h` | the game's letters to Unicode |
| `host.cpp`: `page_view`, `page_event`, `draw_page` | the whole window, the mouse, the wheel, the pause |
| `tools/bot/team_compare.py` | the comparison with the DS screen |

Each screen's own (Players here):

| File | Role |
|---|---|
| `runtime/src/team_rules.h` | the rules, no memory of the game: tested alone |
| `runtime/include/ntr/team_pitch.h`, `runtime/src/formations.cpp` | the formations, the places on the pitch, the reckoning of a player's strength |
| `runtime/src/native_team.cpp` | `wanted`, `frame` and `off` of its line in the list; reading, writing back |
| `runtime/include/ntr/native_team.h` | the data of the page (`TeamView`), the areas |
| `runtime/ui/team_page.h` | the drawing, with the kit |

A new page: those four files, its `native::Page` in the list of `native_game.cpp`, and its line in `read_page` and
`show_page` (`host.cpp`). A page's state goes up one version when its structure changes: a savestate made before then
opens the page afresh.

What the mouse does, and each letter of the search, is part of a recorded session: `PAGE@<area>` beside the buttons and `TOUCH@x,y`, one a frame, also accepted by `NTR_INPUT` and by the bot.

Method: read the overlay's create, keys and destroy routines; write the rules as a header without the game; replay the
DS screen's traces through it; only then open the page instead of the scene.

## Measured (Linux, Xeon 2.1 GHz, release build, 1280 × 720 window without a graphics card)

The first version of the page: reading the game took 0.02 to 0.03 ms a picture and laying it out 0.18 to 0.26 ms (the
graphics card's work is not counted). Not measured again since the page was redone. A face seen for the first time has to be
unpacked, about 3 ms: at most three or so a picture, the others come with the next ones.

## What the next screens would cost

The part that costs is understanding a screen's rules, and that follows the size of its own program. Measured: which
overlay each entry of the field menu loads, and its size (overlays 94, 97 and 86, or 85 for the index, are shared).

| Screen | Overlay | Size | Beside Players | Already there | To write |
|---|---|---|---|---|---|
| **Players** (done) | 34 | 36.5 KB | 1 | | |
| Items (done) | 49 | 20.2 KB | 0.55 | | |
| Equipment (done) | 46 | 27.4 KB | 0.75 | | |
| Player index (done) | 42 | 33.2 KB | 0.9 | | |
| Techniques (done) | 53 | 40.1 KB | 1.1 | | |
| Formation (done) | 47 | 43.5 KB | 1.2 | | |

"Beside Players" is the ratio of the sizes, not a promise of hours.

Another language of the same game costs its addresses (`NTR_BP_SHIFT` moves the main program; the overlays have to be
checked one by one) and its letters (`game_text.h`).
