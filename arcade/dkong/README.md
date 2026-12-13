# Donkey Kong arcade logic

**[Unfinished · Current progress and next checkpoint](UNFINISHED.md)**

[dkong_arcade.c](dkong_arcade.c) is a headless C99 translation of the
1981 Nintendo US set 1 main program. It handles power-on, the rankings,
scripted demo, title cycle, coin insertion, start prompt, one- and two-player
setup, scoring and the opening climb. Play the girders and rivets, then
ride the elevators and dodge the springs on level two. Level three adds
conveyors, pies and retracting ladders. Losing a life plays the death
animation and returns a solo player to the height screen for another turn.

## Play on Commander X16

From the enclosing cc8b checkout, build and run the [single-file X16 port](x16/README.md).

```sh
python3 -B ports/arcade/dkong/x16/run.py
```

Press **5** to insert a coin, **1** to start, **arrows** to move and
**Space** to jump. Press **R** to restart or **Esc** to return to BASIC.
Add `--build-only` to create `build/dkong-x16/release/DKONG.PRG` without launching.

## Play the desktop preview

From the enclosing cc8b checkout, with SDL2 and your local arcade archive
at `~/Downloads/dkong.zip`, run the [desktop preview](preview/README.md).

```sh
python3 -B ports/arcade/dkong/preview/run.py --fast
```

