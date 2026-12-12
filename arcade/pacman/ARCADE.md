# Arcade routines and behavior

| Original addresses | C translation |
| --- | --- |
| `$0042–$0050` | Queued task insertion |
| `$0030–$0037`, `$0051–$0064` | First-free timed-task insertion |
| `$01DC–$0218`, data `$0219–$0220` | Clock counters, cadence, two byte recurrences |
| `$0221–$0246`, `$025B–$0262` | Timed-task scan and callback continuation |
| `$0247–$025A` | Ten-entry timed callback table, used by the test oracle |
| `$070E–$0795`, `$0814–$0842` | Difficulty selection and speed/threshold setup; explicit metadata and final display boundaries |
| `$0796–$0813`, `$0843–$0878`, `$330F–$3434` | Verified difficulty, release, Elroy, frightened/starvation, speed and phase data |
| `$2419–$2447`, data `$3435–$35B1` | Mirrored maze tile writes from the verified terminated stream |
| `$2448–$24C8`, data `$35B5–$36A4` | Draw/save 240 packed pellet bits and four raw energizer tiles |
| `$24C9–$24D6` | Initialize thirty saved pellet bytes and four energizer tile bytes |
| `$253D–$2674`, `$268B–$2697` | Actor placement/display registers and house-pattern/Blinky-state setup |
| `$0C42–$0E22` | Shared house-speed gate, waiting-ghost bounce and house exits |
| `$0E36–$0E6B` | Scatter/chase phase clock, with an explicit threshold sample |
| `$1376–$13DC` | Frightened expiry, retained inactive flags and sound/color changes |
| `$13DD–$141E` | Dot-starvation timer and first-waiting-ghost release |
| `$2379–$2386`, `$238D–$23A7` | Queue initialization and consumption |
| `$23A8–$23E7` | Complete 32-entry queued dispatch table |
| `$0267–$039C` | Coins, BCD credits, counter/lockout, start lamps and player labels |
| `$03C8–$06BD` | Startup, attract and coin/start mode dispatch |
| `$0879–$0AC2` | Round state, cinematic dispatch and inactive-player block swapping |
| `$2108–$230A` | All three original intermission state machines |
| `$039D–$03C7`, `$15E6–$168B` | Giant Pac-Man, torn costume and trailing-cloth sprites |
| `$26B2–$272F`, `$2AE0–$2B0A`, `$2BA1–$2BCC` | Bonus/DIP setup, score reset and credits |
| `$28E3–$291D` | Automatic player steering |
| `$0008–$0037` | Original fill/RST helpers executed by tests, including word lookup |
| `$1004–$100A` | Clear fruit position, retaining its score index |
| `$171D–$1782`, `$1789–$1805` | Tile/pixel collision selection, stopping before the score call |
| `$1783–$1788` | Post-score collision sound continuation |
| `$1806–$199A` | Player pause, speed, input, turning, and position; stops before `$199B` interactions |
| `$199B–$1A18` | Fruit pickup, pellet consumption, queued score/display requests, sound bits |
| `$1A6A–$1AC8` | Energizer flags, duration, reversal requests, sprite/color registers |
| `$1B08–$1B35` | Eaten-dot release-counter selection |
| `$1A19–$1A69`, `$1AC9–$1B07` | Automatic player movement and manual turn setup |
| `$1047–$1052` | Original four movement CALLs used by the sequential test oracle |
| `$1B36–$1C4A` | Blinky movement, speed selection, and targeting requests |
| `$1C4B–$1D21` | Pinky movement |
| `$1D22–$1DF8` | Inky movement |
| `$1DF9–$1ECF` | Clyde movement |
| `$1ED0–$1EFD` | Tunnel-column wrapping and turn-request exclusion |
| `$1EFE–$1F99` | Four pending-reversal handlers |
| `$2052–$2068` | Original color address/sample helpers executed by tests |
| `$2069–$20D6` | Local/global dot-threshold release checks |
| `$20D7–$2107` | Blinky's two remaining-dot speed thresholds |
| `$2730–$276B` | Blinky target: scatter/chase gates and force-chase byte |
| `$276C–$27A8` | Pinky target: packed-word four-step projection |
| `$27A9–$27F0` | Inky target: packed-word two-step projection, byte reflection |
| `$27F1–$283A` | Clyde target: mode gates and strict distance threshold |
| `$283B–$28E2`, `$291E–$2965` | Four fixed frightened/home-target entries and ordered random candidate scan |
| `$2966–$29E9` | Four-candidate direction selection |
| `$29EA–$2A11` | Unsigned-coordinate squared distance with word wrap |
| `$2A12–$2A22` | Unsigned byte square |
| `$2A23–$2A34`, source data `$0000–$1FFF` | Original 13-bit random recurrence, with only the consumed two-bit direction data stored in C |
| `$2A5A–$2ADF` | Score entry/lookup boundary, packed-BCD update, bonus test, high score and digit writes |
| `$2B0B–$2B16` | Current-player score selection |
| `$2B17–$2B32` | Fourteen packed-BCD award words |
| `$2B33–$2B69` | One-time extra-life award and five life-display slots |
| `$2B7E–$2BA0` | Original 2x2 blank/icon write helpers |
| `$2000–$200E` | Independent coordinate-byte addition |
| `$200F–$2017` | Neighbor tile read, executed by the player oracle |
| `$2018–$202C` | Pixel-to-tile conversion |
| `$202D–$2051`, `$0065–$0067` | Tile-to-video address and its jump entry |
| `$32FF–$3306` | Four direction vectors |
| `$3307–$330E` | Repeated vectors used by the frightened test oracle |

