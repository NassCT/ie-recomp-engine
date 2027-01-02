# Running the match bot on your own PC

The bot (`tools/bot/`) plays the recompiled game by itself: it reads the game's memory, taps the touch screen and
presses buttons, frame by frame. It is how the story of IE2 and IE1 was played to the end credits. This page sets it
up on a developer's PC from scratch.

It needs Unix named pipes (`os.mkfifo`) and a Unix socket, so it runs on **Linux** (any distribution), **macOS** or
**WSL** on Windows; not in Windows' own Python. Nothing of the game is in the repository: you use your own cartridge
dump, and everything made from it stays in `build/` and in your work folder.

## 1. Tools

Fedora (41 or later):

```sh
sudo dnf install git python3 cmake ninja-build gcc-c++ SDL3-devel
```

Debian / Ubuntu (25.04 or later; WSL included):

```sh
sudo apt install git python3 cmake ninja-build g++ libsdl3-dev
```

Ubuntu 24.04 has no `libsdl3-dev`: build SDL3 once from source
(`git clone -b release-3.4.18 https://github.com/libsdl-org/SDL && cmake -S SDL -B SDL/build -G Ninja &&
sudo cmake --build SDL/build --target install`), with the development packages SDL's README lists for X11/Wayland
and audio.

Python 3.12 or later and CMake 3.28 or later are needed (`python3 --version`, `cmake --version`).

**ds-decomp** (`dsd` 0.12.1) decrypts the code of the cartridge. Download the pinned binary into `~/tools` (the
default path, or set `DSD` to where you put it):

```sh
mkdir -p ~/tools/ds-decomp-0.12.1/bin
curl -L -o ~/tools/ds-decomp-0.12.1/bin/dsd \
  https://github.com/AetiasHax/ds-decomp/releases/download/v0.12.1/dsd-linux-x86_64
echo "256edde804dd8e5d7bc4c0e4187f85244ee4cd1f42bb427502e01fda6af43ceb  $HOME/tools/ds-decomp-0.12.1/bin/dsd" | sha256sum -c
chmod +x ~/tools/ds-decomp-0.12.1/bin/dsd
```

## 2. The engine and your cartridge

```sh
git clone -b main https://github.com/NassCT/ie-recomp-engine.git
cd ie-recomp-engine
```

(`main` is the branch of the public engine repository; the `dev` integration branch lives on the private development repository.)

Put your dump outside the repository (for example `~/roms/`). In WSL, a Windows folder is under `/mnt/c/...`, but
build in the Linux file system (`~/`): it is much faster than `/mnt/c`.

## 3. Build the game

IE2 (French `ie2fr`; English `ie2en`, Italian `ie2it`, Spanish `ie2es`):

```sh
~/tools/ds-decomp-0.12.1/bin/dsd rom extract -r ~/roms/ie2.nds -o build/dsd-ie2fr/extract
python3 tools/extract.py ~/roms/ie2.nds            # build/ie2fr.pak and the layout
python3 tools/build.py                             # build/cmake-rel-ie2fr/game/ie2
```

IE1 (French `ie1`; English `ie1en`, Italian `ie1it`, Spanish `ie1es`, Japanese `ie1jp` Preview):

```sh
~/tools/ds-decomp-0.12.1/bin/dsd rom extract -r ~/roms/ie1.nds -o build/dsd-ie1/extract
python3 tools/extract.py --game ie1 ~/roms/ie1.nds
python3 tools/build.py --game ie1                  # build/cmake-rel-ie1/game/ie1
```

The first build takes a few minutes (the recompiled game is large); later builds only redo what changed. Check it
starts: `./build/cmake-rel-ie2fr/game/ie2`.

## 4. Run the bot

The bot needs a save that is already in the game (a `.sav`), copied into a work folder of its own: the bot writes
to it. Never use a save you care about without a copy.

```sh
mkdir -p ~/bot-work && cp ~/saves/my-save.sav ~/bot-work/start.sav
# terminal 1: the game, headless, paused between commands
python3 tools/bot/drive.py serve build/cmake-rel-ie2fr/game/ie2 ~/bot-work ~/bot-work/start.sav
```

```sh
# terminal 2: commands, one per call
python3 tools/bot/drive.py c ~/bot-work k A 4 30       # press A for 4 frames, then wait 30
python3 tools/bot/drive.py c ~/bot-work shot here       # both screens -> ~/bot-work/shots/here.bmp
python3 tools/bot/drive.py c ~/bot-work bot 20000 new   # let the bot play a new match for 20000 frames
python3 tools/bot/drive.py c ~/bot-work quit
```

To play another version than the one the executable was built for (Tempête de Glace, Blizzard), give its
package: `python3 tools/bot/drive.py serve build/cmake-rel-ie2fr/game/ie2 ~/bot-work ~/bot-work/start.sav
PAK=build/cmake-rel-ie2fr/game/ie2blizzard.pak`.

