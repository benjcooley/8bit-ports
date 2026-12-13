# Galaga

**Both start sequences announce stage 1. Badge drawing and active play remain unfinished.**

Follow [the C source](galaga_arcade.c) from `galaga_credit_task` through
`galaga_start_prompt`, `galaga_begin_game`, `galaga_finish_start` and
`galaga_announce_stage`.
The code updates tile and color memory, score fields, reserve counts,
start-screen sprites, credit state and the packed play clock. The test
driver supplies the timer updates.

[tests/test_video.c](tests/test_video.c) checks the mapped video planes.
Using $A000 and $A400 removes 2,048 bytes of private buffers. The mapped
6502 and Z80 builds each passed 402,648 comparisons.

The same test records `EB_HW_AUDIO_COMMAND` writes. Slots 0–23 follow
the sound request block and ID 24 carries the credit increment. It checks
the skipped slot during clearing, both edges of the start pulse and
repeated challenge cues after the heading has been written.
Audio synthesis and the sound processor schedule remain open.

## Next checkpoint

Continue at `$01BC`, which calls `$117F` to draw stage badges and reserve
ships. Preserve the existing tiles read by the routine and the eight-frame
wait for each badge at `$121D`. The separate stage delay is polled at
`$01BF`. The scheduler, secondary CPUs, service routines, active gameplay,
input, rendering and sound still need work.

## Verification

From the enclosing tools checkout, run the [reference checks](README.md#reproduce-the-checks).

```sh
python3 -B ports/arcade/galaga/tests/run.py ~/Downloads/galaga.zip --native
```

Clang, GCC and the native Z80 and 6502 builds passed 402,648 cases per
build, including all 256 stage inputs for each player count. Host checks
also followed both starts through the first announcement and 6,000 clock
ticks each. These tests cover selected main CPU routines and their outputs.
