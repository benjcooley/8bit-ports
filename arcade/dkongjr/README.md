# Donkey Kong Jr. movement and foreground tasks

**[Unfinished · Current progress and next checkpoint](UNFINISHED.md)**

[dkongjr_arcade.c](dkongjr_arcade.c) advances a prepared turn through the
spawn countdown, draws both player halves and handles walking, turning and
jump flight. Both feet can land on a fixed platform. The player reverses
at walls and enters the loss phase below the screen. The translated
interrupt ends at the first enemy update at `$1983`. Vines and moving
platforms remain open. Only the tests use the archive and local listings.

| Main CPU address | Translated behavior |
| --- | --- |
| `$0066..00DF`, `$0057`, `$06FE` | Sample the selected stick, detect a jump press, decrement the frame, mix the idle count into the random byte and dispatch spawn or active play. |
| `$017B..01B9` | Accept a coin after release, count complete groups and queue a packed credit update during gameplay. |
| `$00E0..011B`, `$3831`, `$0C2F` | Step the effect timers and publish eleven ordered sound commands. |
| `$1247..127B`, `$4F24..4F39` | Count down the spawn timer, choose coordinates by stage, initialize the player, advance phase and enqueue task 6 with parameter 1. |
| `$197A..1982`, `$1E0F`, `$1E4A`, `$18DD` | Toggle the palette every sixteen frames, expire an existing points display and gate movement during a pause. |
| `$1AC3..1B03`, `$1B55`, `$598F`, `$241F` | Count down recovery, restore the jump lock, test the sides and apply the upper-left wall outside stage three. |
| `$1C8F..1CF1`, `$3009`, `$11FA` | Advance the walking cycle, select the footstep sound and clamp X on the upper ledge. |
| `$1B6E..1BB1`, `$3A59`, `$5812` | Set jump direction, fractional velocity, takeoff height, pose and jump effect. |
| `$1BB2..1C05`, `$239C`, `$2407`, `$4792`, `$58BD` | Integrate both 8.8 coordinates, apply lift and gravity, reverse at a side wall and stop a fall at Y = 248. |
| `$2B53`, `$2B9B`, `$2FF0`, `$5225` | Probe two feet for the top edge of a solid character in the rotated map. |
| `$1C08..1C8E`, `$54A9`, `$5855..5896` | Track descent on an empty stage, flag long falls, align the landing, request sound and start four recovery ticks. |
| `$4095..409B`, `$40AA..40F3` | Refresh the two sprite halves at `$694C` and `$6954`, exchanging X positions when bit 7 of the second code is set. |
| `$0291..02A3`, `$309F..30BC` | Initialize the 32-slot queue and drop a request when its writer points to a busy slot. |
| `$02BD..0314` | Consume one request, release its slot before dispatch and wrap offsets. Run idle work when the queue is empty. |
| `$051C..056A`, `$11B9..11D0` | Add the selected award in packed decimal, redraw the active score and update the high score on a strict win. |
| `$056B..05E8` | Clear or redraw one score or all three. Each row has six digits, including leading zeros. |
| `$06B8..06FD` | Draw the remaining lives, cap the level at 43 and honor the no-credit gate. |
| `$0315..034F`, `$0350..037E` | Blink the player labels and award a single extra life using the selected packed score. |
| `$037F..03A1`, `$563C..5640`, `$03A2..03FA` | Update the frame dividers and speed byte and step the stage-gated idle sprite. |

## Hardware bindings

The default record holds sparse outputs for comparison with the original.
Bind `EB_HW_TILE_WRITE` to receive zero-based tile offsets for scores, labels
and remaining lives. Bind `EB_HW_SPRITE_WRITE` for the two player halves in
slots 19 and 21. Each override removes the corresponding output fields.
Stage sprite writes for presentation at the start of the next vertical
blank. The original transfers the previous sprite buffer before polling
the controls. The [adapter test](tests/test_hw.c) checks tile locations,
all 65,536 pose and horizontal position pairs, control sampling and coins.

Bind `EB_HW_TILE_READ` for floor tests, or load the default 1,024-byte
`dkjr_terrain` array with the stage tiles. A pixel at (x, y) maps to
`(31 - (x >> 3)) * 32 + (y >> 3)`. Codes `$D0..FF` are solid. Both
the foot and the pixel three rows above it are sampled in the same
column. A tile reader removes the separate terrain array. The fixed
floor fixture places `$D0` across tile row 19 below a launch at Y = 144.

Binding both `EB_HW_ACTIONS` and `EB_HW_SYSTEM` enables `dkjr_hw_frame()`.
It samples both players and then the system once. The upright cabinet
shares the first stick. A table cabinet selects the second stick on
player two's turn. Both coin inputs feed the same latch.

`EB_HW_AUDIO_COMMAND` receives effect levels 0 through 6, auxiliary gate 7,
the current tune 8, its gate 9 and music selector 10 in that order.
The values are levels or selections. Holding a gate high does not restart
the sound. A temporary selection overrides the tune through its final
tick. A footstep also writes command 11 to select walking or climbing
sound at `$7D07`. Its three-tick effect begins on the next interrupt. The
adapter receives one `EB_HW_AUDIO_COMMIT()` after the commands on each
enabled frame. With `no_credit` set, the regular sound and input scans
are skipped.

