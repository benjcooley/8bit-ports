# Galaga

[Play on Commander X16](x16/README.md) · [Wildbits K2](k2/README.md) · [Desktop preview](preview/README.md) · [C source](galaga_arcade.c) · [Unfinished work](UNFINISHED.md)

Insert a credit at any point during the score card, flight demonstrations
or rankings. Clear two formations to reach the first challenge on stage 3.
Each hit earns 100 bonus points. Hitting all 40 earns 10,000 instead.
The bonus appears for about three seconds before stage 4 starts automatically.
Another challenge follows every fourth stage.

Once the formation assembles, enemies peel off and fire at the fighter.
Bosses can bring two escorts. The last few attackers can dive repeatedly.
On a hit, surviving enemies return to the grid before the next fighter
spawns. In a two-player game, the next pilot takes over after an ordinary
loss. Each keeps their stage, surviving enemies, score, reserves, shot
counts and any captured fighter. Losing a ship to the beam while a spare
remains keeps the same pilot at the controls.

To fly a pair, let a boss take your ship in its tractor beam while you
still have a spare. On your next life, wait until the boss dives with the
red fighter behind it. Destroy the boss in flight and avoid hitting the
red ship. The freed fighter spins, docks on your right and fires with you.
Losing either half leaves the other under your control.

## Play on a desktop

Run from the enclosing cc8b checkout with Python 3, a C99 compiler, SDL2
development files and `sdl2-config` on your path. Supply your local archive.

```sh
python3 -B ports/arcade/galaga/preview/run.py ~/Downloads/galaga.zip
```

Press **5** then **1**. Steer with **Left** and **Right** and tap **Space**
once per shot. Press **R** to reset or **Esc** to exit. Two credits and
**2** start alternating play on the same controls. Each pilot gets a
results screen after their last fighter. A top-five score earns three
initials. Use **Left** and **Right** to select a letter, space or period,
then **Space** to confirm each one. The table starts at 20,000 points.
Ties follow existing entries. New credits retain the rankings. Reset
clears them.

See the [preview guide](preview/README.md) for controller mappings.

The launcher verifies nine chips and supplies messages, graphics, color
tables, note events and waveforms to the adapter. [The portable C99 source](galaga_arcade.c)
runs the game logic. The original CPU programs are used for reference tests.

## Driving the core

Include `galaga_arcade.c` with `-I compiler/include`. Start from zeroed
storage, call `galaga_reset()` and run `galaga_frame(table, credits, actions)`
once every 16.5 ms. The host passes the current packed-decimal credit
balance. A decrease of one or two credits selects the start. Supply
`EB_ACTION_LEFT`, `EB_ACTION_RIGHT` and `EB_ACTION_PRIMARY` as active-high
bits. The core turns the primary button into one pulse per press.

The 539-byte table covers main CPU `$13F1..$160B`. Its first 30 little-endian
words locate the message colors and text. `galaga_draw_message` accepts zero
for the default destination or a board tile address. Continuation strings
5, 23, 26 and 30 need an explicit address.

