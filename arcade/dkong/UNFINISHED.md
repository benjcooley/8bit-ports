# Donkey Kong

**The first girder board has an interactive desktop preview with music and effects.**

Run from the enclosing tools checkout with SDL2 and `~/Downloads/dkong.zip`.

```sh
python3 -B ports/arcade/dkong/preview/run.py --fast
```

The [preview](preview/README.md) handles input, graphics and audio.
[The portable core](dkong_arcade.c) handles cabinet startup, scores, the
opening, movement, barrels, oil ignition, fireballs, hammers, smash and
jump awards, collisions, death and single-player retries. The preview
stops at board clear or the last death. **R** restarts.

## Audio timing

Bind `EB_HW_AUDIO_COMMAND(id, value)` before including the C file. The
adapter receives each trigger as it happens. Keep repeated commands in
order, including those issued while draining the foreground task queue.

| Command | When the game sends it | Value |
| --- | --- | --- |
| `DK_AUDIO_COIN` | On a new coin press outside play, before the frame updates timers | Initial counter 3 |
| `DK_AUDIO_IMPACT` | Opening impacts, HELP poses, oil contact and player hits | Initial counter 3 |
| `DK_AUDIO_TUNE` | At the climb, end of opening, height display and smash | Tune 1, 15, 2 or 6 |
| `DK_AUDIO_MUSIC` | On board setup, low bonus, hammer swing and expiry | Music 8, 3, 4 or the saved selection |
| `DK_AUDIO_STEP`, `DK_AUDIO_JUMP`, `DK_AUDIO_FALL` | Footstep, takeoff and fatal fall | Initial counter 3 |
| `DK_AUDIO_REWARD` | Hammer pickup or award display | Initial counter 64 or 3 |
| `DK_AUDIO_DEATH` | Start of death spin | Initial counter 3 |

Holding a coin input, polling a counter, decrementing a timer and clearing
state produce no commands. The counters run even without a binding. The
tests check these requests and their order. The [desktop mixer](preview/README.md#audio)
plays the supplied music and samples. The analog effects and some note
timings are approximate.

## Next checkpoint

Continue the last-life branch at `$130A`, complete the other player's turn
and follow phase 22 through the award and next stage. Verify a full climb
against the cabinet program. Later boards, ranking, full attract play,
X16 sound and a bootable X16 build remain unfinished.

## Verification

[Run the reference and target checks](README.md#build-and-check) from the
enclosing tools checkout. The first command needs no archive.

```sh
python3 -B ports/arcade/dkong/tests/run.py
python3 -B ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip --native
python3 -B ports/arcade/dkong/preview/run.py --check
```

The host comparison covers 771,318 frames and 1,600 score cases. Each
linked processor replays 8,451 frames. The [size and timing table](README.md#size-and-frame-cost)
separates clock costs from instruction counts. The desktop renderer has
separate checks for the sprite layout, facing, hazards and both respawns.
