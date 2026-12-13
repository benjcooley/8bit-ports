# Galaga

**Both start sequences reach the stage setup call at `$060F`. The stage itself is still missing.**

Follow [the C source](galaga_arcade.c) from `galaga_credit_task` through
`galaga_start_prompt`, `galaga_begin_game` and `galaga_finish_start`.
The code updates tile and color memory, score fields, reserve counts,
start-screen sprites, credit state and the packed play clock. The test
driver supplies the timer updates.

[tests/test_video.c](tests/test_video.c) checks the mapped video planes.
Using $A000 and $A400 removes 2,048 bytes of private buffers. The mapped
6502 and Z80 builds each passed 402,136 comparisons.

The same test records `EB_HW_AUDIO_COMMAND` writes. Slots 0–23 follow
the sound request block and ID 24 carries the credit increment. It checks
the skipped slot during clearing and both edges of the start pulse.
Audio synthesis and the sound processor schedule remain open.

## Next checkpoint

Trace the main CPU's stage setup at `$060F` and compare its first writes
to shared state. The scheduler, secondary CPUs, service routines, active
gameplay, input, rendering and sound still need work.

## Verification

From the enclosing tools checkout, run the [reference checks](README.md#reproduce-the-checks).

```sh
python3 -B ports/arcade/galaga/tests/run.py ~/Downloads/galaga.zip --native
```

Clang, GCC and the native Z80 and 6502 builds passed 402,136 cases per
build. Host checks also followed both start sequences through 6,000 clock
ticks each. These tests cover selected main CPU routines and their outputs.
