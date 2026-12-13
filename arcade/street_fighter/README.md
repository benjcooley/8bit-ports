# Street Fighter · Arcade

[Portable C](street_fighter_arcade.c) · [Remaining work](UNFINISHED.md)

Choose a country, see the matchup portraits and watch the first round
open on the selected stage. The SDL2 preview accepts one or two players.
**It stops at the opening HUD before either fighter enters.** The portable
C core handles cabinet inputs, foreground tasks and the sound queue.
The Z80 music port covers FM initialization and command filtering.

## Try the menu

From the cc8b checkout, use a C99 compiler, SDL2 with `sdl2-config` and
the local SFE archive. The launcher extracts text, graphics, tile maps
and palettes into memory. The game runs as C.

```sh
python3 -B ports/arcade/street_fighter/preview/run.py ~/Downloads/sf.zip
```

Press **5** or **6** for a coin. Use **1** for one player or **2** for two
players with at least two credits. Move with the **arrow keys** and press
**Space** for a pressure pulse. **R** resets and **Esc** exits. The preview
holds a static logo during the insert prompt. After confirmation it shows
the chosen flag, player portraits, ROUND 1 and the stage with the score
and energy bars. The window title marks the end of the test. Sound
commands are queued but there is no audio playback.

Add `--check` to run both Start paths, insufficient credit, selection,
confirmation, the 414-tick introduction and reset without a window. The
adapter writes captures to `build/street-fighter-preview/` and checks 14
scrolling scenes against fingerprints from a separate plane decoder.

## What runs

The cabinet adapter supplies four pressure bytes in player order, four
active-high coin switch bits and a pair of packed stick readings. The two
game selectors choose which pad histories advance. A pressure below 15
arms a pad. A later reading above 15 starts a hit. The peak survives until
two consecutive readings fall below it. On the next poll the game accepts
the peak if the press lasted fewer than 15 samples.

Call `sf_game_reset(dips)`, then `sf_game_tick(starts)` once per tick.
Set bit 0 for one player or bit 1 for two players. The game tick calls
the cabinet interrupt internally and stops when `sf_round.step` reaches
`SF_ROUND_READY`. For the isolated menu test use `sf_front_reset` and
`sf_front_tick` through country confirmation.

For the cabinet alone call `sf_cabinet_reset(dips)` with the low six board switch bits, then
`sf_cabinet_tick()` once per interrupt. A return value of one requests a
sound latch write, including the idle word `$FFFF`. An inhibited tick
samples pressure and coins and leaves the sound queue and task timers
alone. Use `sf_queue_sound(command)` for an unconditional enqueue. The
producer can wrap onto an unread command.

| Original program | C behavior |
| --- | --- |
| 68000 `$3A030`, `$3A318` | Set coin ratios for four switches from two DIP fields |
| 68000 `$3A080`, `$3A3C4`, `$3A46A` | Select sides, capture pad peaks and time out long presses |
| 68000 `$3A0F2`, `$3A330` | Count releases after 1–99 active ticks |
| 68000 `$3A778`, `$3A7F0`, `$3A160` | Initialize, enqueue and publish 16-bit commands |
| 68000 `$3A19E` | Wake sleeping tasks when their byte delays reach zero |
| 68000 `$47144` | Apply coin ratios and time the four meter outputs |
| 68000 `$3E336`, `$3CE90` | Blink insert and start prompts, check and debit credits |
| 68000 `$3D1A6` | Choose and confirm one of four countries |
| 68000 `$3D334`, `$3D598`, `$4389A` | Bind the two controllers and select the first opponent |
| 68000 `$41334`, `$3E772` | Schedule the country, matchup and round notices |
| 68000 `$3EB64`, `$3D806` | Reveal the stage and draw the opening HUD |
| Music Z80 `$0070`, `$019D` | Reset the FM device and decide when to dispatch a new cue |

## Reproduce the checks

Run from the enclosing cc8b checkout. Use your local SFE archive, a C99
compiler and Python 3. For native checks build cc8b and its assemblers,
install Rust with Cargo, and put ca65, ld65 and Pasmo on your path.
The Rust runner uses the locked `m65c816` 0.2.4 dependency.

```sh
game=ports/arcade/street_fighter
python3 -m venv build/sf-checks
py=build/sf-checks/bin/python
"$py" -m pip install unicorn==2.1.4 capstone==5.0.9
"$py" -B "$game/tests/run.py" ~/Downloads/sf.zip --cc clang --cc gcc-16 --native
"$py" -B "$game/tests/run.py" ~/Downloads/sf.zip --cc clang --native --debug-contracts
"$py" -B "$game/tests/front.py" ~/Downloads/sf.zip --cc clang --cc gcc-16 --native
"$py" -B "$game/tests/front.py" ~/Downloads/sf.zip --cc clang --native --debug-contracts
"$py" -B "$game/tests/handoff.py" ~/Downloads/sf.zip --cc clang --cc gcc-16 --native
"$py" -B "$game/tests/handoff.py" ~/Downloads/sf.zip --cc clang --native --debug-contracts
"$py" -B "$game/tests/listings.py" ~/Downloads/sf.zip
```

