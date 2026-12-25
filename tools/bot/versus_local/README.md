# Two real games against a local server

The scripts used on 2026-12-23 to try « Défier » (a match between two players) with two games on one Linux PC. They are
work notes, not a supported tool: paths at the top of each script (`S=…`, saves, ports, displays) must be adapted.

- `srv/server.sh` starts a local server, `srv/seedhi.py` makes its accounts and characters; never use the public server.
- `start.sh`, `win.sh`, `cap.sh`, `defy.sh`, `stop.sh`: two windows on two virtual screens, captures, the challenge.
- `duel.py N [options]`: one command for a whole match between two bots through the local server, on a chosen link (delay, jitter,
  losses, a cut), hurried or not, to the end, with the kicks of both sides compared and what the server recorded. Its options are at its top.
- `direct1.sh`, `direct2.sh`, `end.sh`, `endmix.sh`: the two games linked directly, without a server, to the end of a match.

What is proven and what is not: `docs/online/VERSUS.md`.
