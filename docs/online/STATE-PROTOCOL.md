# Online state protocol, `state.v1`

Roadmap 5.2, step D of the saves study. The server holds the player's game; the game sends what changes. This is the
wire format between the engine and `ie-recomp-server`. **Not live**: the engine speaks it
(section 8), the server's side is on its own branch, off by default. A server that does not announce `state.v1` gets
exactly what it gets today (the save file sent by the launcher).

It travels on the existing WebSocket (`/v1/online/ws`, [`IE1-PROTOCOL.md`](IE1-PROTOCOL.md)): JSON text frames with a
`type`, at most 16 KiB each. Numbers are whole numbers below 2^53. Hashes are SHA-256 in lower-case hexadecimal.
Unknown fields are ignored by both sides; an unknown `type` is only sent after the capability was agreed.

## 1. Words

| Word | Meaning |
|---|---|
| **session** | One stretch of play of one character, opened by the server (`session`, a UUID). It outlives the connection for `keep_secs` (server setting, 600 by default). |
| **batch** | A few changes of the *notebook* (money, friendship, items, players' XP, level and techniques), numbered by `seq`, 1, 2, 3... for ever for a character, never reused. |
| **full state** | The whole game at a calm moment: the text of an `.iesave` document ([`SAVE-FILES.md`](../modding/SAVE-FILES.md)), numbered by the server (`base`). |
| **pending batch** | A batch made after the story moved and before the next full state. It counts only once that full state is accepted. |
| **committed state** | The last accepted full state plus the batches confirmed after it that are not pending. |
| **snapshot** | The game's exact moment (the engine's savestate), kept on the player's PC. The server only knows its hash. |

## 2. Opening

`welcome` gains one field when the server speaks this protocol:

```json
{"type":"welcome", "...": "...", "state": {
  "version": 1, "session": "2f0c...", "new_session": true,
  "base": 57, "seq": 417, "pending_from": null,
  "keep_secs": 600, "batch_min_ms": 5000, "snapshot_min_ms": 20000,
  "resume": null }}
```

- `base`: the number of the last accepted full state, 0 when the character never played. `seq`: the last confirmed batch,
  0 when none. `pending_from`: the first pending batch, or null.
- `new_session` is false when the character's earlier session is still open.
- `resume`, only with an open session that has a usable snapshot: `{"seq":417,"hash":"...","kit":"...","closes_in_secs":412}`.

The game answers with **one** `state_open` before any other `state_*` message:

| `mode` | When | What the server does |
|---|---|---|
| `live` | The game never stopped: the connection dropped and came back. `session` is the one it plays. | Answers `state_opened`; unconfirmed batches follow. |
| `resume` | The player said **Yes** to « Your session is still open ». With `hash`, `seq`, `kit`. | Checks (section 5), then `state_opened` or `state_refused`. |
| `fresh` | The player said **No**, there is no snapshot, or a resume was refused. | Closes the earlier session, drops its pending batches, opens a new one, sends the committed state. |

```json
{"type":"state_open","mode":"resume","session":"2f0c...","seq":417,"hash":"9a1e...","kit":"ie1-fr 0.1.64 5f22c1"}
{"type":"state_opened","mode":"resume","session":"77b1...","base":57,"seq":417,
 "snapshot_key":"51c0...","resume_key":"e07a..."}
```

`snapshot_key` seals the snapshots of the session to use from now on. `resume_key`, only when a resume is accepted, opens
the snapshot that was just accepted (section 5). `live` is refused with `late` when its session is over: send `fresh`.

`fresh` is followed by the committed state (section 4) unless `base` is 0: then it is a new character. The game keeps its
loading card until it has everything. `state_opened` always gives the session to use from now on.

## 3. Batches (game to server)

```json
{"type":"state_batch","session":"77b1...","seq":418,"base":57,"pending":false,"play_frames":4063657,
 "changes":[
   {"money":-300,"why":"shop"},
   {"friendship":25,"why":"match"},
   {"item":12,"by":1,"why":"chest"},
   {"player":1,"xp":1506,"level":20,"why":"match"},
   {"player":1,"techniques":[31,44],"why":"level"}],
 "check":"5d11a0c2"}
```

- `money`, `friendship` and `item`/`by` are differences. `xp`, `level` and `techniques` are the new values. `player` is the
  game's number of the player (`uid`).
