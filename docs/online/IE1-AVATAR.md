# IE1 Online: Made-to-Measure Characters (Avatars)

Roadmap `5.2`. Status: **working on `YEEF`** (branch `online-avatar`, private test, multiplayer not published).

A **look** (server `ie_protocol::IE1_LOOKS`, [`IE1-REMOTE-PLAYERS.md`](IE1-REMOTE-PLAYERS.md) section 7) makes a
player one of the game's characters. An **avatar** builds the character part by part: any head, any outfit, and
the colours of the hair, the skin and the outfit. Like looks, nothing of the game travels or is stored: the server
keeps a few numbers, and every client draws the pictures from its own cartridge.

## 1. What an avatar is

The parts are the keys the game itself computes for a field character (`0x020878AC` on `YEEF`, see
[`ie1_sprite_sheet.h`](../../runtime/include/ntr/ie1_sprite_sheet.h)), so any combination is drawn exactly as the
game draws its own characters:

| Field | Range | Meaning |
|---|---|---|
| `head` | 1..4095 | head sprite: `data_iz/spr/char/pch` key `head * 100 + 50` (the field variant) |
| `head_palette` | 1..9999 | head palette: `pph` key |
| `body_type` | 0..1 | the character table's body type (`unitbase.dat +0x54`, 2 counting as 0) |
| `outfit` | 1..1023 | `data_iz/logic/wearset.dat` entry: body sprite (`pcb` key `type * 10000 + body * 100 + 50`) and its palette |
| `body_palette` | 0..9999 | body palette: `ppb` key; `0` keeps the outfit's |
| `hair`, `skin`, `kit1`, `kit2` | 0..0x7FFF, optional | DS BGR555 colours (`r \| g << 5 \| b << 10`) |

On the `YEEF` cartridge: 640 heads at the field variant (IDs up to 2453), 1931 head palettes, 484 outfits (451
drawable with body type 0, 385 with body type 1), palettes up to 9000. The ranges are what the server checks
(`ie_protocol::Ie1Avatar::validate`); the cartridge is the final judge on each client.

In the engine: `ntr::online::Ie1Avatar` (with `ie1_avatar_in_range`, `hash`, the text form `parse_ie1_avatar` /
`format_ie1_avatar`: `"head,head_palette,body_type,outfit,body_palette[,hair,skin,kit1,kit2]"`, colours in hex or
`-`), `ie1_avatar_keys`, and `Ie1CharacterSprite::load_avatar_from`.

## 2. Colours

A colour replaces a **ramp** (a run of shades) of a decoded 16-colour palette. The chosen colour becomes the
ramp's lightest shade and the other shades keep their darkness relative to it
(`c' = min(31, c × luma(shade) / luma(lightest))` per channel, `luma = 3r + 6g + b`), so the pixel art keeps its
shading:

- **Hair**: indices 10, 11, 12 of the head palette; **skin**: 13, 14, 15 of the head palette and of the body
  palette (hands). This layout is the same in every head and body palette read (1 is the outline, 2..3 the shoes).
- **Outfit** (`kit1`, `kit2`): the body palettes differ, so the ramps are found per body by
  `ie1_kit_ramps`: runs of used indices 4..12 that get lighter with a close hue (within 40°, greys together),
  sorted by the pixels they cover in the 16 field animations. `kit1` recolours the first, `kit2` the second. On
  the Raimon uniform (outfit 401), `kit1` is the jacket and `kit2` the yellow details.

The launcher's preview (`src-tauri/src/avatar.rs`) uses the same integer maths, so it shows the same ramps.

## 3. On the wire

`welcome` and every `PlayerPresence` (`presence_snapshot`, `player_moved`) carry an optional `avatar` object next
to `look`; only the colours that are set are written:

```json
"look": 10, "avatar": {"head": 10, "head_palette": 10, "body_type": 0, "outfit": 401, "body_palette": 0, "hair": 23006, "kit1": 4250}
```

An absent, `null` or invalid avatar (out of range, wrong shape) reads as none **without refusing the message**:
the player is then drawn with the look. `RemotePlayerState::avatar` keeps it for drawing,
`OnlineSessionController::local_avatar()` keeps the player's own from `welcome`.

## 4. Drawing

- **Other players** (`remote_players_swap_hook` in [`host.cpp`](../../runtime/src/host.cpp)): a player with an
  avatar the cartridge can draw gets a 32×32 picture rendered from its parts and colours
  (`RemoteLooks::get_avatar`, cached by `Ie1Avatar::hash`, at most 256 kept), on the leader's billboard exactly as
  a look is (shadow, depth, culling, widescreen, mirrored facings). Else its look, else the leader's frames. A part
  missing on this cartridge is logged once.
- **The player themself**: the leader's own billboard (its sprite layer and its shadow) is drawn with the avatar's
  picture instead of the game's (`retexture_local_leader`, `gpu3d_retexture_pending_polygon`), after the other
  players were copied from it. Only the 3D list of the frame changes; the game's memory, VRAM and savestates are
  untouched. Facing and walk come from the leader's own state (`Ie1OverworldSnapshot::dir`/`anim`). Followers keep
  their own sprites.
- Solo mode: nothing changes (the swap hook is not installed).

## 5. Trying it without a server

```sh
NTR_ONLINE_GHOST_TEST=1 \
NTR_ONLINE_GHOST_AVATAR=10,10,0,401,0,59de,-,109a,7bde \
NTR_ONLINE_GHOST_AVATAR2=30,30,0,1,0,1084,1951,037f,6144 \
NTR_ONLINE_SELF_AVATAR=1,1,0,431,0,1084,-,6144,- ./ie1
```

`NTR_ONLINE_GHOST_AVATAR` dresses the test ghost (here Axel's head with pink hair in a red and white uniform),
`NTR_ONLINE_GHOST_AVATAR2` adds a second ghost on the other side of the circle (Jude's head, dark hair and skin,
yellow and blue kit), `NTR_ONLINE_SELF_AVATAR` dresses the leader (Mark's head, dark hair, blue outfit 431).

Verified on `YEEF` (headless, shopping street, chapter 4 save; screenshots kept outside the repository): both
ghosts walk around the leader with their own parts and colours, shadows and facings, and hide behind the shop's
front and the railing; the leader walks east and south with its avatar.

## 6. Tests

- `test_online_avatar` in [`ie1_online_hooks_test.cpp`](../../tools/tests/cpp/ie1_online_hooks_test.cpp): text
  form and ranges, hash, ramp recolouring, outfit ramps, keys, loading and drawing from made-up packs, refusals; with
  `IE1_EXTRACT_FILES=<dump>/files` (development only, never in CI) Axel's head on the Raimon uniform with pink hair
  is drawn from a real dump.
- [`online_bridge_test.cpp`](../../tools/tests/cpp/online_bridge_test.cpp): decoding (parts, colours, `null`, out of
  range dropped with the look kept), compact encoding, round trip, `welcome`, the tracker.

## 7. What is left

- `YEEP`/`YEEI`/`YEES`: the sprite files are the same paths; one live check per cartridge before release.
- A real two-client test on the server (the server side has its integration test, `online_avatar.rs`).
- Followers keep the game's sprites (only the leader is the player's character).
