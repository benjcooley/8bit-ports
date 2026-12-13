# Galaga · Unfinished

The [desktop](preview/README.md) and [Wildbits K2](k2/README.md) previews
start with zero credits and accept coins throughout the attract loop.
Play continues after challenge results with the same score and reserves.
Both builds show a moving starfield and play sound. Steering works during READY.
Fire opens after the heading clears. Bees, butterflies and escorted
bosses attack the fighter. The last few enemies can make repeated runs.
Enemy shots and collisions cost lives. Respawning preserves the surviving
formation, and a new credit can start another game after GAME OVER.
A tractor beam can carry the fighter to the back row. Destroying the
diving boss frees the captive. The two fighters then steer and fire
together until either one is hit.

## Next checkpoint

Implement alternating pilots, including the independent formations,
scores, reserves and any captive left with the first player's boss.

## Remaining work

- Compare the full capture and rescue sequence against the concurrent
  processors, especially interrupts while the beam closes, simultaneous
  hits, interrupted rescues and late-stage dive timing. The beam, spin,
  flight and collision tests exercise individual processor routines.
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

The [K2 replay](k2/README.md#check-every-screen) matched 21,034 desktop
frames. It covers the attract loop, a coin during a demo, warm restart,
three unattended fighter losses, another game, a capture, rescue and
paired fire, two formation clears,
the first challenge results and the opening of stage 4. The audio check
covers nine windows of mixed PCM.

Follow [the reproduction commands](README.md#reproduce-the-checks).
The current Clang checks include a second 4,288-frame scenario through
paired fire, loss of a single ship and the subsequent game over. The two
optimized native replays use the same control inputs. The desktop check
can clear both attacking formations without
injecting state. The separate three-frame shot test seeds both shot slots
to force the collision and fire press onto the same tick.

See [size and timing](README.md#size-and-timing) for the measured code,
data and CPU costs.
