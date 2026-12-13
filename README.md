# 8bit-ports

Classic software ported to run natively on other 8-bit machines. Each port
puts the original program’s behavior in readable C and gives each target
its own graphics, sound, input and timing code.

## Port progress

| Title | Current checkpoint | Inspect |
| --- | --- | --- |
| [Pac-Man](arcade/pacman/README.md) | Playable on desktop, Commander X16 and [Wildbits K2](arcade/pacman/k2/README.md). | [Source](arcade/pacman/pacman_arcade.c) · [K2 core check](arcade/pacman/tests/VERIFICATION.md#wildbits-k2-core-regression) |
| [Donkey Kong](arcade/dkong/README.md) | Playable on [Commander X16](arcade/dkong/x16/README.md), [desktop](arcade/dkong/preview/README.md) and [Wildbits K2](arcade/dkong/k2/README.md). All four boards, alternating two-player games and high-score entry. | [Source](arcade/dkong/dkong_arcade.c) · [Tests](arcade/dkong/tests/) · [K2 core check](arcade/dkong/tests/README.md) |
| [Donkey Kong Jr.](arcade/dkongjr/UNFINISHED.md) | Unfinished. On a prepared stage the player can walk, jump, land on fixed platforms and recover. Vines and enemies remain open. | [Source](arcade/dkongjr/dkongjr_arcade.c) · [Tests](arcade/dkongjr/tests/) |
| [Galaga](arcade/galaga/UNFINISHED.md) | Unfinished. [Commander X16](arcade/galaga/x16/README.md), [desktop](arcade/galaga/preview/README.md) and [Wildbits K2](arcade/galaga/k2/README.md) builds support alternating turns, capture and rescue, challenges, individual results and top-five initials. | [Source](arcade/galaga/galaga_arcade.c) · [Tests](arcade/galaga/tests/) |
| [Street Fighter](arcade/street_fighter/UNFINISHED.md) | Unfinished. The [SDL preview](arcade/street_fighter/README.md) advances from country selection through the matchup and round-one setup. Fighters and combat remain open. | [Source](arcade/street_fighter/street_fighter_arcade.c) · [Tests](arcade/street_fighter/README.md#reproduce-the-checks) |
| [Asteroids](arcade/asteroids/UNFINISHED.md) | Unfinished. [Wildbits K2](arcade/asteroids/k2/README.md), [Commander X16](arcade/asteroids/x16/README.md) and [desktop](arcade/asteroids/preview/README.md) builds start with zero credits. They support alternating turns with separate fields, saucer fire, hyperspace, six-piece ship explosions and initials for both players. | [Source](arcade/asteroids/asteroids_arcade.c) · [Tests](arcade/asteroids/README.md#checks) |
| [Space Invaders](arcade/space_invaders/UNFINISHED.md) | Unfinished. One-player builds for [Commander X16](arcade/space_invaders/x16/README.md), [Wildbits K2](arcade/space_invaders/k2/README.md) and [desktop](arcade/space_invaders/preview/README.md) with destructible shields, enemy shots, saucers and successive waves. | [Source](arcade/space_invaders/space_invaders_arcade.c) · [Tests](arcade/space_invaders/README.md#checks) |

## Pac-Man · Arcade to Commander X16

<p align="center">
  <img src="images/pacman-x16.png" width="640" alt="Pac-Man on the Commander X16. The player rounds the lower-left corner of the maze with 150 points.">
  <br>
  <em>The native X16 build running in the Commander X16 emulator.</em>
</p>

Insert a credit and play solo, or take turns with a second player. The port
includes the attract sequence, all three intermissions and the original
upward-targeting quirk for Pinky and Inky. The desktop, X16 and K2 builds share
[one C file](arcade/pacman/pacman_arcade.c) and run without an arcade ROM.

[Game guide](arcade/pacman/README.md) · [X16 hardware guide](arcade/pacman/X16.md) ·
[K2 guide](arcade/pacman/k2/README.md) · [Original routines](arcade/pacman/ARCADE.md) · [Accuracy and limits](arcade/pacman/README.md#arcade-quirks)

## Bind a target to an arcade core

The arcade sources use the operations they need from `<cc8b_hw.h>` and
`<cc8b_hw_output.h>`. Default builds keep their host and test interfaces.
Choose bindings for the target device independently of the CPU. Each source
supports the operations implemented at its current checkpoint.

| Core | Configurable operations |
| --- | --- |
| [Pac-Man](arcade/pacman/README.md#hardware-bindings) | Two players, system switches, tile/color readback, sprites and three sound voices |
| [Donkey Kong](arcade/dkong/README.md#hardware-bindings) | Two players, system switches, tiles, sprites and sound commands |
| [Donkey Kong Jr.](arcade/dkongjr/README.md#hardware-bindings) | Two players, coin switches, sparse status tiles, two sprite halves and sound commands |
| [Galaga](arcade/galaga/README.md#hardware-bindings) | Tile readback and writes, colors, sprite planes, score-card and bonus illustrations, sprite clear and sound commands |
| [Street Fighter](arcade/street_fighter/README.md#what-runs) | Pressure pads, coin switches, stick input, sound latch and FM command output |
| [Asteroids](arcade/asteroids/README.md#source-and-data) | Vector strokes or sprite poses, sine lookup, cabinet buttons and sound events |
| [Space Invaders](arcade/space_invaders/README.md#hardware-bindings) | Bitmap columns, individual pixels, shape data, cabinet buttons and sound events |

Keep the logical cell offset, sprite slot and control semantics of the
original. The target owns the physical layout. Check individual title notes
before overriding operations. A new binding still needs target-specific
timing, display, audio and input verification.

## Build a port

Start with [cc8b](https://github.com/benjcooley/cc8b) and clone this
repository into its `ports/` directory. Each checkout has its own Git history.
Run the remaining commands from `cc8b/`.

```sh
git clone https://github.com/benjcooley/cc8b.git
cd cc8b
git clone https://github.com/benjcooley/8bit-ports.git ports
```

### Play on a desktop

With Make, a C99 compiler and SDL2 installed, run

```sh
make -C ports/arcade/pacman run
```

### Play on the Commander X16

Install stable Rust, Make, Python 3 and the cc65 tools. Build the native program
with

```sh
make -C ports/arcade/pacman x16
```

Copy **`build/arcade-x16/single/PACMAN.PRG`** to the X16. This single file
includes graphics and sound. From BASIC, enter `LOAD "PACMAN.PRG",8,1`
and then `RUN`.

To try the same PRG in the [optional X16 emulator](https://github.com/benjcooley/cc8b/blob/main/tools/x16_compat/README.md),
run

```sh
make emulator
make -C ports/arcade/pacman x16-play
```

### Play on Wildbits K2

Build the Rust emulator and launch the native 65816 program from the cc8b
checkout. The [K2 guide](arcade/pacman/k2/README.md) also covers creating
a standalone PGZ and verifying its video and audio.

```sh
make cc8b k2emu
python3 -B ports/arcade/pacman/k2/run.py
```

## Controls

Press **5**, then **1** to start. For two players, insert two credits and
press **2**. Both players use the same controls on their turns.

| Action | Keyboard | X16 gamepad in port 1 |
| --- | --- | --- |
| Insert a credit | **5** | **Select** |
| Start one player | **1** | **Start** |
| Start two players | **2** | Use the keyboard |
| Move | **Arrow keys** or **WASD** | **D-pad** |
| Quit | **Esc** | Hold **Start + Select** for one second |

On the X16, quitting returns you to BASIC. On the desktop, **R** restarts
the attract sequence. On K2, **R** resets the cabinet and **I** toggles
invincibility. It starts turned off.

## Explore the code

Follow the [C core](arcade/pacman/pacman_arcade.c) through one frame,
then compare the [desktop adapter](arcade/pacman/host.c) with the
[X16 video](arcade/pacman/x16/VIDEO.md) and [audio](arcade/pacman/x16/AUDIO.md)
implementations. The [verification guide](arcade/pacman/tests/REFERENCE_PROVENANCE.md)
explains how to compare individual routines with a locally supplied reference.

The directory names identify the original machine. Arcade titles live in
`arcade/<title>/` and Commodore 64 originals go in `c64/<title>/`. Target
adapters live under the title, such as `arcade/pacman/x16/`.

Unfinished ports may be checked in with **UNFINISHED.md** in the title
folder. Keep the file current at each [tested checkpoint](AGENTS.md).
Add the title directory to [.gitignore](.gitignore) as an exception and
review the staged files. Leave ROM archives, generated listings and build
outputs local. Once the port is playable and verified, document the controls
and supported targets and remove the marker.
