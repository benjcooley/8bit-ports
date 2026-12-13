# Impossible Mission (C64) — Port Status (Work in Progress)

This is a logic-accurate, portable `cc8b` C99 port of Commodore 64 *Impossible Mission* (Epyx / Dennis Caswell, 1984) in [impossible_mission_c64.c](impossible_mission_c64.c). Hardware video (VIC-II / VERA / SDL), sprites, SID/PSG audio, and ESS speech stay outside the core, using `<cc8b_hw.h>` compile-time bindings and shared shims in `ports/c64/shared/`.

## Measured 6502 Code Size (`cc8b --target 6502 --whole-program --outline`)

- **Core gameplay (`im_boot` + `im_frame`)**: `CODE 22,020 B`, `RODATA 4,639 B`, `DATA 3,764 B`, `BSS 7,892 B`, `ZP 21 B`
- **All entry points (including puzzle composer/combiner, control room, BCD scoring)**: `CODE 24,633 B`, `RODATA 6,955 B`, `DATA 3,764 B`, `BSS 7,928 B` (original hand-written 1984 6502 gameplay CODE: ~19,277 B)
- **Commander X16 build (`IMPOSSIB.PRG`)**: `29,147 B` (`CODE $0A40..$6B25`, `DATA $6B26..$79D9`, `BSS $7A00..$996C`) + `IMRODATA.BIN` (`4,639 B` in HiRAM Bank 1)
- **Commodore 64 rebuild (`IMPOSSIB_C64.PRG`)**: `47,105 B` self-contained single-PRG (`$0801..$8396` core/shell + `$8400..$BFFF` VIC Bank 3 graphics copied to `$C400..$FFFF` at boot)

## Completed & Verified

- **Core logic (6502 differential against original `im_clean.prg` + native 6502 & Z80)**:
  - PRNG (`$82D6`), dual IRQ LFSRs (`$84EA`), bit-reversal LUT (`$3939`), piece address math (`$82AB`), 6-hour BCD game clock & time penalties (`$8398`/`$83C2`), 60 Hz tick (`$82F6`).
  - Full mission init (`$7236` = `$B07E` robot types + `$B03B` lift reset + `$B0C3` password + `$B0E9` 9 punchcards + `$B176` 36 puzzle pieces + `$B263` 54 hidden items) and procedural 32-room complex generator (`$B2B3`, verified across 16 seeds).
  - All 32 room layouts × both entry doors (`$A39C` + `$ABDB` + `$A68B` + `$A714`, 64 full room builds verified byte-for-byte), elevator scrolling (`$744B..$786C`, 76 frames verified), pocket chrome, and minimap (`$B68F`/`$B74C`).
  - Agent physics, 28-pose hitbox (`$8C46..$8CC2`), tile probe (`$8CC3`), floor check (`$AE36`), running & 12-frame somersault arc (`$8857`/`$8815`), 4-sided swept collision (`$88F7`), doorways (`$8B6C`), respawn (`$95DA`), lift riding (`$AC81`), furniture search (`$9296`/`$97F1`).
  - Robot bytecode VM AI (`$8ECA`, 300 continuous frames verified), security orb bytecode VM AI (`$92C1`, 300 continuous frames verified), and Manhattan-distance orb-vs-robot collision (`$94FA`).
  - Puzzle piece composition (`$9C3A`, all 36 pieces verified), V/H flips (`$7901`/`$7968`), overlap & solve (`$802A`/`$80B6`, all 9 punchcards solved), room terminal (`$A0D1`/`$A0F5`), control room check (`$AA40`), and 6-digit BCD scoring (`$B9FB`).
- **Compile-time `<cc8b_hw.h>` & `CC8B_HOT`/`CC8B_BSS` interface**: Verified by [tests/test_hw.c](tests/test_hw.c) (tile/color windows, sprites, 3 voices, active-high actions).
- **Commander X16 port (`x16/`)**: Built with `x16/build_x16.py` (using shared `ports/c64/shared/x16_sid_psg.s`), booted and visually verified in `emulator/x16emu` (`x16/validate_x16.py`: elevator shaft, corridor, agent sprites, row-15 pocket computer chrome, minimap).
- **Native Commodore 64 rebuild (`c64/`)**: Built with `c64/build_c64.py` (`ca65 --cpu 6502` / `ld65`), booted and verified through `SYS 2061`, VIC Bank 3 setup, row-15 `$AA`/`$F8` raster IRQ split, 10 joystick frames, and SID motor output via `c64/test_c64_prg.c`.
- **Desktop adapter (`host.c`)**: Uses shared `ports/c64/shared/{c64_vic.h, c64_sid.h, c64_ess.h}` (including ESS phrase 0 synthesis).

## Remaining Work Before Release

- Interactive pocket-computer cursor & button UI (`$3AC6..$3FA9`) for flipping/combining collected puzzle pieces in-game on X16/C64/SDL.
- Interactive Simon-Says musical memory puzzle (`$A73D..$AA3F`) in rooms `$11` and `$1B`.
- Title/ending/high-score screens (`$71C0`, `$B77C..$BEFF`) and X16 VERA PCM ESS speech playback (`$E000..$FBFF`).
- Single-PRG LZ packaging for Commander X16 (`IMPOSSIB.PRG` currently loads 4 companion HiRAM bank files from the same directory) and visual verification of `IMPOSSIB_C64.PRG` in VICE `x64sc`.

## Reproducing Checks

```sh
# 1. Host Clang + original 6502 differential + native 6502 & Z80 replays:
python3 -B ports/c64/impossible_mission/tests/run.py ports/c64/impossible_mission/impossible_mission.zip --cc clang --native

# 2. Compile-time <cc8b_hw.h> adapter test:
cc -std=c99 -O2 -Wall -Wextra -Werror -Icompiler/include ports/c64/impossible_mission/tests/test_hw.c -o /tmp/im_test_hw && /tmp/im_test_hw

# 3. Commander X16 build & x16emu smoke test:
python3 -B ports/c64/impossible_mission/x16/build_x16.py ports/c64/impossible_mission/impossible_mission.zip -o build/impossible_mission-x16
python3 -B ports/c64/impossible_mission/x16/validate_x16.py

# 4. Native Commodore 64 rebuild & NMOS 6502 execution verification:
python3 -B ports/c64/impossible_mission/c64/build_c64.py ports/c64/impossible_mission/impossible_mission.zip -o build/impossible_mission-c64
cc -std=c99 -O2 -Wall -Wextra -Werror ports/c64/impossible_mission/c64/test_c64_prg.c -o /tmp/im_test_c64_prg
/tmp/im_test_c64_prg build/impossible_mission-c64/IMPOSSIB_C64.PRG build/impossible_mission-c64/impossib_c64.lbl
```
