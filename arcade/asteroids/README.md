# Asteroids arcade

[Unfinished](UNFINISHED.md) · [Commander X16](x16/README.md) · [SDL preview and controls](preview/README.md)

The one-player preview runs a C translation of part of the rev 4 board
program. Turn, thrust, fire and try hyperspace. Large rocks split into
smaller ones. Clearing a field starts a larger wave. The preview starts
directly in play with three ships. After the last ship, any remaining
shot can still earn an extra ship. Otherwise **GAME OVER** appears,
the explosion finishes and the final score stays on screen. Press **5**
to add a credit and **1** or **Return** to start again.

For a single Commander X16 PRG, follow the [X16 build and controls](x16/README.md).
For the desktop version, install SDL2, `sdl2-config`, Python 3 and a C99
compiler and run this from the cc8b checkout.

```sh
python3 ports/arcade/asteroids/preview/run.py
```

The launcher defaults to `~/Downloads/asteroid.zip` and accepts another
path as its first argument. It loads only the 2,048-byte vector chip
`035127-02.np3` for graphics, lettering and a sine table. The original
CPU program is used for comparison tests. Supply your own local archive.

Use **Left** and **Right** to turn, **Up** to thrust, **Space** to fire
and **H** to enter hyperspace. **P** pauses, **R** resets and **Esc** closes.

## Source and data

[asteroids_arcade.c](asteroids_arcade.c) contains the game core and the
digital vector display-list reader. The caller loads the vector words
little-endian starting at word index `0x800`. Call `asteroid_reset()` once
and `asteroid_frame(buttons)` for each game tick. The core writes a new
list from word zero. The adapter clears its drawing surface, resets the
beam with `dvg_reset()` and calls `dvg_step()` until HALT or a fault.
A separate command limit prevents an invalid list from trapping the host.

