# Asteroids arcade

[Unfinished](UNFINISHED.md) · [Wildbits K2](k2/README.md) · [Commander X16](x16/README.md) · [SDL preview and controls](preview/README.md)

The desktop, K2 and X16 versions share a C translation of the rev 4
board program. All three start with a silent moving field and zero credits.

- **One player** — Tap **5** and hold **1** or **Return** until **PLAYER 1** appears.
- **Two players** — Tap **5** twice and hold **2** until **PLAYER 1** appears.
  Take turns on the same controls. Each player keeps a separate field,
  wave, saucer timers, score and ships.
- **Initials** — Turn left or right to select a letter. Hold **H** for
  three ticks and release for at least two before the next letter.
  If both players qualify, player two enters initials first.

A single coin takes 32 ticks to register, just over half a second.
Start is read continuously. The player banner lasts 128 ticks before
the first ship and four rocks appear. The initial positions depend on
when you start. Large rocks split into smaller ones. Clear the field
to face a larger wave.

A large saucer typically enters about 8½ seconds into an untouched wave.
Large and small saucers have different sirens and award 200 and 1,000
points respectively. Large saucers fire in random directions. Small ones
aim at the player and get more accurate at 35,000 points. Their shots
can destroy rocks without scoring.

The ship breaks into six drifting pieces when hit. After the last ship,
any shot still in flight can earn an extra ship. Otherwise **GAME OVER**
appears and a qualifying score opens initials entry. The top ten and
the silent field then alternate. You can insert credits during a game
and start the next one even during initials entry. **R** clears scores
and credits and returns to the moving field.

