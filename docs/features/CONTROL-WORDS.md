# The player's controls in the game's own words and pictures

Part of the DS engine (IE1 and IE2), always on, with no setting. The two games are played with buttons
([`BUTTON-PLAY.md`](BUTTON-PLAY.md)), but their dialogues, tutorials and menus still speak of a stylus, a touch
screen and the A, B, X, Y, L, R of a DS. The engine replaces these words and pictures by the player's own keys or
gamepad buttons. Code: `runtime/src/control_words.cpp` (`ntr/control_words.h`), its data `control_words_data.h`, the
drawing in `runtime/ui/ui.cpp` (`control_picture`). Roadmap 4.8.

## What the player sees

| In the game | Shown instead |
|---|---|
| A dialogue that names the stylus, the touch screen or a button | our sentence, with the player's keys (« garde C enfoncé et avance avec W A S D »), in the game's own window and letters |
| « Sortez votre stylet ! » | « Place au match ! »: the controls of a match |
| The tutorials of the match, of the training and of the help menu that show a stylus or a button | a card of ours, true for the buttons, with the same page number |
| « Toucher l'endroit où envoyer le ballon ! », « Bouton B : annuler la passe » | a strip with the player's keys |
| The round A B X Y, the L and R tabs of the menus | the key or the gamepad button, at the same place |
| The finger that says "touch here" | a small arrow |
| « Bouton B » in the settings; « carte DS », « bouton POWER » while saving or loading | the player's key; "do not close the game" |

- The names and icons follow the device used last (keyboard, Xbox, PlayStation, Switch) and the bindings of
  **Settings › Controls**, at once.
- **When the stylus is used** (a click in the game, a finger on a phone) the originals come back, until the next key
  or gamepad button. A dialogue line already open keeps its words until the next line.
- Recorded inputs (`NTR_INPUT`, bots) keep the originals, as `button_play_on` does.
- Our cards are in the language of the interface (6 languages); the dialogues in the language of the cartridge.

## How

Nothing is changed in the game's data and no text or picture of the game is in the repository: an original is
recognised by a **64-bit fingerprint**.

- **Dialogues**: a hook on the routine that receives a whole message (IE1 `0x020569E4`, IE2 `0x02056EC0`, the same on every
  European cartridge; IE1 Japan `0x02040360`). Its bytes
  are hashed; when one of our sentences has that fingerprint it takes its place, with its rows cut by the game's own
  measure of the letters. A button without a key, or a letter the game's font has not, leaves the original.
- **Pictures**: each frame of a screen (before the fade) is looked at when it has changed: a whole-screen card, the
  buttons and tabs, and the messages, by an opaque part of them. Colours are numbered in the order they appear, so a
  fade or another palette gives the same fingerprint. A message that appears mixed with the picture under it is looked
  for as it was before the mix, and ours takes its place at once: the original never shows during a fade. A card in a fade
  made by the engine's effects, where dark colours become one, is looked for in the picture as it was before it. The overlay then draws ours at the window's resolution. Measured
  on one core of the development machine: 0.2 to 0.8 ms for a real frame that changed, nothing for one that did not.
  With the redrawn text of the window (`[video] text_font`), a picture that holds one of these cards or messages keeps the
  game's own words (`control_picture_in`): redrawn, it would not be recognised.
- **Mods and translations win**: a text or a picture changed by a mod has another fingerprint, so it is shown as is.

- **IE1 Japan** (`YEEJ`): the same, with its own letters. The text is Shift-JIS; its font has no Latin letters but the
  wide ones, so « C » is written « Ｃ », and the names of the PlayStation's shapes are written in kana. A sentence is written
  with its furigana, `[記録|きろく]`: the game gets the kanji in the text and the kana in the table beside it, as its own
  lines do. This version starts the burning phase by itself, so its card of a match has no line for it.

## Languages

| Cartridge | Read | Seen in the game |
|---|---|---|
| IE1 France, IE2 France (Tempête de Feu, Tempête de Glace) | texts, cards, messages | yes |
| IE1 Europe, IE2 Europe (Firestorm, Blizzard), in English | texts, cards, messages | yes (Blizzard and Firestorm hold the same texts: only Firestorm was played) |
| IE1 Italy, IE2 Italy (Tempesta di Fuoco), IE1 Spain, IE2 Spain (Tormenta de Fuego) | texts, cards, messages | yes |
| IE2 Italy (Bufera di Neve), IE2 Spain (Ventisca Eterna) | not read: expected to hold the same as the other version, as in French and English | no |
| IE1 Japan | texts, messages, cards | dialogues of a new game and the first matches; the other cards only by their picture |

The two versions of IE2 share these texts and pictures. In both English games and in the
Italian and Spanish IE1 the sign on a long shot is an S, not a T: the same card says so. To add a cartridge, with your own dump:

    python tools/image.py export <rom.nds> <empty folder> <folder> --retail
    python tools/control_words.py cards <folder> --like "Inazuma Eleven 2, French"   # kCards, with its page numbers
    python tools/control_words.py note <picture.png> <x> <y> <w> <h>  # kNotes
    python tools/control_words.py texts <evet.pkh> <evet.pkb>       # the lines to replace, for kSentences
    python tools/control_words.py scripts <eve.pkh> <eve.pkb>       # the same on IE1 Japan, whose lines are in the scripts

A line has the same place (`key:n`) in every language, which gives the one that a sentence of ours replaces. A
sentence uses `{A}`, `{B}`, `{X}`, `{Y}` and, after a word such as « avec », "with" or "con", `{MOVE}`.

## Not replaced

- The screens of the DS's wireless and closed online services (their blog posts, Contact Mode, multiplayer pages).
- The « En force » dribble asks for a tap on one's own player: no button does it, so its card says what the buttons
  can do instead.
- The second window, when the two screens are apart, and the game's own F12 capture: the overlay is not drawn there.

## Tests

`python -m unittest tools.tests.test_control_words`. With `NTR_GAME_PICTURES=<folder>` (the export of your own
cartridge) it also checks that each card is found, and no longer is once one pixel is changed.