| Original routine | Where to follow it in C |
| --- | --- |
| Main `$0977`, `$039D`, `$03D8`, `$0414` | `galaga_credit_task`, `galaga_start_prompt`, `galaga_begin_game`, `galaga_finish_start` |
| Sub `$051F`, main `$1DD8` | `galaga_advance_clock` and `galaga_count_down` share a 32-frame divider |
| Main `$1700`, `$17B2`, `$3214` | Scripted steering and shots, attract sequence and current rankings |
| Main `$0185`, `$117F`, `$137E` | Stage heading, timed badges and reserve fighters |
| Main `$2896`, `$25A2`, `$2916` | Enemy images, wave stream and launch into twelve flight records |
| Sub `$08D3`, `$06F5`, `$0749` | Flight paths, shot movement and contact scan |
| Main `$1DEC`, `$2A90`, `$1DB9`, `$23DD` | Formation motion, hit acceptance, animation and counts |
| Main `$0857`, `$1B6B`, `$1079` | Attack timers, boss escorts and flight allocation |
| Main `$1C07`, sub `$0444–$0472` | Boss selection, capture flight, flyaway and return |
| Main `$21CB`, `$2222`, `$20F2`, `$19B2` | Beam alignment, tiles and pulses, spinning abduction and tow |
| Main `$2000`, `$2188`, sub `$05EE` | Rescue, docking and independent fighter collisions |
| Sub `$034F`, `$03A9`, `$0411` | Bee, butterfly and boss dives, including repeated approaches |
| Sub `$0D63`, main `$1EAA` | Release, aim and move eight enemy shots |
| Sub `$05EE`, main `$081B`, `$04E2` | Fighter collision, explosion, loss and respawn |
| Main `$058E`, `$110C`, `$1D38` | Change pilots, swap player state and scroll the returning formation |
| Main `$0514`, `$0A53`, `$0A72` | Display shots, hits and the board’s rounded hit ratio |
| Main `$0310`, `$3000–$3344` | Seed and update the top five, edit initials and redraw the rankings |
| Main `$1F8F`, `$1F0E`, `$0728` | Steering, fire and scoring |
| Main `$080B`, `$049F`, `$04DC`, `$0632` | Wait for the final effects, announce the next stage and open its entry stream |
| Main `$0650–$06DB` | Challenge hit count, bonus, perfect result and return to play |
| Sound `$0581–$06AA` | [Three-voice note sequencer](sound.h) |

The frame routine orders the two processors' tasks explicitly. Launches
use the previous active flight count. The clipping pass at `$254D` reads
the board's sprite copies from before movement. The C version saves only
32 visibility flags on odd frames. When a hit clears a shot's Y coordinate,
its X still occupies the firing slot until the next tick.

The active player always occupies the first 64-byte bank. Switching
exchanges the pilot records and uses one byte for each of 48 parked
slots. The live bit, sprite family and color retain a damaged boss and
its captive independently. The two score fields stay in tile RAM.
If the switch interrupts an entry wave, the core reconstructs the wave
from its original frame seed and resumes at the saved launch cursor.

## Hardware bindings

`galaga_video` contains 1,024 tile bytes followed by 1,024 color bytes.
The rotated tile map advances by 32 bytes per column. A target can supply
`EB_HW_TILE_READ`, `EB_HW_TILE_WRITE` and `EB_HW_COLOR_WRITE`, or set
`EB_HW_TILE_BASE` and `EB_HW_COLOR_BASE`. Mapping both planes saves 2,048
bytes of RAM. Badge drawing and scoring need tile readback.

The renderer consumes code/color, position and attribute pairs from
`galaga_prompt` for 64 sprite slots. Capture them before each frame and
draw the updated tiles over them. `EB_HW_SPRITE_WRITE` publishes score-card
and bonus illustrations. For live sprites the preview reads the object
planes directly. `EB_HW_AUDIO_COMMAND` records sound requests, including
repeated cues. IDs 0–23 correspond to the request block and 24 carries the
credit increment. Command 25 triggers an approximation of the separate
fighter explosion circuit. [The sequencer](sound.h) tracks music, effects
and credits separately and combines them into three voices. Coins queue
behind earlier credits. Music keeps its place while a higher-priority cue
uses a voice. The adapters suppress demo effects while allowing credit
sounds. The desktop advances the supplied waveforms on the SDL audio
clock. K2 and X16 update their PSGs twice per refresh. Some overlapping
effects still use approximate priorities.

[Star controls](starfield.h) select two of four banks, change one bank
every eight ticks and ramp the scroll rate after launch. A [seeded
generator](preview/stars.py) approximates the hardware dot positions
and colors without consuming gameplay randomness.

## Reproduce the checks

