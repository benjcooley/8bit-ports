# Desktop movement preview

From the cc8b checkout, run with Python 3, a C99 compiler and SDL2
(`sdl2-config` on your path).

```sh
python3 -B ports/arcade/dkong/preview/run.py
python3 -B ports/arcade/dkong/preview/run.py --fast
python3 -B ports/arcade/dkong/preview/run.py --check
```

The default archive is `~/Downloads/dkong.zip`. Supply another path as a
positional argument. The launcher verifies the nine graphics and color
chips and pipes them to the display adapter. No files are extracted. All
gameplay runs in [the existing C core](../dkong_arcade.c).

The adapter inserts a coin and presses one-player Start. Use **F** or
`--fast` to run the opening at full speed until the first spawn. The arrow
keys walk and climb, **Space** jumps, **R** restarts and **Esc** exits.
Walk right from spawn to the first full ladder at X = 203 and hold **Up**.
If you stay still, the opening blue barrel hits you. After the death
animation the core returns to the height screen and respawns the player
while lives remain. The preview holds the last frame after losing the
final life (phase 14) or clearing the board (phase 22). **R** starts
a fresh one-player game at any time and preserves the `--fast` setting.

The preview is silent. It exposes the [current translation](../UNFINISHED.md)
and adds no gameplay. Display timing uses 60 updates per second with one
idle pass per update. Colors and sprite composition are approximate.

## Headless replay

`--check` drives three paths using normal controls. It writes 20 BMPs and
the executable under the ignored `build/dkong-preview/` directory at the
root of the tools checkout. Ticks below count from the first spawn.

* The opening, height screen, walk and jump check rendered player pixels
  and a return to ground level. At spawn the test samples both elbows
  and both feet of Kong, Pauline's hair and face, and the player facing
  right. These checks catch a reversed sprite decoder even when every
  byte of the sprite list matches the board.
* The ladder route checks the first two throws on ticks 27 and 124,
  the oil drum on ticks 221 and 222, then the climb to (203, 211) on
  tick 267. The high flame appears at 223. The fireball request on tick
  283 launches a fireball at (39, 232) on tick 284. It reaches (97, 238)
  on tick 400 after landing and walking along the girder.
* The stationary route checks the hit on tick 198, the rotating sprite,
  the final pose and a return to play with one fewer life. It runs through
  both respawns and the last death, then checks the frozen frame and a
  fresh three-life restart. Board clear has the same stop behavior but
  this replay does not exercise a complete ascent.
