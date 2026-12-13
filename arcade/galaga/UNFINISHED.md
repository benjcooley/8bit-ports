# Galaga · Unfinished

The [desktop](preview/README.md) and [Wildbits K2](k2/README.md) previews
start with zero credits and accept coins throughout the attract loop.
Play continues after challenge results with the same score and reserves.
Both builds show a moving starfield and play sound. Steering works during READY.
Fire opens after the heading clears. Bees, butterflies and escorted
bosses attack the fighter. The last few enemies can make repeated runs.
Enemy shots and collisions cost lives. Respawning preserves the surviving
formation, and a new credit can start another game after GAME OVER.

## Next checkpoint

Trace the boss capture decision at main `$1C15` and the beam, captive
and rescue tasks. Check the change of sprite ownership and the transition
to a dual fighter against the original processors. Keep the ordinary
boss team and loss replays as regressions.

## Remaining work

- Capture and rescue. Capture turns currently launch ordinary boss teams.
  Only a single fighter is playable. Enemy fire targets the upright ship.
- Later stages use the difficulty-zero attack tables and deterministic
  draws for extra enemies. The arcade uses the CPU refresh register.
  The continuous input replay reaches stage 4. Subsequent stages have
  individual entry and motion tests. Longer gameplay still needs comparison.
- Alternating turns, post-game statistics, initials entry and service mode.
  Both starts currently play the first pilot only. The attract loop shows
  factory rankings. Demo motion and timing still need a full board trace.
- Exact star generator patterns, priorities for overlapping effects beyond
  the [tested sound sequences](README.md#reproduce-the-checks), and physical K2 validation.
  Both adapters approximate the fighter explosion
  with noise. K2 approximates the other waveforms with square waves.
  The linked Z80 and 6502 programs are test builds.
- End-to-end comparison with the concurrent arcade CPUs. The current
  replay checks individual routines and uses a fixed frame order for
  shared state.

## Verify

The [K2 replay](k2/README.md#check-every-screen) matched 20,490 desktop
frames. It covers the attract loop, a coin during a demo, warm restart,
three unattended fighter losses, another game, two formation clears,
the first challenge results and the opening of stage 4. The audio check
covers five windows of mixed PCM.

Follow [the reproduction commands](README.md#reproduce-the-checks).
Clang and GCC 16 passed the reference and desktop checks. The Z80 and
6502 targets passed optimized, mapped-video and unoptimized debug-contract
replays. The desktop check can clear both attacking formations without
injecting state. The separate three-frame shot test seeds both shot slots
to force the collision and fire press onto the same tick.

See [size and timing](README.md#size-and-timing) for the measured code,
data and CPU costs.
