# Game kit release notes

What the launcher shows in "What's new" for each game kit, in the player's language. One section per
version, newest first: `## X.Y.Z`, then `### Added`, `### Changed`, `### Fixed`. Each entry:
`- **Short title**: one or two plain sentences on what changes for the player.` Same versions and
entries in each language file (fr.md…). tools/release_notes.py puts them in the release.

## 0.1.65

### Added
- **Match difficulty**: Normal, Hard or Expert. On Expert, the other team is clearly stronger.
- **Weather and time of day**: snow, rain, storm, fog, petals, evening or night, or following the season. Off at the start.
- **Nintendo's online gifts are back**: 12 items and 60 players, in Multiplayer › Download. The Japanese cartridge gives fewer.
- **"Unlimited" pictures per second**: 3D as smooth as your PC can make it.
- **Camera zoom, game font and text speed** to set in the pause menu.
- **Accessibility**: colour filters, high contrast, fewer flashes, menu size.
- **Pause menu in Polish and Brazilian Portuguese**, translated by players.

### Changed
- **Quick saves from before this update no longer load**: save in the game's own menu before you update. Your saves, settings and achievements are kept.
- **3D about twice as fast**, and closer to the DS.
- **A tidier pause menu**. FXAA and FSR 1 are gone, and 3D goes up to ×8.
- **Widescreen**: the small screen no longer hides the game.
- **A clearer log**: if the game crashes, it gives the cause and the place.

### Fixed
- **The game's save is written in one go**: closing the game at the wrong time no longer damages it. Not on the Japanese cartridge yet.
- **Picture**: players missing at the edges in widescreen, and flaws during special techniques.
- **Gamepad**: plugged in during the game, it also works in the pause menu.

## 0.1.64

### Fixed
- **Windows: the game builds again with launcher 0.1.32**: kit 0.1.63 needed two Windows libraries that launcher 0.1.32 doesn't link, so the preparation stopped. They are now loaded while the game runs.

## 0.1.63

### Added
- **New cartridges**: Inazuma Eleven (Spain), Inazuma Eleven 2 Tempesta di Fuoco and Bufera di Neve (Italy), and Inazuma Eleven 2 Tormenta de Fuego and Ventisca Eterna (Spain), each with its HD text mod.
- **Inazuma Eleven (Japan) as a preview**: the Japanese cartridge can be played, with its three save slots. It stays labelled "Preview" for now.
- **Spanish and German** in the pause menu and the achievements.
- **Second window**: the bottom screen can open in its own window, to place on another monitor.
- **30 fps cap**: one picture in two is shown while the game, its sound and its controls keep their full speed.
- **16:10 widescreen**: a new choice; Auto picks it on screens of that shape, like the Steam Deck.
- **Performance test**: a button in the Display page recommends the highest 3D resolution your PC keeps smooth.
- **Controls diagram**: the Controls page shows a DS; click a button on it to bind it.
- **Achievements in RecompLauncher**: the game sends its achievements to RecompLauncher.
- **Discord for Inazuma Eleven**: where you are, your match and its live score, on every Inazuma Eleven cartridge.
- **FXAA, SMAA and AMD FSR 1 on Mac**.

### Changed
- **Warning when your PC can't keep up**: at a 3D resolution above ×2, if frames come late or the sound cuts out for a while, the game says so once and the pause menu offers a lower resolution. Nothing changes unless you choose it.
- **Lighter rewind**: at high 3D resolutions, rewind keeps its full 30 seconds and costs much less.
- **Faster 3D at a high resolution**: drawn on up to four processor cores, about 2.6 times faster at ×4.
- **Wider widescreen**: 3D characters at the sides stay visible, and the European Inazuma Eleven cartridges get the wide touch screen and the bag.

### Fixed
- **Clicks in the sound** after a busy moment, and a longer sound delay at start.
- **A thin line beside dialogue boxes** in widescreen.
- **Pause menu with a gamepad**: B goes back to the list of pages before closing the menu.
- **The bag in widescreen**: one tap opens the menu again after the bag was dragged to the edge of the screen.
- **False "missing file"** on RecompLauncher's Troubleshoot page.
- **Windows folders** with accented or Japanese letters in their name.
- **Screens at 120 to 240 Hz**: a smooth picture without tearing.
- **A game log that could fill the disk**, and settings files left broken when the game closed while saving.
- **Many stability fixes**: memory, sound, background tasks and picture.

