# Street Fighter · Unfinished

[Run the reference and native checks](README.md#reproduce-the-checks).

The SFE cabinet and music tests cover the interrupt inputs, task delays,
sound queue and the FM reset and command gate. There is no title screen,
fight loop, playable adapter or audio playback.

## Next checkpoint

Trace the initial foreground task at `$3B0B2` and the scheduler at
`$3A1CE`. Follow the pulse counters into credit accounting, then carry a
coin and a Start press through the first visible transition. Check both
players on the supplied revision. Keep pressure measurements separate
from any mapping to a digital controller.

Remaining work includes task scheduling, player and opponent state,
motion, collisions, rounds, scoring, stage data, graphics and sound.
The music test ends at command dispatch. Sample processor operation,
FM timing, service mode and interactions between processors are open.
The cabinet comparisons cover selected original paths, with injected
state for boundary cases. A complete original-machine replay is pending.

## Destination fit

The main program image occupies 384 KiB across six chips. An X16 adapter
will need a plan for resident code, banked scene data and VRAM transfers.
Measure the busiest fighter animation with background updates, music
and sample playback before promising a frame rate. The pressure-pad
cabinet also needs a control mapping on machines with digital buttons.
The measured cabinet tick covers a small part of a frame. Target selection
and full scene timing remain open.
