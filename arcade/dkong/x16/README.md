# Donkey Kong for Commander X16

Run from the enclosing cc8b checkout. The default command builds one PRG
and opens it in the local X16 emulator. Add `--build-only` to skip launch.

```sh
python3 -B ports/arcade/dkong/x16/run.py
```

The build needs Python 3, a host C99 compiler, ca65, ld65 and the release
cc8b compiler. If cc8b is missing, the script builds it with Cargo.
Supply your own US set 1 archive as a positional argument or place it at
`~/Downloads/dkong.zip`. The builder checks the graphics, palette and sound
chips and converts their data. The [game rules](../dkong_arcade.c) compile
to native 6502 code. The PRG contains no arcade executable or interpreter.

To run separately, copy **`build/dkong-x16/release/DKONG.PRG`** to the X16,
load it in BASIC and type `RUN`. All assets are inside the PRG.

| Action | Keyboard | SNES pad in port 1 |
| --- | --- | --- |
| Coin | 5 or C | Select |
| Start one player | 1 or Enter | Start |
| Walk or climb | Arrows | D-pad |
| Jump | Space | A, B or Y |
| Restart at zero credits | R | |
| Return to BASIC | Esc | Hold Select and Start for one second |

The game starts in attract mode with zero credits. Invincibility is off.
After the last life, press **R** to restart. The full game-over sequence,
high-score entry and two-player handoff are still in progress.

For practice, run the following command and press **5**, then **1**.

```sh
python3 -B ports/arcade/dkong/x16/run.py --invincible
```

This builds a separate `build/dkong-x16/practice/release/DKONG.PRG`.
Invincibility applies only during play and stays on after **R**. The
attract sequence runs normally. Run without the flag to play with
ordinary lives again.

## How the package works

[The loader](boot.s) stages the compressed blocks in banked RAM starting
at bank 1. It expands the artwork into fixed RAM, copies it into VERA,
then expands the resident program over the same temporary buffer.
The bank window returns to bank 0 before the first KERNAL input call.
The 37,683-byte build uses the following layout.

| Region | Use |
| --- | --- |
| CPU `$22–$3F` | Adapter scratch, shared with the loader at boot |
| CPU `$40–$D3` | cc8b temporaries and static call frames |
| CPU `$0801–$09FF` | BASIC stub and loader |
| CPU `$0A00–$9485` | 35,462 bytes of resident code and constants |
| CPU `$9486–$9DF8` | 2,419 bytes of zero-initialized state |
| VERA `$00000–$05FFF` | Characters, sprites, tile map and palette banks |
| VERA `$1F9C0–$1FFFF` | PSG, active palette and sprite registers |

[The driver](main.s) polls VSYNC with interrupts masked and takes one
snapshot of the keyboard and gamepad per update. It runs the portable core,
drains its task queue and accounts for the same foreground passes as the
desktop preview. On each refresh [video.s](video.s) translates the rotated
tile and sprite buffers into a centered 224 × 256 field with VERA scaling.
The board redraw can span two refreshes. A pending VSYNC is serviced
immediately during the spawn countdown.

[The sound driver](audio.s) uses six PSG channels with short volume ramps
at note boundaries. The impact sound uses a low, irregular triangle.
[The walking sound](pcm.py) comes from the desktop analog circuit model.
The builder renders four footfalls, filters them and converts them to
signed mono samples at 12,207 Hz. The PCM FIFO plays each attack and
release. The four samples repeat in order, so long walks differ from
the continuously running desktop oscillators.

The builder uses the [desktop mixer](../preview/audio.h) to decode the
`$FE` call from the supplied sound bank. The opening and broken-heart
sequences share one 3,328-byte sample at 6,103.5 Hz. Each sequence keeps
its own spacing, rounded to the nearest frame. The first ten frames of
each call are quiet. The [PCM driver](pcm.s) loads the entire call in
one pass. Music and other analog effects remain approximations.

## Checks

With py65 1.2.0 installed, run the following checks. The pixel comparison
also needs SDL2 with `sdl2-config`.

```sh
for test in input audio video prg; do
    python3 -B "ports/arcade/dkong/x16/test_${test}.py"
done
python3 -B ports/arcade/dkong/x16/test_prg.py --invincible
```

The input test stubs the KERNAL calls. The sound test checks the PSG
ramps, footfall uploads, both call sequences, the 47 Hz peak and restart
during a call. The display test compares 30 full frames against
the desktop renderer at RGB444 precision. The package test executes the
actual decompressor, checks both expanded blocks and compares 1,270
snapshots of the game, actors, tiles and sprites against C through the
first ladder climb. It supplies the two input bytes after device polling.
It then expires the bonus timer to check that only practice survives.
The measured peak after input was 59,357 cycles in active play and
212,698 cycles for the initial board draw.

A separate emulator run with R48 firmware verified the credit prompt,
opening, first board, walking, jumping, restart, another start and exit
to BASIC. Physical X16 hardware and a physical gamepad remain untested.
