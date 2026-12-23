# IE1 Online: Showing Other Players on the Overworld

Roadmap `5.2`. Status: **working on `YEEF`** (branch `ie1-remote-players`, not merged into `dev`): remote
players are drawn as the game's own sprite (the leader's), with their own facing and walk cycle, inside the 3D
frame, so scenery hides them (section 4).

The online client already receives the other players of the local map (`RemotePlayerTracker` in
[`online_bridge.cpp`](../../runtime/src/online_bridge.cpp), fed by the server, see
[`IE1-PROTOCOL.md`](IE1-PROTOCOL.md) and [`IE1-HOOKS.md`](IE1-HOOKS.md)). This page records how IE1
draws its field characters, the two ways studied to draw remote players, the one prototyped, and
what is left. Every address below was read in the recompiled code (`build/recomp-ie1/gen`) and
checked live on the French cartridge (`YEEF`) during headless and windowed play on the shopping
street (`Aller à la boutique de modélisme !`, chapter 4 save).

## 1. How IE1 draws field characters

- Field characters are **2D pixel-art sprites drawn as 3D billboards** in the 3D scene (engine A),
  shown on the **bottom screen** on the field (the top screen holds the map). The game culls them
  with `Sprite3D_IsOnScreen` (`0x02095C74`), which projects `obj->pos + part->offset` with
  `NNS_G3dWorldPosToScrPos` (`0x0202BAFC`).
- Every field character is an entity of `CharacterManager` (pointer at `0x020C4C2C` on `YEEF`;
  vtable `0x020AF4C0`): 24 slots of `0xD4` bytes from `+0x30`, handle at `+0x5C` (character id
  `<< 8`: `0x100` Mark, `0x300`, `0xA00`, `0xB00` party members, `0x68B00`... map NPCs), animation
  at `+0x60`, facing `+0x64`, position `fx32 × 3` at `+0x84`. The header holds the party handles
  (`+0x18..+0x24`, leader first) and their count (`+0x28`). On the probed map 14 of the 24 slots
  were used (leader, 3 followers, 10 NPCs).
- Functions (all in the main ARM9 module, the same code on `YEEF`/`YEEP`/`YEEI`/`YEES`):

| Address | Role (from the recompiled code) |
|---|---|
| `0x020859C0` | `CharacterManager::Spawn(mgr, char_id & 0xFFF, ...)`: looks the character up in the character table (`0x0207A5C0` on `0x020E8E00`), makes the handle (vtable slot 0), loads it (slot 1), returns at once if the handle already has an entity (`0x02085298` `FindByHandle`), else takes a free slot (`0x02085324`), sets `+0x5C` handle, `+0x60` anim (`0x020864A8`), `+0x64/+0x65` facing, `+0xA8`, `+0x9C = 0x555`, and builds the sprite object at `+0xAC` from the position (`0x02099B64`) |
| `0x0208663C` | loads a map's NPC table: 64-byte records (`u16` character id at `+0`, position `+4..+0xC`, flags `+2`, `+0x39`, `+0x3A`), calls `Spawn` for each |
| `0x02085B6C` | runs `0x02085728` on all 24 slots (clears the characters of a map) |
| `0x02085BB4` / `0x02085298` / `0x0208530C` | `GetEntity(index)` / `FindByHandle` / `GetSlot` (already used by `IE1-HOOKS.md`) |
| `0x0202BAFC` | `NNS_G3dWorldPosToScrPos`: camera × position, projection, divide by w, viewport |
| `0x02028898` | viewport getter (packed word in `NNS_G3dGlb + 0xA0`) |

Other callers of `Spawn`: `0x0205ACD8` (main, event scripts), overlays 3, 28, 29, 38 and 45.

### The game's camera (`NNS_G3dGlb`)

`NNS_G3dWorldPosToScrPos` reads `NNS_G3dGlb` (the literal pool of `0x0202BAFC` and of
`0x02028898`). It is in the main module's BSS, so it moves with the European BSS shift:

