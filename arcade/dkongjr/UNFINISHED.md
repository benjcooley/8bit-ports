# Donkey Kong Jr.

**Player setup and foreground tasks work in isolation. There is no playable loop yet.**

In [the C source](dkongjr_arcade.c), start at `dkjr_setup_player` for spawn
and sprite placement. Follow `dkjr_run_task` for queue dispatch, score
updates, lives, the bonus check and the idle animation. A driver still
supplies the frame counter and initial stage state.

[tests/test_hw.c](tests/test_hw.c) checks the sprite binding over 65,536
pose and X combinations. The default native builds passed 565,578 checks
per CPU for the translated routines.

## Next checkpoint

Connect the interrupt schedule to the foreground loop and check the
transition from spawn to the first live frame. Tasks 3 through 5 stop
at their handler boundaries. Stage progression, movement, input, graphics
and sound remain open.

## Verification

From the enclosing tools checkout, run the [comparison](README.md#reproduce-the-comparison).

```sh
python3 -B ports/arcade/dkongjr/tests/run.py ~/Downloads/dkongjr.zip --native
```

The host and both optimized and unoptimized Z80 and 6502 builds passed
565,578 comparisons of return values and state. The tests exercise each
input domain separately. Both local assembly listings also round-trip to
the original 24,576 program bytes with `--listings`.