## 0.1.62

### Added
- **Automatic 3D resolution**: a new "Auto" choice raises or lowers the 3D resolution to what your PC can keep smooth. ×2 stays the default.
- **Technique names in HD**: with an HD font chosen in the "HD text" mod, the name shown above a technique in a match is sharp too.
- **macOS and Linux tested**: the kit is tested on a Mac with Apple silicon and on Linux (Fedora).

### Changed
- **A clearer HD text mod**: its name says what it does, and the game does less work when no HD font is chosen.
- **Savestate cards** in the pause menu have slightly rounded corners.

### Fixed
- **Pause menu with a gamepad**: the D-pad moves through the settings, L/R change page, and going right from the page list always enters the page.
- **Slowdowns at a high 3D resolution**: the game keeps its speed and the sound no longer cuts out when the PC cannot keep up.
- **3D that shook or flickered** between sharp and blocky after a busy moment.
- **In-between frames** pause by themselves when the PC cannot keep up.
- **Thin dark lines on the ground** along the edges of the 3D floor at a high resolution.
- **Small skips in the sound** after a late frame.
- **Widescreen**: the stylus works in the side bands, walking with the stylus no longer turns back past the edge, and the European cartridges get the wide touch screen and bag too.
- **Outlines** of the pause menu buttons no longer look dashed or cut.
- **Restart from the pause menu** works when the game was started by the launcher.
- **Crash when loading a quick save at 3D ×2 or more**, a hang after a crash, unreadable game data closing the game silently, and settings files saved by Notepad.

## 0.1.61

### Added
- **Inazuma Eleven 2 in English**: the European cartridges, Firestorm and Blizzard, are now supported, with their own saves, settings, achievements and Discord presence, and the pause menu in English.
- **Italian and Japanese menus**: the pause menu now also comes in Italian and Japanese. It starts in English and can be changed in the launcher or in General. These translations are new: corrections from native speakers are welcome.
- **Touch screen with a controller**: the right stick moves a cursor over the bottom screen, a left stick click holds the stylus down (to draw passes and runs in a match) and a right stick click taps; matches can now be played with a controller alone (Steam Deck, Big Picture). Speed and acceleration are in Controls.
- **Mute**: Sound can now mute the game, or mute it only while its window is in the background (off by default).
- **Erase a savestate**: the bin on a savestate's card erases it, after a confirmation.

### Changed
- **New default settings**: a new install starts in full screen, with Widescreen on Auto, the volume at 35 and the menus in English. Settings you already changed are kept.
- **Widescreen on Auto**: a new first choice, Auto, picks 16:9, 21:9 or Off from the shape of your screen, and picks again when the window moves to another screen.
- **Small screen back in place**: a double click on the small screen with the right mouse button puts it back at its usual place and size; a yellow note under its settings explains the mouse.
- **Button icons follow what you use**: with Auto, the menus show the keyboard's keys after a key press, and the buttons of the controller you used last (Xbox, PlayStation or Nintendo).
- **Discord presence always on**: it no longer has a setting; as before, it only shows while the Discord app is open.
- **Widescreen in one setting**: Display now has a single "Widescreen" choice, Off, 16:9 or 21:9, which shapes the window and widens the 3D at once; it replaces the Wide and Ultrawide layouts and the "Widescreen 3D" option, and your current choice is kept.
- **Loading a savestate asks first**: Load now asks for a confirmation, as saving over a slot does, since where you are in the game is lost.
- **Keys by their place**: Controls has a switch to bind keys by the letter printed on them instead of their place on the keyboard.
- **Rewind on the controller**: holding L2 now rewinds, and holding R2 still fast-forwards.