| Cartridge | `NNS_G3dGlb` | projection (`+0x08`, `MtxFx44`) | camera (`+0x4C`, `MtxFx43`) | viewport (`+0xA0`) | How it was checked |
|---|---:|---:|---:|---:|---|
| `YEEF` (`ie1`) | `0x020BF978` | `0x020BF980` | `0x020BF9C4` | `0x020BFA18` | decompressed `arm9.bin` literal pool + live RAM |
| `YEEP` (`ie1en`, `-0x560`) | `0x020BF418` | `0x020BF420` | `0x020BF464` | `0x020BF4B8` | decompressed `arm9.bin` literal pool |
| `YEEI` (`ie1it`, `-0x200`) | `0x020BF778` | `0x020BF780` | `0x020BF7C4` | `0x020BF818` | decompressed `arm9.bin` literal pool |
| `YEES` (`ie1es`, `-0x120`) | `0x020BF858` | `0x020BF860` | `0x020BF8A4` | `0x020BF8F8` | `config/ie1es/dsd` relocation `0x0202BC7C → 0x020BF860` |

The function's code is identical at `0x0202BAFC` on the three dumps read (`e92d43f0...`). Only
`YEEF` was played live.

Live values on the shopping street (`YEEF`): projection `(21861, 0, 0, 0 / 0, 29146, 0, 0 /
0, 0, -4112, -4096 / 0, 0, -8208, 0)` (a perspective, 4:3), camera rotated 45° down and centred on
the leader, viewport `0xBFFF0000` (0, 0, 255, 191). With these, the leader projects to
`(127.5, 95.5)` and the two NPCs beside the shop to `(39.5, 75.2)` and `(174.1, 79.0)`: the feet
of their sprites on the bottom screen. The unit test keeps these numbers.

## 2. Option A: spawning "ghost" characters in the game

Spawn an extra entity per remote player with `Spawn` (`0x020859C0`, e.g. Mark's character id or a
fixed one), then write its position/facing/animation every frame from `RemotePlayerTracker`.

What speaks for it: the game's own sprite, animation, shadow, depth and widescreen culling.

Why it was **not** prototyped (risks found in the code):
- `Spawn` refuses a handle that already exists: a second Mark needs a new handle scheme (the
  handle comes from vtable slot 0) or another character id; which ids are safe on each map is
  unknown.
- Each character loads its own sprite sheet into texture VRAM; the field's VRAM budget with up to
  10 extra characters is unknown (a full map already uses 14 of 24 slots).
- Entities are seen by the rest of the game: collision with the leader (a ghost would block the
  player), the A-button talk search, event scripts that look characters up, followers' path
  logic. A "non-solid, non-interactive" flag was not found yet (`+0xB9` bit `0x10` is set by
  `Spawn`; its meaning is unverified).
- It writes game state: anything wrong can break scripts, saves or savestates, and every map
  change must remove and re-create the ghosts at the right moment (`0x02085B6C` clears all slots).

Estimate to make it safe: about 1–2 weeks of reverse engineering (handles, the flags of `+0xA4..+0xC0`,
collision and talk lookups, VRAM budget) plus a long test pass over many maps and events.

## 3. Option B: an overlay projected with the game's camera (prototyped)

Each frame, the host reads `NNS_G3dGlb`, projects each remote player's feet and head (feet + 1.9
world units, the height of Mark's sprite) with the same math as `NNS_G3dWorldPosToScrPos`, and
draws a marker over the 3D screen in the window: a shadow, a translucent figure, a small arrow
for the facing, and the player's name. Nothing is written to the game's memory.

Code:
- [`ie1_online_hooks.h`](../../runtime/include/ntr/ie1_online_hooks.h) /
  [`.cpp`](../../runtime/src/ie1_online_hooks.cpp): `Ie1OverworldAddresses::g3d_glb_addr` (per
  cartridge), `project_ie1_world_point`, `layout_ie1_remote_markers` (projection, off-screen
  culling with the widescreen margin, far-to-near sort, sanitized names, on-screen facing),
  `ie1_ghost_test_player` and `ie1_ghost_test_npcs` (test sources).