- `why`: `match`, `shop`, `chest`, `talk`, `level`, `event`, `trade`, `unknown`. A hint: the server never trusts it.
- At most one batch every `batch_min_ms`; the end of a match sends one at once. At most 200 changes; more: several
  batches, `check` being the notebook after each.
- `pending` is true once the story moved since the last full state the game **sent**. Every batch after a pending one waits
  with it, whatever it says, until a full state containing the story is accepted.
- A player the server does not know yet comes with a full state, never with a batch (`state_need`, `full`).
- An event item never comes in a batch that is not pending.

Answers:

```json
{"type":"state_ack","seq":418}
{"type":"state_need","from_seq":417}
{"type":"state_need","full":true,"reason":"check"}
{"type":"state_refused","what":"batch","seq":418,"reason":"impossible"}
```

- `state_ack` confirms every batch up to `seq`, and is sent **after** the database commit. A batch received twice is
  confirmed again and counts once. The game keeps unconfirmed batches on disk and sends them again, in order, after
  `state_opened`; a batch keeps its number and its content for ever.
- `state_need` with `from_seq`: some are not there, send from that number. With `full`: the sums differ (`check`) or the
  server wants one (`request`).
- `state_refused` for a batch: it and the later ones are void, and so are the pending ones. The server sends the committed
  state (section 4) and the game loads it. Everything the game sends before `state_loaded` is ignored.

### `check`

CRC-32 (IEEE, as zlib), eight hexadecimal digits, of these little-endian bytes, taken after the batch:

1. `u32` money, `u32` friendship;
2. for each item with a quantity above 0, by increasing number: `u16` number, `u8` quantity; then `u16` 0xFFFF;
3. for each recruited player, by increasing `uid`: `u16` uid, `u32` xp, `u8` level, `u8` number of techniques, then `u16`
   each, in the player's order.

## 4. Full states (both ways)

An `.iesave` document is about 25 KB of text: it goes in parts, each within the frame limit.

```json
{"type":"state_full","session":"77b1...","id":3,"seq":421,"reason":"story","part":0,"parts":3,
 "size":24817,"hash":"c0de...","text":"{\"format\":\"ie-recomp-save\",..."}
```

- `seq`: the last batch whose changes are already inside. `hash`: of the whole text. `reason`: `calm`, `story`, `match`,
  `quit`, `asked`, `new_character`; from the server: `open`, `refused`, `trade`.
- `text` is a slice of the document on a character boundary, at most 8000 bytes of UTF-8. Parts come in order; one
  document at a time in each direction; at most 1 MiB in all.
- The server checks the document as it checks a save today (it must rebuild a valid image) and the rules of the study's
  part 5, and answers `{"type":"state_full_ack","id":3,"base":58,"seq":421}`. The batches up to `seq`, pending or not, are
  then part of `base` 58. Refused: `{"type":"state_refused","what":"full","id":3,"reason":"story_back"}` and the
  committed state follows.
- The game sends one when the story moved and a calm moment comes, after a match, on quit at a calm moment, when asked,
  and at least every 5 minutes of play when something changed. Batches made after it name the new `base` only once it is
  confirmed; until then they keep the old one, which the server accepts.
- From the server, the same message without `session`. The game answers `{"type":"state_loaded","hash":"..."}`.

## 5. Quitting anywhere and coming back

In a dialogue, a scene or a match against the game, no full state can be taken: the player's exact moment is only in the
running game. The game keeps **one** snapshot per character on the player's PC, always replaced, never two.

**Making one**: on quit, when the connection drops, and every `snapshot_min_ms` at most while playing. First every change is
in a batch, then the snapshot is written to disk, then:

```json
{"type":"state_snapshot","session":"77b1...","seq":421,"hash":"9a1e...","kit":"ie1-fr 0.1.64 5f22c1"}
{"type":"state_snapshot_ack","seq":421,"hash":"9a1e..."}
```

The server keeps the latest one only, with the session. It confirms it only when `seq` is its own last batch. When the
connection is down, the game sends its batches, then `state_snapshot`, once it is back; if it was closed before that, the
server never heard of that snapshot and it cannot be used.

**Coming back** within `keep_secs` after the connection ended: `welcome` carries `resume`. If the file on this PC has that
hash, the game asks, on its loading card, *« Your session is still open. Go back to the exact moment you left? »*
**Yes** sends `state_open` with `resume`; **No** sends `fresh`. If the file is not there (another PC) or differs, it does
not ask and sends `fresh`.