## Behavior and adapter boundary

Coordinates are two independent unsigned bytes: row is the original low byte,
column is the original high byte. Adding a movement vector wraps each byte
separately. The screen column axis is reversed relative to ordinary Cartesian
x coordinates. The direction table is right, down, left, up, numbered 0–3.

The target projection deliberately differs from movement addition: Pinky and
Inky first use packed 16-bit arithmetic, including its low-to-high carry. This
preserves the original upward-targeting quirk and behavior at all byte-wrap
boundaries. Inky's reflection then uses independent byte operations. Distances
use absolute **unsigned** coordinate differences and a wrapping 16-bit sum;
they are neither signed-byte distances nor shortest toroidal distances.

The chooser excludes the reverse direction and tiles whose high two bits both
equal one. It replaces a candidate on **equal** distance, giving later table
entries priority. If all allowed candidates are blocked, it retains the input
direction and the initial distance `$FFFF`, as the original instructions do.
Clyde scatters below squared distance 64 and chases at exactly 64.

`arcade_target_blinky`, `arcade_target_pinky`, `arcade_target_inky`, and
`arcade_target_clyde` are separate translations of the four original entries.
Each accesses its fixed actor fields directly and commits that actor's pending
step/direction. There is no state pointer, runtime ghost-ID parameter, or
neighbor-array argument. The shared chooser reads the three nonreverse tiles
through `ARCADE_VIDEO_READ`, in the original right/down/left/up order, at
`arcade_tile_address(arcade_add_coord(position, direction_step))`. Direction
fields must be 0–3. The common direction chooser remains shared as in the ROM.
Its original target/distance/direction scratch at `$4D40`/`$4D44`/`$4D3B` is
represented once in the canonical object, which also lets tests observe it.
Original CPU flags are not a game-state API.

The mode/state bytes preserve the original frontend and round tables. Ghost
movement consumes pending reversals, rotates movement masks, wraps tunnel
columns, and queues direction requests. The frame dispatcher now connects
startup, attract, start selection and one-/two-player rounds.

`arcade_frightened_blinky/pinky/inky/clyde` are fixed no-argument entries. They
read actual tile memory through `ARCADE_VIDEO_READ`, preserving candidate-read
order and skipping the reverse direction before reading. The original word at
`$4DC9` is the canonical `frightened_random` field. Its recurrence samples a
verified packed two-bit table; no executable ROM is stored in the game.
Nonzero inactive flags instead choose toward the original home target without
advancing that word. The random path requires direction 0–3 and at least one
open nonreverse exit, as in reachable maze decisions. The original advancing
IX pointer can leave its repeated-vector table for artificial all-blocked
states; these are outside the contract and receive no invented fallback.

