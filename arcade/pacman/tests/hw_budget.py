"""Isolate the linked cost of optional bindings on a synthetic flat 6502 target."""
import json
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
CC8B = HERE.parents[3] / "compiler/target/release/cc8b"

# Use distinct volatile endpoints so cc8b cannot discard unobserved output.
# These are test fixtures. No platform driver or game asset is included.
TILES = "#define EB_HW_TILE_BASE 0x8000u\n"
COLORS = "#define EB_HW_COLOR_BASE 0x8800u\n"
INPUT = """
volatile uint8_t pad[2], console_buttons;
#define EB_HW_ACTIONS(player) pad[player]
#define EB_HW_SYSTEM() console_buttons
"""
SPRITES = """
volatile uint8_t sx[32], sy[32], frames[32], inks[32];
static inline void present(uint8_t slot, uint8_t x, uint8_t y, uint8_t pose, uint8_t ink)
{
    sx[slot] = x;
    sy[slot] = y;
    frames[slot] = pose;
    inks[slot] = ink;
}
#define EB_HW_SPRITE_WRITE present
"""
AUDIO = """
volatile uint8_t waves[3], volumes[3];
volatile uint32_t steps[3];
static inline void present_voice(uint8_t v, uint8_t wave, uint32_t step, uint8_t level)
{
    waves[v] = wave;
    steps[v] = step;
    volumes[v] = level;
}
#define EB_HW_VOICE_WRITE present_voice
"""


def main():
    core = (HERE.parent / "pacman_arcade.c").read_text()
    print("Added         CODE   change   BSS    ZP   RODATA")
    previous = None
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "core.c"
        binary = source.with_suffix(".bin")
        for name, video, inputs, sprites, audio in [
            ("baseline", "", "", "", ""),
            ("tiles", TILES, "", "", ""),
            ("colors", TILES + COLORS, "", "", ""),
            ("sprites", TILES + COLORS, "", SPRITES, ""),
            ("controls", TILES + COLORS, INPUT, SPRITES, ""),
            ("voices", TILES + COLORS, INPUT, SPRITES, AUDIO),
        ]:
            source.write_text("#include <stdint.h>\n" + video + inputs + sprites + audio + core)
            result = subprocess.run([
                CC8B, "--whole-program", "--link", "--target", "6502",
                "--entry", "arcade_boot", "--entry", "arcade_start_one_player",
                "--entry", "arcade_hw_frame" if inputs else "arcade_frame",
                source, binary,
            ], capture_output=True, text=True)
            if result.returncode:
                raise SystemExit(result.stdout + result.stderr)
            layout = json.loads(binary.with_suffix(".json").read_text())
            size = layout["code_bytes"]
            delta = size - previous if previous is not None else 0
            print(f"{name:12} {size:6} {delta:+7} {layout['bss_bytes']:5}"
                  f" {layout['zero_page_bytes']:5} {layout['rodata_bytes']:8}", flush=True)
            previous = size


if __name__ == "__main__":
    main()