The instruction format follows the [Hitch-Hacker’s Guide to the Atari
Digital Vector Generator](https://arcarc.xmission.com/PDF_Arcade_Atari_Kee/Hitch-Hacker%E2%80%99s%20Guide%20to%20the%20Atari%20Digital%20Vector%20Generator.pdf).
This reader computes integer endpoints. Twelve-bit signed positions,
truncating displacements, out-of-range scale handling and checked return
stack errors are implementation conventions awaiting hardware validation.
The SDL adapter owns rendering, keys, the preview clock and synthesized
audio. The core uses 23 bytes of frequently accessed game state, 18 bytes
of beam state, 224 bytes of object arrays and 8 KiB of display memory.
Only the desktop adapter allocates a full-resolution intensity buffer.
The X16 uses `asteroid_reset_state()` and `asteroid_update(buttons)`
with a precomputed `AST_SINE` lookup. It draws the objects with VERA
sprites and omits the vector reader and display memory at runtime.

## Checks

Run from a cc8b checkout containing this repository under `ports/`. Build
the release tools and ensure GNU GCC, Clang, Rust, ca65 and ld65 are on
the path. The original-instruction comparisons use py65.

```sh
cargo build --release --manifest-path compiler/Cargo.toml --bins
game=ports/arcade/asteroids
python3 "$game/tests/rom.py"
python3 "$game/tests/run.py"
python3 -m venv build/asteroids/env
build/asteroids/env/bin/python -m pip install py65
build/asteroids/env/bin/python "$game/tests/original.py" --cc clang
build/asteroids/env/bin/python "$game/tests/ending.py" --cc clang
build/asteroids/env/bin/python "$game/tests/heartbeat.py" --cc clang
python3 "$game/tests/vector.py" --archive ~/Downloads/asteroid.zip
python3 "$game/tests/sound.py"
```

- `rom.py` verifies the three CPU chips, vector chip and C8 timing PROM.
  It joins EF2, H2 and J2 at `$6800`, creates local raw and annotated
  listings plus a function index, then reassembles each listing with
  as8b. Both match all 6,144 CPU bytes. da8b identified 71 routines
  and reached 5,489 bytes with no overlapping instructions. The one
  stopped path is a known false fallthrough. At `$76eb`, `LDY #0` sets
  the zero flag and the following `BEQ` always branches. The byte at
  `$76ef` stays data and the aim calculation starts at `$76f0`.
  Generated data and listings stay outside Git.
- `run.py` runs both GCC and Clang, then compares the traces against linked
  6502 and Z80 code at `-O1` and `-O0 --debug-contracts`. The 65816 check
  links only. Host cases cover all 65,536 first words at all 16 global
  scales with a generated second operand. Native execution checks 196,632
  beam snapshots, including one scale per first word and boundary cases.
  Inactive stack entries are ignored. Separate host checks inject collisions,
  a score rollover, a final fragment and a ship death. Collision checks
  cover every signed coordinate difference and all six radii over a 257×257
  grid against the full-width distance formula. Three input replays
  compare live game state, every object slot and every emitted display
  word across 3,082 snapshots. The first uses steering, firing, thrust
  and hyperspace for 1,024 ticks. After a warm reset, a second replay
  steers and fires for 855 ticks. It clears the first field with three
  ships and 2,080 points and verifies that six rocks start the next wave.
  The third replay takes 1,200 ticks. Two hyperspace failures and a rock
  collision end the game with 20 points. A held start cannot spend a new
  credit. A fresh press starts again with three ships and zero points.
- `vector.py` checks geometry, fault handling, SDL event handling and a
  separate 300-frame display replay. `sound.py` exercises the synthesizer
  and dummy audio device. [Preview checks](preview/README.md#checks)
  describe the adapter tests.

### Board comparison

[heartbeat.py](tests/heartbeat.py) compares 3,773 ticks against the
rev 4 cabinet and sound instructions with injected rock, ship and warp
states. The direct start skips the cabinet intro. The first gates open at
ticks 48, 100 and 151. Each lasts four ticks unless interrupted. The
silence between gates falls to eight ticks on a long wave. The ROM
selects the pitch and controls the gate. The adapters approximate the
two filtered pulses at 81.62 and 87.49 Hz using the component values
in [MAME’s sound model](https://github.com/mamedev/mame/blob/master/src/mame/atari/asteroid_a.cpp#L30-L46)
and its [timer implementation](https://github.com/mamedev/mame/blob/master/src/devices/sound/disc_dev.hxx#L580-L708).

[ending.py](tests/ending.py) compares the original cabinet, ship and
motion routines with host C over 3,664 ticks. It injects post-collision
states with one or zero surviving ships. The 128 short cases cover all
shot masks and four tick phases. The 16 full traces check the timing and
visible words of **GAME OVER**, shot expiry, the explosion, the timer
transition from `$81` to `$80` to `$10`, and the choice to respawn or
end play. These comparisons stop at the handoff to high-score handling.
The preview substitutes a static score and coin/start prompts there.

`original.py` runs the supplied instructions on a test CPU and compares
selected effects with both host C and linked cc8b 6502. Inputs cover every
random seed, angle and signed rock speed, all angles and steering switches
at both tick parities and four velocity pairs, and six wave sizes with
256 seeds each. Wave probes start after the intermission with no saucer
and seeded low position bytes. These routine checks cover part of the board behavior. Full-game
equivalence remains unverified.

Each pair below is the board followed by cc8b. Sizes count distinct
executed opcode bytes. Mean instructions and cycles include helpers and
RTS, excluding caller setup.

| Routine | Cases | Bytes | Instructions | Cycles |
| --- | ---: | ---: | ---: | ---: |
| Random sequence | 65,536 | 28 / 63 | 11.5 / 27.0 | 42.0 / 80.0 |
| Sine | 256 | 29 / 96 | 10.5 / 47.0 | 32.5 / 128.5 |
| Rock speed | 256 | 28 / 52 | 6.8 / 12.1 | 19.3 / 31.6 |
| Steering | 16,384 | 212 / 362 | 33.2 / 94.4 | 101.0 / 265.4 |
| Wave launch | 1,536 | 228 / 559 | 1,165.6 / 3,150.5 | 4,248.8 / 9,532.1 |

Counting shared instructions once gives 444 and 931 bytes. Checking sign
before comparing byte limits reduced the translated rock speed routine
from 103 to 52 executed bytes. The next gaps include address arithmetic
for the odd-byte sine table, temporary storage for word shifts and
repeated random draws during wave launch.

### Linked core cost

`-O1` code sizes include the list reader. The run totals cover only
`asteroid_frame` over the three replays (3,079 ticks). They exclude display-list
execution, rasterization, audio, reset and caller setup.

| Target | Code bytes | Instructions | Total clocks | Peak clocks per tick |
| --- | ---: | ---: | ---: | ---: |
| NMOS 6502 | 5,382 | 21,707,666 | 63,266,362 | 51,841 |
| Z80 | 3,998 | 16,017,621 | 135,628,923 | 114,297 |
| 65816 | 5,452 | Link only | — | — |

The radius table and message text occupy 41 additional read-only bytes. [X16 measurements](x16/README.md#how-it-fits) cover the sprite-based
build, including the cost of display, input and audio.
