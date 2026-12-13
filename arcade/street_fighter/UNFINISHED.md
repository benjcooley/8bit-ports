# Street Fighter · Unfinished

[Run the reference and native checks](README.md#reproduce-the-checks).

[Try the SDL2 menu](README.md#try-the-menu). The SFE port accepts coins,
checks credits for both Start buttons and confirms a country. Clang, GCC
and linked 6502, Z80 and 65816 code agreed on 21,644 foreground ticks.
The host matched the original text plane each tick. The cabinet and
FM command checks still pass separately.

## Next checkpoint

Trace the country branch at `$3D334` through opponent selection and the
first round setup. Decode the scrolling map and compare both the selected
country and its background against the supplied revision. Add the selector
timeout, remaining DIP modes and player-two input checks.

The SDL preview holds a logo during the missing attract animation, draws
only the text plane and stops at confirmation. Its keyboard pressure pulse
and 60 Hz pacing are provisional. The reference test substitutes a task
scheduler and skips cold boot and service mode. Combat, motion, collisions,
scoring, stage rendering and playable target builds remain open. The
music test ends at dispatch. Sample playback, FM timing and scheduling
between processors still need verification.

## Destination fit

The main program image occupies 384 KiB across six chips. An X16 adapter
will need a plan for resident code, banked scene data and VRAM transfers.
Measure the busiest fighter animation with background updates, music
and sample playback before promising a frame rate. The pressure-pad
cabinet also needs a control mapping on machines with digital buttons.
The measured cabinet tick covers a small part of a frame. Target selection
and full scene timing remain open.
