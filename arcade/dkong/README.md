# Donkey Kong arcade logic

[dkong_arcade.c](dkong_arcade.c) is a headless C99 translation of the
1981 Nintendo US set 1 main program. It handles power-on, the rankings,
scripted demo, title cycle, coin insertion, start prompt, one- and two-player
setup, scoring and the opening climb. Play the girders and rivets, then
ride the elevators and dodge the springs on level two. Level three adds
conveyors, pies and retracting ladders. In a two-player game the players take
turns after each death. Each keeps their own score, lives, level and board.
After the last turn, qualifying players can enter their initials in the
top five. Rankings last until the cabinet is reset.

## Play on Wildbits K2

The [K2 guide](k2/README.md) covers controls, packaging and the RGB and
audio replays. Run from the enclosing cc8b checkout.

```sh
python3 -B ports/arcade/dkong/k2/run.py
```

## Play on Commander X16

From the enclosing cc8b checkout, build and run the [single-file X16 port](x16/README.md).

```sh
python3 -B ports/arcade/dkong/x16/run.py
```

Press **5** for a coin. Start with **1** for one player or insert two
coins and press **2** for two players. Both use **arrows** to move and
**Space** to jump. Press **R** to reset or **Esc** to return to BASIC.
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
Use **A** or `--attract` to begin at zero credits. Coin and start keys
match the X16 version.
Omit `--fast` to see the credit prompt blink twice and hear the opening.
To practice a 50 m board, use `--elevators --invincible` for level two
or `--conveyors --invincible` for level three.

The core runs as native C. The desktop adapter reads
graphics, palettes, music tables and samples from the supplied archive.

## Entering initials

