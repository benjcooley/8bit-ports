# Donkey Kong

**The first barrel board reaches player spawn. Active play is still missing.**

Start with [the C source](dkong_arcade.c). Follow `dk_reset`, then `dk_frame`,
drain `dk_run_task` and call `dk_idle`. The translated code handles credits,
one- and two-player starts, scores, the opening climb and jumps, the height
screen and board setup. Phase 12 is the current stopping point.

The custom display bindings are exercised in [tests/test_hw.c](tests/test_hw.c).
The default 6502 and Z80 builds each ran 4,324 frames with 3,976 tile and
sprite snapshots against the original through spawn.

## Next checkpoint

Translate the first active-play update at `$197A`. Compare inputs, player
state and sprite positions at the first movement and jump against the local
reference. Collisions, subsequent stages, later turns, full attract mode,
display and sound still need work.

## Verification

From the enclosing tools checkout, run the [documented checks](README.md#build-and-check).
The first command works without reference files.

```sh
python3 -B ports/arcade/dkong/tests/run.py
python3 -B ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip --native
```

The host comparison passed 754,337 frames and 1,600 score cases.
Each native target passed 4,324 replay frames with 3,976 complete tile and
sprite comparisons. These tests cover the translated states through spawn.
