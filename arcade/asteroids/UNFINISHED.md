# Asteroids · Unfinished

The [desktop SDL](preview/README.md), [Commander X16](x16/README.md)
and [Wildbits K2](k2/README.md) builds start with zero credits. Tap **5**
once or twice and hold **1** or **2** until **PLAYER 1** appears. Share
the controls between players. Turn to choose an initial, then hold **H**
briefly and release it before the next letter. **R** clears the table.

## Verified play

- The [board comparisons](README.md#board-comparison) follow a cold
  two-player game from the coin switches through six turns, both sets of
  initials and a new paid game. Both fields and shared state also match
  a separate six-life run with a fixed seed. Hyperspace destinations and
  failure decisions match across all seeds and rock-count thresholds.
- All three builds show six moving ship fragments. The endpoint tests
  compare 7,050 lit strokes with the original vector program. A shot
  still in flight can save the final ship. At GAME OVER a surviving
  saucer stays on the field and falls silent.
- Both [X16 renderers](x16/README.md#checks) matched 7,826 snapshots,
  including a wave clear with all three ships. The enhanced emulator
  verified a paid restart and reported no frame overruns.
  The [K2 replay](k2/README.md#checks) matched 17,007 RGB frames and
  checked the enemy shot sweeps, both bass pitches and silence in attract.

## Remaining checks

- Compare longer multi-wave runs with the original program, especially
  simultaneous shots, a saucer at wave end and bonus ships late in play.
  Agreement between the compiled builds alone cannot establish these.
- Verify vector timing, rounding and brightness against a cabinet. The
  adapters adjust text placement and approximate the monitor and analog
  audio. The coin key models a valid switch release at the default price.
  Alternate pricing and cabinet diagnostics are outside this build.
- Test controllers, sound balance and refresh timing on physical X16
  and K2 systems. Check dense sprite scanlines on X16 and simultaneous
  key presses on K2. All target measurements so far used emulators.
