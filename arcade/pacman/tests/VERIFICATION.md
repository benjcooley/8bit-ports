# Verifying the port

Two comparisons answer different questions. Run selected original Z80 routines
to check the translation. Replay the same C program on both target CPUs to
check code generation. An error shared by every C build can pass the replay.

## Reproduce the checks

Start in [cc8b with the ports checkout](../../../README.md#build-a-port).
Install Make, Python 3, Clang, GNU GCC, stable Rust, cc65 and Pasmo. Supply a
local 16 KiB CPU image or ZIP via `PACMAN_ROM`, or use [automatic discovery](REFERENCE_PROVENANCE.md).
Relative overrides resolve from the cc8b root. The reader verifies all four
banks by size, CRC32 and SHA-1 before selecting any bytes.

```sh
cd ports/arcade/pacman
python3 -B tests/verified_reference.py
make check
make sanitize
make 6502-test z80-test
make check-tables
```

All remaining commands run in this port directory. To compare the same replay
cases with no profile or outlining, size-only outlining and a required
embedded profile, respectively, run

```sh
EIGHTBIT_PROFILE=0 EIGHTBIT_OUTLINE=0 make 6502-test z80-test
make 6502-size-test z80-size-test
make profile-test
```

## Wildbits K2 core regression

With cc8b and k2emu built in the enclosing checkout, run these commands
from the port directory. The test needs neither firmware nor an archive.

```sh
python3 -B tests/run_k2.py --cc clang
python3 -B tests/run_k2.py --cc gcc-16
```

[The fixture](test_k2.c) starts a one-player game with fixed direction
changes. A host C build supplies 19 bytes per tick for 720 ticks, including
player and ghost positions, score, lives, pellet count, one sound register
and fault status. It appends the full tile and color maps. The linked
65816 program compares all 15,728 bytes in the K2 emulator. It prints
`OK` on success or `X` and the first differing one-based byte offset in
hexadecimal. A timeout also fails. This tests the compiler and emulator
against the host C build. It runs without a K2 graphics, keyboard or
sound driver and makes no claim about frame pacing.

## What supplies the expected result?

| Check | Evidence and scope |
| --- | --- |
| `make check` · [routine tests](run.py) | The [test Z80](../../../tests/support/z80_subset.h) executes verified bytes from mapped initial states. Compare C results for steering, scheduling, movement, collisions, pellets, packed-decimal scores, lifecycle, startup and maze operations. Selected checks also compare ordered memory accesses. Self-tests exercise the interpreter and rejection of unsupported instructions. |
| `make check` · other `run_*.py` suites | Original instructions cover frightened choices, gameplay transitions, display writes, coins, switches, starts, player swaps, attract mode, intermissions, sprites and sound control. Attract and intermission tests deliberately substitute some callees to isolate dispatch. `run_playable.py` checks C integration invariants. `run_direction_budget.py` compares compact and full C traces. |
| Host checks | `check_assets.py` checks art hashes. Separate C tests independently calculate score values, rendered pixels and PCM samples. [Presentation details](PRESENTATION.md). `make sanitize` adds Clang address and undefined-behavior checks to the host routine and integration suites. |
| `make check-tables` | [Reconstruct 20 tables](check_linked_tables.py) from verified bytes, accounting for packed directions, speed word order and relocated offsets. Compare linked data in default, baseline and size builds for both CPUs. Compiler dispatch tables are excluded from byte comparison. |
| `make 6502-test` | [Native routine tests](native/tests/arcade_native.rs) run assembled code against Z80-derived fixture records. [Contract tests](native/tests/arcade_contracts.rs) check proofs, queue guards and boundary values. Also runs the three replays below. |
| `make z80-test` | Compiler regressions and [native Z80 tests](native/tests/z80_arcade.rs), including the three replays and an isolated comparison of the original square routine and generated widening multiply for every byte squared. |
| Optional `make x16-test x16-smoke x16-runtime-test` | After installing the emulator, [X16 checks](../X16.md#validation) cover packaging, adapter behavior and banked replay, then standalone boot and controls, then instrumented stack, memory, timing and audio counters. The [isolated testbench](../x16/VALIDATION.md) skips raster and audio clocks. |

## Replay checkpoints

Clang and GCC must agree on the action stream and expected snapshots before
the CPU harness runs the linked cc8b image. The [probe](make_playable_fixture.py)
serializes game fields low byte first, six staged sprites and positions, then
1,024 tiles and 1,024 colors. Each snapshot has 2,683 bytes.

- [Direct play](make_playable_fixture.py) covers deaths, restart, movement and injected events. Frame batches sample the first frame, every eighth thereafter and the last.
- [Frontend](make_frontend_fixture.py) covers attract, paid one- and two-player games and restart. It samples boot, selected state changes and every 32nd record.
- The [intermission replay](make_intermission_fixture.py) injects level-clear conditions and checks every action through the scenes and return to play.

For one build, the three streams cover the following checkpoints. Setup
actions can produce a snapshot without advancing the game clock.

| Stream | Frames | Actions | Snapshots |
| --- | ---: | ---: | ---: |
| Direct play | 6,298 | 6,307 | 815 |
| Frontend | 30,976 | 30,977 | 1,175 |
| Intermissions | 13,140 | 13,184 | 13,184 |
| Total | 50,414 | 50,468 | 15,174 |

## Find the first difference

1. Save the failing command, source revisions, program digest and compiler versions. For a gameplay failure, run `python3 -B tests/run_gameplay.py --sanitize --output-dir ../../../build/arcade/gameplay-debug`. Match the reported entry, call and RAM address to `gameplay_mapping.h` in that directory. Compare initial fields and the first differing access before changing the translation.
2. For a replay failure, keep the printed artifact directory. The zero-based record counts actions, including setup. Map the reported canonical offset to `playable_output[index]` in the generated C probe. Offsets 635–1658 are tiles and 1659–2682 are colors. Use `driver.c` and `expected.bin` to recover inputs. If snapshots are sparse, temporarily sample every action between the last match and first failure.
3. If the hosts disagree, resolve that first. If only one target or optimization mode fails, compare its assembly and symbols at the first differing write with the passing build. Retain the smallest reproducer and rerun the matrix.

These checks cover selected inputs and observed state. They cannot establish
cycle-exact arcade behavior or physical X16 operation. [Compact directions](REFERENCE_PROVENANCE.md#frightened-direction-data)
can diverge after 1,024 draws from reset. [Known limits](../README.md#build-and-verify)
include level 256, service mode and board self-tests.
