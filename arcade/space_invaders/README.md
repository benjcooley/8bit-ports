# Space Invaders arcade

[Commander X16](x16/README.md) · [Wildbits K2](k2/README.md) · [Desktop](preview/README.md) · [Unfinished](UNFINISHED.md)

All three builds run the same [one-player C game](space_invaders_arcade.c)
with a 55-alien formation, destructible shields, enemy shots, a flying
saucer and successive waves. From a cc8b checkout with Python 3, a C99
compiler and SDL2 development tools installed, run

```sh
python3 -B ports/arcade/space_invaders/preview/run.py
```

Use **5** to insert a coin, **1** to start, **Left / Right** to move and
**Space** to fire. Press **P** to pause and **Esc** to close. Pass
`--mono` for a white display without tinted strips.

The launcher expects the four 2 KiB shooter chips in
`~/Downloads/invaders.zip` or the archive specified on the command line.
It verifies the chip CRCs and the combined SHA-256. The desktop program
receives just 1,389 bytes of graphics, lettering and tables. Keep the
archive, listings and generated builds local.

## Native builds

Run either launcher from the cc8b checkout. The X16 opens upright. The K2
launcher rotates the portrait monitor clockwise. Both use the controls
above. Press **R** to reset. Close the K2 window to quit.

```sh
python3 -B ports/arcade/space_invaders/x16/run.py
python3 -B ports/arcade/space_invaders/k2/run.py
```

See the [X16](x16/README.md#checks) and [K2](k2/README.md) notes for
build dependencies, controls and packaged replays. The table below
measures the headless cores separately from these complete programs.

## Hardware bindings

Call `invaders_reset()` once, then `invaders_frame(buttons)` at 60 Hz.
Input bits represent left, right, fire, coin and start. A target supplies
`INV_ASSET` for read-only shape and pattern bytes, `INV_DRAW` for
eight-pixel-high strips, `INV_PIXEL` for individual dots and `INV_SOUND`
for ordered effect requests. Columns are indexed from the left, with
positive Y pointing up. [The adapter](preview/preview.c) applies the
display orientation and translates the keyboard and audio events.

The headless build reads 512 bytes of tables from `invader_assets`.
Its 35 frequently used bytes include two words for the score and saucer
timer. Ordinary RAM holds three 55-byte alien arrays, 88 shield columns
of 16 bits each and three sets of bomb positions and poses. The core
uses the logical shapes to test hits even with presentation disabled.

## Checks

From the tools checkout, build the tools and ensure Clang, GNU GCC, Rust,
ca65, ld65, Pasmo and SDL2 are on the path. Use `--gcc` on `tests/run.py`
to change the GNU compiler executable.

```sh
cargo build --release --manifest-path compiler/Cargo.toml --bins
game=ports/arcade/space_invaders
python3 -B "$game/tests/rom.py"
python3 -B "$game/tests/game.py"
python3 -B "$game/tests/run.py" --gcc gcc-16
python3 -B "$game/tests/display.py"
python3 -B "$game/tests/audio.py"
```

[The listing generator](tests/rom.py) follows both interrupts, reset and
the five indirect handlers from the object templates. It keeps the
graphics and tables as data. da8b identifies 134 entries and reaches
4,593 instruction bytes with no stopped paths or overlaps. as8b reproduces
all 8,192 bytes from both local listings. The board CPU is an Intel 8080.
The tools currently use Z80 notation for shared encodings. The generator
rejects divergent opcodes on decoded paths.

[Instruction checks](tests/original.rs) execute the original bytes using
only instructions and flags shared by the two processors. They compare
680 combinations of legal cannon positions and direction switches,
including simultaneous directions, and 40,425 alien positions and
first-pose selections against the C results. Inputs begin after the
switch read and at the start of the position routine. These checks
exclude drawing, interrupt scheduling and 8080 clock timing.

[Game checks](tests/game.c) drive the first wave through ordinary inputs,
reaching wave two in 3,058 ticks after Start with 990 points and three
lives. Separate fixtures inject hit positions and score thresholds.
A further 60,000 ticks of varied inputs cover eleven restarts. The
[display and sound checks](preview/README.md#reproduce-the-checks) exercise
the SDL adapter separately.

[Linked replays](tests/native.rs) compare all gameplay fields, alien
positions and poses, shields and bombs after each tick against identical
Clang and GCC traces. The first 4,096 ticks reach wave two at 1,330
points. The next 4,096 start with a warm reset and allow all three ships
to be lost. Optimized and debug-contract 6502 and Z80 builds matched
all 8,194 snapshots, including both resets.

| Optimized target | Code bytes | Constant bytes | Instructions in 8,192 ticks | Total clocks | Peak clocks per tick |
| --- | ---: | ---: | ---: | ---: | ---: |
| NMOS 6502 | 2,973 | 32 | 8,833,608 | 24,653,142 | 30,338 |
| Z80 | 2,604 | 32 | 8,156,530 | 65,080,871 | 76,869 |
| 65816 | 2,936 | 32 | Link only | — | — |

Costs cover the headless frame entry including helpers. They exclude
reset, caller setup, video and audio. Z80 clocks are T-states. Size and
speed comparisons with the full original program need the missing game
features and a measured target adapter.
