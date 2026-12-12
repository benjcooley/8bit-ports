# Native arcade Pac-Man

`pacman_arcade.c` runs the original coin/start flow, character introductions,
scripted attract sequence, automatic maze demo, one- or two-player games, and
all three original between-level intermissions.
Movement, ghosts, pellets, fruit, packed-BCD scoring, death, saved-maze restarts,
level progression and sound use translated arcade routines. The C file includes the artwork.
`host.c` provides SDL or headless video and PCM audio.

Generate the numeric listing, annotated listing and routine index alongside
the C file using [the local ROM workflow](https://github.com/benjcooley/cc8b/blob/main/docs/tools/ROM_MAPS.md).
On the X16, press **Esc** or hold **START + SELECT** for about a second on
the port 1 gamepad to quit to BASIC.

Follow [the setup instructions](../../README.md#build-a-port) first.
Run the commands below from the enclosing `cc8b/` directory.

```sh
make -C ports/arcade/pacman run
```

Press **5** to insert a coin, **1** to start one player, or **2** to start two
players after inserting two coins. Use arrows or WASD on each turn. **R** reboots
to attract mode; **Escape** quits. SDL2 and an ordinary C99 compiler are required
for the windowed runner. The earlier direct one-player entry remains available:

```sh
make -C ports/arcade/pacman run ARGS=--direct
make -C ports/arcade/pacman capture FRAMES=600
make -C ports/arcade/pacman core
```

The platform API is `arcade_boot()` and `arcade_frame(input0, input1)`.
`arcade_start_one_player()` bypasses the front end and holds GAME OVER until a
new direct start. Input ports retain their original active-low encoding. Call
one frame every 33/2000 seconds. Each frame preserves the clock/timed callback
order, fixed ghost entries, sprite/audio staging and queued steering latency.
The inactive player's maze, lives, level, release counters and difficulty are
saved independently; scores remain in fixed player slots.

Platforms override `ARCADE_VIDEO_*` and `ARCADE_COLOR_*`; the ordinary-C default
owns two 1 KiB display windows. Define `ARCADE_INCLUDE_ART` for original images
and palettes. Waveforms accompany the sound engine. Coin-counter, lockout,
start-lamp and screen-flip output bytes are canonical adapter outputs. The
cocktail renderer flips the tilemap; original sprite routines already transform
the actor registers. Default DIP byte C9 selects one coin per credit, three
lives, a 10,000-point bonus, normal difficulty and familiar character names.

Headless captures default to `build/arcade/arcade.ppm` and `arcade.wav`.
Override `CAPTURE`, `WAV`, or `ARGS`. The binary accepts `--direct`, `--frames`,
`--capture`, `--wav`, `--input`, `--input1`, and `--events`. Event files contain
ascending, zero-based `frame port0 port1` rows; port values are hexadecimal bytes
and stay active until the next event. SDL `--frames 0` runs until quit.
Audio advances the original waveform phases at 96 kHz and produces 48 kHz mono.
See [presentation evidence](tests/PRESENTATION.md) for captures and adapter tests.

## Build and verify

The game runs without the original ROM. Tests against original instructions
require a [local reference program](tests/REFERENCE_PROVENANCE.md). Install
the cc65 tools for native 6502 builds and both Clang and GCC for comparisons.

```sh
make -C ports/arcade/pacman 6502
make -C ports/arcade/pacman x16-budget
make -C ports/arcade/pacman check
make -C ports/arcade/pacman sanitize
make -C ports/arcade/pacman 6502-test
```

This produces a callable flat core, not an X16/C64 boot image. Original
intermissions run after levels 2, 5, 9, 13 and 17, including the giant Pac-Man,
torn costume and trailing cloth. Level 256's overflow display is an explicit
runtime fault. Board RAM/ROM self-tests and service mode are not implemented.
These boundaries mean this is **not yet a complete arcade replacement**.

The same source also compiles to native Z80 with our Rust compiler:

```sh
make -C ports/arcade/pacman z80
make -C ports/arcade/pacman z80-test
```

Pasmo is required for assembly. The flat core is `build/arcade-z80/arcade.bin`,
with assembly, symbols, a JSON memory/ABI manifest and a RAM initializer alongside.
It uses **21,191 CODE bytes**, 4,725 constant bytes and 2,801 BSS bytes. Three
native replays match GCC/Clang across 50,414 frames. This target still needs a
hardware adapter and further optimization: active frames average 41,263 Z80
T-states in the direct-play fixture. See the [Z80 target guide](https://github.com/benjcooley/cc8b/blob/main/docs/tools/Z80.md)
and [optimization measurements](https://github.com/benjcooley/cc8b/blob/main/docs/internals/Z80_PRODUCT_BOUNDS.md).

## Arcade quirks

| Quirk | Current status |
| --- | --- |
| Pinky and Inky's upward-targeting overflow | Preserved. Packed-word projections are compared with the original Z80 instructions for every 16-bit player position in all four directions. |
| Ghost pass-through | The original tile-collision and frightened pixel-collision routines are translated and individually tested. The timing-dependent pass-through outcome still needs a complete original-frame regression. |
| Level-256 split screen | Not implemented. `arcade_fruit_row` reports a runtime fault at internal level 255; reproducing the original reads beyond the fruit table requires an explicit, verified data representation. |

Intentional byte/word wrapping remains part of the game semantics. Optimizer
contracts must not exclude those inputs or turn the quirks into undefined C
behavior. See `tests/test_arcade.c` for projection/collision oracle comparisons.

The game contains nine `/*@ prove(...); @*/` annotations, with eleven clauses
covering guarded table indices, loop bounds and masked shift amounts. cc8b
proves them even at O0; no unchecked assumptions are added. Release ROM/data
remain byte-for-byte identical with these annotations enabled. Defining
`ARCADE_DEBUG_CONTRACTS` additionally enables two queue-index `assert` annotations
that trap before an invalid slot access. Use `-DARCADE_DEBUG_CONTRACTS=1` with
cc8b; `--debug-contracts` controls assumption checks and does not set this define.
Ordinary GCC/Clang ignore the comments. The dedicated `arcade_contracts` compiler
test instruments a host-only copy, checks both host compilers against native
execution, and verifies proof rejection and debug traps on deliberate faults.
Debug trap/stack analysis currently declines outlining: the opt-in debug core
uses 28,826 CODE bytes and 2,802 BSS bytes, compared with release
26,472 CODE / 2,800 BSS. The release proof annotations have no binary cost.

## Commander X16

The Commander X16 port has a dedicated loader, banked state,
VERA tiles/sprites, PCM audio, keyboard/controller input and hardware timing.
Build and run it with `make -C ports/arcade/pacman x16-run`. The resulting
`build/arcade-x16/single/PACMAN.PRG` (32,805 bytes) includes all required
graphics and audio. See the [X16 guide](X16.md) for controls, memory use
and current hardware limits.

Run these commands from the enclosing `cc8b/` directory.

| Command | Purpose |
| --- | --- |
| `make -C ports/arcade/pacman x16-play` | Launch an existing PRG |
| `make -C ports/arcade/pacman x16-test` | Test the adapter and replay the native core in the X16 emulator |
| `make -C ports/arcade/pacman x16-smoke` | Record a boot and play session |
| `make -C ports/arcade/pacman 6502-size-test` | Replay the outlined 6502 core independently |

## Source organization

The game remains one directly compilable C file. Types, canonical state and
platform macros come first, followed by output storage, constant tables and
shared declarations. Related routines are grouped into coordinate helpers,
queues/timers, maze drawing, scoring, steering, player movement, fixed ghost
movement, lifecycle, sprites, sound, arcade front end and intermissions.
Frame dispatch and public entries follow; optional artwork is last. Original
address comments stay with their translated routines.

See the [routine map and behavior notes](ARCADE.md) for the original
addresses, data layout, scheduling and hardware boundaries.

## Provenance

The program reference is the original Pac-Man arcade release (Namco, 1980).
The [verification procedure](tests/REFERENCE_PROVENANCE.md) checks CRC32
and SHA-1 for each of the four 4 KiB banks before comparing any routine.
For a fresh checkout, supply a local archive or the mapped 16 KiB program.

```sh
PACMAN_ROM="$HOME/Downloads/pacman.zip" make -C ports/arcade/pacman test
```

Use the [ROM tools](https://github.com/benjcooley/cc8b/blob/main/docs/tools/ROM_MAPS.md) to generate
`pacman_arcade.raw.asm` and `pacman_arcade.asm` for navigation. Neither
listing is needed to play. The earlier transcription supplied no disassembler
attribution or license. The license of the separate desktop implementation
does not establish rights to the original game or its assets.