The [runner](tests/run.py) validates the main and motion CPU images from the
ZIP. A flat 16 KiB main image also works and skips motion CPU comparisons.
Native runs require stable Rust, Pasmo, ca65 and ld65. Replace `gcc-16`
with the installed GNU C executable as needed.

```sh
game=ports/arcade/galaga
archive="$HOME/Downloads/galaga.zip"
python3 -B "$game/preview/run.py" "$archive" --check
python3 -B "$game/tests/sound.py" "$archive" --cc clang
python3 -B "$game/tests/run.py" "$archive" --cc gcc-16
cargo build --release --manifest-path compiler/Cargo.toml --bin cc8b
python3 -B "$game/tests/run.py" "$archive" --cc clang --native
python3 -B "$game/tests/run.py" "$archive" --cc gcc-16 --native --mapped-video
python3 -B "$game/tests/run.py" "$archive" --cc clang --native --unoptimized --debug-contracts
python3 -B "$game/tests/run.py" "$archive" --cc gcc-16 --native --unoptimized --mapped-video
```

The instruction comparisons execute selected original routines from
specified input states. Highlights from the full archive run follow.

| Behavior | Host reference coverage | Linked replay coverage per CPU |
| --- | ---: | ---: |
| Old and new credits across four modes | 262,144 | 262,144 |
| Prompt bonus thresholds | 65,536 | 65,536 |
| Clock frame and divider pairs | 65,536 | 65,536 |
| Grid anchors and enemy seeds | 131,072 | 131,072 |
| Wave streams with controlled draws | 1,020 | 1,020 |
| Launch and gate cases | 10,240 | 10,240 |
| Flight record updates | 302,152 | 60,932 |
| Single and dual shot offsets, states, colors and overlaps | 132,128 | 2,456 |
| Formation ticks including clipping | 16,384 | 1,024 |
| Score and bonus cases | 4,096 | 4,096 |

[Session tests](tests/test_session.c) separately compare game state and video
snapshots with both linked programs. Each of two runs covers 1,800 frames.
The first leaves the fighter stationary. A butterfly dives on tick 1,360
and fires on ticks 1,390 and 1,410. The fighter explodes on tick 1,466 and
respawns on tick 1,630. The second run starts with two credits and sweeps
the screen while firing, recording 30 hits, 2,960 points and 12 enemies
left. A three-frame regression starts with two occupied shot slots and
checks a simultaneous hit and fire press. A 5,569-frame run covers the
score card, both demos, the factory rankings and the first line of the
next cycle. A separate 4,288-frame session buys one credit and uses
steering and fire alone to exercise abduction, rescue, paired fire, a
one-sided loss and the destruction of the survivor.

A [two-player replay](tests/routes.h) uses only inputs. The first pilot
returns to seven occupied slots, including a captive. The second returns
to fifteen enemies.
They finish with 3,900 and 2,520 points. The 7,522 ticks include both
results and another paid start. The solo ranking run takes 12,560 ticks.
All seven sessions compare 33,542 ticks plus seven initial snapshots
on each compiler target. Only the three-tick shot test seeds live slots.

The [original CPU tests](tests/turns_rom.h) compare 1,024 bank exchanges
covering all 256 packed values in each slot and 98,176 statistics screens.
[Formation tests](tests/test_formation.c) cover 252 turn scroll ticks. [Ranking checks](tests/initials.h) exercise 32
decisions, 22 insertions and 18,484 editor ticks, supplying the interrupt
clock and input at each original wait loop. Host tests also interrupt
every one of 192 ordinary entry waves and each of the 15 attract steps.
A separate test seeds two tied scores at elimination, confirms the first
name, inserts a coin during the second and spends the credit.