### Frightened direction budget

The original takes two bits from a program byte at the **new** address
`(5 * seed + 1) & 0x1fff`. We keep that entire word in game state. After a
zero reset the first 1,024 addresses cover all low-ten-bit values exactly
once. The [reference generator](tests/verified_reference.py) checks the
permutation and places each original two-bit choice in its corresponding
slot. A byte index selects four adjacent slots. The compact build stores
**256 bytes** and uses no additional RAM.

During ordinary play the first READY, restored maze and new level paths
clear the gameplay area, including the seed, through task 17. A life can
consume at most four energizers. Each starts a new window or replaces the
remaining time. The movement masks for frightened and tunnel motion rotate
independently. For `t` active substeps the two masks together pass through
at most `ceil(t / 32) + 1` blocks, counting each partial block in full.

| Speed profile | Longest window in substeps | Maximum steps per 32-bit mask | Pixel bound |
| --- | ---: | ---: | ---: |
| 3 | 720 | 10 | 240 |
| 4–6 | 600 | 12 | 240 |

A ghost requests a choice at most once per eight pixels, including a
possible request at the first pixel. Stopped ghosts do not step. Returning
eyes take the home path without drawing, and becoming active again clears
the frightened flag. A pause for an eaten ghost also stops normal movement.
This gives at most **4 energizers × 4 ghosts × 30 choices = 480 draws**.
The bound uses the original 21 difficulty records and the normal maze.

The scripted intro and intermissions have their own movement schedules.
The intro resets the seed at substate 28, the demo restores the maze, and
round state 30 clears gameplay before the intermission. The [scripted
regression](tests/test_direction_budget.c) checks all 256 DIP bytes and
level selectors separately. The intro consumes 24 choices, the automatic
games use 210 or 245, and only the first intermission consumes any (26).
The test also interrupts the intro for both paid starts and checks that
READY clears the seed.

