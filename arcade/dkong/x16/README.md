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
| Start two players with two credits | 2 | X |
| Walk or climb | Arrows | D-pad |
| Jump or confirm a letter | Space | A, B or Y |
| Restart at zero credits | R | |
| Return to BASIC | Esc | Hold Select and Start for one second |

The game starts in attract mode with zero credits and invincibility off.
Two players share the controls, alternating after each death. Each player
keeps their own score, lives and stage.

After GAME OVER, use **Left** and **Right** to choose letters and **Jump**
to confirm. **RUB** erases a letter and **END** finishes the entry. With
credits left, the game returns to the start prompt. Otherwise the attract
loop resumes. The top five scores and initials survive new games until
you reset with **R** or exit.

For practice, run the following command and press **5**, then **1**.

```sh
python3 -B ports/arcade/dkong/x16/run.py --invincible
```

This builds a separate `build/dkong-x16/practice/release/DKONG.PRG`.
Invincibility applies only during play and stays on after **R**. The
attract sequence runs normally. Run without the flag to play with
ordinary lives again.

## How the package works

[The packer](run.py) works backward through each block to find the
smallest stream of literals and LZ matches. [The loader](boot.s) can
stage the stream in banks 1 through 5. It expands each block at `$0A00`,
copying the artwork into VERA and the samples into bank 6 before unpacking
the resident program. The bank window returns to bank 0 before the first
KERNAL call. During play, each PCM upload saves and restores the RAM bank.
The 31,042-byte release uses the following layout.

| Region | Use |
| --- | --- |
| CPU `$22–$3F` | Adapter scratch, shared with the loader at boot |
| CPU `$40–$D3` | cc8b temporaries and static call frames |
| CPU `$0801–$09FF` | BASIC stub and loader |
| CPU `$0A00–$80CC` | 30,413 bytes of resident code and constants |
| CPU `$80CD–$8A71` | 2,469 bytes of zero-initialized state |
| Bank 6 `$A000–$BCFF` | 7,424 bytes of PCM samples |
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
actual decompressor, checks all three expanded blocks and compares 1,270
snapshots of the game, actors, tiles and sprites against C through the
first ladder climb. It supplies the two input bytes after device polling.
It then expires the bonus timer to check that only practice survives.
For the normal build it sets the last life and a 6,200-point score, then
checks GAME OVER, initial entry, the rankings and a new two-player start.
The [native replay](../README.md#reference-and-test-boundaries) also earns
a ranking through ordinary controls. Unpacking took 4,372,011 cycles.
The measured peak after input was 59,092 cycles in active play and
213,021 cycles for the initial board draw.

A separate emulator run with R48 firmware verified the credit prompt,
opening, first board, walking, jumping, restart, another start and exit
to BASIC. A two-credit emulator run reached PLAYER II and the second
opening after player one's death. Physical X16 hardware and a physical
gamepad remain untested.
