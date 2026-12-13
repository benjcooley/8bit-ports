# Desktop preview

From the cc8b checkout, run with Python 3, a C99 compiler and SDL2
(`sdl2-config` on your path).

```sh
python3 -B ports/arcade/dkong/preview/run.py
python3 -B ports/arcade/dkong/preview/run.py --fast
python3 -B ports/arcade/dkong/preview/run.py --invincible
python3 -B ports/arcade/dkong/preview/run.py --elevators --invincible
python3 -B ports/arcade/dkong/preview/run.py --conveyors --invincible
python3 -B ports/arcade/dkong/preview/run.py --attract
python3 -B ports/arcade/dkong/preview/run.py --check
```

The default archive is `~/Downloads/dkong.zip`. Supply another path as a
positional argument. The launcher verifies nine graphics and color chips
and two sound chips. It passes graphics, palettes, music tables and
compressed samples to the adapter in memory. It removes executable
regions from the sound data. All gameplay runs in the [C core](../dkong_arcade.c).

Press **A** or use `--attract` to start with the rankings, watch the
scripted demo and see the title screen. Press **5** or **C** for a coin,
then **1** or **Enter** for one player. For two players, insert two
coins and press **2**. Players alternate after a death and share the
upright controls. Each keeps their own score, lives and stage. The demo
ignores gameplay inputs and invincibility. Inserting a coin interrupts
any part of the demo.
The rankings stay still for 512 frames. After a credit, the active player
label alternates between visible and blank every 16 frames.

By default the adapter inserts a coin, shows two full **1UP** blink cycles
and presses one-player Start. Press **1** or **Enter** to start sooner.
Inserting a second coin during the prompt cancels automatic Start.
Use **F** or `--fast` to skip to the first spawn. **R** restarts and
**Esc** exits. The first connected SDL game controller can share the
keyboard controls.

| Action | Keyboard | SDL game controller |
| --- | --- | --- |
| Coin | 5 or C | Back or Select |
| Start one player | 1 or Enter | Start |
| Start two players | 2 | Top face button (SDL Y, SNES X) |
| Walk or climb | Arrows | D-pad |
| Jump or select a letter | Space | Bottom, right or left face button |

After **GAME OVER**, players with a top-five score can register up to
three initials. Use **Left** and **Right** to move over the letters
and **Jump** to select. Select **RUB** to erase or **END** to finish.
Left from A wraps directly to END. If both qualify, player one signs
first. The game returns to the credit prompt if a coin remains or the
attract loop otherwise. Rankings stay in memory across credited games.
**R** and **A** reset the cabinet and restore the original table.

Walk right from spawn to the first full ladder at X = 203 and hold **Up**.
If you stay still, the opening blue barrel hits you. After the death
animation the core returns to the height screen and respawns the player
while lives remain. Reach Pauline to trigger the exit, then walk across
all eight rivets on the second board. The holes remain open, so plan your
route or jump back across. Level two starts with another girder board.
The second 50 m card leads to the elevators. Ride the left lift up, cross
the middle platforms, then watch the springs before the final ladder.
The next board is the 75 m rivets. At 50 m on level three the conveyors
appear. Move against the belt to reach an outer ladder, then hold **Up**
while the ladder extends. The upper belt carries Kong back to the ladder
on the way to the 75 m elevators.

Use `--elevators` or `--conveyors` to start a fresh game on the 50 m card
of level two or three with three lives and zero points. **R** preserves
the starting option. In practice mode, falling into the pit or riding into a shaft cap returns
you to the left ledge with the board and score intact.

Press **I** to toggle invincibility, or start with `--invincible`. The title
shows **INVINCIBLE** while it is enabled. Barrels, fireballs, oil, long
falls and an expired timer cannot kill the player. The timer keeps running.
When **BONUS** turns red at 900, the three descending warning notes repeat
about twice a second. In practice mode the board music returns at zero.
Turning protection off restores normal timeout behavior, including the
grace period and the check for landing. Restarting preserves the setting.
Normal play is the default.

## Audio

Sound is on by default. **M** mutes or unmutes it during play. Use
`--mute` to start without loading the sound chips or opening an audio device.
If the device cannot open, the launcher reports the error and the preview
continues silently. Skipping the opening or restarting clears queued sound.

The [mixer](audio.h) binds `EB_HW_AUDIO_COMMAND` and queues 800 mono samples
per tick at 48 kHz. The [two-voice sequencer](music.h) uses the supplied
pitch, note and waveform tables. The [sample decoder](sampled.h) plays
Kong's laugh. During rests in the girder music the oscillator holds its
last voltage. The output filter lets that voltage decay, giving each
new note a distinct attack. Repeated music writes keep the beat, and a
held hammer pickup can repeat the reward phrase.

At the girder exit the heart appears on frame 1 with an eight-note
duet. The heart splits on frame 105 and Kong's three calls start on
frames 108, 151 and 194. The last call ends on frame 225, before the
height display on frame 281. The opening uses the same recording with
shorter pauses.

