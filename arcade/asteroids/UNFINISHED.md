# Unfinished Asteroids arcade port

The one-player preview runs on [Commander X16](x16/README.md) and
[desktop SDL](preview/README.md). Both use the same vector outlines,
player steering and thrust, shots, hyperspace, rock fragmentation,
collisions, packed decimal score, replacement ships,
subsequent waves and synthesized sound effects. The single-file X16 build
matches the desktop simulation through a first-wave clear and the start
of wave two, plus a separate game through all three deaths, GAME OVER
and a credited restart. Run the [core checks](README.md#checks) and
[X16 checks](x16/README.md#checks) to reproduce the comparisons.

## Remaining work

- Translate saucer timing, movement, targeting, shots, sound and scoring.
  The current object arrays hold player shots and rocks only.
- Restore attract mode, board coin and start timing, the second player
  and high-score entry. The preview starts directly in play and holds
  the final score with INSERT COIN or PUSH START after the last ship.
- Compare complete play sessions with the board, including respawn,
  collision ordering, hyperspace, wave timing and scoring. Five routines
  plus the last-ship decisions and heartbeat have instruction comparisons.
  Host and linked trace agreement elsewhere establishes compiler
  consistency only.
- Match the original vector timing, position rounding, intensity,
  fragment animation and ship explosion. The current ship explosion
  reuses the generic fragment calls. The preview adjusts HUD placement,
  ticks at 60 Hz on SDL and once per VSYNC on X16. Both approximate the
  analog sound circuits. The X16 emulator recordings verify both bass
  frequencies, pulse spacing and sustained level over the four-tick gate.
- Verify keyboard, controller, audio and frame timing on a physical X16.
  Emulator runs with R48 and R49 firmware showed zero overruns. Check
  sprite density on busy scanlines and remeasure after adding saucers.
  The separate 65816 build currently links without execution coverage.

The next milestone is an instruction-checked saucer encounter followed
by a deterministic full-wave replay with both friendly and hostile shots.
