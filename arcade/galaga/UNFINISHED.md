# Galaga · Unfinished

The [desktop](preview/README.md), [Commander X16](x16/README.md)
and [Wildbits K2](k2/README.md) versions
start with zero credits. Press **5** then **1** to play solo, or press
**5** twice then **2** to alternate turns. Each pilot keeps an independent
formation, score, reserves, stage, shot counters and captive. Capture
and rescue can produce a dual fighter. A pilot who loses one half keeps
playing. Both pilots receive statistics after their last ship. A top-five
score opens the initials editor. The rankings survive until reset.

## Next checkpoint

Compare a full two-player run against a trace from all three processors,
including a beam capture, a turn change, a rescue and the final rankings.

## Remaining work

- Compare full games against the concurrently running arcade processors.
  The current frame order is fixed. Particular gaps include simultaneous
  hits, interrupted rescues, the closing beam, demo timing and handoffs
  between pilots during an attack. The original CPU tests run individual
  routines with controlled inputs.
- Later stages use the difficulty-zero attack tables and deterministic
  draws for extra enemies. The arcade uses the CPU refresh register.
  The continuous input replay reaches stage 5. Subsequent stages have
  entry and motion tests. Longer games still need comparison.
- Service mode is missing. The shared controls assume an upright cabinet.
- Verify the star generator and remaining overlapping sound priorities
  beyond the [tested sequences](README.md#reproduce-the-checks). The
  adapters approximate fighter explosions with noise. K2 uses square
  waves for the music and effects.
- Check DMA stalls, scanout, keyboard input and audio timing on physical
  K2 hardware. Verify sprite timing and sound on a physical Commander X16.
  The Z80 build covers the core only.

## Verify

The [X16 PRG](x16/README.md#checks) matched desktop state over 20,080
ticks with 40,160 sound updates. Neither replay exceeded the modeled
frame budget. The sound chip approximates the original instruments.

The [K2 replays](k2/README.md#check-every-screen) matched 33,030 desktop
frames and checked eleven windows of mixed PCM. One run parks a captive,
changes players three times and finishes both games. Another buys one
credit, rescues a fighter, completes the first challenge, reaches stage 5,
scores 20,260 and enters initials using keyboard input alone.

The [host tests](README.md#reproduce-the-checks) compare the original
bank swap, formation scroll, statistics, initials and sound routines
separately. A seeded tie checks two qualifying pilots and a coin during
initials entry. A separate three-frame test seeds both shot slots to
force a collision and fire press on the same tick.

See [size and timing](README.md#size-and-timing) for measured code, data
and CPU costs.