Use **Left** and **Right** to move the cursor and **Jump** to select up
to three letters. **RUB** erases the last letter. **END** saves the name.
Move left from A to reach END directly. If both scores qualify, player
one enters initials first. The next screen asks for a start when credits
remain or returns to the attract loop at zero credits.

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
[ordered sound requests](#audio-timing) to a target adapter.

## Audio timing

Bind `EB_HW_AUDIO_COMMAND(id, value)` before including the C file. The
adapter receives each trigger as it happens. Keep repeated commands in
order, including those issued while draining the foreground task queue.

| Command | When the game sends it | Value |
| --- | --- | --- |
| `DK_AUDIO_COIN` | On a new coin press outside play or a spring rebound | Initial counter 3 |
| `DK_AUDIO_IMPACT` | Opening impacts, HELP poses, oil contact and player hits | Initial counter 3 |
| `DK_AUDIO_TUNE` | Opening, height display, smash, rivets and board exits | Tune 1, 2, 5, 6, 7, 12, 13, 14 or 15 |
| `DK_AUDIO_MUSIC` | On board setup, low bonus, hammer swing and expiry | Music 8 through 11, 3, 4 or the saved selection |
| `DK_AUDIO_STEP`, `DK_AUDIO_JUMP`, `DK_AUDIO_FALL` | Footstep, takeoff, fatal fall or spring drop | Initial counter 3 |
| `DK_AUDIO_REWARD` | Hammer pickup or award display | Initial counter 64 or 3 |
| `DK_AUDIO_DEATH` | Start of death spin | Initial counter 3 |

The footstep switch turns on one tick after `DK_AUDIO_STEP` and stays
on for three ticks. The walk oscillator keeps running between triggers.
Regular walking requests a step every 12 ticks, climbing up every 20
and climbing down every 16.

Holding a coin input, polling a counter, decrementing a timer and clearing
state produce no commands. The counters run even without a binding. The
tests check these requests and their order. The [desktop mixer](preview/README.md#audio)
plays the supplied music and samples. Timed reference checks cover the
five loops, silent elevator latch, rivets over music, the opening laugh and the complete heart
sequence. The analog mix, other duets and some track transitions still
need verification.

## Build and check

Run from the enclosing cc8b checkout. The first command needs Python 3 and a C99
compiler. The second checks the original program in your local `dkong.zip`.
The preview check also needs SDL2. Use `--cc gcc-16` or `--cc clang` to select the host compiler.

```sh
python3 ports/arcade/dkong/tests/run.py
python3 ports/arcade/dkong/tests/run.py ~/Downloads/dkong.zip
python3 -B ports/arcade/dkong/preview/run.py --check
```

The [K2 core check](tests/README.md) runs the same self-test as a
bare-metal 65816 program and checks the result on the emulator's text plane.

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
| `$1E57`, `$1A07`, `$127C` | Finish detection, timeout and death animation |
| `$12F2..13C9`, `$196B` | Retry, game over, player handoff and board restoration |
| `$13CA..1614` | Ranked scores, initials, cursor and registration timer |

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

Phases 14 and 15 save the outgoing player. Phase 23 clears the field
before phases 18 and 19 switch turns. A final death shows GAME OVER for
192 ticks. Phases 20 and 21 handle qualifying scores. New ties take the
higher place. The timer allows 30 counts of 62 ticks and each submission
shows the updated table for 128 ticks.

The port runs the game loop. The separate service program and cabinet DMA
hardware are outside its scope. See the [X16 notes](x16/README.md) for
sound approximations and hardware testing limits.

## Reference and test boundaries

The authority is the user's four 4 KiB program banks at `$0000..3FFF`.
[The MAME driver](https://github.com/mamedev/mame/blob/master/src/mame/nintendo/dkong.cpp)
provides the bank order and SHA-1 identities. [The annotated listing by Jeff
Willms, Kef Schecter and contributors](https://github.com/furrykef/dkdasm/blob/4d296c5737e768c35afdfa2bf64fcadea93a9677/dkong.asm)
helped locate the routines. The tests execute the verified bank bytes directly.

Both local listings, `dkong_arcade.raw.asm` and `dkong_arcade.asm`,
round-trip through `as8b` to the same 16 KiB image. Neither listing is
needed to run the tests. The bank reader is local to [tests/run.py](tests/run.py).

[tests/test_rom.c](tests/test_rom.c) compares 1,529,428 frames, including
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
and four lives. The replay continues through four deaths, enters initials, confirms the
ranking and inserts another coin. These measurements use one foreground
idle pass per tick.

A separate two-player replay follows six turns to the attract loop.
Another test sets player one's saved progress to the level-three elevators
and leaves player two at the opening. It follows four alternating turns
through falls and barrel hits, checking each player's board and height.
Additional tests inject 324 pairs of scores at the last-life decision to
check ties, displaced entries and the cutoffs for all five places. A
cocktail control test injects a tie at 6,100 points, exercises all thirty
cursor positions, lets player one time out and submits player two's entry.

Separate probes exercise all 65,536 rider positions, 50,880 airborne
contacts, both jump widths over springs and every conveyor row. The jump
tests include overlapping fireballs and the two contact boxes at Kong's
feet. Only girders award multiple hits on a single jump.

With both the archive and `--native`, [tests/native.rs](tests/native.rs)
replays nine original runs. Four cover the first 600 active ticks with
both start modes at DIP values 0 and 255. One upright solo run follows
a stationary player through the first hit, death and respawn. Two runs
cover the level-three route through registration and two consecutive
attract cycles. Another inserts a coin after the demo lights the oil drum,
checks that the flame stays hidden and follows the blinking label through
a second coin. The final replay covers both players through game over.
Each linked target executes 39,502 frames, compares 37,335 complete tile and
sprite snapshots, and checks 20,877 player and motion records. The archive-free
self-test also checks takeoff, landing, the first throw and level 22.

## Size and frame cost

The four gameplay entry points above give these optimized sizes, excluding
the test harness, target adapter and graphics. All initialized RAM sizes
were zero.

| CPU | Code bytes | Constant bytes | Total bytes |
| --- | ---: | ---: | ---: |
| Z80 | 22,471 | 1,907 | 24,378 |
| 6502 | 25,038 | 2,011 | 27,049 |

The linked replay counts instructions and clocks for the 13,122 ticks that
**begin** in active play. This includes the test entry, interrupt logic,
queue drain and one idle pass. The opening, death animation, video transfer
and audio synthesis are outside the measurement. These figures describe
the tested routes and this compiler build.

| CPU | Mean instructions | Clock unit | Mean | 95th percentile | Maximum |
| --- | ---: | --- | ---: | ---: | ---: |
| Z80 | 2,500 | T-states | 22,342 | 33,511 | 48,322 |
| 6502 | 3,475 | cycles | 10,346 | 15,133 | 21,991 |
