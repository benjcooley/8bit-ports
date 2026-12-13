# Impossible Mission (C64) — Port Status (Work in Progress)

This is a logic-accurate, portable `cc8b` C99 port of Commodore 64 *Impossible Mission* (Epyx / Dennis Caswell, 1984) in [impossible_mission_c64.c](impossible_mission_c64.c). Hardware video (VIC-II / VERA / SDL), sprites, SID/PSG audio, and ESS speech stay outside the core, using `<cc8b_hw.h>` compile-time bindings and shared shims in `ports/c64/shared/`.

## Measured 6502 Code Size (`cc8b --target 6502 --whole-program --outline`)

- **Complete game (`im_boot` + `im_frame`, including pocket computer UI, Simon-Says keyboard, security terminal CRT, furniture search popup, puzzle composer/combiner, control room win, timeout ending, BCD scoring)**:
  - **Native Commodore 64 rebuild (`IMPOSSIB_C64.PRG`)**: `58,177 B` single self-contained PRG (`CODE $0B60..$908F`, `RODATA $9090..$AE60`, `DATA $AE61..$BD14`, VIC Bank 3 `$C400..$F1BF`, direct `$C000` screen / `$D800` color RAM, `$F1C0..$FFE5` high BSS) — verified on NMOS 6502 via `c64/test_c64_prg.c`.
  - **Commander X16 build (`IMPOSSIB.PRG`)**: `32,595 B` (`CODE $0AED..$7895`, `DATA $7896..$8751`, `BSS $8800..$9ECC`) + HiRAM `IMRODATA.BIN` (`4,818 B`, Bank 1) + `IMBANK5.BIN` (`5,576 B`, Bank 5) + `IMBANK6.BIN` (`6,198 B`, Bank 6) — verified in `emulator/x16emu` (`x16/validate_x16.py`).
  - **Desktop SDL2 (`host.c`)**: Pixel-exact VIC-II `$D01E` collision, 3-voice SID + ESS speech (`"Another visitor. Stay awhile... stay forever!"`, `"Destroy him, my robots!"`, `"Aaaaargh!"`, `"No! No! No!"`, `"Mission accomplished!"`, Elvin's 6:00 laugh), sprite pixel disintegration on electrocution.

## Completed & Verified

- **Core logic (6502 differential against original `im_clean.prg` + native 6502 & Z80)**:
  - PRNG (`$82D6`), dual IRQ LFSRs (`$84EA`), bit-reversal LUT (`$3939`), piece address math (`$82AB`), 6-hour BCD game clock & time penalties (`$8398`/`$83C2`), 60 Hz tick (`$82F6`).
  - Full mission init (`$7236`) and procedural 32-room complex generator (`$B2B3`, verified across 16 seeds).
  - All 32 room layouts × both entry doors (`$A39C` + `$ABDB` + `$A68B` + `$A714`, 64 full room builds verified byte-for-byte), elevator scrolling (`$744B..$786C`), pocket chrome, and minimap (`$B68F`/`$B74C`).
  - Agent physics, 28-pose hitbox (`$8C46..$8CC2`), tile probe (`$8CC3`), floor check (`$AE36`), running & 12-frame somersault arc (`$8857`/`$8815`), 4-sided swept collision (`$88F7`), doorways (`$8B6C`), smooth 2-phase lifts (`$AC61`/`$AD23`), full timed electrocution (`$9610..$97D6`) & pit-fall scream (`$95FD`), and respawn (`$95DA`).
  - Robot bytecode VM AI (`$8ECA`), security orb bytecode VM AI (`$92C1`), and Manhattan-distance orb-vs-robot collision (`$94FA`).
  - Interactive **Furniture Search Popup UI** (`$97F1..$9C39`: agent turns around, `"SEARCHING"` progress bar, `"NOTHING HERE"`, Snooze/Lift icons, live composed Puzzle Piece reveal).
  - Interactive **Security Terminal CRT UI** (`$9D09..$A247`: RLE bezel, corner sprites, Up/Down/Fire menu, lift reset / robot snooze / log off).
  - Interactive **Simon-Says Musical Keyboard Minigame** (`$A73D..$AA3F`: blinking lights, 3-octave shimmering SID chimes, ascending-pitch replay, Snooze/Lift reward, win flash).
  - Interactive **Pocket Computer & Puzzle Combiner UI** (`$3AC6..$3FA9`: cursor, tray scroll, drag/combine, flip H/V, recolor, clear/undo, pause, 9-letter password reveal).
  - **Control Room Victory & 6:00 Timeout Endings** (`$8401..$84A0`, `$AA40..$B9FA`: ESS speech, 6-digit BCD score screen, Fire to replay).
  - **A/B visual & audio comparator (`tests/ab_compare.c`)**: 0 pixel diffs across original 1984 6502 vs C port scenes + full end-to-end audio/UI checks.
- **Compile-time `<cc8b_hw.h>` & `CC8B_HOT`/`CC8B_BSS` interface**: Verified by [tests/test_hw.c](tests/test_hw.c).

## Remaining Polish Before Release

- Commander X16 VERA PCM ESS speech playback (`$E000..$FBFF`), `im_simon_buf` dynamic tile upload in `x16/video.s` & `c64/c64_shell.s`, and native C64 sprite horizontal mirroring (`IM_SPR_FLIPX`).
- Single-PRG LZ packaging for Commander X16 and visual verification of `IMPOSSIB_C64.PRG` in VICE `x64sc`.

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