## Calling the C code

A driver can include the C file, zero the two state records on cold boot,
call `dkjr_reset_queue()` once and set
`dkjr_game.stage`, `phase = DKJR_SPAWN`, `wait`, `lives` and `level`. Set
`coins_needed` and `credits_given` to 1 for one credit per coin. Set the bonus
threshold in packed thousands, for example `0x10` for 10,000. Keep
`scores` in little-endian packed decimal, three bytes each for P1, P2 and the
high score, in that order. The `score_tiles` array follows the same row
order with the most significant digit first. For a turn in progress set `awarded` to one if the bonus has already been paid.

Call `dkjr_frame(first, second, system)` once per vertical blank with
portable action and system bits, or use `dkjr_hw_frame()`. Run the
foreground between vertical blanks. Its idle count affects the next random
byte. The tick that sets `phase` to `DKJR_PLAY` finishes the spawn. The next
tick runs `dkjr_move_player()` unless paused. Set `cabinet_mode = 3` for
gameplay or 1 for the demonstration's separate fall exit. The driver must clear
`dkjr_player` when preparing a fresh attempt. The original spawn routine
sets only selected fields. Keep credits and scores in `dkjr_game` across
attempts.

Holding a direction advances one pixel on each of three ticks and changes
the pose in place on the fourth. The first step after spawn has only one
movement tick left. Right takes priority when both directions are held,
unless the right wall blocks it. Jumping sets a horizontal velocity of
−½, 0 or +½ pixel per tick and upward lift of 1 + 72/256. The jump tick
keeps the previously staged sprites. On each subsequent tick, the player
moves horizontally, subtracts lift from Y and adds 8, 24, 40, ... subpixels
of gravity. On a normal level jump the descent flag sets on tick 20,
the player lands on tick 42 and the standing pose returns on tick 46.
A drop of at least 24 pixels without a landing sets the long-fall flag.
A fall to Y = 248 ends the turn at phase 13 in gameplay or 4 in the demo.

The spawn phase calls `dkjr_setup_player()`. A zero timer wraps to
255. While waiting it returns zero. On expiry it requests `0x0601` and
returns that word even if the busy queue drops it. The queue uses byte
offsets relative to `$60C0`. Reset and enqueue maintain the even offsets.

Call `dkjr_run_task()` for each foreground pass. An empty queue runs idle
work and returns `0xFFFF`. Otherwise the return value contains the decoded
task number in the high byte and its parameter in the low byte.

Task 0 uses the award index from the queue. Index `$14` reads the next
three bytes after the regular award table and adds 17,794. Index `$15`
adds 1,200 and higher indices add 1,600. The credit gate suppresses all
three score writes and display changes. An idle poll can then award a
bonus life for a score that crossed the threshold.

Task 1 clears and redraws a score. Task 2 redraws it without clearing.
Use parameter 0 for P1, 1 for P2, 2 for the high score and 3 for all.
A clear request outside this range is treated as a single clear of all
scores, avoiding the original's nested, repeated clears. Task 6
updates the seven modeled life-tile positions in the range supported by
the original cabinet settings and one extra life. Tasks 3 through 5
currently stop at the handler boundary. Idle work increments
`idle_counter` on every empty pass while
the speed and sprite updates occur only once per distinct frame.

## Reproduce the comparison

Run from the enclosing tools checkout with a local copy of the program archive.

```sh
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --cc clang
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --cc gcc-16
```

[The test launcher](tests/run.py) locates three 8 KiB chips by size and CRC,
verifies each SHA-1 and maps the halves and quarters in CPU address order.
[The original-byte runner](tests/test_rom.c) executes the verified instructions
and checks every modeled field against the C result. Add `--listings` to
reassemble both supplied local listings with as8b. Add `--native` to replay
the checked calls on [both linked binaries](tests/native.rs). These options
need the release tools, Rust, Pasmo and ca65/ld65.

```sh
make cc8b as8b
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --listings --native
```

The host compares **842,890 snapshots** with instructions from the local
program. With `--native`, the independent Z80 runner checks **71,648**
additional host snapshots against the supplied code at `$1AC3`.
Each linked run replays **914,538 snapshots**, checking 168 game bytes,
30 player bytes and the applicable return value. The builds cover both
CPUs at `-O0` and `-O1` plus a 6502 `-O1 --debug-contracts` build with
`-DDKJR_PLAYER_IN_RAM`. The host also checks the order of the sound
commands and compares the footstep selector writes with the board.

- 565,578 cases cover the earlier queue, score, bonus, spawn and sprite
  routines. They include every stage/timer pair, pose/X pair, queue payload
  word, producer offset and marker pair, packed thousands and bonus threshold
  for both players, level and period pair, and idle sprite mode and timer.
  Score tests include malformed decimal digits, ties, rollover, all award
  indices and an extra life awarded once after crossing 10,000.
