# Unfinished Asteroids arcade port

The one-player preview runs on [Commander X16](x16/README.md) and
[desktop SDL](preview/README.md). Both use the same vector outlines,
player steering and thrust, shots, hyperspace, rock fragmentation,
collisions, packed decimal score, replacement ships, subsequent waves,
saucers and synthesized sound effects. The single-file X16 build
matches the desktop simulation through a first-wave clear and the start
of wave two. A separate replay covers all three deaths, GAME OVER,
initials entry, the high-score table and a credited restart. Run the
[core checks](README.md#checks) and [X16 checks](x16/README.md#checks)
to reproduce the comparisons.

## Remaining work

- Translate saucer targeting, hostile projectiles and the separate firing
  effect. Entry, flight, contacts, scoring and the two sirens work now.
- Restore the second player, board coin and start timing, and original
  attract text. The preview starts directly in play. GAME OVER leads to
  initials entry for qualifying scores, then alternates the score table
  and silent moving field. X16 shows five scores at a time. Both builds
  keep scores in RAM between credits and clear them on reset.
- Compare complete play sessions with the board, including respawn,
  collision ordering, hyperspace, wave timing and scoring. The [board checks](README.md#board-comparison)
  cover five routines, heartbeat timing, saucer behavior, end-of-game
  decisions and score entry.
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
  sprite density on busy scanlines and remeasure with enemy shots.
  The separate 65816 build currently links without execution coverage.

The next milestone is an instruction-checked enemy shot and a deterministic
full-wave replay with both friendly and hostile fire.
