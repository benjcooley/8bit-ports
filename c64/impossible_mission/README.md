# Impossible Mission (Commodore 64)

[impossible_mission_c64.c](impossible_mission_c64.c) is a portable cc8b C99
translation of the 1984 Epyx / Dennis Caswell Commodore 64 program. It compiles
cleanly with desktop C99 compilers (Clang and GCC) and natively with
`cc8b --whole-program --outline` for **6502** (both **Commander X16** and
**Commodore 64** rebuilds) and **Z80**. See [UNFINISHED.md](UNFINISHED.md) for
current checkpoint status and remaining work.

This port implements cold-boot state initialization, the 16-bit PRNG and dual
frame LFSRs, the 256-byte bit-reversal lookup table, the 6-hour packed-BCD game
clock and time penalties, the 60 Hz logical frame tick (`im_tick`), the
procedural 32-room underground complex and corridor/shaft generator, secret
password selection, 9-card punchcard bitmap generation, 36-piece puzzle
color/orientation pairing, searchable furniture distribution, V/H piece flips,
all 32 room decompressions × both doors (`im_build_room`), elevator scrolling,
minimap, 28-pose agent hitbox, running/somersault physics, 4-sided swept tile
collision, doorways, lift riding, furniture searching, robot bytecode VM AI
(`im_robot_ai_tick`), security orb bytecode VM AI (`im_orb_ai_tick`),
orb-vs-robot collision disambiguation, puzzle composition/combination, room
computer terminal (`im_terminal_exec`), control-room unlock, and 6-digit BCD
scoring (`im_compute_score`).

All hardware-specific video, raster splits, sprite registers, SID/PSG audio,
and ESS speech live outside the core via `<cc8b_hw.h>` compile-time bindings
(verified by [tests/test_hw.c](tests/test_hw.c)) and platform adapters in
[x16/](x16/), [c64/](c64/), and [host.c](host.c) sharing `ports/c64/shared/`
with the Ghostbusters port.

The two screen planes and dirty shadows each retain the original 1,000
packed cells. `im_hw_stage_screen` selects a constant output stride with
`EB_HW_TILE_STRIDE(40u)`. The C64 uses 40 cells per row. With
`-DCC8B_VIDEO_X16` the tile and color writers receive 64-cell rows and
leave all 24 padding cells untouched. The separate assembly adapter also
uses the packed source planes and advances its VERA destination by 128 bytes.
Robot positions and furniture search ranges use zero-based cell offsets
in the packed grid. The differential tests add the original screen base
only when comparing those offsets with the source program's pointers.
The elevator scrolls its two side strips in the grid so the center shaft
and pocket computer stay fixed.

The C64 raster interrupt sequences the display. Outside rooms, line
`$AA` selects the pocket computer graphics for row 15. Line `$F8` restores
the playfield and queues one tick. In a room, only the frame event is
armed. The X16 uses tiles for the split and queues one tick per VSYNC.
Both adapters preserve pending ticks up to 255 and call `im_frame` from
the main loop. A split never advances the clock or the sound sequence.

Speech requests publish zero-based phrase IDs through `EB_HW_AUDIO_PLAY`
while the legacy request byte retains its one-based encoding.

`im_hw_stage_audio` sends three logical waveforms, pitch steps and levels
through `EB_HW_VOICE_WRITE`. Gates change separately through
`EB_HW_VOICE_GATE`, so switching from motor to plasma leaves the first
voice sounding. A warm restart releases active gates. The desktop adapter
packs these values into its synthesizer registers. The C64 and X16 assembly
adapters read the game's effect and pitch fields directly.

## Build and verify

Run from the `cc8b` repository root. The ROM-free self-test needs Python 3 and
a C99 compiler. Supplying `impossible_mission.zip` (or the extracted
`Impossible Mission.d64`) also verifies every translated routine directly
against the original 6502 machine code.

```sh
python3 -B ports/c64/impossible_mission/tests/run.py --cc clang
python3 -B ports/c64/impossible_mission/tests/run.py ports/c64/impossible_mission/impossible_mission.zip --cc clang
```

For native 6502 and Z80 execution via `cc8b`, install stable Rust, `ca65`, `ld65`,
and `pasmo`:

