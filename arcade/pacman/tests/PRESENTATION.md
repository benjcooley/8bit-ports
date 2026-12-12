# Sprite, picture and PCM presentation evidence

The dated capture and log paths below refer to earlier local tests.
Those generated files stay outside the repository.

The ordinary-game `$141F/$1490–$171C` translation updates the original six
sprite coordinate pairs and images. Death/lethal states retain the player's
death image; a selected eaten ghost retains score-pause images. Cabinet/player
orientation and coordinate arithmetic retain byte wrapping. Intermission
controls `$4E06..$4E08` select the original cinematic image overrides and giant
sprite composition. The live direction domain is 0–3.

`arcade_sprite_stage()` translates `$00D5–$018B`: image rotation into hardware
encoding, eaten-score priority swap, then the frightened priority swap. The
original register outputs are separate from actor state. While eaten_phase is 1,
selected is 1–4. The complete-bank-verified `$0132` source correction is described
in [REFERENCE_PROVENANCE.md](REFERENCE_PROVENANCE.md). This is not an inferred
repair or a new priority policy.

`arcade_player_label_tick()` advances `$4DCE` and translates the `$02FD–$039C`
label/lamp branches. The original 16-frame blink, player selection and startup
suppression are preserved. The historical direct-game sprite suite retains
its 256-clock regression; the frontend `run_two_player.py` suite additionally
checks 16,384 original label/lamp cases across all clock bytes, game modes0–3,
player/two-player gates, start states, credits and raw lamp values. Its log is
`build/pacman-frontend-20261211/two-player-final.log`.

`run_presentation.py` tests original program bytes, including the raw IRQ
priority swap. Clang, GCC16 and Clang ASan/UBSan each pass **1,967,104 independent
ISA checks**, **485,920 original sprite update/staging cases** (17,168 ordinary plus
468,752 cinematic), and **256 label
clock states**. Expected outputs are computed before C execution. Entire
canonical-state comparisons also detect unrelated field changes. New
instructions are narrowly implemented and independently tested in the test's
`presentation_step`; the shared oracle is unchanged. The modeled S/Z/H/N/C
flags follow the existing documented subset; BIT's unobserved S choice is not
claimed as a complete undocumented-flag model. Log:
`build/pacman-intermissions-20261211/presentation-integrated.log`.

