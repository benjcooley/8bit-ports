# Pac-Man program verification

## Run the oracle tests

The original-instruction tests need a verified 16 KiB Pac-Man CPU program.
The native game runs without the reference program. From the `cc8b/` directory,
check the input before running the tests.

```sh
python3 -B ports/arcade/pacman/tests/verified_reference.py
python3 -B ports/arcade/pacman/tests/run.py
```

To check discovery and rejection of bad inputs without any game files, run
`python3 -B ports/arcade/pacman/tests/test_verified_reference.py`. These
tests construct synthetic banks in a temporary directory.

[The reader](verified_reference.py) selects input in this order.

1. Set `PACMAN_ROM` to a ZIP archive or a flat program image to override
   discovery. Relative paths start at the `cc8b/` directory, including when a
   Rust test or a game-local Make target launches the reader.
2. With no override, the reader looks for `~/Downloads/pacman.zip`.
3. It then checks for a local flat image at `build/rom-analysis/pacman_arcade.bin`.

A missing override, invalid archive, truncated image or failed checksum stops
the test. The reader never silently switches sources after a validation error.
For example, to use a local flat image for every child process, run

```sh
export PACMAN_ROM=build/rom-analysis/pacman_arcade.bin
python3 -B ports/arcade/pacman/tests/run_gameplay.py
```

## Program identity

