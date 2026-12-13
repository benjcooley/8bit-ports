# Donkey Kong Jr. spawn frames and foreground tasks

**[Unfinished · Current progress and next checkpoint](UNFINISHED.md)**

[dkongjr_arcade.c](dkongjr_arcade.c) advances a prepared turn through the
spawn countdown, draws the player and processes the lives request. The
following vertical blank reaches the active-play call at `$197A`. Movement
and collisions remain unfinished. The code runs independently of the program
archive and assembly listings.

| Main CPU address | Translated behavior |
| --- | --- |
| `$0066..00DF`, `$0057`, `$06FE` | Sample the selected stick, detect a jump press, decrement the frame, mix the idle count into the random byte and dispatch the gameplay spawn phase. |
| `$017B..01B9` | Accept a coin after release, count complete groups and queue a packed credit update during gameplay. |
| `$00E0..011B`, `$3831`, `$0C2F` | Step the effect timers and publish eleven ordered sound commands. |
| `$1247..127B`, `$4F24..4F39` | Count down the spawn timer, choose coordinates by stage, initialize the player, advance phase and enqueue task 6 with parameter 1. |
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

Binding both `EB_HW_ACTIONS` and `EB_HW_SYSTEM` enables `dkjr_hw_frame()`.
It samples both players and then the system once. The upright cabinet
shares the first stick. A table cabinet selects the second stick on
player two's turn. Both coin inputs feed the same latch.

`EB_HW_AUDIO_COMMAND` receives effect levels 0 through 6, auxiliary gate 7,
the current tune 8, its gate 9 and music selector 10 in that order.
The values are levels or selections. Holding a gate high does not restart
the sound. A temporary selection overrides the tune through its final
tick. The adapter receives one `EB_HW_AUDIO_COMMIT()` per enabled frame.
With `no_credit` set, the sound timers and input latch stay unchanged.

## Calling the C code

A driver can include the C file, call `dkjr_reset_queue()` once and set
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
tick runs the common frame work up to the active-play dispatch boundary.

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

Run from the repository root with a local copy of the program archive.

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

The 637,314 comparisons include 65,536 frame/idle pairs and 6,200 calls
in sequences spanning all four stages and starting timers 0, 1, 2 and
255. Each sequence checks the queued lives task, repeated idle polls and
the next interrupt through the entry to `$197A`. The host checks all eleven
sound values against the original output ports and the order of the C
commands. Native replays check the resulting 167 bytes of modeled state
and applicable return values for each call.

The remaining 565,578 comparisons include every stage/timer pair, pose/X pair,
queue payload word, producer offset and marker pair, packed thousands byte
and threshold pair for both players, level and period pair, and idle sprite
mode and remaining-time pair. Other checks include queue overflow, seven
life counts, every blink phase, both credit states, the active-player and
stage gates, and repeated polls within one frame. The scoring checks cover
all 256 award indices on both players with and without credit, decimal
rollover, ties, each possible byte at each score position with zero or
nine-filled neighbors, all redraw parameters and all four valid clear
parameters. A queue-wrap case crosses 10,000 points and checks that two
idle polls award exactly one life. Each comparison covers
the modeled state and return value. The input domains are tested separately.
Timing, bus-write order, interrupt interleaving and all possible combinations
of live state remain unverified.

For this slice the optimized whole-program builds measured 1,729 Z80 code
bytes and 1,797 6502 code bytes with 23 bytes of constant data each. BSS
used 225 and 167 bytes respectively. The 6502 build used 92 zero-page
bytes. These sizes exclude any platform adapter.

Startup, service and reset handling, remaining task handlers, stage
progression, movement, collisions, sound synthesis and rendering remain open.
