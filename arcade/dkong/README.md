# Donkey Kong arcade logic

**[Unfinished · Current progress and next checkpoint](UNFINISHED.md)**

[dkong_arcade.c](dkong_arcade.c) is a headless C99 translation of the
1981 Nintendo US set 1 main program. It handles power-on, the initial rankings
wait, coin insertion, the start prompt, one- and two-player setup, score
accounting, the opening climb and jumps, the height screen and setup of
the first barrel board through player spawn. It stops before the first
active-play frame. There is no playable stage yet.

## Hardware bindings

Use the [direct adapter test](tests/test_hw.c) as an example. Override
`EB_HW_TILE_READ` and `EB_HW_TILE_WRITE` together to preserve background reads.
Bind `EB_HW_SPRITE_WRITE` and `EB_HW_SPRITES_CLEAR` together to replace the
384-byte sprite plane with 48 bytes of live pose state. Both pairs together
release 1,360 bytes of presentation storage. Supply `EB_HW_ACTIONS` and
`EB_HW_SYSTEM` for `dk_hw_frame(dip)`. The raw `dk_frame` entry remains
available for original-board input traces.

## Build and check

Run from the repository root. The first command needs Python 3 and a C99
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

The ROM increments its second random counter on each foreground idle pass.
One `dk_idle()` per frame gives repeatable tests. Change the number of idle
passes to reproduce a different CPU schedule. The code does not model the
original hardware's instruction timing.

| Main CPU address | C responsibility |
| --- | --- |
| `$0266`, `$01C3`, `$0207` | RAM reset, startup scores and DIP decoding |
| `$0057`, `$0066`, `$0087`, `$017B` | Random update, frame counter, controls and coins |
| `$073C`, `$08B2`, `$0986` | Credit transition, start acceptance and first turn |
| `$309F`, `$02BD` | 32-slot queue, drop on full and ordered dispatch |
| `$051C`, `$059B`, `$0691`, `$0350` | Six-digit BCD scores, resets, bonus payout and extra life |
| `$0A76..0BD9`, `$304A..309E` | Climb, ladder removal, leap, five bounces, girder changes and final pose |
| `$0BDA..0C90` | Height display, lives, level and caption |
| `$0DA7`, `$2FF0` | Segment drawing, broken ladders and rotated pixel-to-tile addressing |
| `$0C91`, `$0D5F`, `$2441` | First board, Kong's pose and ladder coordinates |
| `$0F56`, `$0FD7`, `$11A6..123B` | Stage defaults, time limit, oil, hammers and barrel pile |
| `$062A..0690`, `$06A8..06B7` | Bonus panel, countdown task and timeout latch |
| `$123C..127B` | Player spawn and lives display |

After draining the queue, read `dk_tiles` for the 1,024 tile IDs at
`$7400..77FF`, `dk_sprites` for all 96 four-byte sprite records at
`$6900..6A7F`, and `dk_game.palette` for the two palette bits. Sound command
counters are exposed in the same state. The extra random draw every eight
climb ticks affects later state. The intro lasts 768 or 769 vertical blanks
depending on the frame counter parity at entry. The next tick draws the
height screen. After 160 more ticks, phase 11 shows the board and a
5,000-point bonus. After another 64 ticks the player appears, the lives
display drops by one and phase 12 begins. The actual life count is unchanged.

The next routine is `$197A` for active play. Movement, collisions, scheduling
the bonus countdown, other boards, subsequent turns, service mode,
ranking data and attract-mode rendering remain open. This version
produces tile and sprite state. It still needs graphics decoding, video
output, DMA scheduling and sound synthesis for a live display.

## Reference and test boundaries

The authority is the user's four 4 KiB program banks at `$0000..3FFF`.
[The MAME driver](https://github.com/mamedev/mame/blob/master/src/mame/nintendo/dkong.cpp)
provides the bank order and SHA-1 identities. [The annotated listing by Jeff
Willms, Kef Schecter and contributors](https://github.com/furrykef/dkdasm/blob/4d296c5737e768c35afdfa2bf64fcadea93a9677/dkong.asm)
helped locate the routines. The tests execute the verified bank bytes directly.

Both local listings, `dkong_arcade.raw.asm` and `dkong_arcade.asm`,
round-trip through `as8b` to the same 16 KiB image. Neither listing is
needed to run the tests. The bank reader is local to [tests/run.py](tests/run.py).

[tests/test_rom.c](tests/test_rom.c) compares 754,337 frames, including
all 256 DIP settings with both start modes, a separate sweep of all 256
initial interrupt counter values, all 65,536 pixel-coordinate pairs, cabinet
switch edges, queue overflow, 1,600 score cases and 100 packed bonus values.
It checks all 1,024 tiles and 96 sprite records on every update from the
climb through spawn. Separate calls exercise all 256 level bytes and every
nonzero countdown byte. At level 22 the time calculation wraps to 4 before
the cap. The bonus task produces `$A1` and the first decrement produces
`$40`, matching the original decimal adjustment on invalid packed digits.
The score and display tasks use the foreground schedule
shown above. Label blinking and the remaining original idle-loop work
are outside this schedule.

With both the archive and `--native`, [tests/native.rs](tests/native.rs)
replays inputs recorded during four original runs, covering both start
modes at DIP values 0 and 255. Each linked target executes 4,324 frames
and compares 3,976 complete tile and sprite snapshots with the original.
These checks cover observable state at the frame boundary. They leave CPU
timing and intermediate bus-write order unverified. The ROM-free self-test
also checks the board, spawn and level-22 bonus behavior.

For the four roots above, the optimized core measured 5,213 code bytes and
564 constant bytes on Z80, and 6,632 code bytes and 604 constant bytes on
6502. These measurements exclude the native self-test and any target adapter.
