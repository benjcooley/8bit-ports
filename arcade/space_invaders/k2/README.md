# Space Invaders on Wildbits K2

This [one-player preview](../UNFINISHED.md) opens on the score table with
zero credits. Press **5**, then **1** or **Enter** to play. Move with
**Left / Right** or **A / D**. Tap **Space** for each shot. A new shot
requires the previous one to clear. **P** pauses or resumes and **R**
returns to the title with zero credits and clears the high score. Close
the emulator window to quit.

## Play

Use the cc8b directory with the ports checkout at `ports/`. Install Python 3,
Rust, ca65, ld65, a C99 compiler and SDL2 development files with
`sdl2-config`. Supply your verified `~/Downloads/invaders.zip` or
give its path as the launcher's first argument.

```sh
make cc8b k2emu
python3 -B ports/arcade/space_invaders/k2/run.py
```

Use `--build` to produce just the PGZ. The game owns the machine and uses the
emulator's cold loader. No K2 firmware or separate game data file is required
to play the built program.

```sh
emulators/wildbitsk2-emu/target/release/k2emu build/space-invaders-k2/space-invaders-k2.pgz --rotate right
```

## Display and sound

The [adapter](adapter.c) calls the [shared C game](../space_invaders_arcade.c)
once per 60 Hz refresh. The program reads PS/2 make and break sequences and
retains fast taps. The monitor rotates clockwise to show all 224 × 256
pixels. The [graphics converter](graphics.py) builds five 40 × 30 tile maps
for the title and game-over prompts with and without credit, plus the
playfield. Dynamic scores, reserve ships and credits use the active map.
A DMA transfer restores the four shields at the start of a wave. Hits update
only the damaged columns in writable tiles.

Up to 62 of VICKY's 64 sprites cover the formation, saucer, blast, bombs,
shot and cannon. The converter prepares several tints for a projectile
crossing a colored strip. This keeps the overlay fixed on the display as
the projectile travels.

The [build helper](effects.c) renders ten cues with the same
[synthesis routines](../preview/sound.h) used on the desktop. The
[packer](audio.py) filters and resamples them for the K2. No recordings
are needed. The four fleet notes keep their original pitches of 98, 87,
82 and 73 Hz, below the square-wave dividers' 109 Hz floor.

The [sound driver](sound.c) sends one-byte commands to seven independent
voices. Timer 0 runs the [mixer](mixer.s) at 7,875 samples per second,
including during sprite updates. The mixer combines the voices, then
sets two PSG attenuators to the nearest available output level. This
gives the fleet its triangle wave and lets a hit overlap a passing
saucer. The timer owns its playback positions. Cold start and warm
reset clear them before allowing interrupts.

The **102,867-byte PGZ** includes 5,240 bytes of compiled 65816 code,
56 bytes of compiler constants and 528 bytes for the mixer and startup.
The remaining bytes hold graphics, generated effects, tables, the cold
loader and segment headers. The compiled program uses 120 direct-page
bytes and 364 BSS bytes. The mixer reserves another 40 direct-page bytes
at `$18–$3F`. Tile maps and shields have separate writable storage.
Keep the PGZ and source archive local.

## Replay

Install Pillow 9.1 or newer, then run

```sh
python3 -B ports/arcade/space_invaders/k2/run.py --check
```

The [checker](check.py) runs the packaged PGZ with regular PS/2 inputs.
After the setup refresh it checks every byte of the rotated 480 × 640
RGB screen against the [desktop renderer](../preview/display.h), including
all margins. The [host reference](reference.c) exercises fast taps,
alternate controls, pause and reset, then plays two 4,096-tick runs. The
first clears a wave and reaches 1,330 points. The second loses all three
ships and returns to the score table. A fresh credit starts a new game.

All 8,286 screens matched. Clang and GCC 16 generated identical control
and sound cue streams. The WAV check verified silent boot and pause, plus
signal during 262 shots, 146 steps, three ship explosions, 79 hits and
one passing saucer. A separate replay compares each fleet pitch and a
shot with the desktop synthesis output, allowing one millisecond of
latency. It also fills the direct page and BSS with nonzero values before
boot and compares the entire audio track and final reset screen with a
clean run.

A separate CPU trace over the long replay averaged 48,293 active clocks
and peaked at 99,847 of 105,000 per refresh. This includes the timer
interrupts and excludes polling waits. No refresh overran.

These comparisons use the same gameplay C on both platforms. See the
[board checks](../README.md#checks) for the narrower original instruction
comparisons. The emulator samples video at frame end and completes DMA
synchronously. Physical K2 timing, scanout and audio remain unverified.