```sh
python3 -B ports/c64/impossible_mission/tests/run.py ports/c64/impossible_mission/impossible_mission.zip --cc clang --native
python3 -B ports/c64/impossible_mission/tests/run.py ports/c64/impossible_mission/impossible_mission.zip --cc gcc-16 --native --unoptimized --debug-contracts
```

Standalone core builds for size and layout inspection:

```sh
mkdir -p build/impossible_mission
for cpu in 6502 z80; do
    compiler/target/release/cc8b --whole-program -O1 --target "$cpu" --link \
        --entry im_reset --entry im_irq_step --entry im_clock_tick --entry im_clock_add_minutes \
        --entry im_prng --entry im_lfsr_tick --entry im_piece_addr \
        --entry im_flip_piece_v --entry im_flip_piece_h --entry im_paint_piece_slot \
        --entry im_shaft_step --entry im_map_probe_top --entry im_map_probe_bot --entry im_room_grid_index \
        ports/c64/impossible_mission/impossible_mission_c64.c \
        -o "build/impossible_mission/$cpu.bin"
done
```

## Translated C64 routines

| C64 address | C entry point | Behavior |
| --- | --- | --- |
| `$38D2..$3A14` | `im_reset(raster)` | Cold-boot hot state, LUTs, complex, elevator screen, password, cards, puzzles, and furniture |
| `$3A15..$3AC5`, `$855A..$85C7` | `im_elevator_step(joy, raster)`, `im_elevator_move_up/down`, `im_elevator_decay_motor` | Elevator cab motion between corridor landings and shaft caps, motor pitch ramp/decay, fire edge |
| `$3939..$3948` | `im_init_bitrev()` | Build 256-byte horizontal bit-reversal table (`$C500..$C5FF`) |
| `$7218..$7235` | `im_clear_pocket_window()` | Clear 8×22 pocket-computer screen region at `$4286` (`$53`), reset `$91` |
| `$7294..$73BF`, `$744B..$786C`, `$78D2..$7900` | `im_draw_elevator_screen`, `im_scroll_shaft_up`, `im_scroll_shaft_down_screen/color`, `im_draw_shaft_top/bottom_row`, `im_draw_intro_backdrop`, `im_draw_pocket_chrome`, `im_draw_top_cap` | Full 40×25 logical tile & color rendering for elevator shaft, scrolling corridors, room doors, rock walls, caps, and pocket-computer UI |
| `$73CA..$73E3` | `im_shaft_step()` | Advance elevator cable phase (`$1B`) and vertical scroll counter (`$1C`/`$28`) |
| `$786D`, `$7875` | `im_map_probe_top()`, `im_map_probe_bot()` | Sample corridor map bitmap (`$FC08..$FF2F`) at elevator `($27, $28)` |
| `$78B0..$78D1` | `im_room_grid_index()` | Convert elevator `($27, $28)` to 6×9 room-grid index (`0..53`) |
| `$7901`/`$7934` | `im_flip_piece_v(slot)` | 10-pass in-place vertical flip of a 144-byte piece bitmap (`$5C50`) |
| `$7968`/`$7999` | `im_flip_piece_h(slot)` | 21-pass in-place horizontal flip via `$C500` bit-reversal LUT |
| `$7A34`/`$7A37` | `im_paint_piece_slot(slot, color)` | Paint a 3×6 puzzle preview slot in logical color grid (`$DA87..$DB4F`) |
| `$82AB..$82D5` | `im_piece_addr(slot)` | Compute `$5C50 + slot * 128 + ((slot << 4) & $FF)` (exact wrap for `slot >= 16`) |
| `$82D6..$82E6` | `im_prng(raster)` | 16-bit LFSR (`$EB:$EC`) mixed with entropy byte (`$D012`) |
| `$82F6..$836A` | `im_tick()` | Logical 60 Hz frame tick (counters, sound timer expiry, BCD clock, dual LFSRs) |
| `$8398..$83E9` | `im_clock_tick()` | 60 Hz 6-hour packed-BCD clock (`$12:00:00` through `$06:00:00` timeout) |
| `$83C2..$83E9` | `im_clock_add_minutes(bcd)` | Packed-BCD minute penalty (`$02` computer hint, `$10` death) and rollover |
| `$84C2`, `$84C4`, `$84D6` | `im_clear_screen()`, `im_fill_screen()`, `im_clear_color()` | Clear 40×25 logical tile grid and color grid |
| `$84EA..$8515` | `im_lfsr_tick()` | Dual frame LFSRs (`$E1` and `$E3`) without the `$D024` copy-protection jam |
| `$8C46..$8CC2` | `im_agent_top()`, `im_agent_bottom()`, `im_agent_left()`, `im_agent_right()` | Exact 28-pose agent hitbox with 9-bit X mirroring across facing (`$50`) |
| `$94DB`, `$94FA..$95D9` | `im_check_room_collision(overlap_mask)` | In-room agent/robot/orb collision with Manhattan-distance orb-vs-robot disambiguation |
| `$970E..$971F`, `$AFE5..$B02A` | `im_sprite_defaults()`, `im_setup_elevator_sprites()` | Logical sprite table initialization (agent, elevator cab, default images/colors) |
| `$B0C3..$B0E8` | `im_pick_password(raster)` | Select 1 of 8 9-letter passwords (`SWORDFISH`..`CORMORANT`) into `$4FB5` |
| `$B0E9..$B175` | `im_generate_cards(raster)` | Generate 9 punchcard master bitmaps (`1,296` bytes at `$C9F0..$CEFF`) |
| `$B176..$B262` | `im_generate_puzzles(raster)` | Assign 36 puzzle pieces with non-colliding color-pair matrix (`$C100`) |
| `$B263..$B2B2` | `im_hide_items(raster)` | Distribute 36 puzzle pieces, 9 snoozes (`$FC`), and 9 lift resets (`$FD`) |
| `$B2B3..$B562` | `im_generate_complex(raster)` | Shuffle 32 rooms, populate 6×9 grid (`$FF96`), stamp 816-byte map (`$FC00`) |

