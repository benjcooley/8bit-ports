# Donkey Kong Jr.

**The spawn sequence reaches active-play dispatch at `$197A`. Movement is still missing.**

In [the C source](dkongjr_arcade.c), start at `dkjr_frame` with a
prepared stage in phase 11. It samples input, advances frame and random
state, counts coins, publishes sound levels and calls `dkjr_setup_player`.
Between frames, `dkjr_run_task` handles queue dispatch, scores, lives, the
bonus check and idle animation. The next interrupt after spawn reaches
phase 12. A driver still supplies the stage and initial turn state.

[tests/test_hw.c](tests/test_hw.c) checks the sprite binding over 65,536
pose and X combinations, controller selection, jump edges and coin inputs.

## Next checkpoint

Continue at `$197A`. Trace the animation and pause checks at `$1DBD` and
`$1E8C` before implementing player movement at `$1AC3`. Tasks 3 through 5
stop at their handler boundaries. Startup, stage progression, collisions,
graphics and sound synthesis remain open.

## Verification

From the enclosing tools checkout, run the [comparison](README.md#reproduce-the-comparison).

```sh
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --native
```

The host and both optimized and unoptimized Z80 and 6502 builds passed
637,314 comparisons of return values and state, including the 16 sequences
from countdown through the following vertical blank. The tests exercise
input domains separately. Both local assembly listings also round-trip to
the original 24,576 program bytes with `--listings`.
