# Galaga desktop preview

Play the opening wave from the [portable C source](../galaga_arcade.c).
You can steer and fire through five entry groups, hit enemies in flight
and clear all 40 enemies from the formation.

Run this from the enclosing cc8b checkout with Python 3, a C99 compiler,
SDL2 development files and `sdl2-config` on your path.

```sh
python3 -B ports/arcade/galaga/preview/run.py
```

The launcher looks for your copy of `~/Downloads/galaga.zip`. To use a
different path or compiler, pass the archive and `--cc`. The default
compiler is `$CC` or `cc`.

```sh
python3 -B ports/arcade/galaga/preview/run.py /path/to/galaga.zip --cc clang
```

## Controls

Start with zero credits. Press **5** then **1** for a solo game. Steering
works as soon as the fighter appears. When the heading clears, tap **Space**
once per shot. Two shots can be on screen at a time.

| Action | Keyboard | SDL controller |
| --- | --- | --- |
| Insert a credit | 5 or C | Back or Select |
| Start one player | 1 or Enter | Start |
| Start two players with two credits | 2 | Top face button (SDL Y, SNES X) |
| Steer | Left or Right | D-pad |
| Fire | Space | Bottom, left or right face button |
| Reset to zero credits | R | |
| Exit | Esc | |

**The preview ends at the first clear.** Once the last explosion or points
image disappears, the window title suggests **R** to reset. Both starts
reach the first fighter. Later stages, alternating turns, enemy attacks,
player deaths, audio and the starfield are [unfinished](../UNFINISHED.md).

## Display and timing

The launcher verifies the size, CRC and SHA-1 of seven chips. It passes
only the 539 message bytes at `$13F1–$160B`, three graphics banks and three
color PROMs to the preview. The C core runs the game logic.

The host schedules a tick every 16.5 ms, about 60.6 Hz. A long pause
discards excess backlog. Coin and start taps advance one switch per
tick so a quick coin and start sequence reaches the core as two distinct
credit changes. The preview ignores starts with insufficient credit.

The 224 × 288 upright display uses a rotated 28 × 36 tile grid. The score
and reserve rows occupy the two ends of tile RAM. Each frame begins by
drawing all 64 sprite slots from their positions before movement. The
core then advances one tick and the renderer paints the foreground tiles
over the sprites. This treats the two processors' sprite transfers as one
frame boundary. Lookup PROMs select transparent pens and colors. RGB
values use nominal resistor weights. See the
[board driver](https://github.com/mamedev/mame/blob/master/src/mame/namco/galaga.cpp)
for the chip order and display geometry.

## Checks

```sh
python3 -B ports/arcade/galaga/preview/run.py --check --cc clang
python3 -B ports/arcade/galaga/preview/run.py --check --cc gcc-16
```

These headless runs exercise all 1,008 visible cell addresses, 128 sprite
codes with 16 size and flip combinations, and clipping at each corner.
They verify live frame timing using the first score-card letter and two
moving shots. The 14 BMP captures under `build/galaga-preview/` show
the core state at each checkpoint, including updated sprite positions.

Scripted inputs check both starts, credits from 0 to 99, steering, fire
presses and shot reuse. One replay fires during entry and checks blasts
and scoring. Another waits for all five groups to settle, then clears
the 20 bees, 16 butterflies and four armored bosses. That clear takes
**44 hits for 2,880 points**. Controller tests exercise button mappings
without a physical gamepad.
