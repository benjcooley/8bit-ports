# Space Invaders · Unfinished

The [desktop](preview/README.md), [Commander X16](x16/README.md) and
[Wildbits K2](k2/README.md) builds start on a static score table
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
- Check both native adapters on physical machines. Verify the X16 overlay
  and K2 audio timing, sprite scanout and DMA stalls. The Z80 tests still
  cover only the core. Dedicated 8080 assembly and timing remain open.

## Verification

The [X16 PRG](x16/README.md#checks) matched the host game over 8,192
ticks and the renderer across 54 scenes. The [K2 PGZ](k2/README.md)
matched all pixels of 8,286 frames. Both replays exercised wave two
at 1,330 points, loss of all three ships, restart and sound output.
These checks compare the portable game and its adapters. The original
instruction comparisons cover a narrower set of routines.
