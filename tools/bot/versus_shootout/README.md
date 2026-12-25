# Two-player shoot-out bench

Plays IE2's shoot-out between two copies of the game linked on one machine, with a chosen delay, jitter
and loss, and compares what each side counted. Used for `docs/online/VERSUS.md`, sections 3 and 6.

- `lab.py`: runs the pair and forces the shoot-out; `self.sh`: prepares two data folders (`IE_SAVES` = your own test saves).
- `quick.sh`: one build and one run; `matrix.sh`: many runs over delays; `cmp.py`, `goals.py`, `peek.py`, `ring.py`, `fld.py`: read the logs.
- `mesures.txt`: what was measured so far. Working files go to `/tmp/ie-work`.

State: the fix of commit 00677040 lost 0 of 40 kicks at delays of 3 to 12 frames, and 1 round with 12 frames of jitter
and no delay. 6217995a aims at that case and has only been compiled. Next: at least 300 kicks with it, first alone, then
with the count sent by the host, before any merge.
