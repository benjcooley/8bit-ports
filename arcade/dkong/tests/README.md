# K2 core check

From the cc8b checkout with this repository at `ports/`, run

```sh
make cc8b k2emu
python3 -B ports/arcade/dkong/tests/run_k2.py
```

The script builds `build/dkong-k2-test/selftest.pgz` for the 65816 and
cold-boots it in the K2 emulator. No firmware or ROM archive is needed.
The emulator allows 600 video frames for the result to appear. `DK 00`
means success. Other numbers identify the failing return in
[`dk_selftest()`](test_arcade.c). A missing result also fails the check.

The fixture supplies inputs and checks credits, both start modes, the
intro, jumping, barrel state, scoring, reset and an injected level-22
timeout. It runs the core as fast as possible. Display, controls, audio
and real-time frame pacing require separate K2 adapter tests.
