# Galaga · Unfinished

The [desktop](preview/README.md) and [Wildbits K2](k2/README.md) previews
start with zero credits and reach the stage 3 challenge results. Both
show a moving starfield and play sound. Steering works during READY.
Fire opens after the heading clears. Bees, butterflies and escorted
bosses attack the fighter. The last five enemies can make repeated runs.
Enemy shots and collisions cost lives. Respawning preserves the surviving
formation, and a new credit can start another game after GAME OVER.
Press **R** at the challenge results to reset.

## Next checkpoint

Trace the boss capture decision at main `$1C15` and the beam, captive
and rescue tasks. Check the change of sprite ownership and the transition
to a dual fighter against the original processors. Keep the ordinary
boss team and loss replays as regressions.

## Remaining work

- Capture and rescue. Capture turns currently launch ordinary boss teams.
  Only a single fighter is playable. Enemy fire targets the upright ship.
- Stage 4 onward, including later challenge paths and mixed wave
  selection. The stream tests cover more stages than the motion
  interpreter can play.
- Alternating turns, the full post-game statistics and ranking sequence,
  the complete attract sequence and service mode. Both start choices
  currently play the first pilot only.
- Exact star generator patterns, concurrent sound command priority and
  physical K2 validation. Both adapters approximate the fighter explosion
  with noise. K2 approximates the other waveforms with square waves.
  The linked Z80 and 6502 programs are test builds.
- End-to-end comparison with the concurrent arcade CPUs. The current
  replay checks individual routines and uses a fixed frame order for
  shared state.

## Verify

The [K2 replay](k2/README.md#check-every-screen) matched 13,796 desktop
frames, including a warm restart, three unattended fighter losses, a
second game, two keyboard-only clears and the first challenge results. Its audio check covers five windows of mixed PCM.

Follow [the reproduction commands](README.md#reproduce-the-checks).
Clang and GCC 16 passed the reference and desktop checks. The Z80 and
6502 targets passed optimized, mapped-video and unoptimized debug-contract
replays. The desktop check can clear both attacking formations without
injecting state. The separate three-frame shot test seeds both shot slots
to force the collision and fire press onto the same tick.

See [size and timing](README.md#size-and-timing) for the measured code,
data and CPU costs.
