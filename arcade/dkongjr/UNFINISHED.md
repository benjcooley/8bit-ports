# Donkey Kong Jr.

**A prepared turn can spawn, walk, reverse direction and launch a jump.
Flight and landing are still missing.**

In [the C source](dkongjr_arcade.c), start with a cleared player and a
prepared stage at phase 11. After the countdown, `dkjr_frame()` enters
phase 12 and handles movement on fixed ground. Call `dkjr_run_task()`
between interrupts to process scores, lives, bonus checks and idle work.
The reference stops at `$1983`, before the first enemy update. The driver
still supplies the initial stage and turn state.

## Next checkpoint

Continue the airborne path from `$1BB2` through `$4792` and `$239C`.
Verify the two fractional carries, gravity, side reversals and the
`$F8` fall boundary before connecting landing and vine collisions.
Takeoff currently sets velocity and pose while leaving the previous
sprite pair visible. Repeated calls in airborne state do not move it.

[The native runner](tests/native.rs) checks 22 additional **original-only**
cases in `flight_boundaries()`. They give the next C translation precise
inputs and stop addresses.

- Enter `$1BB2` at X/Y `$80/$90`, lift `$0148`, stage 1, zero fractions
  and flight tick zero. Stop at `$1C05` before the contact query. Horizontal
  velocities `$FF80/$0000/$0080` yield X `$7F80/$8000/$8080`. Y becomes
  `$8EC0` except when the horizontal high byte is zero and the selector
  at `$6A8A` is `$50..$53`. That path at `$58BD` produces `$8DD0`.
  Test both neighboring selectors too. Their gameplay meaning is still open.
- Trace `$553E → $2B1C → $4E21` next. The current tests inject its result
  at `$1C08` with A=1, Y=`$93`, pose `$8E`. B=0 clears the velocities
  and begins descent. B=1 lands at Y=`$90`, pose `$8F`, with effect 2
  held for three ticks. Recovery at `$1DA6` is four ticks, or one when
  `$6A8B` is set.
- With gameplay mode 3, Y=`$F8` and zero launch velocity, `$1BB2` reaches
  `$47BC` with phase 13 and a one-tick wait.

Other gaps include the following.

- The special stage-two path at `$4049`, moving platforms at `$49A9`,
  vine climbing, scripted controls and enemy updates are absent. The
  replay uses ordinary ground and disables scripted input.
- The palette blink and popup expiration are present. Starting a points
  display at `$5CF7` and the frozen enemy sequence at `$1E96` remain
  open. A pause holds movement. The exact role of the `$6A3A` sprite
  and the later grip checks still need confirmation in the full stage.
- Startup, tasks 3 through 5, stage progression, rendering and sound
  synthesis remain open. The prepared-turn replay excludes the rest
  of the interrupt after player movement. It does not establish a
  frame budget or test interrupt interleaving.
- The [timing comparison](README.md#matched-instruction-costs) measures
  movement and the shared sprite builder. Full interrupt, queue and
  scoring timing, unvisited paths and device bus ordering remain open.

## Verification

Run from the enclosing tools checkout with the local archive and release
tools. Add `--listings` to check both local disassemblies against all
24,576 program bytes.

```sh
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --cc clang --native
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --cc gcc-16
```

The host and each of five native builds passed 842,890 state and result
comparisons. The four walk-and-jump sequences cover 520 interrupts and
516 foreground polls with injected starting state. The native checks
replay individual snapshots. The replacement sprite binding checks all
65,536 pose and X pairs, movement, takeoff and a second prepared attempt.
The input domains and storage measurements are listed in the
[comparison notes](README.md#reproduce-the-comparison).