- [`host.cpp`](../../runtime/src/host.cpp): `prepare_remote_players()` once per presented frame,
  `draw_remote_players_in(which, rect)` called by `draw_layout` right after the 3D screen is
  drawn (so a picture-in-picture screen drawn later covers the markers; also the enlarged copy of
  the wide layout). The 3D screen is engine A's (top when `POWCNT1` bit 15 is set). DS pixels map
  to the window as the stylus cursor does (`x + margin` over `256 + 2 × margin`).
- Shown only when the online session is active (or with the test flag), the local player is on
  the overworld (`read_ie1_overworld_from_ram`) and not busy (events, dialogue, menus), and only
  for players with the same map id. Solo mode: one cached `getenv` and `is_active()`, nothing else.

Test flag (development only, works without a server):
- `NTR_ONLINE_GHOST_TEST=1`: a fake player "Ghost" walks a 3-unit circle around the leader (8 s per turn).
- `NTR_ONLINE_GHOST_TEST=npc`: a marker on every character that is not in the party, at its own
  position: each marker must cover an NPC's sprite, which checks the projection against the game's
  picture.

What was verified (windowed on Xvfb, `YEEF`, screenshots kept outside the repository):
- 4:3 "wide" layout (column + enlarged screen): both NPC markers sit on the NPCs' feet, in the
  column and in the enlarged copy, standing still and while the camera scrolls (walking right,
  then down-left): no visible lag between the markers and the sprites.
- 16:9 window with widescreen 3D and the picture-in-picture layout: the markers stay on the NPCs,
  including one in the side column beyond the 4:3 edge; the map PiP covers the markers.
- The circling ghost follows the leader as the camera pans and keeps its ground position.
- Unit test (`tools/tests/cpp/ie1_online_hooks_test.cpp`, `test_remote_player_projection`): the
  per-cartridge `NNS_G3dGlb` addresses, the live camera numbers above, a point behind the camera
  refused, an empty `NNS_G3dGlb` refused, sorting, name sanitizing, the test ghost's path.

## 4. Option C: the game's own billboard, redrawn in the 3D frame (done)

The overlay of Option B draws over everything and looks generic. Option C draws each remote player
**inside the game's 3D frame**, with the leader's real sprite.

How IE1 draws a field character (read in the 3D list on the shopping street, `YEEF`): each character is
**two screen-facing textured quads** (two 32×32 16-color layers, e.g. `TEXIMAGE 0x2D204920` palette `0xB9`
and `0x2D204960` palette `0xBB` for Mark, polygon ID 9, alpha 30, depth update on), standing on the feet
(the quad's bottom edge is 1.5 px below the projected feet, its clip `w` equal to the feet's), plus **two
shadow quads** that reuse the same two textures, flattened and skewed (polygon ID 0x30, alpha 8). Texture VRAM
holds **only the frame on screen** for each character: the game uploads the next one at VBlank. East and west
share their pictures, drawn with mirrored texture coordinates.

What the runtime does (no write to the game's memory):

- `gpu3d.cpp`: a **swap hook** (`gpu3d_set_swap_hook`) called at every `SWAP_BUFFERS` before the list is sorted
  and frozen (the pictures in between of `interpolate_3d` are made from the list it completed); `gpu3d_pending_polygon` lets the host read the
  polygons of the frame; `gpu3d_clone_pending_polygon` emits a copy moved in clip space (clipped, culled and
  widened for widescreen like a game polygon, sorted with the others); `gpu3d_host_texture_capture` keeps a
  copy of a VRAM texture by content hash (at most 512, a few KB each), drawn instead of VRAM through the
  polygon's `host_tex` (stored in existing padding: `Polygon` keeps its size and savestates their format);
  `gpu3d_depth_hidden` tests a point against the depth buffer of the last frame.
- `ie1_online_hooks.cpp` (pure, unit-tested): `select_ie1_leader_billboard` finds the leader's quads (textured,
  upright, centred on the projected feet, same depth) and every polygon with the same textures (the shadow);
  `ie1_world_to_clip` gives clip coordinates through `NNS_G3dGlb`; `Ie1SpriteFrameCache` keeps the leader's
  frames by facing and animation and **learns each loop** by watching it (runs of frames, smallest period that
  repeats twice, e.g. walk east = A 4, B 2, C 4, B 2 frames at 30 Hz).
