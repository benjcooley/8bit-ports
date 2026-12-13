# Asteroids on Commander X16

This [preview](../UNFINISHED.md) starts on a silent moving field with zero credits.
One BASIC-loadable file contains the native game, graphics, input and sound.
The X16 needs no auxiliary files or banked RAM. Use VERA firmware 0.3.1
or newer for the default FX renderer. See the [VERA register reference](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2009%20-%20VERA%20Programmer%27s%20Reference.md).

## Build and play

Run from the cc8b checkout with this repository in `ports/`. Install Python 3,
a C99 host compiler, ca65 and ld65. The launcher builds the release cc8b
compiler with Cargo if it is missing. Supply your own `~/Downloads/asteroid.zip`
or pass the archive path as the first argument.

```sh
python3 ports/arcade/asteroids/x16/run.py --build-only
```

Copy `build/asteroids-x16/ASTEROIDS.PRG` to the root of the X16 SD card.
From BASIC, load it and run it.

```basic
LOAD "ASTEROIDS.PRG",8
RUN
```

To build and play in x16emu, omit `--build-only`. The launcher defaults to
`emulator/x16emu` and `emulator/rom.bin` in the tools checkout. Use
`--emulator PATH` and `--rom PATH` to select another installation.

| Action | Keyboard | SNES pad on port 1 |
| --- | --- | --- |
| Turn | Left / Right or A / D | Left / Right |
| Thrust | Up or W | Up or A |
| Fire once | Space | B |
| Hyperspace | H or either Shift | Y |
| Pause or resume | P | X |
| One player | Tap 5, then hold 1 or Return | Tap Select, release it, then hold Start |
| Two players | Tap 5 twice, then hold 2 | Use the keyboard for 2 |
| Clear scores and credits and return to attract mode | R | — |
| Return to BASIC by resetting the machine | Esc | Hold Select and Start for 60 polls |

Keep Start held until **PLAYER 1** appears. One coin takes just over
half a second to register. The first ship follows the banner about
two seconds later.

The last ship explodes while **GAME OVER** appears. A shot still in
flight delays that message because it can earn another ship. At the end,
qualifying scores open initials entry. Turn to pick each letter. Hold **H**
or pad **Y** for three ticks, then release to confirm the next letter.
After entry or timeout, the high scores and moving field alternate.
You can start another paid game during initials entry.

## Renderer choice

