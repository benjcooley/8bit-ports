# Space Invaders on Commander X16

Insert a credit with **5**, then press **1** to play. The [one-player
game](../space_invaders_arcade.c) starts on a static score table and
returns to it after game over. Tap fire for each shot. The previous
shot has to clear before you can fire again.

| Action | Keyboard | SNES pad on port 1 |
| --- | --- | --- |
| Credit | 5 or C | Select |
| Start | 1 or Return | Start |
| Move | Left / Right or A / D | D-pad |
| Shoot | Space | B, Y or A |
| Pause or resume | P | |
| Reset to zero credits and clear the high score | R | |
| Reset to BASIC | Esc | Hold Select and Start for one second |

## Play

Run from the cc8b checkout with this repository under `ports/`. Use
Python 3, Rust, ca65, ld65 and the X16 emulator with its system ROM.

```sh
python3 -B ports/arcade/space_invaders/x16/run.py
```

The build verifies `~/Downloads/invaders.zip`. Pass an alternate archive
as the first argument. Use `--emulator` and `--rom` for alternate X16
installations. Use `--build-only` for the standalone
`build/space-invaders-x16/release/INVADERS.PRG`. Copy this file to
drive 8, enter `LOAD "INVADERS.PRG",8` and then `RUN`.

## Display and sound

The 6,019-byte PRG contains the native game, adapters, effects tables
and compressed graphics. The [loader](../../../shared/x16/boot.s)
uploads 16,896 bytes of maps, patterns and palettes into VERA RAM.
It then expands 5,534 bytes into ordinary RAM. The cc8b core contributes
3,117 code bytes and 32 constant bytes. The program clears 894 bytes of
ordinary writable state and 112 bytes of compiler zero page on startup.

The [display](video.s) centers the 224 × 256 playfield at 404 × 462.
The tile layer draws labels and scores. Up to 66 sprites draw the 55
aliens, saucer, shot, bombs, cannon, blast and four destructible shields.
The red and green bands stay fixed as objects move.

The [audio driver](audio.s) plays the fleet, shot, hit, explosion,
saucer and bonus effects on eight PSG channels. It samples the pitch and
volume curves once per X16 refresh, about 59.5 Hz. It approximates the
analog sounds with triangle waves and noise. Pause mutes all channels
and preserves the effect timers.

## Checks

The [video comparison](test_video.py) needs a C compiler, SDL2 and Python
with py65. The [packaged replay](test_prg.c) builds against x16emu's
CPU source and generated tables. Use `--cpu /path/to/src/cpu` if needed.

```sh
game=ports/arcade/space_invaders/x16
python3 -B "$game/test_video.py"
python3 -B "$game/test_prg.py"
```

The video check compared 3,096,576 unscaled RGB444 pixels with the
desktop across 54 scenes. The PRG check starts in dirty RAM, then uses
key transitions to reach wave two at 1,330 points. A second run uses
the pad to start and lets the player lose all three ships. Both runs
check every gameplay field, shield, bomb and PSG gate for 4,096 ticks.
Separate cases exercise the bonus and saucer explosion together, pause
and restart. Peak measured cost was 73,053 of 134,400 clocks including
a simulated 12,000-clock input allowance. An emulator run also confirmed
movement, a scoring hit, pause, reset and exit.

These comparisons use the portable C game as their reference. Physical
hardware and full arcade accuracy remain [open](../UNFINISHED.md).
