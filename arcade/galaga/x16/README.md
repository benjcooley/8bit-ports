# Galaga on Commander X16

Press **5**, then **1** for one player. Press **5** twice, then **2** for
alternating turns. Both pilots use the same controls. The game starts in
attract mode with zero credits.

| Action | Keyboard | SNES pad on port 1 |
| --- | --- | --- |
| Credit | 5 or C | Select |
| Start one player | 1 or Return | Start |
| Start two players | 2 | X |
| Steer or select a letter | Left / Right or A / D | D-pad |
| Fire or accept a letter | Tap Space | B, Y or A |
| Reset and clear rankings | R | |
| Reset to BASIC | Esc | Hold Select and Start for one second |

## Build and play

Run from the cc8b checkout with this repository in `ports/`. Use Python 3,
Rust, ca65, ld65 and the optional X16 emulator. The build reads the local
`~/Downloads/galaga.zip`. To use another copy, pass the archive as the
first argument. The emulator loads a single native program.

```sh
python3 -B ports/arcade/galaga/x16/run.py
```

Use `--emulator` and `--rom` to select other installations. Playback was
checked with x16emu revision `15ebcbbf` plus the cc8b controls and eight
audio buffers. Use `--build-only` to write
`build/galaga-x16/release/GALAGA.PRG`. On a machine with the file on
drive 8, enter `LOAD "GALAGA.PRG",8` and then `RUN`. The PRG includes
the graphics, tables and audio data it needs.

## How it runs

The [adapter](adapter.c) builds the [portable C](../galaga_arcade.c)
and [sound sequencer](../sound.h) with cc8b. The [loader](../../../shared/x16/boot.s)
stages the compressed blocks in RAM banks 1 through 5. It expands 89,088
bytes into VERA and leaves 5,376 bytes of sound and message tables in
bank 8. The 34,576-byte PRG expands to 32,882 resident bytes, including
29,335 bytes of compiled code and 2,128 bytes of compiler constants.
The core uses 172 bytes of zero page. Startup clears the 3,644 bytes of
ordinary writable state separately.

The [video driver](video.s) centers the 224 × 288 image with the stars
behind 64 sprite slots and the character layer in front. One game tick
runs per X16 refresh, about 59.5 Hz. Line compares at 150 and 412 time
the two sound updates. The [audio driver](audio.s) uses one PSG oscillator
per melodic voice and a noise channel for fighter loss. A rest holds
oscillator phase at zero gain. Instrument shapes and the noise circuit
are approximations. The arcade refresh is slightly faster.

## Checks

Use a C compiler, SDL2 development files and Python with py65. The PRG
check also needs x16emu's `src/cpu` directory with generated tables.
Supply `--cpu /path/to/src/cpu` if the installed emulator is binary only.

```sh
game=ports/arcade/galaga/x16
python3 -B "$game/test_input.py"
python3 -B "$game/test_audio.py"
python3 -B "$game/test_video.py"
python3 -B "$game/test_prg.py"
```

The input tests cover 256 key codes, 4,096 pad states and 1,500 credit
cases. The sound tests cover 710 PSG updates and 8,749 sequencer ticks.
The video test checks 3,225,600 unscaled RGB444 pixels across 50 scenes.

The PRG replay boots with dirty RAM and runs the linked game with the
emulator CPU, synthetic input and modeled raster waits. It compares the
screen, session, rankings and both sound updates each tick to desktop C.
The solo run reaches stage 5 and records 20,260 points. The second run
alternates players. Across 12,560 solo and 7,520 two-player ticks the
peak was 128,816 of 134,400 clocks, including waits and a 12,000-clock
input allowance. A separate emulator run checked the title, start,
formation, controls, reset and return to BASIC. Physical scanout, timing
and sound still need verification. See [remaining work](../UNFINISHED.md).