The default 19,619-byte build uses the
[VERA FX line helper](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2010%20-%20VERA%20FX%20Reference.md#line-draw-helper)
during startup. For softer edges or a VERA without FX, add
`--video shaded`. This produces a separate 33,478-byte
`build/asteroids-x16/shaded/ASTEROIDS.PRG`. The shaded version unpacks
20,717 bytes of run-length encoded art at startup. The two versions share
the same simulation, controls, sound, resolution and frame loop.

## How it fits

[The C simulation](../asteroids_arcade.c) handles movement, collisions,
randomness, scoring, waves and sound cues. cc8b links just
`asteroid_reset_state` and `asteroid_update` and their dependencies.
[The launcher](run.py) asks cc8b for the packed field offsets the adapter
needs. The target reads object slots directly.

At build time, [shapes.c](shapes.c) runs the desktop vector reader against
the archive's verified 2 KiB vector chip. It extracts the strokes and
expands the sine lookup to all 256 angles. This removes the 8 KiB vector
buffer and per-frame display-list construction from the X16. The build
never reads the arcade CPU program.

[graphics.py](graphics.py) shares mirrored contours. [fx.py](fx.py)
precomputes a starting address, axis increments, intensity, pixel count
and fixed-point slope for each stroke. The PRG stores 829 eight-byte
records and one terminator. Drawing into small sprite patterns uses
4, 8, 16 or 32 bytes per row. A 640×480 4-bit framebuffer alone would
need 153,600 bytes.

[video.s](video.s) sets FX_CTRL to `$05` with interrupts masked. For
each stroke the 65C02 sets the two address increments and writes the
slope, high byte last, starting the fractional phase at half a pixel.
Each write to DATA1 advances the major axis. VERA accumulates the slope
and adds the minor step on overflow. The CPU only writes the intensity,
decrements the count and branches. Four dim offset passes precede the
bright centers. A flag in the stroke record adds a brighter dot at acute
and right angles. The build checks the angle before rounding to sprite
pixels. After 29,900 pixel writes, the adapter disables FX,
restores address port zero and enables the display. Boot took about
204 ms in the CPU model, excluding the load and firmware calls.

At 640×480, VERA uses 120 patterns in 65,280 bytes of VRAM. The game
selects from 220 pose descriptors. Its 59 slots cover 35 objects,
five score digits, up to eleven life icons, two player label sprites
and six drifting ship fragments. The player banner reuses three of
the fragment slots. Initials and score pages reuse the same slots.
A second page appears only when more than five entries qualify.
A 472-byte buffer holds the next sprite list. Each vertical blank
publishes that list and starts one game tick.

[audio.s](audio.s) uses seven PSG voices for thrust, both shot sweeps, rock and ship
explosions, extra ships and the saucer. The siren updates pitch up to
eight times per frame while waiting for VSYNC. The sweep advances with
the frame clock even if a busy frame skips an intermediate pitch.
For the alternating beat, [thump.py](thump.py)
builds one filtered period and a short release per pitch. Each onset sends
636 signed bytes to the [VERA PCM FIFO](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2009%20-%20VERA%20Programmer%27s%20Reference.md#audio-data-formats).
Pause stops its clock and retains the unread samples. A gate cutoff empties
the FIFO. No streaming interrupt or sample buffer in main RAM is needed.

| Component | Bytes in the PRG |
| --- | ---: |
| Load address, BASIC entry and main loop | 241 |
| cc8b game code | 6,897 |
| Sine, aim, steering, radius and fragment tables | 292 |
| Video, input and sound code | 2,569 |
| FX strokes, glow offsets and sprite tables | 8,767 |
| Input and sound tables | 853 |
| **Total** | **19,619** |

The program loads at `$0801`. The last loaded byte is at `$54A1`.
Startup clears 1,109 bytes of ordinary BSS through `$58F6` and the hot game
state. cc8b uses `$40–$E3` for 45 bytes of hot state plus temporaries.
Video and input use `$22–$2B` and `$38–$3A`. No uninitialized arrays are
stored in the PRG.

## Checks

Run these after building. The input timing check needs the tested R48
KERNAL. The emulator check needs an x16emu build with MCP and WAV capture.
Replace `--compare-pixels --game-over` with `--display-only` on older MCP builds
without memory reads.

```sh
python3 -m venv build/asteroids/env
py=build/asteroids/env/bin/python
"$py" -m pip install py65 Pillow
x16=ports/arcade/asteroids/x16
"$py" "$x16/test_prg.py" --built
"$py" "$x16/test_input.py"
"$py" "$x16/test_input_timing.py"
"$py" "$x16/test_audio.py" --prg build/asteroids-x16/ASTEROIDS.PRG
"$py" "$x16/test_emulator.py" --compare-pixels --game-over
"$py" "$x16/test_prg.py" --video shaded
```

- The packaged PRG boots from dirty RAM in py65. Four input replays
  compare 7,826 snapshots including reset and restart with the desktop C
  game. All motion, scores, timers, random state and object slots agree.
  The desktop display cursor is excluded. The FX test checks every byte of all
  120 VRAM patterns. Both versions compare 132,281 visible
  sprite records against the rasterized shapes and check the transfer
  to VRAM. The second replay clears wave one with three ships and 2,080
  points. Six rocks enter on the next wave. The third replay checks three
  deaths, initials, the final score, silence, start held through credit
  insertion and restart when the coin pays. The fourth plays all six turns of a
  two-player game. A separate injected full table checks both pages
  and reset.
- Across the 7,822 simulated FX ticks, mean cost was 20,534 clocks and peak
  was 49,076 before firmware input. A separate injected frame forced all
  216 rock pairs through both axis tests with 51 visible sprites,
  starting the siren and a bass pulse together.
  It used 117,688 clocks. Adding 12,000 for polling gives 129,688 against
  a conservative 133,333 clocks at 8 MHz and 60 Hz. The shaded replay
  averaged 20,553 clocks, reached 49,026 and used 117,520 in the
  injected frame, all before firmware input. These are sampled
  costs. The serial input model assumes no clock stretching.
- Input tests cover all 256 key codes and 4,096 pad combinations. The audio
  tests exercise 1,152 cue combinations, gate durations, ramps and retriggers.
- The enhanced x16emu run checked automatic motion,
  turn, thrust, fire, hyperspace, credits, pause, restart, audio, counters
  and exit to BASIC. It reported zero overruns. WAV analysis measured
  about 81.5, 87.5 and 81.5 Hz after restart and checked gate length,
  spacing and sustained power. A paused
  opening frame matched the independent CPU and VRAM model at all 307,168
  compared pixels, excluding the emulator's 8×4 activity LED.
  A second accelerated boot starts a paid game and lets all three ships
  die without steering. It
  checks the initials timeout, score table, moving field, rejection of
  an uncredited start and the retained high score after 5 then 1.
  The legacy check covers the moving attract screen only. Captures stay under
  `build/asteroids-x16-verify/`.

Physical hardware is untested. Sprite shading and synthesized sound approximate
the vector monitor and analog circuits. See the [shared remaining
work](../UNFINISHED.md) for gameplay omissions and the
[board comparison](../README.md#board-comparison) for original instruction
coverage.
