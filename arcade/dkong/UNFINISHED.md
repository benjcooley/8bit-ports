# Donkey Kong

**The first barrel board reaches player spawn. Active play is still missing.**

Start with [the C source](dkong_arcade.c). Follow `dk_reset`, then `dk_frame`,
drain `dk_run_task` and call `dk_idle`. The translated code handles credits,
one- and two-player starts, scores, the opening climb and jumps, the height
screen and board setup. Phase 12 is the current stopping point.

The custom display and audio bindings are exercised in [tests/test_hw.c](tests/test_hw.c).
The default 6502 and Z80 builds each ran 4,324 frames with 3,976 tile and
sprite snapshots against the original through spawn.

## Audio timing

Bind `EB_HW_AUDIO_COMMAND(id, value)` before including the C file. The
adapter receives each trigger as it happens. Keep repeated commands in
order, including those issued while draining the foreground task queue.

| Command | When the game sends it | Value |
| --- | --- | --- |
| `DK_AUDIO_COIN` | On a new coin press outside play, before the frame updates timers | Initial counter 3 |
| `DK_AUDIO_IMPACT` | On landing and each of the five bounces | Initial counter 3 |
| `DK_AUDIO_TUNE` | At the climb, end of the opening and height display | Tune 1, 15 or 2 |
| `DK_AUDIO_MUSIC` | At first board setup and each bonus display task with a zero tens digit | Music 8 or 3 |

Holding a coin input, polling a counter, decrementing a timer and clearing
state produce no commands. The counters run even without a binding. The
tests check these requests and their order. Sound synthesis and audible
timing remain unverified.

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