For synthetic state injection, altered rules or a longer sequence use
`-DARCADE_FULL_DIRECTIONS=1`. That selects the full 2,048-byte lookup in
the same C file. Draw 1,025 is the first difference after a zero reset.
The [reference checks](tests/REFERENCE_PROVENANCE.md#frightened-direction-data)
compare both modes with the original instructions, including every 16-bit
input to the recurrence, playable wall masks and ordered tile reads.

```sh
python3 -B ports/arcade/pacman/tests/run_direction_budget.py
python3 -B ports/arcade/pacman/tests/run_frightened.py --sanitize
```

### Ghost movement

The four separate `arcade_move_blinky/pinky/inky/clyde` functions translate
the original fixed movement entries. Blinky accepts
any nonzero movement state; the other three require state 1. Inactive flags stop
the update before color sampling. Blinky first updates its two speed-threshold
flags, preserving byte wrap in `244 - dots_eaten`. Pattern selection is tunnel,
frightened, second Blinky speed, first Blinky speed, then normal. Only the selected
pattern rotates; its outgoing high bit decides whether position processing runs.
The original stores each pattern's high word before its low word. Native C uses
one `uint32_t`, and tests serialize the original word ordering explicitly.

Tile-center alignment selects the pixel row when the current step's row byte is
nonzero, otherwise the column; the selected coordinate must have low bits 4.
At a center, tunnel handling precedes a possible queued request, reversal, the
lookahead-tile advance, and committing the pending step/direction. The pixel
position then advances by independent byte additions, followed by updating the
stored pixel-derived tile. Commands 8–11 request normal targeting; commands
12–15 request the alternate/frightened handlers. Queue writes
occur before reversal and movement, retaining original event timing.

The movement adapter supplies two color bytes: one at the stored `pixel_tile`
address plus `$0400`, then one at the lookahead `tile` address plus `$0400`.
The second read occurs only at a center, outside the tunnel exclusion, and when
not frightened. A tunnel wrap skips that read, so both addresses can be derived
from the input state. Aliased color addresses must supply the same byte; the
oracle explicitly covers this. Directions remain 0–3. Clyde's state, Elroy
flags, dots and pending reversals each have one canonical location; no mirrored
rules object supplies them. Remaining coordinate, flag, and pattern bits
retain the original unsigned behavior, including unusual stored values.

The lifecycle routines access the same canonical actor field groups directly.
`arcade_release_pinky`, `arcade_release_inky`, and `arcade_release_clyde` preserve
the separate original entries: local dot counts compare
greater than or equal to their limits, while global counts require exact 7, 17
or 32. Clyde's global threshold clears global mode/count without releasing him.
`arcade_starvation_tick` resets elapsed time when the current dot count differs
from the movement snapshot; it never updates that snapshot. On an exact word
timeout it releases only the first waiting ghost in Pinky/Inky/Clyde order.

`arcade_house_step` returns immediately on a selected collision, otherwise rotates
one shared byte pattern and uses its outgoing bit for the entire four-ghost
sequence. Blinky state zero moves up. The other ghosts bounce in state zero,
remain untouched in state one, and otherwise leave the house; Inky/Clyde state
three first moves horizontally to the center. House completion establishes the
leftward step and lookahead tile but leaves the stored pixel-derived tile alone.
Direct house reversals preserve pending request flags. The second bounce test
uses the first reversal's returned accumulator, including its unusual substate
byte behavior. Directions remain 0–3, as for the movement API.

`arcade_frightened_tick` preserves the original zero-duration wrap: if any ghost
still has a frightened flag, a zero timer decrements to `$FFFF`. With no such
flags, expiry is immediate. Expiry clears individual flags only for ghosts whose
inactive byte is zero, clears global mode/phase/combo, restores player color 9,
and removes sound bits 5 and 7. These are native state/register changes, not
rendered pixels or synthesized audio.

The phase clock has an explicit two-part read boundary. `arcade_phase_begin`
returns zero while frightened or at phase 7; otherwise it increments the
cumulative elapsed word and returns `$4D86 + ((phase * 2) & 255)`. Sample that
original RAM word after the increment, then call `arcade_phase_finish` without
changing phase or elapsed between calls. An exact threshold match advances the
wrapped phase and sets all four pending reversal bytes to one. The elapsed clock
does not reset. This boundary preserves unusual phases that alias live state,
instead of indexing outside an assumed seven-element table. Supplying original
threshold data remains the low-level API caller's responsibility; the direct-game
frame supplies the normal phase-table value for its live domain 0–6.

These routines connect release counters to house motion, house exits to normal
movement, and phase timing to the existing reversal consumer. Their original
caller order is now connected by `arcade_frame` and its two movement substeps.

The startup APIs write the same canonical fields consumed by movement,
scoring and lifecycle code. There is no startup-state pointer or copy.
`arcade_actor_init` corresponds to queued command 4:
parameter zero establishes the normal round coordinates, current/pending
vectors and directions; any nonzero byte establishes the alternate/demo
placement. Both branches set original sprite/color registers and retain
unrelated actor state and speed-mask positions. Only the normal branch clears
the fruit position. `arcade_house_seed`, command 5, always installs the shared
`$55` house-speed byte; parameter 1 uniquely preserves Blinky's state, while
all other bytes set it to 1.

`arcade_difficulty_setup` implements queued command `$10` through the call at
`$0792`. Parameter zero consumes the caller-supplied byte sampled through the
original difficulty pointer at `$4E0A`; a nonzero parameter ignores that sample.
The six-times metadata offset wraps to a byte before adding `$0796`.
`arcade_difficulty_address` exposes that exact lookup address for all inputs.
Selectors 0–20 and their 128–148 aliases use the 21 verified metadata records.
Other selectors return `ARCADE_SETUP_NEED_METADATA` before any state mutation
or metadata read. Their pointed-to bytes are not guessed or substituted.

Successful setup installs player, Elroy and ghost speed masks, the seven
cumulative phase thresholds, release limits, Elroy thresholds, frightened
duration, starvation timeout, and the byte at `$4DB0`. That byte is named
`difficulty_parameter`; its meaning is not inferred or confused with the
separate Blinky force-chase flag at `$4DB6`. Mask constants preserve the original
high-word-first storage order. Timers, live counters and unrelated fields remain
untouched. `ARCADE_SETUP_DRAW_FRUIT_ROW` requires the original `$2BEA` display
handler synchronously before resuming the caller. The queued dispatcher now
performs it through `arcade_fruit_row`.

Actor placement and mask distribution name the fixed Blinky/Pinky/Inky/Clyde
fields directly. Adjacent original byte groups remain arrays accessed with
compile-time actor indices; four actor bodies are not wrappers around a generic
ID-based routine. Queues, timers, scores, controls and lifecycle state likewise
use the canonical object, with no live compatibility views. Only test harnesses
map historical fixture snapshots into it. Startup does not invent initial values
for the rest of RAM or run a substitute game/frame loop.

`arcade_player_move` translates the movement prefix, not the complete original
player routine. A pause byte other than `$FF` decrements and returns, including
zero wrapping to `$FF` without moving. Otherwise the selected normal/frightened
32-bit pattern rotates, and its outgoing bit gates movement. Only an allowed
movement snapshots the eaten-dot count. Input comes from port `$5040` when
`cabinet & current_player` is nonzero, otherwise `$5000`; active-low priority
is left, right, up, down.

Manual movement checks stored `pixel_tile` columns `$21..$3A`; outside them,
only horizontal input is considered and interactions are suppressed. A blocked
requested turn can fall back to the current vector. The original no-input,
blocked, off-center case copies the old pending direction because its byte
counter wraps; the C preserves this even for inconsistent stored directions.
Manual movement adjusts the other coordinate toward residue four after adding
the movement vector. Automatic/demo movement instead uses lookahead `tile`,
queues command `$17` at eligible centers, commits the pending vector/direction,
and does not apply manual off-axis correction. Command `$17` remains an event.

The player adapter supplies **tile bytes**, not color bytes. Use
`arcade_player_turn_address` for the first read and
`arcade_player_forward_address` for the fallback. These reads are needed only
for manual movement inside the normal column range after pause/speed gates;
the fallback occurs only when a requested turn is blocked. Equal addresses
must supply the same byte. Address helpers do not read a host pointer or change
state. Current and pending vectors/directions are independent fields, and the
player routines preserve all byte patterns rather than requiring canonical
vectors or direction values.

After a position commit, stored `pixel_tile` updates and the suppression byte
clears. A prior nonzero suppression byte ends the call. Otherwise the function
returns `ARCADE_PLAYER_INTERACTIONS`, corresponding exactly to original PC
`$199B`. Call `arcade_player_interact` synchronously before advancing the game. The
movement and interaction entries already share the canonical pixel, stored-tile,
pause, frightened, and dot-count fields. The separate prefix
API remains useful for verifying the exact boundary independently.

`arcade_player_interact` translates the complete `$199B` suffix and its three
direct helpers. Fruit pickup requires a nonzero **low** fruit-position byte,
a nonzero score index, and player pixel word `$8094`; the fruit's high position
byte is not part of that gate. Pickup queues score command `$19` with the fruit
index, then display command `$1C` with `(index + $15) & 255`, clears both fruit
position bytes while retaining the index, and requests timed callback 5 with
countdown `$54` and parameter zero. It then sets sound bit two.

This particular full-table timer path is verified: its inline bytes `$54,$05,$00`
execute `LD D,H; DEC B; NOP`, then reach `$19C8`. Those register/flag changes do
not affect the suffix's observable state. The C therefore continues pickup with
an unchanged full timer table. This finding applies to this exact call site;
it is not an assumption about every RST-$30 producer.

The interaction adapter supplies a writable tile byte at
`arcade_tile_address(arcade_game.player_pixel_tile)`. The suffix reads it after
fruit handling.
It resets pause to `$FF` even when no pellet is present. Only glyphs `$10` and
`$14` are consumed: the eaten-dot byte increments with wrap, the tile becomes
`$40`, score command `$19` queues parameter 0 or 1, and pause becomes 1 or 6.
The appropriate release counter then increments. Global-release mode takes
priority; otherwise a nonzero Clyde state stops local counting, a nonzero Inky
state selects Clyde's counter, a nonzero Pinky state selects Inky's, and all
zero states select Pinky's. These counters do not directly release ghosts.

Pause six triggers the energizer helper even when its duration is zero. It
copies the duration word, sets all five frightened and reversal bytes to one,
clears phase/combo, writes ghost sprite `$1C` and color `$11`, and sets sound
bit five while clearing bit seven. These are register values, not software
sprite rendering. The suffix finally alternates dot-sound bits zero/one from
the new eaten-dot parity. All other sound bits retain their prior values.

Queued score command `$19` now has the translated handler `arcade_score` below.
Call it when the original task consumer dispatches that command, retaining the
existing queue order. Display command `$1C` and timed callback 5 remain events
with untranslated handlers; fruit pickup does not dispatch them immediately.

`arcade_collide_tiles` compares stored pixel-derived ghost tiles, in Clyde,
Inky, Pinky, Blinky priority, skipping nonzero inactive flags. It writes both
selected and lethal IDs even when there is no collision (ID zero). The pixel
variant first returns unchanged when a collision is already selected or global
frightened mode is zero. Its two tests are unsigned wrapped
`ghost_pixel - player_pixel < 4`; they are directional, not absolute distances.
A frightened hit clears the lethal ID, increments the combo byte, and returns
one with `(new_combo + 1) & 255` as the score parameter. This is the boundary
before the original `$2A5A` score call. Handle the score synchronously, then call
`arcade_collision_finish` to set sound bit three, preserving the original
post-callback ordering. Capture `(uint8_t)(arcade_game.combo + 1u)` immediately on a one return;
a zero return supplies no score argument and requires no finish call. The synchronous score request can now use `arcade_score`,
including its explicit lookup dependency if needed, before the finish call.

`arcade_score` translates the score entry and normal fourteen-word award table.
Game mode 1 returns before any lookup or gameplay-state mutation. The original
lookup doubles its index as a byte, so indices 128–141 alias 0–13. Other indices
would read adjacent program bytes as award data: this C does not guess them.
It returns `ARCADE_SCORE_NEEDS_AWARD`, leaves score state unchanged, and emits
no writes. Obtain the exact two little-endian award bytes at `arcade_score_lookup_address(index)`,
then resume with `arcade_score_award` before proceeding. The latter corresponds
to original `$2A64`; it does not repeat the earlier mode gate. Its explicit
award-word interface also lets tests exercise all malformed BCD operands.

Score state remains three low-to-high packed-BCD bytes. The scoring caller
packs those bytes, calls `eb_bcd_add24(left, right)` once, and unpacks the result.
There is no caller-visible carry or CPU flag state. The method uses `uint32_t`
as a portable container for the low 24 bits, ignores the upper input byte,
and returns that byte as zero. It preserves each original ADD/ADC followed by
DAA, including malformed nibbles and overflow, rather than normalizing through
a host decimal integer. Both decimal-correction decisions inspect the
uncorrected binary result.

The game includes the compiler support header
[`cc8b.h`](https://github.com/benjcooley/cc8b/blob/main/compiler/include/cc8b.h) and calls its `eb_bcd_add24` method.
The helper implementation lives only in that shared header. GCC/Clang builds
use `-I compiler/include`; our compiler recognizes the same include directly.
Root-based tree shaking removes unused width methods. `--keep-all-functions`
retains all definitions, including unused header methods.

The extra-life threshold uses the high byte of a wrapped word shift, with the threshold byte decremented modulo 256. Threshold zero disables
that test. An award occurs once per player's flag bit zero, preserves other
flag/sound bits, and increments both life counts with byte wrap. High-score
selection compares the resulting raw bytes high-to-low and updates only on
strictly greater values.

Score and display code calls `ARCADE_VIDEO_WRITE(address, value)` directly at
the original write points. There is no production command collector, `writes`
parameter, or intermediate list to replay. Platforms can define that macro
before including the C file. The ordinary-C default stores into the actual
1,024-byte `$4000..$43FF` tile window; it does not model a virtual CPU address
space. `ARCADE_VIDEO_READ(address)` accesses the same default window. Real
platform adapters override both macros together. Each macro has its own guard
so existing write-only score capture adapters still compile; such an adapter
must also redirect reads before using pellet saving. Tests capture ordered
accesses externally; no access log belongs to production state.

A score call emits up to twenty life-icon writes, six player-score writes, then
six high-score writes. Player scores start at `$43FC`/`$43E9`, high score at
`$43F2`, descending one address per glyph. At most four leading zero nibbles
become blank `$40`; the final two digits always appear. Malformed nibbles remain
glyph values. `arcade_draw_score(source, address)` selects player zero, player
one, or high score (sources 0, 1, or 2); its bounded helper consumes three bytes
and permits four leading blanks. `arcade_draw_lives(count)` writes five 2x2
slots in original store order; counts 1–5 draw icons, zero or greater than five
clears all slots. Genuine variable score-byte ranges and tile-address adapters
remain shared, while all fixed score/current-player/life fields are accessed
directly. No software sprite rasterization or host font substitution occurs.

The DAA oracle and independent tests use the documented Z80 flags in the
[Zilog CPU manual](https://www.zilog.com/docs/z80/um0080.pdf), the complete
[malformed-input reference algorithm](https://worldofspectrum.org/faq/reference/z80reference.htm),
and the separately encoded piecewise tables in section 4.7 of
[The Undocumented Z80 Documented](https://sam.speccy.cz/asm/undoc_z80_documented.pdf).
These establish the chosen instruction semantics, not a verified board or ROM
revision. Production contains direct arithmetic; only tests execute Z80 bytes.

`arcade_maze_draw()` translates queued command 2. It consumes the original
381-byte stream through its verified zero terminator and performs 596 ordered
writes within `$4040..$43BF`. A positive stream byte skips to the next tile;
a negative byte advances one cell. Each first write is followed by the original
mirrored address and tile value with bit zero toggled. It retains every other
tile; callers must perform the original screen-clearing task separately.

`arcade_pellets_init()` translates queued command `$12`: it writes `$FF` to
`arcade_game.pellet_bits[30]` (`$4E16..$4E33`) and `$14` to
`energizer_tiles[4]` (`$4E34..$4E37`). It does not clear dot counts, release
counters, tile memory, or other round state. `arcade_pellets_draw()` is command 3.
The 240 original address deltas visit `$4062..$439E`, consuming bit seven first
in each saved byte. A set bit writes tile `$10`; an unset bit leaves its current
tile untouched. Four final writes copy raw energizer bytes to `$4064`, `$4078`,
`$4384`, and `$4398`, in that order.

`arcade_pellets_save()` translates command `$15`. It reads those same 240 dot
sites in order, treating exactly tile `$10` as present, and shifts each result
into the canonical saved byte. After eight reads the previous byte is entirely
overwritten. It then reads the four energizer sites and retains their raw
bytes, including values other than `$14` or `$40`. These fixed entries have no
state pointers, and their platform hooks see the original address/value order.
The host oracle additionally compares all 34 saved bytes at every access,
including intermediate packed-byte updates during saving.

The task API preserves two distinct dispatch namespaces. Queued commands 8–11
invoke the four translated ghost handlers through `arcade_dispatch_ghost`.
The adapter can route queued 2/3/`$12`/`$15` to the maze/pellet APIs,
4/5/`$10` to the startup APIs, and `$19` to
`arcade_score`; these routes are not added to the ghost-only dispatcher. Timed callback IDs 0–9 and remaining queued
commands stay explicit events with untranslated handlers. The ring itself
accepts all command bytes, although only 0–31 have verified queued table
entries. A set sign bit means the consumer must wait, including values other
than `$FF`. The producer blindly overwrites its next slot, and the consumer
clears both bytes before exposing an event. Read/write equality does not
determine emptiness. `arcade_queue_pop` returns zero instead of busy-spinning.

`arcade_clock_tick` reproduces the exact packed counter thresholds and byte
recurrences at `$01DC`. From zero, its first counter rolls after 60 calls, then
the successive counters roll after 60, 60, and 100 lower-counter carries.
Cadence classes 0–3 normally advance after 1, 6, 60, and 600 calls. Invalid
counter digits retain the original byte behavior instead of being normalized.

Start a timer pass with `arcade_timed_begin`, then call `arcade_timed_next`.
Process each returned event **before** resuming the scan: a callback can fill
or change later slots, and those changes are visible in the same pass. Earlier
slots are not revisited. The pass captures cadence once, so a callback changing
the clock does not change its cadence. The full countdown byte is decremented,
including a borrow into the class bits when the low six bits are zero.

Timed insertion uses the first slot whose countdown is zero. It returns zero
without changing a full table. The original RST-$30 failure returns into the
inline three-byte parameters instead of skipping them, so the resulting
behavior depends on that producer's bytes. The C insertion API returns failure
without interpreting the inline bytes; each translated producer must account
for its original continuation. The fruit-pickup producer's verified full-table
fallthrough is described above. A zero
countdown is accepted and leaves the chosen slot free, just as in the original.

The verified IRQ fragment calls the clock at `$018C` and timed scan at `$018F`
in that order. `arcade_frame` preserves this order at 2000/33 Hz, followed by
the direct-game state handler, sprite/audio work and main-loop queue draining.
It does not reproduce producer/consumer instruction-level preemption. The
`$0131` listing error is now resolved by complete-bank hash verification.

## Original sound control

`arcade_sound_tick` translates `$2CC1–$2FB9`: three fixed effect voices run
first, followed by the three original song contexts. Active songs override
their voice's output. Existing effect-command fields remain canonical;
`arcade_game.audio` holds the effect/music state and sixteen register-shadow
bytes. `arcade_sound_stage` translates `$009D–$00D4`, exposing the previous
tick's raw register bytes and selected waveforms at the start of the frame.
The platform masks the hardware's frequency, waveform and volume bits.

The game contains ordinary effect parameters and music-format data, including
the original loop/control records. Song cursors and loop targets are native
table offsets. No CPU interpreter or executable ROM is present. The 256-byte
`arcade_sound_wavetable` matches the published `82s126.1m` PROM identity:
CRC32 `a9cc86bf`, SHA1 `bbcec0570aeceb582ff8238a4bc8546a23430081`.
The [MAME driver](https://github.com/mamedev/mame/blob/master/src/mame/pacman/pacman.cpp)
also specifies the sound clock as 18.432 MHz / 6 / 32 = 96 kHz. PCM synthesis
belongs to the host adapter, outside game state.

Run `python3 ports/arcade/pacman/tests/run_sound.py --sanitize`. Strict Clang,
GNU GCC16, and Clang ASan/UBSan each pass 2,468,160 checks and 217,248 original
calls, including 2,031,616 independent instruction-extension checks. Coverage
includes all 256 effect-command masks, envelope modes 0–15, fresh and existing
effects at expiry, all 256 song-shift bytes, 18,000 mixed music/effect timeline
ticks, and 1,024 hardware-staging cases. Tests compare every sound-state and
register byte through named-field serialization, retaining original quirks
such as the temporary clear mask on first-tick expiry and the music parser's
continuation after an end command. The test interpreter is isolated from the
game and the shared instruction subset.

Reachable song masks are 0–3; the third music channel remains disabled during
normal play. Unsupported masks or out-of-table stream cursors report an
explicit runtime fault. The direct-start entry omits the original seven-second
prelude and leaves introductory song commands zero while retaining the normal
two-second READY delay. These tests compare host audio state with the original
instructions. Native replay checks the entire frame separately.
