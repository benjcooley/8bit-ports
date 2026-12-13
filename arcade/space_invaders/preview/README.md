# Native Space Invaders SDL preview

From the tools checkout with Python 3, a C99 compiler, SDL2 and
`sdl2-config`, run one of the following.

```sh
python3 ports/arcade/space_invaders/preview/run.py
python3 ports/arcade/space_invaders/preview/run.py /path/to/invaders.zip --mono
```

The default is `~/Downloads/invaders.zip`. The launcher verifies the four
8080 shooter chips, then passes only the 1,389 bytes at `$1A93..$1FFF`
to the native C executable. These contain the original labels, column
graphics, glyphs and game tables. The build stays under
`build/space-invaders-preview/`.

The [one-player preview](../UNFINISHED.md) opens on a static score table
with zero credits. Press **5** to add a credit, then **1** or **Return** to
play. Tap **Space** to fire. Move with **Left / Right** or **A / D**.
**P** pauses or resumes. **Esc** quits. The window title also lists the
controls.

The display uses the cabinet's upright 224 × 256 bitmap. The shape data
stores one column per byte, with the low bit at the bottom. The adapter
flips the Y axis once and tints the upper and lower strips. Use `--mono`
for white pixels throughout. The high score lasts for the current session.
The SDL loop advances 60 game ticks per second and latches quick key taps.
If SDL cannot open an audio device, the game continues silently. Sounds
are synthesized approximations.

## Reproduce the checks

```sh
python3 ports/arcade/space_invaders/preview/run.py --bmp build/space-invaders-preview/title.bmp
python3 ports/arcade/space_invaders/preview/run.py --check --bmp build/space-invaders-preview/play.bmp
python3 ports/arcade/space_invaders/tests/display.py
python3 ports/arcade/space_invaders/tests/audio.py
```

The first two commands capture the initial screen and the result of 600
scripted ticks, respectively. The display test checks all 256 column
patterns at 265 Y positions, boundary clipping, the initial four shields,
credit handling and HUD glyphs. It injects a score to test high-score
retention. SDL dummy drivers exercise key taps, movement, pause and quit.
Two identical scripted runs compare 20 screen snapshots by digest and the
last frame pixel by pixel. A third checks the monochrome silhouette.
These host checks measure repeatability. See the port status for remaining
board comparisons.
