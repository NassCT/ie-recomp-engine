# What the closed online services gave

The Nintendo Wi-Fi Connection closed in 2014, and Inazuma Eleven 2 keeps a match for those who link its two versions with
two consoles. Since nobody can reach that content any more the way it was meant, the engine answers in the service's place
(`runtime/src/closed_services.cpp`), for the European cartridges of IE1 and IE2 and the Japanese IE1. No option, no mod: the player asks for it
where the games always did, and may refuse.

| Where in the game | What it gives |
|---|---|
| Title screen, a save loaded in **Multiplayer**, Download, Nintendo WFC, "Update?" Yes | the 12 items of the shops below and the 60 players of Celia's search; the game then asks "Save and quit?", No puts back what was there; asked again, it says that there is no new data |
| **Multiplayer**, Secret (IE2, listed by the game once Torch or Gazelle has been met in the forest) | the link with the other version: Chaos waits at the Royal Academy, until beaten |

Nothing changes in a save whose player does not ask. Online, the hooks do nothing: the server decides.

## The gifts

Four bytes of the save, copied in RAM at `NTR_GIFTS` (`game_<game>.h`; French IE2 0x020CAD48, save 0x9D8; French IE1
0x020CB600, save 0x9D4): the items 1 to 8, how many of the 52 weekly players are
open, the 8 players, the items 101 to 108. An item of the
shops names its gift in `item.dat` 0x29 and is listed only when its bit is set (French IE2: 0x02079228).

| Gift | IE1 | IE2 |
|---|---|---|
| 1 | the gym's storage room key | the Inazuma boots |
| 2 | the tower's hut key | the Inazuma gloves |
| 3 | a kit | a shoot technique manual |
| 4 | a kit | a shoot technique manual |
| 5 | a bracelet | a shoot technique manual |
| 6 | a bracelet | a catch technique manual |
| 7 | a shoot technique manual | the secret warehouse key (16 friendly matches behind the door) |
| 8 | a shoot technique manual | the lighthouse key |
| 101 to 104 | two manuals, a kit, a bracelet | two manuals, a kit, a bracelet |

`python3 tools/ie2_data.py export` (IE1: `ie1_data.py`) gives their names in your cartridge. The 8 players are those of
`usearch.dat` whose byte 0x31 has the bit 8, the 52 weekly ones those with the bit 4: the service raised the number, one more
player a week, and the game opens them in an order of the save's own (French IE1: 0x02081D20; French IE2, what the download
writes: overlay 14, 0x020FD908).

The "Save and quit?" after the download writes only the first two of the four bytes (seen in both French games: the 8
players and the items 101 to 104 were gone at the next start; a normal save keeps all four). So after a save is read
(`NTR_FN_SAVE_LOAD`, IE1 0x02039164, IE2 0x020390F8), a save that holds the items 1 to 8 and the 52 weekly players gets the rest back.

## The two screens

- `NTR_FN_DOWNLOAD_STATE` (overlay 14, French IE2 0x02100724): sets the state of the download screen (r0 the screen, r1
  the state: 0 the question, 1 connecting, 2 the result, 7 "Save and quit?", 8 "Are you sure?"). The screen keeps a copy
  of the gifts from its start and puts it back on a refusal. The engine turns 1 into 2, with the library's result (+0x3E0)
  at 7, new data, or 8, nothing new, and sets the gifts as the download did.
- `NTR_FN_SECRET_UPDATE` (overlay 3, French IE2 0x0211E2F4): each frame of "Secret". The state is at +0x0C (1:
  searching), the frames at +0x10C, "the other version was seen" at +0x2D. After two seconds the engine sets that byte and
  ends the search: the game writes the link (0x020D4179, from 1 to 2) and shows its message.

Checked in the game: the French IE2 (`BEEF`), both screens with their messages, the save made by the game, the items in the
shop of the station, the secret warehouse, the Chaos scene and match; the French IE1 (`YEEF`), the download screen and the
save made by the game. The other cartridges' addresses are carried with
`tools/port_addresses.py` (every reference agrees). `tools/tests/test_closed_services.py` runs the hooks on fake screens.

**The Japanese IE1** (`YEEJ`, `NTR_GIFTS_2008`) has the same download with fewer things: three bytes at 0x020CA050 (the items 1
to 8, the weekly players, the 8 players; no items 101 to 108). Its download screen (overlay 14, 0x021019B8) has five states (0 the
question, 1 connecting, 2 the result) and one result, +0xE4: 4 « データが更新されました。 », then the game saves; 5 « 新しいデータはありませんでした。 ».
That save leaves the 8 players out, as the European one: they are given back when it is loaded (0x02088130). The menu opens
in chapter 2.

## Not a closed service: the player codes

IE2 has eight players who join only when a code is typed in the search by name (`ScoutSpCode.dat`). IE1 has the same table,
still in Japanese, but the players cannot be recruited there whatever is typed: their price in `usearch.dat` (0x2C) is 0xFF,
which the search skips. Checked in the game; left as the cartridge has it.
