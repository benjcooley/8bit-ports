# Native arcade Pac-Man

`pacman_arcade.c` runs the original coin/start flow, character introductions,
scripted attract sequence, automatic maze demo, one- or two-player games, and
all three original between-level intermissions.
Movement, ghosts, pellets, fruit, packed-BCD scoring, death, saved-maze restarts,
level progression and sound use translated arcade routines. The C file includes the artwork.
`host.c` provides SDL or headless video and PCM audio.

On the X16, press **Esc** or hold **START + SELECT** for about a second on
the port 1 gamepad to quit to BASIC.

Follow [the setup instructions](../../README.md#build-a-port) first.
Run the commands below from the enclosing `cc8b/` directory.

```sh
make -C ports/arcade/pacman run
```

Press **5** to insert a coin, **1** to start one player, or **2** to start two
players after inserting two coins. Use arrows or WASD on each turn. **R** reboots
to attract mode and **Escape** quits. SDL2 and an ordinary C99 compiler are
required for the windowed runner. Use `--direct` to skip the coin prompt.

```sh
make -C ports/arcade/pacman run ARGS=--direct
make -C ports/arcade/pacman capture FRAMES=600
make -C ports/arcade/pacman core
```

## Play on Wildbits K2

The [K2 guide](k2/README.md) covers controls, packaging and the RGB and
audio replays. Run from the enclosing cc8b checkout.

```sh
python3 -B ports/arcade/pacman/k2/run.py
```

## Practice with invincibility

On desktop, press **I** to toggle invincibility. The window title shows
when it is on. **R** keeps the setting. To begin with invincibility enabled,
use the command for your platform.

```sh
make -C ports/arcade/pacman run INVINCIBLE=1
make -C ports/arcade/pacman x16-run INVINCIBLE=1
```

Both players can pass through dangerous ghosts and still eat blue ones.
The demo and intermissions run normally. The [X16 version](X16.md) selects
the rules at build time and keeps the practice PRG separate. Omit
`INVINCIBLE=1` to launch a normal game.

## Running the core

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
Override `CAPTURE`, `WAV`, or `ARGS`. The binary accepts `--direct`, `--invincible`, `--frames`,
`--capture`, `--wav`, `--input`, `--input1`, and `--events`. Event files contain
ascending, zero-based `frame port0 port1` rows; port values are hexadecimal bytes
and stay active until the next event. SDL `--frames 0` runs until quit.
Audio advances the original waveform phases at 96 kHz and produces 48 kHz mono.
See [presentation evidence](tests/PRESENTATION.md) for captures and adapter tests.

## Hardware bindings

Define only the bindings the target needs before the C source. The default
desktop and X16 builds keep their existing buffers. The [adapter test](tests/test_hw.c)
provides a working example and exercises all 16,384 combinations of the two
direction masks, five system switches and cabinet type.

- `EB_HW_ACTIONS(player)` and `EB_HW_SYSTEM()` enable
  `arcade_hw_frame(cocktail)`. Inputs are active high. A nonzero argument
  selects the cocktail cabinet. Use the raw `arcade_frame` for board traces.
- Tile and color operations take offsets 0 through 1,023. Supply read and
  write together for each plane. The movement rules read back palette tags.
  The older `ARCADE_*` hooks continue to take board addresses.
- `EB_HW_SPRITE_WRITE` gets six slots in final priority order, horizontal
  and vertical coordinate bytes, logical image with flip bits and palette.
  The adapter applies the screen origin, orientation and hardware encoding.
- `EB_HW_VOICE_WRITE` receives the previous tick's three voices in order.
  Waveforms range from 0 to 7. Pitch is a 20-bit phase increment per 96 kHz
  sample and volume ranges from 0 to 15. With a voice writer bound,
  `EB_HW_AUDIO_COMMIT()` publishes the three voices together after the last
  write. The built-in presentation bank is unchanged when unbound.

Run `python3 -B ports/arcade/pacman/tests/hw_budget.py` from the tools root
to measure the marginal cost of each binding on a flat 6502. The test uses
volatile output arrays and mapped tile/color windows. It excludes the X16
driver. Changing the order can affect shared code and placement.

## Build and verify

Use the [verification guide](tests/VERIFICATION.md) to reproduce the
original-instruction comparisons, host checks and linked CPU replays.
It describes what each check covers and how to locate the first mismatch.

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

The native Z80 core needs Pasmo and a hardware adapter to run on a board.
The flat image lives in `build/arcade-z80/arcade.bin` beside its assembly,
symbols, memory/ABI manifest and RAM initializer. See the
[Z80 target guide](https://github.com/benjcooley/cc8b/blob/main/docs/tools/Z80.md).

## Compare Z80 functions

Run `make -C ports/arcade/pacman z80-report` from the tools checkout.
Open `build/arcade-z80/z80-sizes.html` to sort by the largest differences
or filter by name and address. Expand a row for the linked function addresses,
body bytes and switch tables. The same directory contains `z80-functions.csv`
and `z80-sizes.csv`. To compare a previous build too, set `Z80_BEFORE` to
the absolute path of its saved `arcade.bin` with sibling `.lbl` and `.json` files.
For a sortable timing column, set `Z80_REPLAY` to the absolute path of the
matching Z80 direct-play replay directory containing `cycles.csv` and
`hot-functions.csv`. The report checks that exclusive T-states sum to the
measured active frames. The test wrapper stays out of the function rows.
The timing column measures the replay executable, which has different entry
points from the linked release.

The [reviewed mapping](tests/z80_ranges.tsv) groups related functions where
the original branches into a shared tail or the translation splits an entry.
Each inclusive source span counts once, including inline parameters and
dispatch tables. The report uses the checked-in ranges and verifies their
boundaries against `pacman_arcade.asm` when that local listing is available. The comparison covers 11,329 original bytes. The rest
includes shared routines, self-test code, data and padding. The generated
side counts every linked Z80 CODE byte. X16 startup, VERA, input, audio
drivers and art are excluded. The report also gives a subtotal without the
four portable tile and color RAM accessors. Their calls stay with the callers.
The optional direct-start routine and shared compiler helpers have separate rows.
A size difference can also reflect work moved between routines.

## Size and timing

```sh
make -C ports/arcade/pacman z80 6502
make -C ports/arcade/pacman z80-baseline 6502-baseline
make -C ports/arcade/pacman z80-size 6502-size
make -C ports/arcade/pacman profile-test
make -C ports/arcade/pacman check-tables
```

The default balances code size and execution time. It protects the hottest
routines from extra calls and shares repeated code elsewhere. The baseline
disables the profile and outlining. The size build shares code without using
the profile. Use `z80-profile` or `6502-profile` to require a matching profile
and fail if the source lacks one.

Each build runs three replays against matching Clang and GCC snapshots over
50,414 frames. The table measures 4,360 direct-play frames that begin in the
active state. This includes eaten and death sequences, queued work and the
replay wrapper. Hardware adapters are excluded. Means round down.

CODE and static instruction counts cover the entire linked core, including
shared helpers. The last three columns measure the executed path. Compare
performance using clock counts on the same CPU. An instruction can take
different numbers of clocks depending on its addressing mode or branch
outcome.

| CPU and build | CODE bytes | Static instructions | Mean instructions/frame | Mean clocks/frame | Peak clocks/frame |
| --- | ---: | ---: | ---: | ---: | ---: |
| Z80 baseline | 17,170 | 8,264 | 2,771 | 24,393 | 38,677 |
| Z80 size | 15,334 | 7,029 | 3,170 | 28,830 | 45,292 |
| Z80 balanced (default) | 15,649 | 7,231 | 2,878 | 25,506 | 41,241 |
| 6502 baseline | 21,758 | 10,235 | 3,535 | 10,879 | 18,032 |
| 6502 size | 19,186 | 8,706 | 3,832 | 12,490 | 20,673 |
| 6502 balanced (default) | 19,605 | 8,993 | 3,553 | 10,890 | 18,423 |

Clocks are Z80 T-states or 6502 cycles. The original board allows 50,688
T-states per frame. All three Z80 builds stayed within budget for the
4,360 direct-play samples and 8,796 active front-end samples. The balanced
direct-play peak left **9,447 T-states**. The balanced front-end peak was
40,850 T-states. Initialization and full redraws can take several frame periods.

For direct play, the balanced Z80 build uses 315 more code bytes than the
size build and **11.5% fewer T-states**. The flat 6502 balanced build uses
419 more bytes and **12.8% fewer cycles**.

Compare the original 16 KiB program with the **whole linked image**.
Balanced Z80 CODE fits in 16 KiB with 735 bytes to spare. Including constants,
the image is **18,582 bytes**, 2,198 above the original. The size build
is **18,267 bytes**, 1,883 above the original. All six images contain the same 20
[verified tables](tests/REFERENCE_PROVENANCE.md#check-constants-in-the-linked-images)
totaling 2,933 bytes. Z80 CODE includes 218 bytes of switch addresses.
The 6502 puts 320 dispatch bytes in RODATA, bringing the balanced flat image
to **22,858 bytes**.

Z80 uses 2,801 bytes of BSS. The flat 6502 uses 2,659 BSS bytes and 164
zero-page bytes, including 24 bytes of persistent sprite state, scratch,
alignment and overlapping call frames. Both initializers are empty.
The X16 adapter reserves its own zero-page ranges. Its balanced core
uses **22,161 code bytes** and 2,800 BSS bytes. The 2,383 adapter bytes
are separate from all core figures.

The arcade board read its own program to choose frightened ghost directions.
The [compact lookup](tests/REFERENCE_PROVENANCE.md#frightened-direction-data)
stores the first **1,024 draws from reset** in 256 bytes. All three replay
streams match the full table byte for byte. For arbitrary starting seeds or
modified rules that need more draws, compile with `-DARCADE_FULL_DIRECTIONS=1`.
That restores all 8,192 choices at a cost of 1,792 extra data bytes.

### Reproduce or refresh the profile

Optimized builds read the embedded profile automatically. Use
`--no-profile` for the baseline or `--no-profile --outline` for size alone.
The C comment stores only the functions to protect from extra calls.
Each replay prints an artifacts directory with per-frame `cycles.csv`,
exclusive `hot-functions.csv`, measured `branches.yaml` and an initial
`profile.yaml`. Branch counts are exact for the trace. Backward address
spans can overlap or include other paths, so their costs cannot be summed.

For a refresh, run `make -C ports/arcade/pacman EIGHTBIT_PROFILE=0 z80-test`
or substitute `6502-test`. This keeps previous guidance out of the training
data. From the tools checkout run the following command with the matching
CPU and direct-play `hot-functions.csv` path.

```sh
cargo run --release --manifest-path compiler/Cargo.toml --example train_profile -- \
    --coverage 68 z80 ports/arcade/pacman/pacman_arcade.c path/to/hot-functions.csv \
    arcade_boot arcade_start_one_player arcade_frame
```

The trainer excludes the test harness and includes ties at the cutoff.
The default coverage is 80% of exclusive time. For this Z80 build, 68%
selects 16 routines and produces 12 hints after pruning. Compared with
the 80% trial, this saves 145 code bytes and costs about 1% in mean
direct-play T-states. The 6502 profile is unchanged. The trainer prints a
candidate comment. Keep a target's section only after checking the new
image, the active-frame budget and independent front-end and intermission
replays. Ordinary builds never read the reports.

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
proves them even at `-O0`, with no unchecked assumptions. Defining
`ARCADE_DEBUG_CONTRACTS` additionally enables two queue-index `assert` annotations
that trap before an invalid slot access. Use `-DARCADE_DEBUG_CONTRACTS=1` with
cc8b; `--debug-contracts` controls assumption checks and does not set this define.
Ordinary GCC/Clang ignore the comments. The dedicated `arcade_contracts` compiler
test instruments a host-only copy, checks both host compilers against native
execution, and verifies proof rejection and debug traps on deliberate faults.
It checks that the release build emits no runtime guards and that the debug
build emits exactly two, both at the queue accesses.

## Commander X16

The Commander X16 port has a dedicated loader, banked state,
VERA tiles/sprites, PCM audio, keyboard/controller input and hardware timing.
Build and run it with `make -C ports/arcade/pacman x16-run`. The resulting
`build/arcade-x16/single/PACMAN.PRG` (24,408 bytes) includes all required
graphics and audio. See the [X16 guide](X16.md) for controls, memory use
and current hardware limits.

Run these commands from the enclosing `cc8b/` directory.

| Command | Purpose |
| --- | --- |
| `make -C ports/arcade/pacman x16-play` | Launch an existing PRG |
| `make -C ports/arcade/pacman x16-test` | Test the adapter and replay the native core in the X16 emulator |
| `make -C ports/arcade/pacman x16-smoke` | Record a boot and play session |
| `make -C ports/arcade/pacman 6502-size-test` | Replay the 6502 size build without profile guidance |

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

For a local listing, run [da8b](https://github.com/benjcooley/cc8b/blob/main/docs/tools/DA8B.md)
on a verified flat image with `--target z80 --origin 0`. The listing is
optional. The earlier transcription supplied no disassembler
attribution or license. The license of the separate desktop implementation
does not establish rights to the original game or its assets.