The bank table in [the test reader](verified_reference.py) selects program
chips by CRC32 and size, independent of filenames and ZIP member order.
Graphics and sound assets are outside this test. The expected identities
come from `ROM_START( pacman )` in [MAME's Pac-Man driver](https://github.com/mamedev/mame/blob/master/src/mame/pacman/pacman.cpp).

| Source span | Named bank | CRC32 | SHA1 |
| --- | --- | --- | --- |
| `$0000–$0FFF` | `pacman.6e` | `c1e6ab10` | `e87e059c5be45753f7e9f33dff851f16d6751181` |
| `$1000–$1FFF` | `pacman.6f` | `1a6fb2d4` | `674d3a7f00d8be5e38b1fdc208ebef5a92d38329` |
| `$2000–$2FFF` | `pacman.6h` | `bcdd1beb` | `8e47e8c2c4d6117d174cdac150392042d3e0a881` |
| `$3000–$3FFF` | `pacman.6j` | `817d94e3` | `d4a70d56bb01d27d094d73db8667ffb00ca69cb9` |

All input routes validate both hashes of every complete bank before copying
ranges into an otherwise zeroed test image. This matters even when a test
executes only one short routine. The assembled program SHA256 is
`e9d4817d70bf1931c25e39a3d626e05dd0d5902d9400097316248a52ff627b77`.
The Rust native test records this digest in `sha256.txt` alongside the
source and fixture hashes. The result is the same for a ZIP or flat image.
The separate selected-image digest depends on the tested ranges.

## Transcription checks

An early text listing contained several transcription errors. The tests
read the verified program directly and never patch the supplied bytes.
During translation we made these corrections to the old listing to check
it against the same four bank identities.

- Advance the misaddressed line at `$0131` to `$0132` to avoid overlapping the
  preceding instruction.
- Shift the fourteen packed-decimal awards at `$2B17–$2B32` left by one
  digit. The transcription scaled them down by ten. This correction alone
  changed the third bank's CRC32 from `b3e4259d` to `bcdd1beb` and restored
  the published SHA1. The [annotated translation](https://github.com/mburkley/pacman-c/blob/master/pacman.c)
  helped identify the discrepancy.
- Remove the extra address digit at `$53033`, correct `$36F8` to `$36F9`,
  move the first `$3711` line to `$370F` and remove the stray character in
  the data field at `$37ED`.

The score correction changed 56 of 3,408 expected outputs for the fourteen
valid awards and their wrapped aliases in two score-enabled modes. The
corrected fixture SHA256 is
`b6b15ba6e572e91ae6362009ba2d615ee558271ad7de77431718e194e01570d0`.
All nine other fixture families and the maze-access sidecar were unchanged.

## Full text records

`generate_texts.py` extracts the verified message pointer table at `$36A5` and
52 valid records into 860 bytes of ordinary glyph/color data. Pointer indices
`$18/$19/$1A` really contain `$0001/$0002/$0003`; they remain explicit unsupported
message entries. Normal and erase paths preserve the original variable color
streams, terminator scans, and cross-record reads. The latter matter for message
9 and are not replaced with invented terminators.

The integrated `run_runtime.py --sanitize` suite checks all 52 records in both
normal/erase modes against original instructions with four initial memory fills
(**416 text cases**), including exact ordered tile/color writes and untouched
memory. Per compiler, the combined runtime suite passes **5,584,816 comparisons
across 2,720 original calls**, plus **1,376,616 independent ISA checks**, under
Clang, GNU GCC16 and Clang ASan/UBSan.

## Frightened direction data

The original `$2A23` routine advances the word at `$4DC9` by
`(5 * value + 1) & $1FFF`, then reads a byte at the resulting program address.
The chooser at `$2929` keeps only the low two bits.

The default build stores the first **1,024 draws from a zero seed** in
256 bytes. Each draw uses the low ten bits of the **new** word as its
slot. Those slots visit every value from 0 to 1,023 exactly once before
repeating. Each byte holds four directions, lowest pair first. The game
retains the complete 13-bit word at every step. The [round analysis](../ARCADE.md#frightened-direction-budget)
bounds normal play at 480 draws between resets. The [scripted checks](run_direction_budget.py)
cover the intro, demo and intermissions separately.

The direction sequence can diverge outside that range. On draw 1,025 the
word is 3,073. Its low ten bits select slot 1 again, producing direction 2
where the original reads 1. For arbitrary injected seeds or changed rules,
compile with `-DARCADE_FULL_DIRECTIONS=1` to select the 2,048-byte table
covering all 8,192 program addresses. Both tables contain only the two bits
consumed by the chooser. The original program bytes stay in the test harness.

[The reader](verified_reference.py) reconstructs each table from the verified
banks and rejects a duplicate slot in the compact sequence. These SHA-256
digests identify the packed bytes.

| Mode | SHA-256 |
| --- | --- |
| Compact | `3825603a466fc2962b8eb1d606245b8be587e88042c16d775ed053a7245e4e05` |
| Full | `4cc46119e1409e617fd5015a1be08a69c8554cf95cd70a2fffe6578a2240fb96` |

The four no-argument fixed entries translate `$283B–$28E2`. A nonzero inactive
flag follows the original home-target chooser without advancing the random
word. The random path reads only nonreverse candidates in cyclic order and
stops at the first nonwall. Its playable-state contract requires direction
0–3 and at least one open nonreverse exit. The original IX pointer advances
through the repeated vectors at `$32FF–$330E`; that table is sufficient for
these states. An artificial all-blocked state can advance beyond both copies
in the original code and is not assigned a fabricated fallback here.

Run `python3 -B ports/arcade/pacman/tests/run_frightened.py --sanitize`
to check both modes with Clang, GCC and a sanitizer build. Each run executes
unchanged Z80 instructions and compares the next word for every 16-bit seed.

- The compact test collects the original choices from 1,024 consecutive
  calls starting at zero. It checks every reduced slot for uniqueness and
  compares both the direction and word on each draw. It then verifies the
  compact lookup for all raw seeds against these observed slots. It reports
  the differences from the unreduced choices separately. On the verified
  program, 5,280 of 8,192 possible states produce a different direction.
- The full test compares the original direction directly for every one
  of the 65,536 input words.

Both runs test all playable wall masks for every starting direction and
seed in their respective domains. The compact run uses the actual seeds
from the reset sequence for both wall and coordinate tests. Each run
covers all 65,536 coordinate words and 65,280 inactive selections. It checks
ordered video reads and the entire canonical object, including untouched
fields. The harness counts comparisons and original calls as they execute.

## Check constants in the linked images

Run `make -C ports/arcade/pacman check-tables` from the tools checkout to
build the baseline, size and balanced images for both CPUs. To check an existing image
without rebuilding, keep its adjacent `.json` and `.lbl` files and run

```sh
python3 -B ports/arcade/pacman/tests/check_linked_tables.py build/arcade-z80/arcade-size.bin
```

The check compares the actual linked bytes at each named symbol with values
derived independently from all four verified program banks. It covers the
20 read-only C objects reachable from the three public core entry points.

| Representation | Tables | Compact bytes | Full bytes |
| --- | ---: | ---: | ---: |
| Unchanged ranges, including awards, maze, fruit and sound effects | 14 | 1,133 | 1,133 |
| Seven speed records, with the mask word order converted | 1 | 294 | 294 |
| Two-bit direction choices | 1 | 256 | 2,048 |
| Original text and palette spans plus relocated offsets and three sentinels | 2 | 970 | 970 |
| Music streams and six start offsets, with two loop pointers rebased | 2 | 280 | 280 |
| Total | 20 | 2,933 | 4,725 |

The checker expects compact images by default. For images compiled with
`-DARCADE_FULL_DIRECTIONS=1`, pass `--full-directions` to
`check_linked_tables.py`. The same symbol holds the selected table in both
builds. Checking each named range and its boundaries catches an accidental
second copy or selection of the wrong table.

Compiler-generated switch addresses are outside this comparison. Z80 puts
those words in CODE. The current 6502 build places 320 bytes after the named
objects in RODATA. The checker verifies the length of that tail and the
replays exercise dispatch behavior. The comparison excludes instruction
immediates, separate graphics and waveform PROMs, and adapter assets.