Each rivet triggers a five-note chime. Walking over a rivet requests
the chime immediately. Jumping over one delays the request until landing.
After three frames the backing tune restarts under the chime. On the
last rivet the board-clear tune takes priority.

On the elevators, music command 10 selects silence. The sound clock
keeps running for prize and landing chimes. A spring rebound uses the
coin switch and a drop down the shaft uses the fall switch.

The [footstep circuit](footsteps.h) uses the component values on page 5
of the [TKG-4 schematic](https://arcarc.xmission.com/PDF_Arcade_Nintendo/Donkey_Kong_Schematics/Donkey_Kong_Schematics_%28TKG-4%29.pdf#page=5).
The game closes the switch for three frames starting one tick after each
request. The two oscillators run continuously, so each step catches a
different pitch and pulse width. The sound also changes in volume as
the switch opens and the capacitors discharge. Try holding **Right** from
spawn, then climb the first full ladder to hear the slower cadence.

The [sound board reference](https://github.com/mamedev/mame/blob/master/src/mame/nintendo/dkong_a.cpp)
also describes the analog mixer. Component tolerances, output levels,
jumps, stomps and timing for other duets remain approximate.

## Foreground timing

The display runs at 60 updates per second. During play the [scheduler](timing.h)
estimates how many times the foreground loop runs between updates. Each pass
advances the counter used for fireball entrances, turns and ladder checks.
The first pass also updates the board clocks. A fire can start down a ladder
when it reaches the top and the player is lower on the screen.

The [board clock dividers](https://github.com/mamedev/mame/blob/master/src/mame/nintendo/dkong.h#L26-L65)
give 50,688 CPU clocks per video frame. The estimate subtracts the average
time through the first idle pass on each board in the controller replay.
It accounts for the blinking score label and the shorter loop after an
extra life, carrying unused clocks to the next frame. Replays are repeatable.
Individual frame workloads and DMA stalls can change the choices on a
cabinet. Colors and sprite composition are approximate.

## Headless replay

`--check` exercises normal play and practice mode. It writes 49 BMPs and
the executable under the ignored `build/dkong-preview/` directory at the
root of the tools checkout. Ticks below count from the first spawn.

* The credit test checks all 64 frames of the blinking label and steady
  score, then verifies automatic Start. Manual coin play waits for input.
* The opening, sprite overlap, height screen, walk and jump check rendered player pixels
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
  both respawns and the last death, waits through **GAME OVER** and
  checks the silent return to attract mode and a fresh three-life restart.
* A [two-player replay](check_cabinet.h) simulates keyboard and controller
  input through six stationary deaths. It injects scores of 6,200 and 6,500
  at each player's first spawn to exercise both name prompts. It checks
  the order of the initials on screen, spends a credit banked during play
  and verifies that the next game keeps both rankings.
* Practice mode repeats the first hit, then uses only direction inputs to
  climb all six ladders and reach board clear on tick 1,065 with three
  lives. The replay follows both board transitions, removes all eight
  rivets, climbs the next set of girders and crosses both elevator
  shafts. It checks the 75 m spawn and a protected fall into the pit.
  The renderer checks the cap, face and boots of each starting life icon
  against the player's palette.
* A separate route starts on level three's 50 m card. It checks all 160
  ticks before board setup, the 64-tick spawn delay, moving belts, pies
  and fireballs. A practice run takes the left ladder and reaches the
  elevators with an extra life. The sequence test starts each of the
  20 entries and checks the wrap to the repeating six boards. On the first
  rivet board it follows a fire down the right ladder for 40 pixels, checks
  the visible sprite at the midpoint and verifies it steps off at the bottom.
* The attract replay checks the rankings, demo, title, return to the
  rankings and transition from a coin and Start to actual play.

The [audio checks](check_audio.h) run without speakers. They cover 20 cues,
music latch repetition, pickup duration, the opening and the death
sequence. Five traces check the timing and level of 201,800 DAC writes
across the first 3.5 seconds of each looping command from a fresh start.
Four more traces check 86,301 writes with the rivet chime mixed into the
board, hammer and warning music. Two elevator traces check 40,653 silent
writes and 11,590 writes with a chime. The heart duet and all three calls
account for 37,358 writes, and the opening laugh accounts for 18,171.
The practice replay checks the calls against the heart animation and
follows the chime through all eight rivets.
A separate check measures the second and fourth accents after filtering
during girder play. Four more traces check 24,324 DAC writes across the
three sample selectors and a repeated laugh burst. A walk from spawn
checks the one-frame delay, pulse counts, attack levels and release
of four footsteps with the music silenced. All four boards run through
the low-bonus warning and past zero to check practice mode, switching
protection during the grace period and restoring music after a hammer.
`--check --mute` runs the graphics and gameplay checks alone.