For a native 65816 PGZ, follow the [Wildbits K2 guide](k2/README.md).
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
audio. The core uses 41 bytes of frequently accessed game state, four
bytes of collision scratch and 18 bytes of beam state. Ordinary RAM
holds two 245-byte object fields, nine bytes of parked field state,
25 bytes for ship fragments, 50 bytes of high scores and initials,
and 8 KiB of display memory.
Only the desktop adapter allocates a full-resolution intensity buffer.
The X16 and K2 use `asteroid_reset_state()` and `asteroid_update(buttons)`
with a precomputed `AST_SINE` lookup. They draw objects with VERA or VICKY
sprites and omit the vector reader and display memory at runtime.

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
build/asteroids/env/bin/python "$game/tests/cabinet.py" --cc clang
build/asteroids/env/bin/python "$game/tests/turns.py" --cc clang
build/asteroids/env/bin/python "$game/tests/debris.py" --cc clang
build/asteroids/env/bin/python "$game/tests/ending.py" --cc clang
build/asteroids/env/bin/python "$game/tests/heartbeat.py" --cc clang
build/asteroids/env/bin/python "$game/tests/saucer.py" --cc clang
build/asteroids/env/bin/python "$game/tests/attract.py" --cc clang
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
  here links only. The separate [K2 replay](k2/README.md#checks) executes
  the native game and compares 17,007 frames. Host cases cover all 65,536
  first words at all 16 global scales with a generated second operand.
  Native execution checks 196,632 beam snapshots, including one scale per
  first word and boundary cases.
  Inactive stack entries are ignored. Separate host checks inject collisions,
  a score rollover, a final fragment and a ship death. Collision checks
  cover every signed coordinate difference and all twelve radii over a 257×257
  grid against the full-width distance formula. Four input replays
  compare live game state, every object slot and every emitted display
  word across 7,826 snapshots. Each replay includes reset, 93 ticks
  through the paid start and the 128-tick player banner.
  1. Steer, fire, thrust and use hyperspace for 1,024 more ticks.
  2. Clear wave one in 1,158 active ticks with all three ships and
     2,080 points. Verify that six rocks start the next wave.
  3. Play 1,564 ticks through three deaths, 60 points and initials.
     Hold Start through credit validation. The new game starts on the
     tick the coin pays and retains the previous score in the table.
  4. Reject a two-player start on one credit, spend two credits and
     play all six turns. Both players earn 60 points and enter separate
     initials in this 3,634-tick replay.
- `vector.py` checks geometry, fault handling, SDL event handling and a
  separate 300-frame display replay. `sound.py` exercises the synthesizer
  and dummy audio device. [Preview checks](preview/README.md#checks)
  describe the adapter tests.

### Board comparison

[cabinet.py](tests/cabinet.py) compares 1,719 ticks, including all 1,024
credit and Start combinations, five coin pulse widths, overlapping
coins, English message calls and both paid starts. The adapters model a
key press as one valid chute release. Holding **5** pays once. A second
valid coin can post the previous credit early. **1** wins simultaneous
Start presses.

[turns.py](tests/turns.py) compares both object fields and shared state
at three starts and after 18,299 ticks. Two cold starts use four coin
interrupts per tick. The first checks 480 ticks through a paid start
and a 20-point shot. The second replays 3,850 ticks through both players’
six lives, tied scores, initials and a paid solo restart. A separate
6,305-tick run starts with two credits and a fixed random seed. The
players score 120 and 170 and enter both sets of initials. Sixteen
injected cases check handoffs around an extra ship. The fixed-seed and
injected runs skip coin interrupts.

[debris.py](tests/debris.py) checks the six strokes and their velocities
against the vector data. It compares 1,661 updates and 7,050 visible
strokes, including fractional movement carried between deaths. These
comparisons cover beam endpoints and brightness before rasterization.

[heartbeat.py](tests/heartbeat.py) compares 3,773 ticks against the
rev 4 cabinet and sound instructions with injected rock, ship and warp
states. With the test clock aligned to the start of play, the first gates
open at ticks 48, 100 and 151. Live spacing depends on the cabinet clock.
Each gate lasts four ticks unless interrupted. The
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

[attract.py](tests/attract.py) compares cabinet decisions with the
original instructions over 169 injected ticks and 98 paired score
insertions, including all ten rank positions, ties, letter selection,
confirmation, timeouts and screen changes. Two more traces cover 258
ticks across both seats. Each checks the 128-tick turn prompt and first
respawn countdown tick when only the player with a bonus ship remains.
The test advances the low clock byte to check carries and excludes the
display lists.
The idle field uses the same movement logic as play. The adapters
adjust the text layout to fit each screen.

[saucer.py](tests/saucer.py) checks the rev 4 flight routine and sound
controls against host C over 3,200 isolated ticks and 2,096 entry probes.
Another 210 injected contacts and near misses check hit radii, points,
lives, timers, explosions and the siren cutoff. The aiming check covers
all 65,536 signed coordinate pairs. Another 4,096 probes compare the
random draw, score threshold, muzzle offset, velocity, slot allocation
and firing trigger. Sixty-four shot traces continue through expiry.
Seventy-two contact cases check the ship and rocks, including priority
and score suppression.
The port uses [MAME’s model of the two oscillators](https://github.com/mamedev/mame/blob/master/src/mame/atari/asteroid_a.cpp#L111-L129)
to approximate a 500–1,420 Hz sweep at 5.75 Hz for the large saucer
and 750–1,670 Hz at 8.25 Hz for the small one.

`original.py` runs the supplied instructions on a test CPU and compares
selected effects with both host C and linked cc8b 6502. Inputs cover every
random seed, angle and signed rock speed, all angles and steering switches
at both tick parities and four velocity pairs, and six wave sizes with
256 seeds each. Wave probes start after the intermission with no saucer
and seeded low position bytes. Hyperspace probes cover every seed,
plus all 32 raw Y draws against all 28 possible rock counts. They check
the destination, preserved fractional position, random state, failure
flag, respawn timer and cleared velocity. The board routine also tests
the cabinet switches and ship state. The C caller handles those checks.

Each pair below is the board followed by cc8b. Sizes count distinct
executed opcode bytes. Mean instructions and cycles include helpers and
RTS, excluding caller setup.

| Routine | Cases | Bytes | Instructions | Cycles |
| --- | ---: | ---: | ---: | ---: |
| Random sequence | 65,536 | 28 / 63 | 11.5 / 27.0 | 42.0 / 80.0 |
| Sine | 256 | 29 / 96 | 10.5 / 47.0 | 32.5 / 128.5 |
| Rock speed | 256 | 28 / 52 | 6.8 / 12.1 | 19.3 / 31.6 |
| Steering | 16,384 | 212 / 362 | 33.2 / 94.4 | 101.0 / 265.4 |
| Wave launch | 1,536 | 228 / 579 | 1,165.6 / 3,158.5 | 4,248.8 / 9,555.1 |
| Hyperspace | 66,432 | 128 / 209 | 118.7 / 217.6 | 408.4 / 660.2 |

Counting shared instructions once gives 544 and 1,097 bytes. Checking sign
before comparing byte limits reduced the translated rock speed routine
from 103 to 52 executed bytes. The next gaps include address arithmetic
for the odd-byte sine table, temporary storage for word shifts and
repeated random draws during wave launch.

### Linked core cost

`-O1` code sizes include the list reader. The run totals cover only
`asteroid_frame` over the four replays (7,822 ticks). They exclude display-list
execution, rasterization, audio, reset and caller setup.

| Target | Code bytes | Instructions | Total clocks | Peak clocks per tick |
| --- | ---: | ---: | ---: | ---: |
| NMOS 6502 | 11,285 | 50,640,829 | 166,977,960 | 48,749 |
| Z80 | 7,567 | 38,418,285 | 320,148,382 | 128,480 |
| 65816 | 11,235 | Link only | — | — |

The radius, aiming, steering and fragment tables and message text occupy
109 additional read-only bytes. [X16 measurements](x16/README.md#how-it-fits) cover the sprite-based
build, including the cost of display, input and audio.