The four optional core art arrays are copied byte-for-byte from the existing
assets in the separate desktop fixture. The adjacent source-code
MIT notice is retained; it does not assert ownership of Namco's artwork.
`check_assets.py` checks the desktop fixture when available and always verifies the CRC32 and
SHA1 identities from [MAME's Pac-Man driver](https://github.com/mamedev/mame/blob/master/src/mame/pacman/pacman.cpp):

| Data | Bytes | Named original asset | CRC32 |
| --- | ---: | --- | --- |
| Characters |4096|`pacman.5e`|`0c944964`|
| Sprites |4096|`pacman.5f`|`958fedf9`|
| Physical colors |32|`82s123.7f`|`2fc650bd`|
| Color lookup |256|`82s126.4a`|`3eb3a8e4`|

The renderer decodes the packed graphics into upright 224×288 pixels. Its tile
mapping, sprite priorities, first-two-slot placement correction, flip axes,
clipping and wrap use the hardware behavior documented in
[MAME's video source](https://github.com/mamedev/mame/blob/master/src/mame/pacman/pacman_v.cpp).
Sprite transparency follows palette color zero. `test_render.c` independently
draws the raw 288×224 layout, then rotates its entire bitmap for comparison;
**1,024 complete frames** match under Clang, GCC and sanitizers, including
both cocktail orientations for every case. The `$5003` output reverses the
background tilemap only, as `flipscreen_w` does in the video reference. Original
`$141F` already transforms sprite images and coordinates, so staged sprites are
rendered without another whole-frame reversal.

PCM consumes the original engine's staged nibble registers. The platform owns
three 20-bit oscillator phases and advances them at 96kHz, from the board's
18.432MHz/6/32 sound clock. Two samples form each 48kHz output, yielding exactly
**792 mono samples per game frame**. Waveforms, volumes and frequency fields
are masked as hardware inputs. No sound-effect or tune selection lives in the
host. `test_pcm.c` passes **62,976 independent frequency/sample checks**, plus
phase-continuity and zero-volume checks. This validates digital presentation;
it is not a model of the board's analog amplifier/filter.

The strict headless and SDL builds pass. With dummy SDL video/audio drivers,
180 frames produce byte-identical PPM and WAV captures to headless 180 frames.
The actual 1200-frame WAV contains 950,400 samples, 626,104 nonzero, with range
−9,216..7,296. Its provenance JSON records source and WAV hashes.

Inspected, unedited render outputs under `build/pacman-playable-20261211/`:

- `playable-0001.png`: READY state and 1UP label.
- `playable-0300.png`: moving original sprites and corrected 70-point score.
- `playable-0600.png`: later actor positions.
- `playable-1200.png` and `.wav`: subsequent-life display and actual sound output.

PNG files are lossless conversions of the host's PPM output. The comparison
and build logs are `final-host-check.log`, `audio-host-build.log`, and
`presentation-final.log`. The numeric scoring regression independently checks
252 award/player/carry/wrap cases, the 10,000-point bonus, and visible 70 after
seven dots; it supplements the original-instruction fixture rather than
replacing it.


## Frontend replay and captures

The host now boots through original attract/coin/start flow by default. Keys
`5`, `1`, and `2` supply raw active-low coin, one-player start, and two-player
start bits; arrows/WASD feed both joystick ports. `R` reboots the selected mode,
Escape quits, and `--direct` retains the earlier one-player shortcut. An
`--events` file holds two hexadecimal port bytes from each absolute decimal
frame until the next event. The original game owns coin debounce and credit
accounting.

`make_frontend_fixture.py` uses no injected gameplay fields. Its two host
compilers agree on **30,976 frames**, **30,977 actions**, and **1,175 full
2,680-byte snapshots**. It runs 20,000 attract frames, including four complete
returns from the maze demo, then pays for one-player and two-player games.
Three and six natural deaths respectively lead back to attract; the two-player
game makes five alternating swaps. Each swap checks independent saved pellets,
dot counts and lives, while scores remain in their fixed player slots (70 and
40 points in this replay). A subsequent paid game preserves the high score.
Port1 bit7 selects cocktail hardware at the actual startup DIP sample; both
joystick ports are exercised through ordinary frame inputs.

The same action stream passes on assembled 6502 instructions. All canonical
state, staged sprite registers, tile bytes and color bytes match both host
compilers at every snapshot. This tests compiler/integration equivalence;
separate original-instruction tests establish each translated routine's
semantics. The run records mean **31,126** and peak **856,936** cycles over all
frames including queued setup. The 8,796 paid frames entered in active state3
average **28,677**, peak **44,418**, including death/eaten states and queued
work. Probe cost is excluded. Test-only probe/wrapper code is not a production
size claim.

Artifacts are `compiler/target/arcade-frontend-50919/` and
`build/pacman-frontend-20261211/native-frontend.log`. Fixture SHA256:
`27cb1fbe134f4a06727fd0211c458f01c6b0a494ca22145f1aab951eea531936`.
The full event stream and transition CSV are also retained under
`build/pacman-frontend-20261211/replay/`; regenerating the fixture reproduces
both. Clang ASan/UBSan produces the same complete fixture bytes.

Inspected images in `build/pacman-frontend-20261211/captures/` come from that
same event stream, with no image edits beyond lossless PPM-to-PNG conversion:

| Image | Frames | Visible behavior |
| --- | ---: | --- |
| `character-intro.png` |1,000|Original character/nickname cards and script |
| `push-start-1.png` |20,023|One credit and start prompt |
| `ready-1.png` |20,025|PLAYER ONE / READY, maze and three lives |
| `push-start-2.png` |23,638|Two credits and one-or-two-player prompt |
| `ready-2.png` |23,640|Two-player start prelude |
| `active-player-2.png` |24,978|Cocktail Player2 maze, staged sprites and score |
| `return-attract-2.png` |30,522|Natural return to character cards; both scores retained |
| `paid-restart.png` |30,976|Subsequent paid game and retained high score |

`captures.json` records source/event/image hashes. The 180-frame scripted
coin/start smoke test produces byte-identical PPM and WAV under headless and
SDL dummy drivers. Its 142,560 PCM samples include 103,235 nonzero values,
range −14,848..11,136. `host-smoke.json` records these checks; four malformed
event streams are also rejected. The existing asset-identity, digital PCM and
original sound-engine tests remain in the Makefile check targets.

## Intermission captures

`tests/capture_intermission.py` captures the same integrated frame loop used by
the game. It injects only a completed level/difficulty and `dots_eaten=244` after
normal READY. Original clear/flashing delays, scene state/timers, movement,
sprite staging and sound then run through the next READY without intervention.

Inspected outputs in `build/pacman-intermissions-20261211/captures/`:

| Scene | Dispatch frames | Inspected PNGs | Animation and sound |
| --- | ---: | --- | --- |
| Giant Pac-Man |610|`scene-1-giant.png`|`scene-1.gif`, `scene-1.wav`|
| Torn costume |511|`scene-2-torn.png`, `scene-2-look-back.png`|`scene-2.gif`, `scene-2.wav`|
| Trailing cloth |493|`scene-3-trailing-cloth.png`|`scene-3.gif`, `scene-3.wav`|

The GIFs sample every four game frames (66ms). Their 10ms delay units round
cumulative time, keeping timing error within 5ms of the 2000/33Hz game cadence.
PNG enlargements use nearest-neighbor scaling. No artwork is retouched. Sprite
stage latency remains one frame. The state-machine test covers exact ordered
nail/cloth tile and color writes; sprite tests cover every byte-valued cinematic
state/column, all coordinate words and simultaneous-control precedence.
The renderer, palette and PCM adapters remain unchanged by this feature.