## Source image and PRG round-trip provenance

- Archive: `Impossible Mission.d64` (174,848 bytes, SHA-256 `19a712b5fed02af5799c1bff06aedf1449ccd19d25375c717499bcdec608cc77`, Remember NTSC/PAL +5 disk).
- All three disk PRGs (`I.MISSION+5/REM` 38,698 B, `I.MISSION#/REM` 5,206 B, `I.MISSION HI/REM` 130 B) round-trip byte-for-byte through `da8b` and `as8b` using the native `.prg` format support.
- Decrunching stage 1 (`$080C -> $1000`), relocating pages `$22..$FF -> $0801`, decrunching stage 2 (`$0801 -> $4168`), and applying the `$41DE` copy (`$C080..$CC7F -> $0880..$147F`) yields the clean 62,464-byte unpacked C64 image (`$0800..$FBFF`, cold entry `$38D2`).
- Disassembling the clean image with `da8b --target 6502 --entry 0x38d2 --entry 0x838c --entry 0x82e7 --entry 0x08c3 --entry 0x08d9 --entry 0x08e1 --data 0xd000:0x1000` reaches 235 routines / 9,835 instructions / 19,926 code bytes. Both local annotated (`impossible_mission_c64.asm`) and raw (`impossible_mission_c64.raw.asm`) listings round-trip byte-for-byte via `as8b` back to the exact `.prg`.
- Two original Epyx copy-protection checks were identified and documented: `$7F70` executes `JSR $DD03` (`$DD03` is initialized to `$60` = `RTS`), and `$84F8` checks `($D024 & $0F) == $0A` or jumps to `$799A` (illegal opcode `$02`).

## Target fit: Commander X16 and C64 rebuild

