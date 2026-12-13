# Street Fighter · Unfinished

[Run the reference and native checks](README.md#reproduce-the-checks).

[Try the SDL2 preview](README.md#try-the-menu). The SFE port accepts
coins, starts either player count, selects a country and opens round one
with matchup portraits, a stage and the HUD. It stops at `$3D922`.
Clang, GCC and linked 6502, Z80 and 65816 code agreed on all eight
routes over 4,392 ticks. The host matched every text cell and both
scroll positions through the 414-tick introduction after confirmation.

## Next checkpoint

Translate actor setup at `$431FE` and the opening update at `$3D922`.
Follow the [first-round handoff](README.md#first-round-handoff-in-the-original-program)
through `$3D9F4` and the first live controls. Decode the fighter sprites,
verify their positions and flip flags and compare the first move on both
sides. The controller identities and opponent descriptor are in place.
The actual fighter records, AI, combat, collisions and scoring remain open.

The SDL preview holds a logo during the missing attract animation. Its
keyboard pressure pulse and 60 Hz pacing are provisional. The scheduler
test skips cold boot and service mode. The country timeout, other DIP
settings and additional player-two inputs still need checks. The scrolling
layer test covers the banks in the opening scenes. Vertical flips and
unused graphics banks still need examples. A physical board capture
is needed to confirm palette and layering. Audio playback, processor
scheduling and playable target builds remain open.

## Destination fit

The main program image occupies 384 KiB across six chips. An X16 adapter
will need a plan for resident code, banked scene data and VRAM transfers.
Measure the busiest fighter animation with background updates, music
and sample playback before promising a frame rate. The pressure-pad
cabinet also needs a control mapping on machines with digital buttons.
The measured cabinet tick covers a small part of a frame. Target selection
and full scene timing remain open.