The host-only comparison works without `--native`. Pass only the **--cc**
options for compilers installed on your machine. Capstone is needed only
to generate local listings.

### Menu and credit tasks

The [foreground test](tests/front.py) starts at the insert and credit
tasks with a ready board, initialized control table and blank text plane.
It runs the SFE interrupt and original task instructions. A test scheduler
handles the create, cancel and sleep traps, preserving CPU contexts and
resuming slots 1, 3 and 7 in order. Execution stops at `$3D334` after
confirmation. This skips the boot sequence and attract animation.

Clang and GCC 16 matched the checked cabinet, credit and selection state
and all 2,048 text cells on **21,644 ticks**. All 64 DIP pairs were tried
on each chute. The 18 start scenarios cover one to three credits, all
three Start masks, all 16 direction masks and both pressure pads. Four
starts failed for insufficient credit and 14 reached country confirmation.
The comparison covers tile words before the preview adds its static logo
or holds its last frame. Pixel colors still need a display reference.

The [native replay](tests/front.rs) matched the host state on each tick
with optimization and again with debug contracts. Each row includes
the cabinet, menu and credit logic linked together at `-O1` with only
`sf_front_reset` and `sf_front_tick` exported. Rendering, device I/O
and music playback are excluded.

| Target | Code bytes | Constants | BSS | Fast storage including scratch | Mean tick instructions | Mean clocks | Peak clocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 6502 | 2,433 | 28 | 101 | 120 | 485.9 | 1,457.2 | 2,497 |
| Z80 | 1,971 | 28 | 190 | — | 527.3 | 4,611.2 | 7,288 |
| 65816 | 2,382 | 28 | 101 | 120 | 485.1 | 1,462.5 | 2,498 |

### First round handoff in the original program

[The reference replay](tests/handoff.py) follows all four country choices
for both one and two players. The C game and the original SFE program
run from the insert prompt through `$3D922`. The test resumes the
presentation task in slot 2 between slots 1 and 3. It uses the same ready
board, one coin per player, Start, two single-direction inputs and a first
pad sequence of 15, 16, 180, 180, 50, 0, 0. All controls are then released.

With the four-country setting, the route byte at `A5+$726` loads fifteen
tables at `A5+$748`. The first encounter starts with `+$723` and `+$724`
both zero. The opponent lookup at `$4389A` uses the first table and entry
`2 * country_progress + opponent_in_country`. For one player it writes
the descriptor to `A5+$716`. For two players it skips the CPU opponent.

| Route | Direction | Country | Cue | First opponent and descriptor | Layer offsets at handoff |
| ---: | --- | --- | ---: | ---: | --- |
| 0 | Up, left | Japan | `$8F` | Retsu `$169CE` | `$1D40`, `$1800` |
| 1 | Down, right | China | `$92` | Lee `$1711E` | `$2C40`, `$3E00` |
| 2 | Up, right | U.S.A. | `$90` | Joe `$16EAE` | `$24C0`, `$2B00` |
| 3 | Down, left | England | `$91` | Birdie `$175FE` | `$33C0`, `$5100` |

Count the entry to `$3D334` as tick zero. The menu requests each sequence
through `$41334` and waits for slot 2 to clear bit 5 of `A5+$728`.
The cue ticks below record calls at `$3A7B6` before latch delivery.

| Tick | Event |
| ---: | --- |
| 1–2 | Request 2, then the country cue |
| 93 | Request 4 and matchup cue `$33` |
| 245 | Request 5 for the round announcement |
| 251 | Cue `$97`, then `$0B` |
| 409, 411 | Cue `$27`, then `$3F` |
| 414 | Both controllers bound and HUD initialized at `$3D922` |

At this boundary A4 is `$FFE000` and A5 is `$FF8000`. Actors at
`A4+$400` and `A4+$A00` point at their own and opposing control records
at offsets `+$38` and `+$3C`. Player one uses `A5+$6B0`. Side mode 2
selects the CPU record at `A5+$704` and mode 1 selects player two at
`A5+$6DA`. Two-player play uses Ken in each matchup. The C core stores
controller identities and a descriptor index. The test translates these
into board pointers for comparison. The fighters' sprite records and AI
tables remain to be translated.

Clang and GCC 16 matched the cabinet state, task waits, cue queue and all
2,048 text cells on **4,392 ticks**. From confirmation onward the check
also compares layer enables and scroll offsets, controller bindings and
the opponent descriptor. The 49-column text wipe starts on tick 311 and
advances every other tick. The preview decodes the scrolling planes from
the local chips. Colors and priority still need a board capture.