| Dimension | Original C64 | Commander X16 target (`x16/`) | C64 rebuild target (`c64/`) |
| --- | --- | --- | --- |
| CPU | 6510 @ 1.023 MHz NTSC (~17,095 gross cyc/frame) | 65C02 @ 8 MHz (~133,333 cyc/frame; ~8× headroom) | 6510 @ 1.023 MHz (stock NMOS 6502 via `cc8b --target 6502`) |
| Code (gameplay / all entries) | ~19,277 B gameplay (19,926 B total) | The `--outline` build uses **22,293 B CODE**, 4,639 B RODATA (Bank 1), 3,764 B DATA, 8,020 B core BSS and 21 B ZP. Linked `IMPOSSIB.PRG` occupies **28,903 B** | Single self-contained `IMPOSSIB_C64.PRG` (**47,105 B**: `$0801..$8278` core/shell + `$8400..$BFFF` VIC Bank 3 assets) |
| Video | 40×25 multicolor text (`$D011=$1B, $D016=$18`), VIC bank 1 (`$4000`), 8 hardware sprites, `$AA` raster split | VERA Layer 0 64×32 4bpp 1024-tile mode (flicker-free row-15 pocket split) + 8 dynamic 4bpp sprites — **booted & verified in `emulator/x16emu`** | Native VIC-II Bank 3 (`$C000..$FFFF`) + native `$AA`/`$F8` raster IRQ split — **verified via `c64/test_c64_prg.c`** |
| Audio & Speech | 3-voice SID SFX + ESS 4-bit `$D418` NMI speech (`$0880..$0CFF`) | Shared `ports/c64/shared/x16_sid_psg.s` VERA PSG shim (ESS PCM on X16 pending) | Native SID `$D400` driver |
| Timing (measured) | ~200 cyc/frame for vblank tick + clock + LFSR | Measured `im_tick()`: **190 cyc/frame** (< 0.15% of X16 frame); full mission gen peak 547,802 cyc (~68 ms one-shot at 8 MHz) | Full mission gen ~0.54 s one-shot at 1 MHz; `im_tick` ~1.1% of frame |

The X16 boot check uses `emulator/x16emu`. The C64 PRG test calls the
installed interrupt vector in the 6502 runner, including delayed raster
service and a second interrupt between checking and consuming a tick.
These checks exercise the scheduling logic. Physical display timing still
needs testing on hardware.

## Verification coverage

| Check | Cases per host build | Native 6502 & Z80 |
| --- | ---: | --- |
| PRNG (`$82D6`) all `(rng_lo, rng_hi)` states | 65,536 (exhaustive) | Covered via mission replay |
| Dual LFSR (`$84EA`) all `(e1, e3)` states | 65,536 (exhaustive) | Covered via 600-frame IRQ replay |
| Bit-reversal table (`$3939` -> `$C500`) | 256 (exhaustive) | Checked in `im_selftest` |
| Piece bitmap address (`$82AB`) all slots | 256 (exhaustive) | Checked in `im_selftest` |
| BCD clock tick (`$8398`) & penalties (`$83C2`) | 504 tick boundary cases + 1,440 penalty cases (all 60 BCD minutes × 6 hours × 4 penalties) | Checked in `im_selftest` & 600-frame replay |
| Screen/color clear, pocket window, sprite defaults, 6 preview slots, 40 shaft steps, 832 elevator map/grid probes | 886 | Checked in `im_selftest` |
| Puzzle piece V/H flips (`$7901`, `$7968`) | 6 slots × 144 bytes each | Checked in `im_selftest` |
| Full procedural mission (`$B2B3` + `$B0C3` + `$B0E9` + `$B176` + `$B263`) | 16 PRNG seeds (2,445 bytes/seed compared against original 6502) | 4 full seeds replayed byte-for-byte on 6502 & Z80 |
| Elevator shaft, corridor doors, caps, intro backdrop & pocket chrome (`$7294`, `$72A2`, `$72E5`, `$731C`, `$744B`, `$74C0`, `$75A5`, `$7631`, `$7749`, `$7857`) | Initial screen + 40 scroll-down + 36 scroll-up frames (all 1,000 screen + 1,000 color bytes per step) | Full 76-frame scroll sequence replayed byte-for-byte on 6502 & Z80 |
| 28-pose agent hitbox (`$8C46..$8CC2`) & room collision (`$94FA..$95D9`) | All 28 poses × 2 facings × boundary X/Y (incl. 255→256 wrap) + 12 collision/disambiguation scenarios | Checked in `im_selftest` |
| Logical 60 Hz frame tick (`$82F6..$836A`) | 600 continuous frames | 600 continuous frames replayed on 6502 & Z80 |
