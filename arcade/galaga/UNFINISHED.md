# Galaga · Unfinished

The [desktop](preview/README.md) and [Wildbits K2](k2/README.md) previews
start with zero credits and reach the stage 3 challenge results. Both
show a moving starfield and play sound. Steering works during READY.
Fire opens after the heading clears. Clearing a formation preserves
the fighter, reserves and score through the next stage heading.
Press **R** at the results to reset.

## Next checkpoint

After the last entry, main `$2A29..$2A3B` enables attack tasks 4 and 16.
Trace the first dive through `$1A86` and `$1B6B`, the motion processor's
path interpreter and the bomb task at `$1EAA`. Compare launch timing,
slot ownership, bomb motion and fighter contact with the original bytes.
Keep the existing 40-enemy entry and two-shot replay as regression tests.

## Remaining work

- Enemy attacks, bombs, fighter loss, respawn, capture and rescue. The
  hit routine handles some capture state, but the full sequence is absent.
- Stage 4 onward, including later challenge paths and mixed wave
  selection. The stream tests cover more stages than the motion
  interpreter can play.
- Alternating player turns, game over, rankings, the complete attract
  sequence and service mode. Both start choices currently play the first
  fighter only.
- Exact star generator patterns, concurrent sound command priority and
  physical K2 validation. K2 approximates the waveforms with square waves.
  The linked Z80 and 6502 programs are test builds.
- End-to-end comparison with the concurrent arcade CPUs. The current
  replay checks individual routines and uses a fixed frame order for
  shared state.

## Verify

The [K2 replay](k2/README.md#check-every-screen) matched 13,480 desktop
frames, including a warm restart, two keyboard-only clears and the first
challenge results. Its audio check covers five windows of mixed PCM.

Follow [the reproduction commands](README.md#reproduce-the-checks).
Clang and GCC 16 passed the reference and desktop checks. The Z80 and
6502 targets passed optimized, mapped-video and unoptimized debug-contract
replays. The desktop check can clear the settled formation without
injecting state. The separate three-frame shot test seeds both shot slots
to force the collision and fire press onto the same tick.

See [size and timing](README.md#size-and-timing) for the measured code,
data and CPU costs.
