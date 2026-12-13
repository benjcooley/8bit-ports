# Unfinished Asteroids arcade port

The latest checkpoint is a native one-player SDL preview with the original
vector outlines, player steering and thrust, shots, hyperspace, rock
fragmentation, collisions, packed decimal score, replacement ships,
subsequent waves and synthesized sound effects. Run and check it with the
[README commands](README.md#checks).

## Remaining work

- Translate saucer timing, movement, targeting, shots, sound and scoring.
  The current object arrays hold player shots and rocks only.
- Restore attract mode, board coin and start timing, the second player,
  end-of-game messages and high-score entry. The preview starts directly
  in play and accepts a simple credit and start after the last ship.
- Compare complete play sessions with the board, including respawn,
  collision ordering, hyperspace, wave timing and scoring. Five routines
  have direct instruction comparisons. Host and linked trace agreement
  elsewhere establishes compiler consistency only.
- Match the original vector timing, position rounding, intensity,
  fragment animation and ship explosion. The current ship explosion
  reuses the generic fragment calls. The preview adjusts HUD placement,
  uses a 60 Hz tick and approximates the analog sound circuits.
- Review the remaining code-size and timing gaps before committing to a
  retro target. The 65816 currently links without execution coverage.
  No X16 or other 8-bit display and audio adapter ships here.

The next milestone is an instruction-checked saucer encounter followed
by a deterministic full-wave replay with both friendly and hostile shots.