- 65,536 frame/idle pairs and 6,200 calls across sixteen countdown sequences
  exercise the input latch, coins, audio timers, spawn request and foreground
  work. The sequences start on each stage with waits of 0, 1, 2 or 255.
- 203,772 direct movement calls cover the groups below. The two wall cases
  use every X/Y pair on stages one and three with left held. Another 65,536
  cases combine every input byte and pose, split by the jump edge. Stride
  tests vary every timer, both directions, five stride values and two lock
  settings. Direction tests include every X with neither, either or both
  directions. Recovery covers all nonzero timers, both climb states and
  both saved lock values.
- 768 active interrupts exercise popup expiration with poses 4, 132 and 5.
  Four further sequences start with an injected stage and spawn timer.
  Each checks 130 interrupts and 129 foreground polls, walking right for
  64 ticks, reversing for 64 and jumping left. From spawn through takeoff
  the host retains live state. The native runners restore each checked
  snapshot independently.
- The [flight runner](tests/flight.rs) handles the original alternate
  flags, indexed bits, restart calls and repeated vine searches. The
  board has empty object and vine tables. Sixteen continuous jumps exercise
  all four stages and four direction combinations for 46 ticks each.
  Another 65,536 cases cover every pair of X/Y fractions while varying
  launch images, tick values and directions. There are 768 reversals
  across three walls, 4,096 tile/foot/row cases and 512 Y/mode cases.
  The hardware binding repeats a complete stage-one jump twice and checks
  each sprite write, including the four recovery ticks.

## Matched instruction costs

The second Z80 runner executes both the verified board code and generated
code for the same movement and sprite snapshots. Each cell gives mean
executed instructions and mean T-states or 6502 cycles, including the
return and any helpers. The sprite row measures that helper independently.
Its work is already included in the movement rows where reached.

| Input group | Calls | Original Z80 | cc8b Z80 | cc8b 6502 |
| --- | ---: | ---: | ---: | ---: |
| Left wall | 131,072 | 104.66 / 879.49 | 72.88 / 662.79 | 66.69 / 206.44 |
| Takeoff | 32,768 | 65.75 / 615.50 | 48.25 / 454.75 | 49.25 / 141.75 |
| Input without jump | 32,768 | 140.75 / 1,152.00 | 79.25 / 726.25 | 74.50 / 222.25 |
| Stride | 5,120 | 103.21 / 873.10 | 74.11 / 669.58 | 67.61 / 210.29 |
| Directions | 1,024 | 87.57 / 753.95 | 58.27 / 523.46 | 53.75 / 167.09 |
| Recovery | 1,020 | 14.21 / 143.74 | 9.16 / 84.48 | 11.15 / 31.48 |
| Sprite pair | 65,536 | 41.34 / 329.56 | 33.11 / 296.22 | 31.89 / 96.78 |
| Jump arc with recovery | 736 | 361.60 / 3,594.17 | 204.09 / 1,848.36 | 225.67 / 647.59 |
| Fractions | 65,536 | 360.89 / 3,335.87 | 221.27 / 2,003.68 | 246.52 / 705.29 |
| Reversal | 768 | 500.62 / 5,274.61 | 322.67 / 2,882.38 | 348.77 / 1,020.79 |
| Floor | 4,096 | 364.35 / 3,337.93 | 223.27 / 2,020.08 | 249.09 / 713.41 |
| Fall | 512 | 313.98 / 2,854.66 | 219.23 / 1,979.94 | 241.45 / 692.56 |

The movement cases reached 1,732 distinct board instruction bytes and 74
shared sprite bytes. The optimized Z80 build reached 960 and 71 bytes
respectively. The runner decodes executed PCs and counts each byte once.
The C uses ten bytes of stride tables to replace the original rotation
search. The original scans for enemy, vine and platform contacts even
when the tables are empty. The translated version still omits those
searches. These measurements apply only to the tested paths. The peak
of the 16 jump sequences was 7,885 original T-states, 2,071 compiled
T-states or 724 compiled 6502 cycles.

Testing each action mask explicitly against zero saved 32 Z80 code bytes
by avoiding promotion of the condition to a word. Keeping the sprite offset
in one conditional expression and restoring the flip bit after adding the
partner index reduced the Z80 sprite routine from 84 to 71 bytes. Both
changes passed the enumerated input and sprite domains.

| Optimized build | Code | Constants | Ordinary BSS | Zero page |
| --- | ---: | ---: | ---: | ---: |
| Z80 | 2,759 | 33 | 1,280 | 0 |
| 6502 | 2,769 | 33 | 1,192 | 120 |
| 6502 with player in ordinary RAM | 2,896 | 33 | 1,222 | 92 |

These builds include 1,024 bytes of terrain in ordinary BSS.
The 6502 fast build places the 30 player bytes at `$55..$72`. Zero-page
totals include compiler temporaries. Moving the player into ordinary RAM
increases average stride cost from 210.29 to 225.81 cycles. All sizes
exclude platform adapters. See [UNFINISHED.md](UNFINISHED.md) for the
untested paths and the next milestone.
