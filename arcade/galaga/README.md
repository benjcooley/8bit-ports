# Galaga · Stage 1 opening

[Play on the Wildbits K2](k2/README.md) · [Desktop preview](preview/README.md) · [C source](galaga_arcade.c) · [Unfinished work](UNFINISHED.md)

Insert a credit, start, steer and fire through all five entry groups.
Enemies settle into a moving formation. You can shoot them in flight or
clear the formation after it settles. The preview stops after the first
clear. Enemy attacks, deaths, alternating turns and audio are still open.

## Play on a desktop

Run from the enclosing cc8b checkout with Python 3, a C99 compiler, SDL2
development files and `sdl2-config` on your path. Supply your local archive.

```sh
python3 -B ports/arcade/galaga/preview/run.py ~/Downloads/galaga.zip
```

Press **5** then **1**. Steer with **Left** and **Right** and tap **Space**
once per shot. Press **R** to reset or **Esc** to exit. Two credits and
**2** select the two-player score display and start the first fighter.
See the [preview guide](preview/README.md) for controller mappings.

The launcher verifies seven chips and supplies the message table, graphics
and color data to the adapter. [The portable C99 source](galaga_arcade.c)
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
| Main `$0185`, `$117F`, `$137E` | Stage heading, timed badges and reserve fighters |
| Main `$2896`, `$25A2`, `$2916` | Enemy images, wave stream and launch into twelve flight records |
| Sub `$08D3`, `$06F5`, `$0749` | Flight paths, shot movement and contact scan |
| Main `$1DEC`, `$2A90`, `$1DB9`, `$23DD` | Formation motion, hit acceptance, animation and counts |
| Main `$1F8F`, `$1F0E`, `$0728` | Steering, fire and scoring |

The frame routine orders the two processors' tasks explicitly. Launches
use the previous active flight count. The clipping pass at `$254D` reads
the board's sprite copies from before movement. The C version saves only
32 visibility flags on odd frames. When a hit clears a shot's Y coordinate,
its X still occupies the firing slot until the next tick.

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
credit increment. The preview is silent.

## Reproduce the checks

The [runner](tests/run.py) validates the main and motion CPU images from the
ZIP. A flat 16 KiB main image also works and skips motion CPU comparisons.
Native runs require stable Rust, Pasmo, ca65 and ld65. Replace `gcc-16`
with the installed GNU C executable as needed.

```sh
game=ports/arcade/galaga
archive="$HOME/Downloads/galaga.zip"
python3 -B "$game/preview/run.py" "$archive" --check
python3 -B "$game/tests/run.py" "$archive" --cc gcc-16
cargo build --release --manifest-path compiler/Cargo.toml --bin cc8b
python3 -B "$game/tests/run.py" "$archive" --cc clang --native
python3 -B "$game/tests/run.py" "$archive" --cc gcc-16 --native --mapped-video
python3 -B "$game/tests/run.py" "$archive" --cc clang --native --unoptimized --debug-contracts
```

The instruction comparisons execute selected original routines from
specified input states. Highlights from the full archive run follow.

| Behavior | Host reference coverage | Linked replay coverage per CPU |
| --- | ---: | ---: |
| Old and new credits across four modes | 262,144 | 262,144 |
| Prompt bonus thresholds | 65,536 | 65,536 |
| Clock frame and divider pairs | 65,536 | 65,536 |
| Grid anchors and enemy seeds | 131,072 | 131,072 |
| Deterministic wave streams | 272 | 272 |
| Launch and gate cases | 10,240 | 10,240 |
| Flight record updates | 5,229 | 5,229 |
| Single and dual shot offsets, states, colors and overlaps | 132,128 | 2,456 |
| Formation ticks including clipping | 16,384 | 1,024 |
| Score and bonus cases | 4,096 | 4,096 |

[Session tests](tests/test_session.c) separately compare complete C
snapshots with both linked programs. Each of two runs covers 1,800 frames.
The first leaves 40 enemies in formation. The second resets, starts with
two credits and sweeps the screen while firing, recording 33 hits, 3,030
points and 10 enemies left. A three-frame regression starts with two
occupied shot slots and checks a simultaneous hit and fire press. The
[desktop replay](preview/check.h) also clears the settled formation
through player inputs alone, scoring 2,880 points in 44 hits.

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
| Z80 | 10,546 | 538 | 11,084 | 3,504 | — |
| 6502 | 11,775 | 572 | 12,347 | 3,391 | 140 |
| 65816 | 11,541 | 572 | 12,113 | 3,391 | 140 |

These sizes include the RAM video planes in BSS. The image excludes the
caller-supplied message table, graphics, color PROMs and platform drivers.
Both builds have zero initialized data bytes.

The optimized native test build exports additional entry points. Its
runner counts the complete `galaga_frame` call for frames 449–1,800 of
each session, excluding input polling, display transfer and sound output.

| CPU and input | Mean instructions | Mean clocks | Peak clocks |
| --- | ---: | ---: | ---: |
| Z80, idle | 5,010.9 | 43,723.0 | 85,217 |
| Z80, moving and firing | 8,490.1 | 70,442.1 | 115,279 |
| 6502, idle | 5,082.9 | 14,451.2 | 27,249 |
| 6502, moving and firing | 7,193.2 | 20,177.6 | 33,141 |

At 8 MHz, 16.5 ms allows 132,000 clocks. The measured 6502 peak leaves
room to investigate an X16 adapter. Actual target timing, future attack
logic and the cost of drawing and audio still need measurement.