The three linked targets matched the host with and without optimization.
The `-O1` measurements below include all code reachable from
`sf_game_reset` and `sf_game_tick`. They exclude rendering and audio
playback. These are totals for the new entry points, including the menu.

| Target | Code bytes | Constants | BSS | Fast storage including scratch | Mean tick instructions | Mean clocks | Peak clocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 6502 | 3,124 | 84 | 111 | 128 | 490.1 | 1,466.2 | 2,698 |
| Z80 | 2,603 | 52 | 205 | — | 531.3 | 4,632.7 | 7,616 |
| 65816 | 3,078 | 84 | 111 | 128 | 489.5 | 1,471.1 | 2,699 |

### Cabinet processor

The [reference test](tests/run.py) interleaves the 64 KiB chips
`sfe-19`–`sfe-21` on even addresses and `sfe-22`–`sfe-24` on odd addresses,
then verifies the assembled image by SHA-256. The reset stack is
`$FF81A2`, the reset vector is `$03A000`, and the interrupt handler is at
`$03A078`. Unicorn runs the original 68000 instructions. The test skips
video initialization, keeps the palette transfer inactive, supplies a
ready board, seeds the external sound latch with `$FFFF`, and stops before
the interrupt return. It checks the ordered acknowledge and latch writes,
then compares 114 bytes of named state after each operation.

Clang, GCC 16 and the [linked 6502, Z80 and 65816 replays](tests/native.rs)
matched all **23,490 snapshots**. Each target ran both optimized code and
unoptimized code with debug contracts enabled.
There were 65 resets, 385 sound enqueues and 23,040 interrupts.

- All 64 coin DIP pairs ran on dirty board RAM. A 4,096-tick stream
  exercised one warm reset, queue wrap, input inhibition and switch
  holds of 1, 99, 100 and 101 ticks.
- The remaining 18,944 ticks started from injected state. They covered
  all 256 selection bytes with nine side masks, every peak/sample byte
  pair across four pads with one prior decline, and all 256 press ages
  paired with all byte values of the task delay.

The five exported entry points linked with cc8b at `-O1` with optional
audio writes unbound. The peak tick counts refer to these input cases.
Video traffic, foreground tasks, music work and device access are excluded.

| Target | Code bytes | Constants | BSS | Fast storage including scratch | Mean tick instructions | Mean clocks | Peak clocks |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 6502 | 1,293 | 16 | 81 | 108 | 596.4 | 1,743.1 | 2,568 |
| Z80 | 1,062 | 16 | 165 | — | 564.8 | 4,767.5 | 6,689 |
| 65816 | 1,267 | 16 | 81 | 108 | 596.4 | 1,744.6 | 2,570 |

The [listing generator](tests/listings.py) writes private raw and annotated
listings beside the C file. It decodes 1,793 aligned 68000 instructions
as comments on byte directives and checks the complete 393,216-byte
image by reading those bytes back. The toolchain lacks a 68000 backend,
so this checks data preservation only. The Z80 music listings assemble
back to the original bytes with as8b. The listings and archive stay local.

### Music processor

`sf_music_reset()` mutes 32 FM operators, releases eight keys and programs
both timers. On timer B, pass the low byte of the current latch to
`sf_music_poll()`. It returns one when the chip reaches cue dispatch. A held
command fires once. Sending `$FF` allows the same command to fire again.

```sh
python3 -B ports/arcade/street_fighter/tests/music.py ~/Downloads/sf.zip --cc clang
python3 -B ports/arcade/street_fighter/tests/music.py ~/Downloads/sf.zip --cc gcc-16
```

The [music test](tests/music.py) round-trips `sf-02.bin` with da8b and
as8b and runs the original Z80 instructions at `$0070` and `$019D`.
Clang, GCC 16 and the three linked builds matched all 46 ordered writes
on clean and dirty reset and all 65,536 prior/current latch pairs.

| Music command filter | Mean instructions | Mean clocks | Peak clocks | Reset and filter code bytes |
| --- | ---: | ---: | ---: | ---: |
| Original Z80 | 8.5 | 72.0 | 89 | — |
| cc8b Z80 | 12.5 | 124.3 | 148 | 205 |
| cc8b 6502 | 9.5 | 30.0 | 34 | 170 |
| cc8b 65816 | 9.0 | 29.0 | 32 | 160 |

The original Z80 measurement ends at return or dispatch. The exported
C function also returns a flag to its caller. The code sizes include the
volatile test ports. The check assumes a ready FM device. Device waits,
timer spacing, cue playback and sample decoding remain open.

The host handoff check sends the first three commands, observes the
empty queue, then queues the same cue again. It samples once per active
cabinet interrupt. Hardware timer scheduling still needs verification.
