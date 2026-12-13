# Impossible Mission — Wildbits K2 Port (65816)

Native bare-metal W65C816 port of Commodore 64 *Impossible Mission* (1984, Epyx / Dennis Caswell) for the Wildbits K2 (F256-compatible TinyVicky + dual SN76489 PSG + piezo speaker), compiled directly from the shared portable C99 core [`../impossible_mission_c64.c`](../impossible_mission_c64.c) with `cc8b --target 65816 --whole-program --outline -O1`.

## Quick Start

```sh
# Build the bare-metal K2 PGZ (requires build/impossible_mission/im_clean.prg or a C64 IM image):
python3 -B ports/c64/impossible_mission/k2/run.py --build

# Build and run automated headless verification in k2emu (title, attract, elevator + audio WAV, live room):
python3 -B ports/c64/impossible_mission/k2/run.py --check

# Build without testing cheat hotkeys (-DIM_CHEATS=0):
python3 -B ports/c64/impossible_mission/k2/run.py --no-cheats --check

# Build and launch interactively in k2emu:
python3 -B ports/c64/impossible_mission/k2/run.py
```

Output PGZ: `build/impossible_mission-k2/impossible_mission-k2.pgz`.

## Controls

| Key | Action |
|---|---|
| Arrow keys / `W` `A` `S` `D` | Move, ride elevators & room lifts, search furniture (`Up`), enter Control Room door (`Up`) |
| `Space` / `Enter` | Dismiss title / skip intro speech, somersault jump, open Pocket Computer in elevator |
| `R` | Restart mission |

### Optional Testing Cheats (`IM_CHEATS=1`, disable with `--no-cheats`)

| Key | Action |
|---|---|
| `[` / `]` | Warp to top of previous / next elevator shaft |
| `G` | Toggle immunity to robots, orbs, and plasma beams |
| `P` | Collect all 4 pieces for one unsolved puzzle |
| `O` | Align and solve one puzzle card (reveals next password letter) |
| `K` | Warp to hallway beside special rooms (cycles Control Room `0x05`, Simon #1 `0x11`, Simon #2 `0x1B`) |

## Architecture & Memory Map

- **Native 65816 Separate-Code-Bank Layout (`PBR = $01`, `DBR = $00`)**: An 8-byte Bank 0 cold-boot stub (`CLC; XCE; JSL $01:k2_game; STP`) enters native mode and runs all ~54 KiB of 65816 `CODE` in Bank `$01` (`$01:0200..$01:FFFF`) while `BOOT`, `DATA`, `RODATA`, and `BSS` stay in Bank `$00` (`$00:0200..$00:BFFF`, ~25 KiB free) with zero cross-bank trampolines.
- **TinyVicky 320×240 @ 60 Hz Display** (C64 320×200 playfield centered at `y = 20..219`):
  - **Layer 0 (`Bitmap 0` at `$02:0000`)**: Opaque black 20px top/bottom C64 matte (automatically clips sprites cleanly at viewport edges) plus the attract-mode credits footer (`y = 212..219`).
  - **Layer 1 (`Tile Map 0` at `$03:3000`, 40×28 8×8 tiles, `scroll_y = 4px`)**: Hardware-accelerated tile rendering backed by 6 pre-expanded 64 KiB tileset banks in Window 1 (CPU `$20..$25` == Video `$08..$0D` for `ELEV`, `ROOM_UP`, `ROOM_LO`, `POCKET_LO`, `TITLE`, and `ELVIN`), encoding all 16 C64 hi-res/multicolor foreground combinations across 4 hardware CLUTs and 8 Tile Set registers. Live minimap, puzzle pieces, and Simon/search popups patch only changed tiles via DMA.
  - **16 Hardware 24×24 Sprites (`$03:4000`, Depth 1)**: All 8 C64 sprites (including 2× expanded elevator cab and robot plasma beams) plus pixel-exact electrocution disintegration and collision detection.
- **Audio**:
  - **Dual SN76489 PSG (`$D608`)**: Real-time SID-to-PSG pitch LUT + noise-channel routing for elevator motor, footsteps, plasma beams, Simon tones, and terminal SFX.
  - **Scanline-Locked 31.5 kHz Delta-Sigma PDM Speech (`$D6A0`)**: All 8 authentic Electronic Speech Systems (ESS) phrases pre-synthesized via `ports/c64/shared/c64_ess.h` at exact 7,875 Hz (`31,500 Hz / 4`) in Banks `$04..$06` and streamed in lockstep with `RASTER_LO` (`$D01A`).
