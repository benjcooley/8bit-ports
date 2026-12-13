# Galaga desktop preview

Play the [portable C version](../galaga_arcade.c) in SDL. Hit enemies in flight
or after they join the formation. Expect attack runs and aimed fire once
the formation has assembled. The last few enemies can make repeated dives.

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

After each challenge, wait about three seconds for the next stage.
In two-player mode, share the controls. Each pilot gets their own
formation, reserves and score. An ordinary loss passes the controls.
A capture lets you stay in play if you have a spare ship. Destroy the
captor during its next dive to rescue your fighter. The pair moves and
fires together.

After GAME OVER each pilot sees shot statistics. For a top-five score,
use steering to choose a letter, space or period and fire to accept it.
A coin or timeout accepts the remaining letters. After the last pilot
finishes, the score card, two demonstrations and the updated rankings
repeat. Press **5** at any point in that loop to insert another coin.
Reset restores the five factory entries.

## Display and timing

The launcher checks the size, CRC and SHA-1 of nine chips. It extracts
539 message bytes at `$13F1–$160B`, three graphics banks, three color PROMs,
notes from the sound processor and a waveform PROM. The C core runs
the game logic. SDL requests mono audio at 48 kHz. Its callback advances
the three voices once per 396 samples (8.25 ms) and saves the unused part
of each block for the next request. The music keeps time even when video
runs at 60 Hz or pauses. A reset discards any remaining samples.

Demo effects stay silent. Coins play a credit cue while the opening tune
continues to advance underneath it. A separate noise burst approximates
the loss of a fighter. If the audio device cannot open, the preview reports
the error and continues silently. Both display adapters approximate the
hardware star generator with the same pattern.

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

To check playback on the local audio device, run

```sh
python3 -B ports/arcade/galaga/tests/sound.py ~/Downloads/galaga.zip --cc clang --device
```

The test compares all 332,640 opening samples during two 110 ms video
stalls with a continuous reference. It checks the callback output before
device conversion and sends silence to the speakers. Omit `--device` to
run the sound CPU and buffer tests without opening an audio device.

To check the game and display, run

```sh
python3 -B ports/arcade/galaga/preview/run.py --check --cc clang
python3 -B ports/arcade/galaga/preview/run.py --check --cc gcc-16
```

These headless runs exercise all 1,008 visible cell addresses, 128 sprite
codes with 16 size and flip combinations, and clipping at each corner.
The mixer check requires both positive and negative samples for coin and
start, followed by silence on reset. The video tests verify timing using the first score-card letter and two
moving shots. The BMP captures under `build/galaga-preview/` show
the core state at each checkpoint, including updated sprite positions.

Scripted inputs check both starts, credits from 0 to 99, steering, fire
presses and shot reuse. One replay fires during entry and checks blasts
and scoring. Another waits until just before the first dive, lets a boss capture
a fighter, rescues it on a later dive and clears both formations with 88
hits for **10,000 points**.
The challenge replay checks 21 hits and 14,200 points, waits through the
results and reaches stage 5 at 19,580 points. It earns the extra ship,
finishes at 20,260 and enters `CB.`. A two-player replay parks a captive
during the second pilot’s turn and plays through both results screens.
A separate run buys a game during the second score-card demo after a complete loop.
Controller tests exercise button mappings without a physical gamepad.
