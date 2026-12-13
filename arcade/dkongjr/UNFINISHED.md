# Donkey Kong Jr.

**A prepared turn can spawn, walk, reverse, jump, land on a fixed
platform and recover. A complete game still needs stage and enemy logic.**

Start [the C source](dkongjr_arcade.c) with a cleared player and a prepared
stage at phase 11. Supply a 32 by 32 tile plane or a tile reader for the
floor probes. After the countdown, `dkjr_frame()` enters phase 12. Call
`dkjr_run_task()` between interrupts for scores, lives, bonuses and idle work.
The translated interrupt stops at `$1983`, before the first enemy update.

## Next checkpoint

Connect vine contact during a jump at `$4478`. The board tests two hand
positions, X ± 9 then X ± 1 according to facing, both at Y − 5. It aligns
the candidate column and searches `$6300` for 21 entries, or eight on stage
three. Check the vertical span at `$463A`, then the grip at `$44D2` and the
switch to climbing at `$454A`. Test both ends of the span and a second
matching column after a first miss. Continue with the climbing controls
at `$5897`.

The fixed-floor tests leave every vine, moving platform and enemy inactive.
The following paths still need original-instruction comparisons.

- `$29AF`, `$4E3E` and `$4A68` handle moving objects. The separate landing
  probe at `$1C08` with A = B = 1, Y = `$93`, pose `$8E` and `$6A8B` set
  confirms one recovery tick. Presently the C path handles four-tick
  fixed landings. The velocity correction at `$58BD` accepts the platform
  image sampled by `$4DE0`, but riding and launching from it remain open.
- The stage-two exception at `$4049`, side impacts on moving objects,
  scripted controls and the loss phase following `$47BC` remain open.
  The original uses phase 13 during play and 4 during demonstrations.
- The empty checks at flight ticks 19 and 20 exclude enemies and moving
  objects. Trace `$2954`, `$2853` and the points request at `$0FC2` before
  populating those tables. Popup expiration and the palette blink work.
  Starting the points display and the frozen enemy sequence still need work.
- Startup, tasks 3 through 5, stage progression, rendering, sound synthesis,
  interrupt interleaving and a complete frame budget remain open.

## Verification

Run from the enclosing tools checkout using the local archive and release
tools. Both listings reassemble to all 24,576 program bytes.

```sh
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --cc clang --native --listings
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --cc gcc-16
```

The C runner checks 842,890 state and result snapshots against the
original and records 71,648 additional flight snapshots for the Rust
Z80 runner to check. All five native builds pass all 914,538 snapshots.
Sixteen continuous jumps reach the floor on tick 42 and finish recovery
on tick 46. The hardware test repeats a complete jump with tile readback
and verifies the sprite writes. See the [measurements](README.md#matched-instruction-costs)
for the tested paths, timing and unimplemented searches.
