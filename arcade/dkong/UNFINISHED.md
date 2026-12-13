# Donkey Kong

**The desktop preview plays all four boards. The [Commander X16 build](x16/README.md)
boots from a single PRG with keyboard input, a gamepad binding and sound.**

Run from the enclosing tools checkout with SDL2 and `~/Downloads/dkong.zip`.

```sh
python3 -B ports/arcade/dkong/preview/run.py --fast
```

The [preview](preview/README.md) handles input, graphics and audio.
[The portable core](dkong_arcade.c) handles cabinet startup, scores, the
opening, movement, barrels, oil ignition, fireballs, hammers, smash and
jump awards, lifts, springs, conveyor belts, pies, retracting ladders,
collisions, death and single-player retries. The board exits include the
bonus award, animation and next height card. The preview stops after the
last death. **R** restarts. Press **I** for practice mode or **A** to
return to attract mode.

## Audio timing

Bind `EB_HW_AUDIO_COMMAND(id, value)` before including the C file. The
adapter receives each trigger as it happens. Keep repeated commands in
order, including those issued while draining the foreground task queue.

| Command | When the game sends it | Value |
| --- | --- | --- |
| `DK_AUDIO_COIN` | On a new coin press outside play or a spring rebound | Initial counter 3 |
| `DK_AUDIO_IMPACT` | Opening impacts, HELP poses, oil contact and player hits | Initial counter 3 |
| `DK_AUDIO_TUNE` | Opening, height display, smash, rivets and board exits | Tune 1, 2, 5, 6, 7, 12, 13, 14 or 15 |
| `DK_AUDIO_MUSIC` | On board setup, low bonus, hammer swing and expiry | Music 8 through 11, 3, 4 or the saved selection |
| `DK_AUDIO_STEP`, `DK_AUDIO_JUMP`, `DK_AUDIO_FALL` | Footstep, takeoff, fatal fall or spring drop | Initial counter 3 |
| `DK_AUDIO_REWARD` | Hammer pickup or award display | Initial counter 64 or 3 |
| `DK_AUDIO_DEATH` | Start of death spin | Initial counter 3 |

The footstep switch turns on one tick after `DK_AUDIO_STEP` and stays
on for three ticks. The walk oscillator keeps running between triggers.
Regular walking requests a step every 12 ticks, climbing up every 20
and climbing down every 16.

Holding a coin input, polling a counter, decrementing a timer and clearing
state produce no commands. The counters run even without a binding. The
tests check these requests and their order. The [desktop mixer](preview/README.md#audio)
plays the supplied music and samples. Timed reference checks cover the
five loops, silent elevator latch, rivets over music, the opening laugh and the complete heart
sequence. The analog mix, other duets and some track transitions still
need verification.

## Next checkpoint

Continue with the last-life branch at `$130A`, player handoff and
high-score entry. The X16 build still needs a full playthrough on the
target, physical hardware checks and further audio comparisons.

## Verification

[Run the reference and target checks](README.md#build-and-check) from the
enclosing tools checkout. The first command needs no archive.

```sh
python3 -B ports/arcade/dkong/tests/run.py
python3 -B ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip --native
python3 -B ports/arcade/dkong/preview/run.py --check
```

The host comparison covers 1,377,352 frames and 1,600 score cases. Each
linked processor replays 30,049 frames. The [size and timing table](README.md#size-and-frame-cost)
separates clock costs from instruction counts. The desktop renderer has
separate checks for the sprite layout, facing, hazards and both respawns.