### Fixed
- **Quick saves come back with their mods**: each set of mods that changes the game's files has its own quick save slots, and they now come back whenever the same mods are on again, even after the launcher's editor saves its mod again or a mod is put back under another name. The pause menu shows which mods the slots go with.
- **Sharp characters with FSR 1, SMAA, FXAA and smoothed textures**: the characters on the maps, the portraits, the text boxes and the menus the game draws in 3D keep their sharp pixels; these options now only touch the rest of the 3D (ground, buildings).
- **Smooth scrolling**: the picture no longer judders or tears while it scrolls, especially in full screen. A new Vsync setting in Display (Auto by default) shows each frame in step with 60 Hz screens; the game then runs 0.3 % faster, which nobody can hear or see.
- **Short sound cuts**: fewer of the rare tiny cuts that sound as if the headphones were unplugged for an instant: saving in the game no longer stalls a frame, the sound has a little more margin, and when it must stop (a very late frame, the pause, loading a savestate) it fades out instead of cutting.
- **Sound cuts**: loading a savestate or rewinding no longer adds delay to the sound, and the log now notes each moment the sound ran out, to help track the remaining crackles (a 3D resolution too high for the processor causes them).
- **Touch screen in widescreen**: in 16:9 and 21:9 the mouse and the controller's stylus cursor now touch the bottom screen across its whole width, not only in the middle. The game itself stops at the edge of its original screen, so a touch on the sides acts on that edge, and the bag icon can be dragged up to it but not beyond.
- **Pause menu in four languages**: "Restart" shows in full again, the Save and Load buttons share their width by their text, labels no longer spill over the button edges, and the volume slider no longer covers "100 %".
- **Achievements in Italian and Japanese**: their names and descriptions are translated, and the Japanese font now has all their characters.

## 0.1.60

### Added
- **Inazuma Eleven 1**: the kit now also builds Inazuma Eleven 1 from your French, English or Italian cartridge, with its own saves, settings, achievements and Discord presence.
- **Screen layouts**: one "Screen layout" setting in Display: Stacked, Side by side, Single screen, Hybrid, Wide and Ultrawide, with a small second screen you can move and resize.
- **Widescreen 3D (experimental)**: in the Wide and Ultrawide layouts, the 3D can fill the extra width instead of showing bars.
- **Sample smoothing**: a new Sound option that smooths the game's instruments; off by default to keep the DS sound.
- **Music mods**: a mod can replace a track played by the game (maps, matches, menus) with its own sound file.

### Changed
- **Redesigned pause menu**: same look as the launcher, larger text, and settings that have no effect are greyed out.
- **Each setting in one place**: display, sound, fast forward, rewind and achievement notifications are set in the pause menu; the language is chosen in the launcher or in General.

### Fixed
- **Sound**: no more crackling, and the sound no longer drifts away from the picture over time; volume and pitch now match the DS.
- **Wireless menus**: Nintendo WFC no longer stays on a white screen, and creating a trade can be cancelled.
- **Ball and character outlines**: outlines now line up with anti-aliasing on.
- **Anti-aliasing and FSR 1**: they now work when the graphics API is set to "Auto".

## 0.1.59

### Added
- **Inazuma Eleven 2 Blizzard**: the game now plays the French Blizzard cartridge (Tempête de Glace) as well as Firestorm, with its own saves, settings and quick saves.

### Changed
- **Invite your friends from Discord**: while you play, friends can "Ask to Join" from your profile and you can invite them from a chat. Multiplayer itself comes later; for now it opens their launcher.
- **File names after each version's English name**: Firestorm's files are now called ie2firestorm, Blizzard's ie2blizzard. Files under the old names are still read.

### Fixed
- **Quick saves and mods**: each set of mods now keeps its own quick-save slots. Turning mods on and off no longer overwrites or hides your quick saves, and they come back when the same mods are on again.

## 0.1.58

### Changed
- **The game's own icon**: the game window and its taskbar button now show the icon of your cartridge (the one the DS shows in its menu), read from it at each launch.
- **Session logs in English**: the logs of each game session (logs folder) are now fully in English, and the history file is called history.txt.

## 0.1.57

### Changed
- **The game's own letters by default**: the "TexteHD" mod now keeps the game's letters, which already stay sharp at every resolution. The Atkinson Hyperlegible and Rubik fonts are still there: pick one in the mod's options (Mods page).

## 0.1.56