- `host.cpp` `remote_players_swap_hook`: each swap, the leader's billboard is found; the texture VRAM holds the
  picture of the previous swap, so it is captured and filed under the previous swap's facing/animation;
  then for every remote player the billboard is copied with `delta = clip(remote feet) − clip(leader feet)`
  (exact for any billboard, since clip coordinates are linear in the world position), with the remote player's
  frame: its own facing and animation if seen, else the mirrored facing (west from east), a neighbouring
  straight facing for a diagonal, the other movement (walk/run), standing, and at worst the leader's live frame.
  Each player plays its loop on its own beat.
- Name tags stay a host overlay (small, printable ASCII from `sanitize_hud_text`, so any language is safe):
  drawn above the projected head, **hidden when the sprite is hidden**: two points of the sprite (45 % and 80 %
  of its height) are tested against the depth buffer with the feet's depth moved 0.3 world units toward the
  camera (the billboards face the screen, so the whole sprite has the feet's depth).
- The marker of Option B is kept as the fallback, drawn only when no remote player could be drawn as a sprite
  during the last 4 frames (the leader not found).

Verified on `YEEF` (windowed on Xvfb, `NTR_ONLINE_GHOST_TEST=1`, screenshots kept outside the repository):
Mark's sprite and shadow, walking with the learned loops in every facing walked once (back view when walking
north, mirrored west); hidden behind the shop's front and partly behind the street lamp pole and the railing;
its name tag hidden while it is behind the shop; nothing drawn while the menu is open; correct in 4:3 (hybrid
layout, column and enlarged screen) and 16:9 widescreen (also in the side columns), at 3D resolution ×1 and ×2.
Unit tests: `test_remote_player_sprites` in `tools/tests/cpp/ie1_online_hooks_test.cpp` (clip coordinates,
billboard selection, loop detection, fallbacks), a Solo-mode guard in `tools/tests/test_ie1_online_hooks.py`.

Limits:
- Every remote player looks like the local leader when their look cannot be read (section 7 gives each player
  their own character).
- Facings and animations the local player has not shown yet use the fallbacks above for the first seconds.
- A remote player standing exactly on the leader shares its polygon ID: the DS rule for translucent pixels of the
  same ID hides the overlapping part (harmless).

## 5. What is left

- Name tags are not drawn on the second window (`second_window`); the sprites are (they are part of the
  3D frame). Nothing is drawn while the local player is busy (dialogues, cutscenes, menus); during dialogues
  the field stays visible, so this could be relaxed later.
- `YEEP`/`YEEI`/`YEES` addresses come from the binaries, not from play: one live check per
  cartridge is needed before release (`NTR_ONLINE_GHOST_TEST=npc` on any field map).
- Real server test: two clients on the same map (the tracker's interpolation was unit-tested, not
  the drawing of a live peer).

## 6. Choice

Option C (with B's projection and name tags, and B's marker as the fallback) is the one kept: the native
look, animation and occlusion of Option A without its risks: it writes nothing into the game, cannot break
scripts, collisions, saves or savestates, works with every layout, widescreen and 3D resolution, and costs
nothing in Solo mode (the swap hook is not even installed).

## 7. Each player's own character (looks)

The server gives every online character a **look**: an IE1 character ID chosen at character creation
(`ie_protocol::IE1_LOOKS`: Mark 1, Nathan 2, Jack 3, Jim 4, Tod 5, Steve 6, Tim 7, Sam 8, Max 9, Axel 10,
Kevin 11, Willy 12, Nelly 13, Celia 14, Silvia 15, Jude 30; Mark by default). It arrives in `welcome` and in every
`PlayerPresence` (`look`, read as 1 when absent) and is kept in `RemotePlayerState::sprite_id`.

