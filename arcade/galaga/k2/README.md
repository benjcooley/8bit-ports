# Galaga on the Wildbits K2

This [unfinished port](../UNFINISHED.md) runs two formation stages and
the first challenge round on a native 65816. It starts with zero credits
and ends at the challenge results. Avoid diving enemies and their shots.
After GAME OVER, wait for the credit display or press **R** to reset.
Boss capture, alternating turns and later stages are still missing.

## Play

From the enclosing cc8b directory, build cc8b and the Rust K2 emulator.
Use a version of k2emu with portrait display, keyboard replay, RGB
streaming and WAV recording. The compiler uses ca65 and ld65. Python reads and verifies your
local archive using the same checks as the [desktop preview](../preview/).
The emulator needs no firmware for this program.

```sh
make cc8b k2emu
python3 -B ports/arcade/galaga/k2/run.py ~/Downloads/galaga.zip
```

Press **5** to insert a coin and **1** to start. Hold **Left** or **Right**
to steer. Tap **Space** for each shot. **R** returns to zero credits.
Two credits and **2** show the second score field and start the first
fighter. Close the window to exit.

Use `--build` for the PGZ alone. To run that file again, use

```sh
emulators/wildbitsk2-emu/target/release/k2emu build/galaga-k2/galaga-k2.pgz --rotate right
```

## What runs on the K2

[The adapter](adapter.c) binds tile access before including the [shared
C core](../galaga_arcade.c). The build expands the local includes for
cc8b. The adapter relies on the cold loader’s initial I/O state
and zeroed SRAM. The startup routine puts the CPU in native mode.
The program takes over the machine. The launcher extracts the message
table, graphics, colors, sound sequences and waveforms from the archive.

- Turn the monitor clockwise. The 288 × 224 image fits inside the 320 × 240
  graphics area. The opaque border clips sprites outside the playfield.
- A 40-cell-wide VICKY tilemap stores the live character and palette pairs.
  Address lookup handles the four special edge rows. Direct tile readback
  saves 2,048 bytes of shadow RAM. A two-dimensional DMA copy repeats one
  blank row across the interior, preserving the scores and reserves.
- The 64 hardware sprites follow the opposite priority order to the arcade
  slots. The adapter submits them before movement. Updated tiles overlay
  those sprites. [The packer](graphics.py) prepares rotated art, reflections,
  blast images, score labels and four shared color tables.
- Two rear tile layers scroll the starfield behind the sprites. Each layer
  selects one of two banks of 55 stars. The desktop and K2 share the same
  approximation of the hardware star generator.
- The [sound sequencer](../sound.h) advances twice per refresh. The adapter
  sends three voices to both PSGs and uses the nearest available divider.
  Square waves approximate the arcade timbres. Overlapping cues use
  simplified priority rules. The PSG noise channel plays the fighter blast.
- The adapter polls the line-zero event once per refresh with CPU interrupts
  masked. It drains PS/2 scan codes and consumes one coin or start event per
  tick. A press and release of Space between polls still counts as a shot.

The measured build has 21,802 code bytes, 880 constant bytes, 1,439 BSS
bytes and 176 direct-page bytes. The single **674,824-byte PGZ** includes
524,288 bytes of precomputed small sprites. This trades storage for a
shorter sprite update. Keep the generated image and archive local.

## Check every screen

Install Python 3.10 or newer, Pillow 9.1 or newer, a C99 compiler and SDL2
development files with `sdl2-config`. Run from the cc8b directory.

```sh
python3 -B ports/arcade/galaga/k2/run.py ~/Downloads/galaga.zip --check
```

The first refresh initializes the display. The test then compares every
RGB byte of the rotated 480 × 640 output, including both margins and pixel
doubling, with the [live desktop renderer](reference.c). Each scenario
starts from a fresh load. On a mismatch the runner saves both frames and
a difference image in `build/galaga-k2/`.

| Replay | Game ticks | Checks |
| --- | ---: | --- |
| Cold boot | 330 | Zero credits, score card, sprite timing |
| [Play](play.keys) | 1,800 | Steering, simultaneous controls, two shots, explosions and score |
| Restart | 950 | Two credits, second score display, warm reset and fresh start |
| Idle fighter | 3,100 | Dive, two shots, fighter blast, respawn, game over and next credit |
| [Clear](clear.py) | 7,616 | One loss, two clears, 11 challenge hits, 1,100 bonus and 12,330 total points |

The clear test records a steering route on the desktop, then feeds both
builds the same keys from reset. It never writes game state into the K2.
The five runs matched on all 13,796 game ticks. The play run also records
`play.wav` at 48 kHz stereo, checking the duration, silent boot and nonzero
samples during credit, start, shot, hit and formation windows. This checks
the portable implementation against the packaged target. The [arcade instruction
comparisons](../README.md#reproduce-the-checks) are separate.

A local CPU trace measured work from the line-zero acknowledgement to
the wait loop, plus the second sound update during the wait. On the clear
replay, ticks 449–7,616 averaged 33,120 clocks and peaked at 61,569.
The highest tick across all five runs took 70,139 of 105,000 clocks. No tick overran. The emulator completes DMA
synchronously and draws at frame end. Check DMA stalls, scanout, input
and pacing on a physical K2 before relying on these timings. The model
runs at 60 Hz, slightly slower than the 16.5 ms arcade tick.
