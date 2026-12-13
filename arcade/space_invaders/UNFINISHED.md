# Space Invaders · Unfinished

The [desktop preview](preview/README.md) starts on a static score table
with zero credits. One player can start, clear a formation, continue to
the next wave and lose a game. Use the [checks](README.md#checks) to
repeat the arcade routine comparisons and host and compiler replays.

## Next checkpoint

Trace the original half-screen object dispatcher and the three enemy
shot handlers. Compare release order, position, artwork, shield damage
and cannon hits while the saucer shares a slot with an enemy shot.

## Remaining work

- Restore attract animation, two-player turns, cabinet switch timing,
  service settings and the original end-of-game flow.
- Verify shot reloads, shield erosion, collision timing, respawn delays,
  later formations and bonus behavior against full interrupt traces.
  The current code approximates several of these rules.
- Measure the analog sound effects, overlay boundaries and display timing.
  The SDL synthesizer uses approximate tones and envelopes.
- Add a target-specific display and sound adapter. The linked 6502 and
  Z80 tests are headless. The 65816 build has link coverage only.
  Dedicated 8080 assembly and timing support remains open.