Texture VRAM only holds the frames on screen, so the runtime reads the character's sprites itself, from the
local cartridge (`rom_image()`, NitroFS), once per look: [`ie1_sprite_sheet.h`](../../runtime/include/ntr/ie1_sprite_sheet.h)
/ [`.cpp`](../../runtime/src/ie1_sprite_sheet.cpp). How the game does it (read in the recompiled code, `YEEF`):

- `0x0207A5C0` is not a table but `UnitBase::Get(table 0x020E8E00, id, out)`: a 64-entry cache of the 0x60-byte
  records of `data_iz/logic/<language>/unitbase.dat` (binary search on the ID at `+0x42`, file read on a miss).
- `0x020878AC(loader *0x020C4C28, id, outfit, sub, variant)`, called by `Spawn` with `variant` 50 on the field,
  loads four assets: head sprite `rec[+0x48] * 100 + variant` from `data_iz/spr/char/pch.pkb`, head palette
  `rec[+0x4A]` from `pph.pkb`; body sprite `type * 10000 + wearset[outfit].body * 100 + variant` from `pcb.pkb`
  (`type` = `rec[+0x54]`, 2 counting as 0; `wearset` = `data_iz/logic/wearset.dat`, 12-byte entries, body at `+4`,
  palette at `+6`; the outfit is `rec[+0x50]` when `Spawn` gets 0), body palette from `ppb.pkb`.
- `.pkh` files: `"PackNum 20080626"`, the count at `+0x16`, then from `+0x30` entries `(key, offset, size)` for
  sprites, or keys only for palettes (32-byte BGR555 palettes in key order). Sprites are LZ77 (`0x10`).
- A sprite file: sections `(offset, size)`; section 0 starts with the offsets of the animation table and of the
  cell table. Animations: frame count, flags (`0x10000000`: mirrored), then `(cell | next << 16, length in 60 Hz
  frames)`; 0–7 stand facing 0 (north) to 7 clockwise, 8–15 walk (1–3 are 7–5 mirrored). Cells: OAM-like pieces
  `(x, y, attr0 | attr1 << 16, -, pixel offset)`, shape and size from the attributes, 4-bit pixels in rows (not
  8x8 tiles), colour 0 transparent. Head and body share the animation numbers; the head is drawn over the body.

In the swap hook (`host.cpp`), a remote player whose look loads gets, instead of a copy of the leader's frame, a
32x32 picture rendered from its own sheets (`Ie1CharacterSprite::render`, stored with `gpu3d_host_texture_add`
under the key look/animation/frame, so each picture is made once): it goes on the polygons of the leader's first
layer (the sprite and its shadow), and a transparent picture on the second layer, with the leader's texture
coordinates turned the right way round (the pictures are drawn already mirrored). Position, depth, shadow, culling
and widescreen are the leader's billboard's, as before. Running plays the walk cycle 1.5 times faster. A look that
does not load (another build, a mod that changes the files) falls back to the leader's frames; the log says so once.

Verified on `YEEF` (headless, `NTR_ONLINE_GHOST_TEST=1 NTR_ONLINE_GHOST_LOOK=10|13|30`): Axel, Nelly and Jude walk
around Mark on the shopping street with their own sprites, shadows and facings, hidden behind the NPCs in front of
them. Unit test `test_online_looks` (`tools/tests/cpp/ie1_online_hooks_test.cpp`) uses made-up files; with
`IE1_EXTRACT_FILES=<dump>/files` it also loads Axel from a real dump (development only, never in CI).

IE2 builds its field characters the same way (same files, records and keys), so looks and avatars are drawn
on IE2 too, from IE2's own files: [`IE2-HOOKS.md`](IE2-HOOKS.md) section 6.

A player can also build a character part by part (head, outfit, colours): see [`IE1-AVATAR.md`](IE1-AVATAR.md).
The avatar is drawn instead of the look when the local cartridge has its parts. The local player sees themself as
the others do: with their avatar, else with the look `welcome` gave.
