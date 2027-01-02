# The field's menu

The menu of the X button on one page, and a « Menu » button in place of the bag, drawn by us over the window. IE1 and
IE2, European cartridges. Only with our own interface, off since 2026-12-24
(`NTR_INTERFACE=native`, `NATIVE-SCREENS.md`); the DS's screens keep the game's own bag and menu. Colours, corners and slant are in
`runtime/ui/theme.h`, shared with the other screens drawn by us. A
screenshot of the field has neither the bag nor the button.

With a theme (`NTR_THEME`, `runtime/ui/themed_menu.h`) the menu covers the game's picture: its lists, the chosen line (if it opens no
list) on a large card which opens it when clicked, and the four who walk with the hero, or the team of the wireless games. The four are a
small note with no frame: until 2027-01-01 they had large cards, which players took for buttons.

## What it is

The game still runs its own menu: the lists, the cursor, the sounds, what the story has not given yet, the screen a line
opens and the list it comes back to. Only the drawing changes.

- **Left out of the picture.** The bag, the dark veil, the windows and the box of points are sprites of the game's own
  manager. `runtime/src/field_menu.cpp` replaces the routine that draws them all: the parts of ours have no opacity while
  it runs, and theirs again after. The routine still loads their pictures, so the game's memory is what it would be with the
  DS's menu drawn, and a savestate made with ours is a normal one.
- **Read.** The lists, their words and the bit of progress that gives each line are written in the code of the
  cartridge; `field_menu.cpp` has them as tables. Everything else is read each frame: which lists are open, the line
  chosen in each, the words, the points, where the bag is. A list that is not in the tables leaves the menu to the DS.
- **Drawn.** `runtime/ui/field_menu.h`. The menu is over the whole window, the button on the top right corner of each copy
  of the bottom screen: a click on it is given to the game as a touch on its bag, whose own place, not seen, is not
  clickable. Both follow the game's fades (`gpu2d_light`).
- **A click** on a line, even of a list that is not open, is played on the game's menu: the lists on the way are opened
  or closed with its own routines, the line is chosen, then A is pressed. The game refuses a line that is not given yet,
  with its sound. A click beside the lists is B. Clicks are recorded with the frame's inputs (`area` in a replay).
- **Buttons.** The game's, and two more: Right opens the list of the chosen line, Left leaves it. They do so even where
  the DS's menu is drawn, so that a replay plays the same.

## What the drawing has

`FieldMenuView` (`runtime/include/ntr/field_menu.h`) gives the main list with every list under it (`lines`), a kind for each
line to pick its picture (`FieldMenuItem`), the path of the cursor, the words and the values of the two points, the objective. The area
of a line is `field_menu_area(path)`. The level of the team, the number of players and the title are on the other
screen.

**Perf. Multi.** needs no screen: while its line has the cursor, the frame of the objective shows the crest, the name,
the level, the wins and the title of the team for the wireless games (`FieldMenuTeam`; the title is the first line of
`teamtitle.dat` whose conditions are met). With the new screens on, A does nothing there; else it opens the DS screen,
which says the same, or its page with the themes (`native_results.cpp`).

**Paramètres**: with the new screens or a theme's menus on, the line opens the settings of the pause menu, which have the game's own;
else its DS screen. Neither line changes where the DS's menu stays (`whole` in `field_menu_frame`).

| | IE1 | IE2 |
|---|---|---|
| Main list | Joueurs, Inventaire, Formation, Infos, Système, Sauvegarde | Joueurs, Techniques, Inventaire, Formation, Infos, Système, Sauvegarde |
| Inventaire | Objets, Equipement, Techniques | Objets, Equipement, Maillot |
| Formation | Match, Défi, Multijoueur | Match, Défi, Multi 1, 2 and 3 |
| Infos | Blog, Index, Recrutement (Statut, Annulation), Transfert (Statut), Maillot, Perf. Multi., Tournoi | Records, Index, Index Tech., Blog, Statut, Perf. Multi. |
| Système | Aide, Paramètres | Aide, Paramètres |

Sauvegarde is not in the list where the game does not allow it. The other lines stay, grey.

## The place and the objective

On the top screen, a map with the name of the place and the objective over it, too small to read in a corner of the
window. In widescreen, with the map in the small screen, both are left out of its picture and drawn beside it
(`field_map.cpp`, `runtime/ui/field_map.h`): over the map, or below it when it is in the upper half of the window.

They are sprites of the second engine with priority 1, the place from line 8 and the objective from line 160; the people
and the flag of the objective have priority 2 (`gpu2d_map_words`). The words come from the save's data
(`place.name`, `place.objective`), and show only while the game has its sprites. The same in both games.

## Where the DS's menu stays

- The other languages: the code is elsewhere in memory (`NTR_BP_SHIFT`), and nobody tried it with those cartridges.
- The phone layout, the second window, online, the replay of a recorded session, and a run without a window.

## Pictures of the story, in the themes

The story shows whole pictures of the cartridge over the field, drawn with the 3D engine (`pic3d/script`: lessons, chapter titles). In the themes
they stay in the middle of the window and the small map fades away while one is there (`story_picture_here`, `host.cpp`): an event runs,
no menu is open and nothing is drawn beside the 4:3 part. Seen: the three pages of the start of IE2, the lessons of IE1's first match.
