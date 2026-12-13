# Pac-Man on Wildbits K2

Run from the cc8b checkout with Python 3, a C99 compiler, ca65 and ld65.
The shared C source supplies all graphics and sound tables.

```sh
make cc8b k2emu
python3 -B ports/arcade/pacman/k2/run.py
```

Use `--build` to create the single PGZ without opening a window. To run
it again directly, rotate the display clockwise.

```sh
emulators/wildbitsk2-emu/target/release/k2emu build/pacman-k2/pacman-k2.pgz --rotate right
```

The cabinet starts with zero credits and invincibility off.

| Action | Keys |
| --- | --- |
| Insert a credit | 5 |
| Start | 1 for one player or 2 after two credits for two players |
| Move | Arrows or WASD, shared between players |
| Toggle invincibility | I |
| Reset to attract mode, keeping the practice setting | R |

## Video and audio

The 592,151-byte PGZ includes 26,104 bytes of compiled 65816 code and
a 159-byte interrupt mixer. The adapter keeps the original tile and
color values readable in an interleaved map. The build runs the game's
maze construction once to cache a background and derive 240 pellet
addresses. At runtime DMA restores that background, then the saved dots
and four energizers are applied. This keeps the redraw within one
refresh during the tested transitions.

The foreground rows cover sprites as they leave the playfield. The
sprite data includes reflected patterns and a second set of hardware
slots for wrapping. Timer 0 drives the three original waveforms with
24-bit phase accumulators at 10,500 samples per second. The two PSG
attenuators approximate a mono DAC.

## Verification

Install Pillow and NumPy for the replay check.

```sh
python3 -B ports/arcade/pacman/k2/run.py --check
python3 -B ports/arcade/pacman/tests/run_k2.py --cc clang
```

The [replay](check.py) compares every RGB pixel against the separate
desktop renderer for 1,700 single-player ticks, 3,800 two-player ticks
and 4,400 attract ticks. It checks coin and start inputs, both sets
of movement keys, practice toggles, warm reset and a player handoff.
Five spectral comparisons below 4 kHz check the captured K2 output
against the board waveforms and desktop voice registers. The
[core test](../tests/VERIFICATION.md#wildbits-k2-core-regression)
also checks internal game state and tile and color memory.

These are emulator results. Real hardware latency, analog audio and
a full sequence of level transitions still need testing.
