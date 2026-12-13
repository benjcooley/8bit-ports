# Asteroids on Wildbits K2

This [preview](../UNFINISHED.md) opens on a silent moving field with
zero credits. The native 65816 program, sprite patterns and sound driver
travel together in one PGZ.

## Play

From the cc8b checkout, build the compiler and the Rust K2 emulator.
Install Python 3, a C99 host compiler, ca65 and ld65. Supply your own
`~/Downloads/asteroid.zip` or pass the archive path to the launcher.
Only the vector chip is needed to build the game.

```sh
make cc8b k2emu
python3 ports/arcade/asteroids/k2/run.py
```

Use `--build` to produce `build/asteroids-k2/asteroids-k2.pgz` without
opening a window. To play an existing build, run this command.

```sh
emulators/wildbitsk2-emu/target/release/k2emu build/asteroids-k2/asteroids-k2.pgz
```

| Action | Keys |
| --- | --- |
| Turn | Left / Right or A / D |
| Thrust | Up or W |
| Fire | Space |
| Hyperspace | H or Shift |
| Pause or resume | P |
| Reset game and clear scores | R |
| One player | Tap 5, then hold 1 or Enter |
| Two players | Tap 5 twice, then hold 2 |

Keep Start held until **PLAYER 1** appears. Allow about half a second for
a coin to register and a further two seconds for the player banner.

On a qualifying score, turn to choose a letter. Hold H or Shift for
three ticks and release between letters. After entry or timeout, the
score table alternates with a silent moving field. To see the first
large saucer, leave the opening field untouched for about 8½ seconds.

## How it fits

[The adapter](adapter.c) calls the same C update routine as the X16 build
once per 60 Hz refresh. The build reads the vector outlines, applies the
X16 renderer's bright corners and reduces the result to 320 by 240.
VICKY draws the objects, digits and lettering with 16- and 32-pixel
sprites. Matching poses share a pattern. The guest runs without a
vector display list or an arcade CPU image.

The measured 89,633-byte PGZ contains 10,560 bytes of code, 1,218 bytes
of constants and 77,824 bytes for 217 sprite patterns, plus the loader and
segment headers. The linked program reserves 172 direct-page bytes
and 603 bytes of ordinary uninitialized storage.

[The sound driver](sound.c) uses the two PSGs. A periodic pulse produces
the two low heartbeat notes. The sirens and shot sweeps advance twice
per frame. A saucer shot borrows one of the two siren channels while
the other keeps playing. Thrust and breaking rocks share one noise
channel, with the louder effect taking priority.

## Checks

Install Pillow in the Python environment used for the replay.

```sh
python3 ports/arcade/asteroids/k2/run.py --check
```

[The replay](check.py) sends PS/2 input to the release K2 emulator and
compares all 17,007 RGB frames with images constructed from a host C
trace. It tests steering, firing, alternate keys, pause and resume,
reset, saucers, a wave clear at 2,080 points, ship breakup, loss of all ships, score
entry for both players, six alternating turns, a credited restart and
the timeout to attract mode. The WAV checks cover silence on boot,
pause and attract, the falling sweep across six saucer shots, and the
81.95 and 87.73 Hz heartbeat notes.

The expected images share the generated patterns with the guest.
This checks placement and timing against the C simulation. The
[board comparisons](../README.md#board-comparison) cover the translated
routines separately. Physical K2 timing and sound remain unverified.
