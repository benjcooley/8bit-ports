# Donkey Kong on Wildbits K2

The native 65816 build boots into the zero-credit attract sequence. Run
these commands from the cc8b checkout with Python 3, a C99 compiler, ca65,
ld65 and your local US set 1 archive at `~/Downloads/dkong.zip`.

```sh
make cc8b k2emu
python3 -B ports/arcade/dkong/k2/run.py
```

Pass a different archive path as the first argument. Use `--build` to
package the PGZ without launching. To replay the local build directly,
use the clockwise display rotation.

```sh
emulators/wildbitsk2-emu/target/release/k2emu build/dkong-k2/dkong-k2.pgz --rotate right
```

| Action | Keys |
| --- | --- |
| Insert a credit | 5 or C |
| Start | 1 or Enter for one player, 2 after two credits for alternating play |
| Move or climb | Arrow keys |
| Jump | Space |
| Reset the cabinet | R |

Both players use the same keys. The adapter calls the shared game core
once per refresh. DMA handles tile, sprite and stage clears. Two layers
let the foreground mask the edges of the rotated 224 by 256 playfield.

The 987,101-byte PGZ contains 27,520 bytes of cc8b game and adapter code.
It packages decoded graphics and audio derived locally from the desktop
sound model. Three independent channels mix the song, an effect and a
movement cue at 8,400 samples per second. The two PSGs act as a mono DAC.
A four-step sequence approximates the varying footfalls. Overlapping
effects on the same channel can replace one another.

## Verification

Install Pillow and SDL2 with `sdl2-config` for the display and sound checks.

```sh
python3 -B ports/arcade/dkong/k2/run.py --check
python3 -B ports/arcade/dkong/tests/run_k2.py
```

[The replay](check.py) compares the complete K2 picture at every refresh
against a host run drawing directly from the original graphics planes.
The first 1,420 ticks cover a coin, the introduction, walking and a jump.
The second 8,650 ticks include the demo, two coins, two-player play, a
warm reset and a new start. Five 25-tick sections of recorded K2 audio
are compared to desktop PCM with allowance for dispatch delay. The
[separate core check](../tests/README.md) runs without display hardware.

The K2 emulator passed these replays. Real hardware timing, audio balance
and a complete playthrough of the later boards on K2 remain unverified.
