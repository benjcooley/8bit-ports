# Galaga arcade front end and display

**[Unfinished · Current progress and next checkpoint](UNFINISHED.md)**

[galaga_arcade.c](galaga_arcade.c) translates selected main CPU routines into
portable C99. They produce tile and color RAM, start-screen sprite records,
credit transitions and player state. The foreground now announces the stage
and stops at the badge drawing call at $01BC. A complete scheduler, service
tests, active gameplay, secondary CPUs, hardware input, graphics and audio
drivers remain open.

| Main CPU address | C entry point | Behavior |
| --- | --- | --- |
| $0020 | `galaga_step_screen(address)` | Subtract a 32-byte column stride with word wraparound. |
| $0160 | `galaga_clear_screen()` | Clear the playfield and initialize color bands. |
| $0030, $13B5 | `galaga_draw_message(table, id, address)` | Draw text and return the next tile address. |
| $039D through $03D7, $043D | `galaga_start_prompt(table, first, second)` | Draw the copyright, start instruction and up to three extra-life thresholds with their sprites. |
| $03D8 through $0413, $003C, $127B | `galaga_begin_game(table, reserves)` | Poll for a start, reset objects and player state, initialize scores and start the eight-count delay. |
| $0414 through $043C | `galaga_finish_start(table, first_bonus)` | Poll the delay, draw the next text, initialize both players’ bonus thresholds and advance to $060F. |
| $0466 | `galaga_init_scores(reserves)` | Set both reserve counts and the one- or two-player score fields. |
| $060F, $0185 through $01BB | `galaga_announce_stage(table)` | Advance the stage, draw its number or challenge heading, request challenge audio and set the stage delay. |
| $0935 | `galaga_flash_players(frame)` | Blink the active player's label on bit 4 of the frame counter. |
| $0977 through $0A26 | `galaga_credit_task(credits)` | Process credit changes, the play clock and the service-test jump. |

## Exercise a start

Use `-I compiler/include` for the packed-decimal support header. A driver
can include the single C source to access `galaga_front`, `galaga_prompt`,
`galaga_bonus_cursor`, `galaga_start`, `galaga_start_latch` and `galaga_video`.
Begin with cleared state. This sequence uses the controller output for a
two-player start.

```c
galaga_front.mode = GALAGA_ATTRACT;
galaga_credit_task(0x02u);             /* Two credits, mode becomes WAIT_START. */
galaga_clear_screen();
galaga_start_prompt(table, 2u, 7u);    /* Bonuses at 20,000 and every 70,000. */
galaga_credit_task(0x00u);             /* Both spent, mode becomes PLAYING. */
galaga_begin_game(table, reserves);    /* Returns 1. The countdown starts at 8. */
/* The driver supplies the timer updates at $92AF between calls. */
galaga_start.delay = 0u;               /* Skip ahead to the end of the delay. */
galaga_finish_start(table, 2u);        /* Returns 1. Next foreground PC is $060F. */
galaga_announce_stage(table);          /* Draws STAGE 1 and sets a separate delay. */
galaga_flash_players(frame);
```

Call the current poll once per update. A zero return leaves that phase
waiting. A one advances to the next phase. The driver supplies timer
updates independently of the polls. The four object planes each hold 128
bytes. The start clears three planes and updates only the ten code/color
pairs at $8B64 through $8B77. A volatile byte records the $A005 pulse.

Call `galaga_announce_stage` once after the countdown releases. The active
player bank holds a byte counter at $9821 that wraps from 255 to zero. The
regular heading uses message 6 and appends the decimal number without changing
digit colors. Stages 3, 7, 11 and every fourth stage thereafter use message 7,
request sound 13 and start with eight targets in the group. Regular stages
leave the sound request untouched. Both paths set the display phase and
the stage delay at $92AE to 3. The driver must still schedule badge drawing
and the subsequent wait.

The board supplies packed credits. A decrease of one or two credits selects
the player count. The previous credit byte controls the FREE PLAY display
when it equals $A0. Input $BB returns 1 to indicate a transfer to $336C.
All other inputs return 0. During play the task advances a four-byte BCD
clock with 60 ticks per second. The sound request block preserves $9AA8
when entering the start prompt. These calls demonstrate state transitions.
The interrupt schedule and work between them remain the driver's responsibility.

The bonus bytes at $9980 and $9981 give points in units of 10,000.
$FF ends the list. A set high bit on the second amount suppresses the
repeating bonus. Use the supplied message table for the start screen.
Slots left unused by the prompt keep their incoming values, so clear sprite
state before transitioning from an earlier display.

## Tile and message layout

`galaga_video[0..1023]` represents tile RAM at $8000 through $83FF. The
next 1,024 bytes represent colors at $8400 through $87FF. The first color
band starts at $87BF, the last byte copied by the second LDIR. The final
cell at $87FF stays unchanged.