### Changed
- **Smoother 3D more often**: with "Smoother 3D (60 fps)" on, the in-between frames now also appear when the camera moves and scenery comes into view or leaves it, in scenes and in matches. Before, the 3D fell back to 30 frames per second about one time in eight.

## 0.1.55

### Changed
- **HD texture packs without stutter**: the pictures of a texture pack are now read in the background, so entering a new place no longer freezes the game for a moment; each picture appears as soon as it is ready.

## 0.1.54

### Added
- **Smooth textures**: a new option (launcher: Settings, Display; pause menu: Video) filters the pictures on the 3D instead of showing their pixels, with no dark edges around leaves and fences. Off by default, as on a DS; only with the 3D resolution above ×1.

## 0.1.53

### Added
- **HD texture packs**: a mod can now replace the pictures on the 3D scenes (the field, the players, the town) with sharper versions, up to 16 times larger, visible with the 3D resolution above ×1. Modders: see "HD textures" in the modding guide.

## 0.1.52

### Changed
- **Lighter on the processor**: the 2D layers of the screens are put together faster, so each frame takes about 30 % less time at the normal resolution and at ×2, with exactly the same picture. The game runs better on modest PCs.

## 0.1.51

### Changed
- **Faster 3D in high definition**: the 3D scenes are drawn about a sixth faster when the 3D resolution is raised, with exactly the same picture. Fewer slowdowns at ×3 and ×4.

## 0.1.50

### Changed
- **Cutscenes on Discord**: while one of the game's videos plays, your Discord profile shows "Watching a cutscene".

## 0.1.49

### Changed
- **The region on Discord**: your Discord profile also shows the region you are in, before the place ("Chapter 1 · Tokyo · Cour du collège"), with the game's names: Tokyo, Nara, Hokkaïdo, Kyoto, Ehime, Osaka, Fukuoka, Okinawa, Mont Fuji.

## 0.1.48

### Fixed
- **Blue streaks on the Formation screen**: the pitch of the Formation screen (Menu, Formation, Match or Challenge) no longer has blue lines crossing it diagonally.

## 0.1.47

### Changed
- **The match score on Discord**: during a match, your Discord profile shows the score next to "In a match" ("In a match · 2 - 1"), with both teams' names once the game knows the rival.

## 0.1.46

### Changed
- **Discord shows where you are**: next to your chapter, your Discord profile shows the place you are in, as the game names it ("Chapter 1 · Cour du collège"). Right after you change places, until the game shows the new name, only the chapter is shown.

## 0.1.45

### Changed
- **Discord shows what you are doing**: under your chapter, your Discord profile now shows "Story mode", "In a match" or "Title screen". Your team's level moves to the logo's tooltip.

## 0.1.44

### Added
- **"Join" button on Discord**: while you play, your friends see a "Join" button on your Discord presence. Multiplayer is not there yet: for now, it opens their launcher and tells them it is coming soon.

## 0.1.43

### Changed
- **Discord shows Inazuma Eleven Recomp**: your Discord profile shows "Playing Inazuma Eleven Recomp" with the launcher's logo and the game's badge, your chapter (or "Story finished") and your team's level. Only with the Discord app open on your PC; turn it off in the launcher's Settings, About.

## 0.1.42

### Changed
- **A new look for the pause menu**: the in-game menu now matches the launcher: slanted buttons, the same blue and orange colours, and the same fonts (Kanit for titles, Barlow for text). Settings checkboxes are now switches.

## 0.1.41

### Added
- **The game, built on your PC**: the launcher turns your own Inazuma Eleven 2 cartridge into a PC game. Nothing from the game is downloaded: only the tools that build it.
- **Sharp HD text**: the letters of the dialogues, menus and place names can be redrawn in high resolution. Turn on the "TexteHD" mod in the Mods page.
- **Smoother 3D (optional)**: the 3D can run at 60 frames per second instead of 30. Turn it on in Display, Advanced settings ("Interpolated frames"); it is off by default.
- **Controller button names**: the Controls page shows the name of each button on your controller (Xbox, PlayStation or Nintendo).
- **Mod settings in your language**: mods can show their settings in French, and fall back to English.
