# Asteroids on Commander X16

This [one-player preview](../UNFINISHED.md) starts in motion with three ships.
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
| Credit, then start after the last ship | 5, then 1 or Return | Select, then Start |
| Restart immediately | R | — |
| Return to BASIC by resetting the machine | Esc | Hold Select and Start for 60 polls |

The last ship explodes while **GAME OVER** appears. A shot still in
flight delays that message because it can earn another ship. At the end,
the field clears and the score stays visible. **5** changes **INSERT COIN**
to **PUSH START**. Press **1** to spend one credit and play again.

## Renderer choice

The default 13,322-byte build uses the
[VERA FX line helper](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2010%20-%20VERA%20FX%20Reference.md#line-draw-helper)
during startup. For softer edges or a VERA without FX, add
`--video shaded`. This produces a separate 23,124-byte
`build/asteroids-x16/shaded/ASTEROIDS.PRG`. The shaded version unpacks
15,330 bytes of run-length encoded art at startup. The two versions share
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
and fixed-point slope for each stroke. The PRG stores 665 eight-byte
records and one terminator. Drawing into small sprite patterns uses
4, 8, 16 or 32 bytes per row. A 640×480 4-bit framebuffer alone would
need 153,600 bytes.

[video.s](video.s) sets FX_CTRL to `$05` with interrupts masked. For
each stroke the 65C02 sets the two address increments and writes the
slope, high byte last, starting the fractional phase at half a pixel.
Each write to DATA1 advances the major axis. VERA accumulates the slope
and adds the minor step on overflow. The CPU only writes the intensity,
decrements the count and branches. Four dim offset passes precede the
bright centers. After 23,170 pixel writes, the adapter disables FX,
restores address port zero and enables the display. Boot took about
155 ms in the CPU model, excluding the load and firmware calls.

At 640×480, VERA uses 85 patterns in 54,336 bytes of VRAM. The game
selects from 183 pose descriptors and updates 32 object slots, five score
digits and up to eleven life icons. The end messages reuse six of the
vacant life slots, with four glyphs per sprite.
One tick runs per vertical blank. A 384-byte buffer holds the next complete
sprite list, which is copied to VERA at the start of the following blank.
[audio.s](audio.s) uses five PSG voices for thrust, fire, rock and ship
explosions and extra ships. For the alternating beat, [thump.py](thump.py)
builds one filtered period and a short release per pitch. Each onset sends
636 signed bytes to the [VERA PCM FIFO](https://github.com/X16Community/x16-docs/blob/master/X16%20Reference%20-%2009%20-%20VERA%20Programmer%27s%20Reference.md#audio-data-formats).
Pause stops its clock and retains the unread samples. A gate cutoff empties
the FIFO. No streaming interrupt or sample buffer in main RAM is needed.

| Component | Bytes in the PRG |
| --- | ---: |
| Load address, BASIC entry and main loop | 236 |
| cc8b game code | 3,549 |
| Sine and radius tables | 260 |
| Video, input and sound code | 1,694 |
| FX strokes, glow offsets and sprite tables | 7,048 |
| Input and sound tables | 535 |
| **Total** | **13,322** |

The program loads at `$0801`. The last loaded byte is at `$3C08`.
Startup clears 658 bytes of ordinary BSS through `$3E9A` and the hot game
state. cc8b uses `$40–$BF` for 23 bytes of hot state and its temporaries.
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

- The packaged PRG boots from dirty RAM in py65. Three input replays
  compare 3,082 snapshots including reset and restart with the desktop C
  game. All motion, scores, timers, random state and object slots agree.
  The desktop display cursor is excluded. The FX test checks every byte of all
  85 VRAM patterns. Both versions compare 46,554 visible
  sprite records against the rasterized shapes and check the transfer
  to VRAM. The second replay clears wave one with three ships and 2,080
  points. Six rocks enter on the next wave. The third replay checks three
  deaths, the final score, silence, start held through credit insertion and
  a fresh start.
- Across the 3,079 simulated FX ticks, mean cost was 20,389 clocks and peak
  was 47,600 before firmware input. A separate injected frame forced all
  135 collision pairs through both axis tests with 48 visible sprites.
  It used 108,171 clocks. Adding 12,000 for polling gives 120,171 against
  a conservative 133,333 clocks at 8 MHz and 60 Hz. These are sampled
  costs. The serial input model assumes no clock stretching.
- Input tests cover all 256 key codes and 4,096 pad combinations. The audio
  tests exercise 192 cue combinations, gate durations, ramps and retriggers.
- Full x16emu runs with R48 and R49 firmware checked automatic motion,
  turn, thrust, fire, hyperspace, credits, pause, restart, audio, counters
  and exit to BASIC. Both reported zero overruns. WAV analysis measured
  81.52, 87.51 and 81.52 Hz after restart and checked gate length,
  spacing and sustained power. A paused
  opening frame matched the independent CPU and VRAM model at all 307,168
  compared pixels, excluding the emulator's 8×4 activity LED.
  A second accelerated boot lets all three ships die with no input. It
  checks both prompts, a stationary field, rejection of an uncredited
  start and a fresh game after 5 then 1. The legacy check covers picture,
  motion and audio only. Captures stay under
  `build/asteroids-x16-verify/`.

Physical hardware is untested. Sprite shading and synthesized sound approximate
the vector monitor and analog circuits. See the [shared remaining
work](../UNFINISHED.md) for gameplay omissions and the
[board comparison](../README.md#board-comparison) for original instruction
coverage.