To send writes directly to a device, define `EB_HW_TILE_WRITE(cell, value)`
and `EB_HW_COLOR_WRITE(cell, value)` before including the C file. Each
operation receives a cell from 0 through 1023 in its own plane. Alternatively,
define `EB_HW_TILE_BASE` and `EB_HW_COLOR_BASE` for contiguous mapped planes.
Overriding both writers removes the 2 KiB `galaga_video` array. A single
override keeps the original layout for the other plane.

Supply 539 bytes from $13F1 through $160B inclusive as `table`. IDs 1 through
30 index little-endian pointers to a color byte followed by slash-terminated
text. Pass a tile address or zero for the default position. IDs 5, 23, 26
and 30 are continuation strings with no position word. They require an
explicit address. The message routine returns zero for invalid IDs, offsets
or out-of-plane writes. Earlier writes remain visible if text runs off the
plane.

## Reproduce the checks

Run from the toolchain root with a local ZIP or a flat 16 KiB main CPU image.
[The test reader](tests/run.py) finds four 4 KiB banks by CRC and checks
the SHA-256 of the full main CPU program in address order. The optional local
raw and annotated assembly listings both reassemble to that image. The tests
read the chip bytes directly and require no mapping tools.

```sh
python3 -B ports/arcade/galaga/tests/run.py ~/Downloads/galaga.zip --cc clang
cargo build --release --manifest-path compiler/Cargo.toml --bin cc8b
python3 -B ports/arcade/galaga/tests/run.py ~/Downloads/galaga.zip --native
python3 -B ports/arcade/galaga/tests/run.py ~/Downloads/galaga.zip --native --mapped-video
```

The [write recorder](tests/test_video.c) checks the order of overlapping
color fills and the offsets of one- and two-digit credits. The mapped run
repeats the native comparisons with tile and color output at $A000 and
$A400 and checks that the linked programs omit the RAM mirror.

Use `--cc gcc-16` for GNU C or `--cc8b PATH` to select a compiler build.
Native checks require stable Rust, Pasmo, ca65 and ld65. Add `--unoptimized`
for O0 or `--debug-contracts` for native debug guards. The runner exports
just the ten C entry points above. Temporary test vectors occupy about
194 MiB when running the native checks.

[The instruction tests](tests/test_rom.c) and [front-end tests](tests/front.h)
execute the supplied Z80 bytes. [The native runner](tests/native.rs)
compares the linked Z80 and 6502 programs with those results.

| Comparison | Cases per build |
| --- | ---: |
| Every 16-bit tile address | 65,536 |
| Every uniform video seed for screen clear | 256 |
| 30 messages at 32 positions plus 26 default positions | 986 |
| Every pair of bonus threshold bytes, including sprite output | 65,536 |
| All four modes, both player counts and all reserve bytes at $03D8 | 2,048 |
| All 255 nonzero delays and all 256 bonus bytes on release, for both player counts | 1,022 |
| Every previous stage byte, for both player counts | 512 |
| Every old/new credit byte pair in each of four modes | 262,144 |
| All frames, active players, single/two-player selections and modes | 4,096 |
| All reserve counts for one and two players | 512 |

The comparisons cover complete video images, modeled RAM fields and return
values. The clock inputs vary with the credit pairs and include cascaded
rollover. They do not cover all 32-bit clock states, per-cycle timing or
the order of every bus write.

The host additionally replays one- and two-player start sequences with
persistent state and checks 6,000 successive clock and label updates for each.
These scripted calls include the transition into the start prompt, spending
credits, initializing scores, polling the countdown through release and
announcing stage 1. The original scheduler and device timing between those
routines remain unmodeled.

### Stage announcement measurements

The ten-entry optimized build used 1,936 code bytes on Z80 and 2,401 on
6502, plus 15 constant bytes each. Mapping both video planes directly
saved 2,048 RAM bytes on each target and increased code to 1,978 and
2,483 bytes respectively. The message table is supplied by the caller.

The following measurements use ordinary RAM and count every preceding
stage byte once. The original path starts with the call at $060F and
stops before $01BC. Generated calls include their return. Body sizes
exclude shared helpers, while execution counts include them.

| Program | Body bytes | Mean instructions | Mean CPU time | Longest CPU time |
| --- | ---: | ---: | ---: | ---: |
| Original Z80 ($0185 through $01BB) | 55 | 391 | 3,052 T-states | 3,742 T-states |
| cc8b Z80 | 110 | 561 | 5,635 T-states | 8,328 T-states |
| cc8b 6502 | 124 | 777 | 2,157 cycles | 3,205 cycles |

The longer challenge text takes the most time in both generated builds.
The portable writer checks table and plane bounds as it advances. The
original assumes valid input. These instruction-runner measurements omit
interrupts, display contention and device transfers.

### Sprite bindings

Supply `EB_HW_SPRITE_WRITE` and `EB_HW_SPRITES_CLEAR` together for the
bonus illustrations and the transition to a new game. The original object
planes remain shared processor state. The [adapter test](tests/test_video.c)
checks illustration order, clear timing and tile/color write order.