The [desktop replay](preview/check.h) clears two formations with player
inputs alone, rescues a captured fighter, scores 21 challenge hits and
enters stage 4 with 14,200 points. It then advances to stage 5, earns
an extra ship, stops firing, enters `CB.` at 20,260 points and waits for
the first-place tune to finish. Separate host tests seed each hit count
from 0 through 40 and check that the award is paid once. The stage sweep starts each byte value
at READY with the fighter hidden to avoid collisions. It checks 192 full
formations and 64 challenge transitions, including the wrap from 255 to 0.
The mixed groups use a reproducible stage and frame seed. The reference
test supplies the same draws to the original routine at `$25A2` for
255 nonzero stage values and four fighter and captive combinations.

Host checks against the original processors also cover 159,904 attack
scheduler ticks, 1,232 score-card dive ticks, 194,564 ordinary dive ticks,
32,225 repeated dive ticks, 69,632 bomb releases, 8,192 eight-slot
projectile updates and 262,144 single and paired fighter contact positions.
[Attack checks](tests/test_attacks.c) cover 24,320 capture and escort
queue ticks, 56 spin cases, 6,405 updates across all 21 horizontal beam
positions and 5,376 tests of the open aperture. [Motion checks](tests/test_flight.c)
compare another 195,708 updates for the abduction path, miss, return and
orphaned captive. They feed the motion CPU individual handoffs with the
main CPU timer overrides disabled. The flight tests seed motion records
and the fighter contact tests vary one threat at a time. A separate hands-off
session loses all three fighters and starts another game with a credit.

The [sound check](tests/test_sound.c) runs the original sound interrupt
for 900 updates per isolated cue. It compares three voices over 22 cues
(59,400 comparisons), checking volume, pitch while gated and waveform
while audible. It also compares all three voices from the credit cue
through the opening music and stage badge for 64 coin-to-start delays
(173,760 comparisons). Another 54,090 comparisons cover extra coins,
shots during the challenge music and an extra fighter awarded during
regular and perfect challenge results. Ranking music adds 1,930,983
voice comparisons for all five ranks and all 641 exit phases of the
first-place phrase. The final chord begins on the terminating interrupt.

With `sdl2-config` installed, the [SDL callback check](tests/test_audio_callback.c)
verifies silent demo effects, a partial-buffer reset and 368,280 samples
of coin and opening audio across varying request sizes. Video stops
entirely after Start in that test. Add [`--device`](preview/README.md#checks)
to compare a live, muted output callback during two shorter video stalls.

## Size and timing

To measure the core with only the two driver entry points, run the following
after building cc8b.

```sh
mkdir -p build/galaga
for cpu in z80 6502 65816; do
    compiler/target/release/cc8b --whole-program --target "$cpu" -O1 --link \
        --entry galaga_reset --entry galaga_frame ports/arcade/galaga/galaga_arcade.c \
        -o "build/galaga/$cpu.bin"
done
```

| CPU | Code bytes | Constant bytes | Image bytes | BSS bytes | Zero page bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Z80 | 23,059 | 2,044 | 25,103 | 3,632 | — |
| 6502 | 26,240 | 2,128 | 28,368 | 3,496 | 168 |
| 65816 | 25,884 | 2,128 | 28,012 | 3,496 | 168 |

These sizes include the RAM video planes in BSS. The image excludes the
caller-supplied message table, graphics, color PROMs, audio and drivers.
All three builds have zero initialized data bytes.

The optimized native test build exports additional entry points. Its
runner counts the complete `galaga_frame` call for frames 449–1,800 of
each session, excluding input polling, display transfer and sound output.

| CPU and input | Mean instructions | Mean clocks | Peak clocks |
| --- | ---: | ---: | ---: |
| Z80, idle | 6,246.3 | 54,028.4 | 94,081 |
| Z80, moving and firing | 8,718.3 | 72,855.7 | 124,149 |
| 6502, idle | 6,065.2 | 17,215.4 | 29,786 |
| 6502, moving and firing | 7,500.8 | 21,109.2 | 35,713 |

These two core timing windows end before the capture. The
[Commander X16 replays](x16/README.md#checks) also cover full games
with graphics, sound and input. Their peak was 128,816 of 134,400 clocks
with waits included.
