"""Build and run the standalone Galaga PRG from the portable C and local assets."""
import argparse
from pathlib import Path
import runpy

import audio
import video

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/galaga-x16"
EMU = ROOT / "emulator"
ARCHIVE = Path.home() / "Downloads/galaga.zip"
x16 = runpy.run_path(str(HERE.parents[2] / "shared/x16/build.py"))
launch = x16["launch"]


def build(archive=ARCHIVE, out=BUILD):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    data = runpy.run_path(str(GAME / "preview/run.py"))["assets"](archive)
    blocks = video.build(data, out)
    sound = audio.build(data, out)
    if len(sound) != 0x1200:
        raise ValueError("Incorrect sound table length")
    bank = (sound + data[:539]).ljust(0x1500, b"\0")
    # Only inline local includes. cc8b directly handles the standard types
    # and hardware bindings. Keep the host sources available to the tests.
    source = (HERE / "adapter.c").read_text()
    for name in ("sound.h", "galaga_arcade.c", "starfield.h"):
        source = source.replace(f'#include "../{name}"', (GAME / name).read_text())
    x16["compile_core"](out, source, ("cabinet_reset", "stars_tick", "cabinet_tick", "sound_tick"))
    return x16["package"](HERE, out, "GALAGA.PRG", blocks, bank)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=ARCHIVE)
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--emulator", type=Path, default=EMU / "x16emu")
    parser.add_argument("--rom", type=Path, default=EMU / "rom.bin")
    options = parser.parse_args()
    program = build(options.archive)
    if not options.build_only:
        launch(program, options.emulator, options.rom)