The server accepts a resume only when **all** of this holds, in one transaction:

1. the session is this character's, still open, and within `keep_secs`;
2. `hash` and `kit` are those it recorded, and `kit` is still allowed to play;
3. `seq` equals both the recorded one and the last batch it confirmed. Anything confirmed after the snapshot, a
   trade included, makes it useless: that is what rules out going back in time and getting a reward twice;
4. the snapshot was not used. Accepting **uses it up**: it is erased, the session gets a new id, and the old id is refused
   from then on. Any batch or full state confirmed after a snapshot also erases it;
5. no more than 5 resumes in a row without a new confirmed batch or full state (server setting): the same moment cannot
   be replayed again and again for a better draw.

Pending batches stay pending after a resume: the scene goes on. After `fresh` they are dropped with the scene, which the
player plays again. Refusals: `{"type":"state_refused","what":"resume","reason":"late|used|seq|hash|kit|limit"}`; the game
says so in one line and sends `fresh`.

**On the PC.** The file is not a savestate a player can use: its own format and folder, bound to the character, session, `seq`
and kit, sealed with a key the server gives in `state_opened` (`"snapshot_key"`, 32 bytes in hexadecimal) and gives again
only in the `state_opened` that accepts the resume (`"resume_key"`; `"snapshot_key"` is then the new session's). The game never writes
that key to disk, erases the file once loaded, and the savestate menu never lists it. `hash` is that of the sealed file.

**In the launcher.** `GET /v1/online/characters` and the ticket carry `session`: null, or
`{"status":"connected|open|closing","closes_in_secs":412,"resumable":true}`. « No » may also be said there:
`DELETE /v1/online/characters/{id}/session` answers `closed`, or `closing` while the game is still leaving.

**Matches between players** are the server's: they are joined again as today (`match_reconnect`) while they run, and never
come from a snapshot. No snapshot is made during one; the last one before it is dropped when it starts.

## 6. When things go wrong

| Case | Result |
|---|---|
| The game crashes | Resume if nothing was confirmed since the last snapshot, else the committed state: at most 5 s of the notebook and the scene in progress. |
| The connection drops, the game runs on | Batches wait on disk; `live` within `keep_secs`. Later, the game stops with a message. |
| The kit was updated | The snapshot is refused (`kit`): committed state. |
| Two PCs | The second `state_open` (`fresh`) closes the first session; the first gets `session_replaced`, as today. |
| The server restarts | Nothing confirmed is lost. Sessions are in the database, and `keep_secs` starts again when it is back. |
| The committed state does not load | A clear message; never a new character over it. |

## 7. For the server

Limits: 1 `state_batch` a second (burst 200, for a game back after a cut), 1 `state_full` every 20 s (burst 3),
1 `state_snapshot` every 10 s (burst 3), refused with today's rate-limit error. Everything is per character, one writer at a time. The key of a snapshot is random for
each session and erased with it.

## 8. In the engine

| Where | What |
|---|---|
| `runtime/src/online_state.cpp` (`ntr/online_state.h`) | The conversation, without socket, window or game memory: notebook, batches, full states, resume, sealed file. Tests: `tools/tests/test_online_state.py`. |
| `runtime/src/online_session.cpp` | The game's memory (`runtime/game`), the two files, the host's requests. |
| `runtime/src/online_start.cpp` | The world opened from the server's state; also after a lost match or the credits (`fresh` again). |

- While the server announces `state`, the game's saves stay in memory (`card_keep_in_memory`): no `.sav` or `.iesave` is
  written and the launcher gets no signal. A full state is still made by the game's own save routine and leaves as our
  `.iesave` text.
- Beside the save, in `session/`: `<save>.changes` (what is not confirmed yet, removed when all is) and `<save>.moment`
  (the sealed snapshot, about 6 MB, removed once used or after « No »).
- The snapshot is the save on the card, then the engine's savestate, taken between two of the game's steps: every 20 s in a dialogue, a scene or a
  match, every 60 s on the free overworld, when the connection drops and on quit. `kit` holds the build's fingerprint: any
  other build refuses it.
- « The story moved » is a print of the chapter, the area, the 256 event variables, the event flags and the players met
  and joined. `NTR_LOG_ONLINE_STATE=1` logs which value moved.
- Without an answer within 15 s of the start, the game starts from the save on this PC, as today; the server's state
  replaces it when it comes.

Not done: no snapshot before a new character's first full state (leaving during the opening starts it again).