Use **arrows** to move, **Space** to jump, **R** to restart and **Esc** to
quit. Press **M** to mute or unmute [music and effects](preview/README.md#audio).
Press **I** to toggle invincibility or launch with `--invincible`.
Use **A** or `--attract` for the attract loop, then **5** and **1** to play.
Omit `--fast` to see the credit prompt blink twice and hear the opening.
To practice a 50 m board, use `--elevators --invincible` for level two
or `--conveyors --invincible` for level three. The preview stops after
your last life.
The core runs as native C. The desktop adapter reads
graphics, palettes, music tables and samples from the supplied archive.

## Hardware bindings

Use the [direct adapter test](tests/test_hw.c) as an example. Override
`EB_HW_TILE_READ` and `EB_HW_TILE_WRITE` together to preserve background reads.
Bind `EB_HW_SPRITE_WRITE` and `EB_HW_SPRITES_CLEAR` together to replace the
384-byte sprite plane with 48 bytes of live pose state and two bytes for
flame visibility and the displayed player image. Together the two
bindings release 1,358 bytes of
presentation storage. Supply `EB_HW_ACTIONS` and
`EB_HW_SYSTEM` for `dk_hw_frame(dip)`. The raw `dk_frame` entry remains
available for original-board input traces. `EB_HW_AUDIO_COMMAND` delivers
[ordered sound requests](UNFINISHED.md#audio-timing) to a target adapter.

## Build and check

Run from the enclosing cc8b checkout. The first command needs Python 3 and a C99
compiler. The second also checks the original program supplied locally in
`dkong.zip`. Use `--cc gcc-16` or `--cc clang` to select the host compiler.

```sh
python3 ports/arcade/dkong/tests/run.py
python3 ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip
```

For native execution, install Rust, ca65, ld65 and Pasmo. The following
commands build the compiler, run the same self-test on both machine targets,
and link the game code alone for size and layout inspection.

```sh
cargo build --manifest-path compiler/Cargo.toml --release --bin cc8b
python3 ports/arcade/dkong/tests/run.py --native
python3 -B ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip --cc clang --native
python3 -B ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip --cc gcc-16 --native --unoptimized --debug-contracts
mkdir -p build/dkong
for cpu in 6502 z80
do
    compiler/target/release/cc8b --whole-program --target "$cpu" --link \
        --entry dk_reset --entry dk_frame --entry dk_run_task --entry dk_idle \
        ports/arcade/dkong/dkong_arcade.c -o "build/dkong/$cpu.bin"
done
```

The linked images expose callable routines. They need a platform driver for
input, scheduling and display. Neither the game nor its native self-test needs
a ROM archive. The instruction runners live only in the tests.

## Calling the code

A host driver can include the single C file to inspect `dk_game` directly.
Compile with `-I compiler/include` for the portable packed-decimal operations.
Call `dk_reset()` once, then use the following schedule for each frame.

```c
dk_frame(in0, in1, in2, dip);
while (dk_run_task() != 0u) {}
dk_idle();
```

The first vertical blank reads the DIP switches. For example, `dip = 0x80`
selects upright controls, three lives, a bonus at 7,000 and one coin per credit.
All inputs are active high. Bits 0 through 4 in IN0 and IN1 mean right, left,
up, down and jump. Upright cabinets share IN0. Cocktail player two uses IN1.
On IN2, pulse bit 7 for a coin and use bits 2 and 3 for one- and two-player
starts. Release the coin switch between coins. A held jump produces one edge.
The start prompt ignores the first frame and every eighth frame when it redraws.

The board increments its second random counter on each foreground idle pass.
The first pass per frame advances the difficulty and oil-drum clocks.
One `dk_idle()` per frame is the baseline for fixed input traces. It also
cancels the frame countdown in the random update at `$0057`, which can
keep all five rivet fires entering on the same floor. For play, run the
foreground loop between interrupts or estimate its remaining passes as
the [desktop preview](preview/timing.h) does. The game advances the board
clocks only once even when the idle loop repeats.

| Main CPU address | C responsibility |
| --- | --- |
| `$0266`, `$01C3`, `$0207` | RAM reset, startup scores and DIP decoding |
| `$0057`, `$0066`, `$0087`, `$017B` | Random update, frame counter, controls and coins |
| `$073C`, `$07CB`, `$21EE` | Attract cycle, title and demo controls |
| `$0315`, `$08B2`, `$0986` | Score labels, credit transition, start acceptance and first turn |
| `$309F`, `$02BD` | 32-slot queue, drop on full and ordered dispatch |
| `$051C`, `$059B`, `$0691`, `$0350` | Six-digit BCD scores, resets, bonus payout and extra life |
| `$0A76..0BD9`, `$304A..309E` | Climb, ladder removal, leap, five bounces, girder changes and final pose |
| `$0BDA..0C90` | Height display, lives, level and caption |
| `$0DA7`, `$2FF0` | Segment drawing, broken ladders and rotated pixel-to-tile addressing |
| `$0C91`, `$0D5F`, `$2441` | Board setup, Kong's pose and ladder coordinates |
| `$0F56`, `$0FD7`, `$11A6..123B` | Stage defaults, time limit, oil, hammers and barrel pile |
| `$062A..0690`, `$06A8..06B7` | Bonus panel, countdown task and timeout latch |
| `$123C..127B` | Player spawn and lives display |
| `$197A`, `$1AC3`, `$239C`, `$2A85`, `$2B29` | Active play, walking, ladders, 8.8 jumps, falls and landings |
| `$2C03`, `$2C8F`, `$1F72`, `$216D`, `$24B4` | Throw choice, release, rolling, bounces, ladders and oil contact |
| `$02D1`, `$037F`, `$03A2`, `$30ED..3526` | Difficulty, flame, fireball launch, pursuit and movement |
| `$2954`, `$2ED4`, `$281D`, `$1E8C` | Hammer pickup, swing, contact and hit animation |
| `$2853`, `$3E88`, `$1DBD` | Jump awards, score queue and popup lifetime |
| `$19DA`, `$1A33`, `$2DDB`, `$2FCB` | Prize collection, rivet removal, fireball requests and bonus clock |
| `$101F`, `$2207`, `$24EA`, `$25F2`, `$2AD3` | Conveyor setup, retracting ladders, pie launches, belt reversal and rider movement |
| `$1087`, `$26FA`, `$29AF`, `$2E04` | Elevator setup, lift movement, platform contacts and spring trajectories |
| `$1615..196A` | Heart, departure, collapse, reunion and level progression |
| `$1E57`, `$1A07`, `$127C`, `$12F2` | Finish detection, timeout, death animation and solo retries |

After draining the queue, read `dk_tiles` for the 1,024 tile IDs at
`$7400..77FF`, `dk_sprites` for all 96 four-byte sprite records at
`$6900..6A7F`, and `dk_game.palette` for the two palette bits. Sound command
counters are exposed in the same state. The extra random draw every eight
climb ticks affects later state. The intro lasts 768 or 769 vertical blanks
depending on the frame counter parity at entry. The next tick draws the
height screen. After 160 more ticks, phase 11 shows the board and a
5,000-point bonus. After another 64 ticks the player appears, the lives
display drops by one and phase 12 begins. The actual life count is unchanged.

The preview decodes sprite columns from right to left for an unflipped
image. Bit 7 of the image reverses the columns. Bit 7 of the palette
reverses the rows. This mapping belongs to the renderer. The core retains
the cabinet's original sprite records.

At phase 22 the girder exit shows the heart, Kong climbs away and the
remaining bonus is awarded. The second height card leads to the rivets.
Remove all eight to trigger the collapse, reunion and next level. On level
two, the 25 m girders lead to the 50 m elevators and the 75 m rivets.
The lift exit uses the same sequence as the girders with an eight-tick
difference in the climb. Level three introduces the conveyors at 50 m.
Kong rides the top belt back to the ladder before climbing away. The
75 m card now leads to the elevators.

The last life stops at phase 14, before the game-over decision. Player
handoff, name entry, service mode and hardware DMA remain open.

## Reference and test boundaries

The authority is the user's four 4 KiB program banks at `$0000..3FFF`.
[The MAME driver](https://github.com/mamedev/mame/blob/master/src/mame/nintendo/dkong.cpp)
provides the bank order and SHA-1 identities. [The annotated listing by Jeff
Willms, Kef Schecter and contributors](https://github.com/furrykef/dkdasm/blob/4d296c5737e768c35afdfa2bf64fcadea93a9677/dkong.asm)
helped locate the routines. The tests execute the verified bank bytes directly.

Both local listings, `dkong_arcade.raw.asm` and `dkong_arcade.asm`,
round-trip through `as8b` to the same 16 KiB image. Neither listing is
needed to run the tests. The bank reader is local to [tests/run.py](tests/run.py).

[tests/test_rom.c](tests/test_rom.c) compares 1,377,352 frames, including
all 256 DIP settings with both start modes, a separate sweep of all 256
initial interrupt counter values, all 65,536 pixel-coordinate pairs, cabinet
switch edges, queue overflow, 1,600 score cases and 100 packed bonus values.
It checks all 1,024 tiles and 96 sprite records on every update from the
climb through spawn. Separate calls exercise all 256 level bytes and every
nonzero countdown byte. At level 22 the time calculation wraps to 4 before
the cap. The bonus task produces `$A1` and the first decrement produces
`$40`, matching the original decimal adjustment on invalid packed digits.
The footstep timing test compares writes to the sound switch at `$7D00`
while walking, changing direction and climbing up and down a ladder.
The rivet test checks the tune latch after walking or jumping over a pin,
including the transition from the final pin to the board-clear tune.
A separate 1,800-tick replay runs the desktop foreground schedule in both
the original program and C. With the player standing still at the bottom,
it checks all four entrance heights and at least one completed descent.
Further probes exercise every player coordinate for both hammer pickup
and jump scoring, all ten-slot barrel occupancy masks, both complete
512-tick hammer lifetimes and all five fireball slots. The roaming checks
include 172,032 horizontal positions and directions plus 54,000 ladder
updates. The end-of-board test covers the height threshold and timeout
priority. A one-player route uses ordinary inputs with all hazards enabled.
It clears the girders in 1,376 ticks and the rivets in 1,509. The second
level starts with 9,600 points and four lives. After another 1,315 ticks
on the girders and 877 on the elevators, the player reaches the 75 m
rivets with 20,100 points and four lives. From there the same replay
clears the rivets in 1,845 ticks, level three's girders in 1,350 and the
conveyors in 848. It reaches the level-three elevators with 39,900 points
and four lives. These measurements use one foreground idle pass per tick.

Separate probes exercise all 65,536 rider positions, 50,880 airborne
contacts, both jump widths over springs and every conveyor row. The jump
tests include overlapping fireballs and the two contact boxes at Kong's
feet. Only girders award multiple hits on a single jump.

With both the archive and `--native`, [tests/native.rs](tests/native.rs)
replays eight original runs. Four cover the first 600 active ticks with
both start modes at DIP values 0 and 255. One upright solo run follows
a stationary player through the first hit, death and respawn. Two runs
cover play through the level-three elevator spawn and two consecutive
attract cycles. The last inserts a coin after the demo lights the oil
drum, checks that the flame
stays hidden and follows the blinking label through a second coin.
Each linked target executes 30,049 frames, compares 27,884 complete tile and
sprite snapshots, and checks 15,166 player and motion records. The archive-free
self-test also checks takeoff, landing, the first throw and level 22.

## Size and frame cost

The four gameplay entry points above give these optimized sizes, excluding
the test harness, target adapter and graphics. All initialized RAM sizes
were zero.

| CPU | Code bytes | Constant bytes | Total bytes |
| --- | ---: | ---: | ---: |
| Z80 | 20,806 | 1,752 | 22,558 |
| 6502 | 22,854 | 1,854 | 24,708 |

The linked replay counts instructions and clocks for the 11,718 ticks that
**begin** in active play. This includes the test entry, interrupt logic,
queue drain and one idle pass. The opening, death animation, video transfer
and audio synthesis are outside the measurement. These figures describe
the tested routes and this compiler build.

| CPU | Mean instructions | Clock unit | Mean | 95th percentile | Maximum |
| --- | ---: | --- | ---: | ---: | ---: |
| Z80 | 2,533 | T-states | 22,672 | 33,871 | 48,322 |
| 6502 | 3,484 | cycles | 10,384 | 15,257 | 21,989 |
