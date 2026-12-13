# Native Asteroids SDL preview

Run these commands from the tools checkout with Python 3, a C99 compiler,
SDL2 and `sdl2-config` on the path.

```sh
python3 ports/arcade/asteroids/preview/run.py
python3 ports/arcade/asteroids/preview/run.py /path/to/asteroid.zip
```

The default archive is `~/Downloads/asteroid.zip`. The launcher verifies the
size, CRC and SHA-256 of `035127-02.np3` and sends only those 2,048 bytes to
the executable. The C game builds display lists using the chip's vector
outlines, font and lookup tables. The program runs natively. Generated files
stay under `build/asteroids-vector/`.

The [unfinished preview](../UNFINISHED.md) starts on a silent field with zero credits.
Tap **5** once for one player or twice for two. Hold **1** or **2** until
**PLAYER 1** appears. The first ship follows about two seconds later.
Use `--paused` to wait on the first frame until you press **P**.
After **GAME OVER**, qualifying scores open initials entry. Turn to
choose a letter, hold **H** for three ticks to confirm and release it
before confirming the next. Without input this screen times out after
about a minute. The top ten scores and silent rock field then alternate.
A paid restart keeps the table.
**R** clears it.
The window title shows points, ships and credits. Sound effects are synthesized
approximations. Gameplay continues if the audio device cannot open.

| Keys | Action |
| --- | --- |
| Left / right or A / D | Turn |
| Up or W | Thrust |
| Space | Fire |
| H or either Shift | Hyperspace or confirm an initial |
| Tap 5, then hold 1 or Return | Start one player |
| Tap 5 twice, then hold 2 | Start alternating turns |
| P | Pause or resume |
| R | Clear scores and credits and return to attract mode |
| Esc | Close |

## Checks

```sh
python3 ports/arcade/asteroids/preview/run.py --check --bmp build/asteroids-vector/play.bmp
python3 ports/arcade/asteroids/tests/vector.py --archive ~/Downloads/asteroid.zip
```

The first command steps 300 frames through a paid start and the first
ship and shot, checks ten visible snapshots and saves the last frame. Using `--bmp` alone saves the first.
The test also repeats the script and compares the digest and final image,
then exercises taps, pause, reset and quit through dummy SDL video and audio.
The replay checks determinism. Original-board behavior requires separate
instruction and timing comparisons. Pass `--cc` to select the host compiler.

The static display tools work without any archive.

```sh
python3 ports/arcade/asteroids/preview/run.py --calibration
python3 ports/arcade/asteroids/preview/run.py --list /path/to/list.bin --bmp build/asteroids-vector/list.bmp
python3 ports/arcade/asteroids/tests/vector.py
```

A list contains 1 to 4,096 little-endian display words starting at word zero.
Unused words receive HALT. Invalid return-stack operations and lists that run
longer than 16,384 instructions report an error. The alignment chart exercises
all intensities, short and long spans, and line clipping. Static modes use a
linear gray scale. Gameplay adds a narrow glow and wider isolated points.
A separate one-bit mask marks joints with an included angle of 90° or
less, including the closing vertex. The phosphor pass adds a brighter
spot at those corners. Blank moves and stationary dots break the path.

## Beam interface

Include `vector.h` before the core to bind `AST_VECTOR_MOVE` and
`AST_VECTOR_DRAW`. Call `vector_clear()` before each list. Positions are
signed 16-bit coordinates measured from the lower left. A zero-intensity
move and an offscreen move both change the next line's starting point.
The default 1024 × 768 plane keeps the brightest overlapping four-bit sample
per pixel, top row first. This desktop buffer lives outside the game state.

Define `VECTOR_PLOT(column, row, intensity)` and `VECTOR_ERASE()` together
to replace storage. The plotter receives clipped coordinates from the upper
left. The standalone geometry test compares both bindings to an independent
rational line calculation on 781,456 cases each, plus full signed spans,
blanking, overlap and reset. An 8-bit display adapter still needs a measured
resolution, framebuffer and erase strategy.
