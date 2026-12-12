The native port has complementary checks against the [optional X16 emulator](https://github.com/benjcooley/cc8b/blob/main/tools/x16_compat/README.md). Both launch their own process, copy the emulator executable into the
evidence directory, and leave existing emulator instances alone.

```sh
# Establish that the validation transport exercises actual hardware behavior.
python3 -B ports/arcade/pacman/x16/test_emulator_harness.py -v

# Run the linked native core in real banked X16 RAM, against two host compilers.
python3 -B ports/arcade/pacman/x16/validate_emulator.py replay \
  --output build/x16-native-replay
python3 -B ports/arcade/pacman/x16/validate_emulator.py replay --irq \
  --output build/x16-native-via-replay

# Boot the standalone PRG with no external assets and exercise paid controls.
python3 -B ports/arcade/pacman/x16/validate_emulator.py smoke \
  --build build/arcade-x16/single --boot-wait 6 --output build/x16-native-smoke
python3 -B ports/arcade/pacman/x16/validate_emulator.py smoke --players 2 \
  --build build/arcade-x16/single --boot-wait 6 --output build/x16-native-smoke-2p

# Measure the complete normal application, including real PCM/VBlank IRQs.
python3 -B ports/arcade/pacman/x16/validate_runtime_dump.py --single --paid 1 \
  --output build/x16-native-runtime
```

The default build directory is `build/arcade-x16`; override it with `--build`.
Smoke uses its `single` subdirectory for the standalone distribution. Runtime
validation always takes the raw build directory, including when `--single`
is selected, so it can prepare a separate instrumented archive.
The executable and ROM default to `emulator/x16emu` and `emulator/rom.bin`.
`--boot-wait` sets the real-time delay before the first screen capture.

Replay generates canonical snapshots independently with Clang and GCC, requiring
agreement before comparing X16 execution. It covers natural attract behavior,
coin debounce, paid one- and two-player starts, and every joystick direction.
Snapshots contain all 611 packed game-state bytes, all six staged sprites and
positions, and both 1,024-byte video arrays. Code and constants must remain
unchanged; guards check the unused bank tail, bank 2, system zero page, and low
RAM. Interrupts are masked for isolated routine comparisons. This is evidence
for the native core and bank layout; it does not establish loader, display,
scheduler, or audio correctness.

`--irq` installs the real VIA timer handler during replay. The emulator's
testbench deliberately skips raster and audio clocking, so this verifies core
state under timer interrupts, not PCM or VBlank service.

`validate_runtime_dump.py` covers that remaining boundary in normal emulator
mode. It appends a small native probe to a separate test PRG, records every
patch, and leaves the release PRG unchanged. The probe poisons the stack and
unused bank tails, observes the completed-frame counter, and exits through the
emulator's documented `$FFFF` memory-dump path. The resulting dump verifies
bank and constant-data integrity, stack headroom, real audio refill/underrun
counters, and the 132,000-cycle game clock. The emulator closes this run cleanly
and finalizes its WAV without header recovery. `--paid 1` or `--paid 2` supplies
real KERNAL keyboard input; omit it for a faster attract-mode run. The probe's
main-loop observation adds four stack bytes while it runs; stack results report
the observed watermark, including the loader and KERNAL, rather than a static
worst-case proof.

`--single` patches `x16_preloaded_entry` so the probe starts after the native
bootstrap has unpacked the game. It copies the raw program, linker symbols and
required assets into a unique evidence subdirectory, then invokes the Rust
packager with `--package-only`. The resulting HostFS directory contains exactly
one `PACMAN.PRG`. Resident memory is compared with the instrumented raw program,
not compressed file bytes; the report records both hashes. Neither production
PRG is overwritten. Stack poisoning occurs after unpacking in this mode, so its
watermark covers game initialization and runtime, excluding bootstrap execution.

Smoke boots the actual `PACMAN.PRG`, using the build directory as HostFS. It sends
`5`, then `1` or `2`, and `WASD` through the emulator's KERNAL keyboard queue.
It retains PNG checkpoints, a GIF, the raw audio capture, recovered playable WAV,
and current-bank snapshots in `smoke.json`. Inspect the images and sound;
`status: captured` deliberately does not assert visual or sonic correctness.

## Optional emulator update

The [installer](https://github.com/benjcooley/cc8b/blob/main/tools/x16_compat/README.md) combines upstream
`15ebcbbf` with local control support and X16 system ROM r49. The updated
build passed a 2,307-frame replay and a 1,200-frame paid run with zero
audio underruns. The smoke test captured all four checkpoints and shut
down normally.

The earlier emulator had incomplete special-key and memory endpoints,
unreliable register fields and occasional unfinalized WAV headers. The
harness keeps the original recording and can recover WAV lengths around
the captured PCM. A corrected header cannot restore missing samples.
Use testbench reads for state comparisons and the runtime dump for timing.

Standalone verification on 2026-12-11 used the 32,751-byte distributed PRG,
SHA-256 `71d6d02dc3c2dbe8db79b0bc2d605bb1b214a3d78550f4f737e869f180fba974`.
The package contains 26,596 CODE bytes and 5,045 core constant bytes, with
2,800 BSS bytes and 21 compiler zero-page bytes. The 28,884-byte fixed image
includes the 2,288-byte adapter and leaves 9,771 fixed RAM bytes and 279 bank-1
bytes free. Exact section and archive figures are in
`build/x16-next5/final-metrics.json`.

The same compiler passes 50,414 continuous assembled-6502 replay frames against
Clang/GCC and 83,264 original-instruction fixture executions. The 4,360 active
frames average 19,909 cycles and peak at 31,617, excluding platform rendering,
PCM and probe serialization. Logs are `build/x16-next5/arcade-replays.log` and
`build/x16-next5/arcade-native.log`. The standalone runtime checks add:

- Unmodified one- and two-player runs boot with only `PACMAN.PRG` in HostFS.
  Both accept credit, start and WASD input. Inspected captures show the centered
  full-height maze, all four ghosts, Pac-Man, scores, lives and fruit; the
  two-player credit screen shows `CREDIT 2` and `1 OR 2 PLAYERS`.
- The instrumented single-file run completes 1,200 paid-game frames in
  158,502,550 measured cycles, with zero pending ticks. This measurement includes
  the final frame's work after the 132,000-cycle scheduling interval.
- The PCM handler performs 3,779 refills with zero underruns. The clean exit
  finalizes 1,053,386 stereo sample frames at 48,828 Hz without header recovery.
- Observed stack use after unpacking is 50 of 256 bytes; minimum sampled SP at
  IRQ entry is `$E6` (230). Resident code, constants, waveform tables, bank-tail guards
  and both production PRG hashes remain intact. The runtime HostFS still contains
  exactly one PRG.

The runtime probe now poisons any bank-1 tail from zero bytes through the whole
8 KiB bank, including unaligned page crossings. Native tests check every write
for 0/1/255/256/279/511/8,192-byte tails and reject out-of-bank starts. The
current 279-byte tail exposed and replaces the old 255-byte test-harness limit.

The single-file report is `build/x16-next5/runtime/runtime.json`; normal
screenshots, GIFs and audio are in `build/x16-next5/smoke-1p/` and
`build/x16-next5/smoke-2p/`. These are native-program tests on the X16 emulator,
not physical hardware measurements or a proof of every stack path.

The earlier separate-asset build was verified on 2026-12-11 against PRG SHA-256
`02b6ecadefcecfc5d78046d6b7e33e458249d9659cdf7b21eb72f0c7c19bd8c3`:

- Four hardware-transport tests pass, including real 65C02-only instructions,
  independent RAM banks, VERA auto increment, and 8 KiB transfers.
- Both isolated and VIA-interrupted replays match Clang/GCC for 2,307 frames and
  74 complete 2,683-byte canonical snapshots; memory guards pass.
- Normal paid runtime completes 1,200 frames in 158,476,479 CPU cycles. The
  132,000-cycle scheduling interval is maintained; the measurement includes the
  final frame's work. There are zero pending game ticks at exit.
- The real PCM handler performs 3,778 refills with zero FIFO underruns. The WAV
  contains 997,668 stereo sample frames at 48,828 Hz and is finalized normally.
- The observed stack watermark is 50 of 256 bytes including loading, KERNAL,
  game, interrupt handlers and probe. Minimum sampled SP at IRQ entry is `$E6`.
  Code, constants, waveform tables and both unused bank-tail guards are intact.
- Unmodified one- and two-player smoke runs load through HostFS, accept credit
  and start keys, and display the full-height centered field. The inspected
  two-player credit screen shows `CREDIT 2`; the playing screens show the maze,
  all four ghosts, Pac-Man, scores, lives and fruit.

The detailed reports are `build/x16-native-final-replay/replay.json`,
`build/x16-native-final-via/replay.json`, and
`build/x16-runtime-final/runtime.json`. Inspected screenshots and recordings are
in `build/x16-native-final-1p/` and `build/x16-native-final-2p/`. These results
establish an emulator-tested native port; they are not a claim of physical
Commander X16 hardware testing or a proof of every possible stack path.