For IE1, add `ie1` to `bot` (`bot 20000 ie1 new`); for the European IE2, `ie2en`. Every command (`t` touch, `drag`,
`path`, `w` wait, `r`/`poke` memory, `ss`/`sl` savestates, the files `tech`, `manual`, `idle` that change how the bot
plays) is described at the top of `tools/bot/drive.py`. `NTR_WINDOW=1` after the save path opens the game's window
to watch it (on WSL, WSLg shows it).

A session is recorded in `~/bot-work/commands.txt` and `inputs.txt`; replay it with
`python3 tools/bot/drive.py replay <exe> ~/bot-work <sav> ~/bot-work/commands.txt`.

## Two games at once

`tools/bot/pair.py` runs two games side by side, joined by the wireless link or by a local server, and drives both with
the same commands (`a …`, `b …`, or both). It is how the match between two players is tested: see
[`docs/online/VERSUS.md`](../online/VERSUS.md), section 5.

## One check per story chapter

```sh
python3 tools/bot/chapters.py --saves ~/chapter-saves --jobs 2     # or IE_CHAPTER_SAVES
python3 tools/bot/chapters.py --saves ~/chapter-saves --only ie2-ch07
python3 tools/bot/chapters.py --saves ~/chapter-saves --screens    # the game's window, with "Nouveaux écrans"
python3 tools/bot/chapters.py --saves ~/chapter-saves --language es  # on the Spanish cartridges (en, es, it)
python3 tools/bot/chapters.py --saves ~/chapter-saves --language fr-blizzard  # on Tempête de Glace (also en-, es-, it-blizzard)
python3 tools/bot/chapters.py --saves ~/chapter-saves --mod mods/Rando --whole-match  # with a mod, the matches to their end
```

Saves of the French cartridges, games already built. With `--language`, the copies of the saves get the other cartridge's
code: the story goes on there, only the words the save holds (the player's name, the place) stay French. Give it a folder of your own in-game saves (never in a repository): the
game and the chapter are read in each one. For every chapter it loads the save, plays the scene that follows,
walks, opens the menu, saves, starts the game again and compares, then talks to someone nearby and plays a match up
to the first duel: the story's when `chapters.json` in the folder gives the way to it (the format is at the top of
the script), else a friendly match where the chapter has one. `--screens` also opens each page of the
menu; the match keeps the DS's display, for the bot plays it with the stylus. A match often asks for a given team: the steps in `chapters.json` are each save's own. Chapters
without a save are listed; screenshots of a failure are in the work folder.

## Following the story of IE1

```sh
python3 tools/bot/ie1_story.py --saves ~/chapter-saves 6                       # chapter 6, from its save
python3 tools/bot/ie1_story.py --saves ~/chapter-saves 6 --work DIR --from DIR/ie1-ch06/g/savestates:2  # goes on
python3 tools/bot/ie1_story.py --list 6                                        # the steps, without playing
```

French cartridge, chapters 3 to 10. It starts at the chapter's save and stops when the chapter's match of the tournament
begins (Zeus's in chapter 10). The next step of the story is not written in the tool: it is read in the event script of
the chapter (`data_iz/script/eve`, 91CC0000), with the story flag and the other variables of the running game. The tool
walks, takes the bus, talks, crosses the areas, flees the random matches and plays the story's. What it cannot tell from
the script is at the top of the file: who must be in the team when the game asks for somebody (rows of the list, so they
fit one set of saves only). Allow ten minutes to an hour per chapter. The training centre of chapter 4 is one room, then
the section is counted as passed by writing in the game's memory. It is a road to a place, not proof that a match can be won.

## The whole story, from a new game

```sh
python3 tools/bot/whole.py ie1 --work ~/story1                                # French IE1, from "New game"
python3 tools/bot/whole.py ie2 --work ~/story2                                # French IE2 Firestorm
python3 tools/bot/whole.py ie1 --work ~/story1b --from ~/story1/state-ch03    # goes on from the start of chapter 3
```

The same player without any save of ours, with the team the story gives. At the start of each chapter it saves from the
menu, loads that save in a second game, compares the two places, and keeps a savestate. In IE1 it buys one thing at the
school's shop in each chapter. When a match had to be won and was lost, the bot plays it again with
its score written in the memory of the game, and the journal (`journal.txt` in the work folder) says "forced". A match the
story wants lost (Royal Academy, the first of the aliens) is played as it comes. Nothing is switched on: it is the game as it ships.

What the script of the chapter does not say, the tool knows by rules, not by steps: the rooms of the training centres (a
door opens once the chest is open or the robot is beaten), the machines that ask for a player or a level, the page where
players change places when the game wants somebody on the pitch or on the bench, the name of the team, the travel map.
After the last match it goes through the credits and the end save, and stops with "the end". Both games have been played this
way to the credits; `try n: the bot is lost` in the journal is the match bot standing still, never a match lost.

## Rules for story matches

When the bot plays a story match: try 1 is played by the bot as is; try 2 with a fix; only then may the score be
forced, with a small margin, and the journal of the project repository says so.
