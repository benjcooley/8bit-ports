"""Build and run the standalone Space Invaders PRG from the portable C and local assets."""
import argparse
from pathlib import Path
import runpy

import video

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/space-invaders-x16"
EMU = ROOT / "emulator"
ARCHIVE = Path.home() / "Downloads/invaders.zip"
x16 = runpy.run_path(str(HERE.parents[2] / "shared/x16/build.py"))
launch = x16["launch"]


def sound_tables(out):
    """Sample the desktop effects once per refresh at each interval midpoint."""
    gains = [0, 4, 8, 12] + [round(511 * 2**((i - 63) / 12)) for i in range(4, 64)]
    def gain(level):
        return 0xc0 | min(range(64), key=lambda i: abs(gains[i] - level * 511))

    def step(hz):
        return round(hz * 131072 * 512 / 25000000)

    def vibrato(hz, elapsed):
        phase = (elapsed * hz / 60) % 1
        return 1 - 4 * abs(phase - 0.5)

    with (out / "audio.inc").open("w") as f:
        def table(label, values):
            print(label + ": .byte " + ", ".join(map(str, values)), file=f)

        def pitch(name, values):
            table(name + "_lo", [step(v) & 255 for v in values])
            table(name + "_hi", [step(v) >> 8 for v in values])

        def envelope(name, ticks, volume, tone=None):
            # Counter zero mutes. Count from ticks down to one.
            table(name + "_gain", [0] + [gain(volume * (i + .5) / ticks) for i in range(ticks)])
            if tone:
                pitch(name, [0] + [tone(i + .5) for i in range(ticks)])

        envelope("shot", 12, .70, lambda t: 175 + t * 1250 / 12)
        envelope("spray", 12, .29)
        envelope("hit", 6, .68, lambda t: 420 + t * 200)
        envelope("loss", 30, .94)
        envelope("march", 4, .87)
        pitch("fleet", [98, 87, 82, 73])
        pitch("saucer", [520 + 200 * vibrato(6, t + .5) for t in range(10)])
        envelope("fall", 32, .70, lambda t: 190 + 25 * t + 120 * vibrato(18, 32 - t))
        envelope("debris", 32, .25)
        pitch("bonus", [0] + [1320 if ((24 - t) // 4) % 2 else 880 for t in range(1, 25)])
        print(f"steady_gain = {gain(.38)}", file=f)


def build(archive=ARCHIVE, out=BUILD):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    data = runpy.run_path(str(GAME / "preview/run.py"))["assets"](archive)
    blocks = video.build(data, out)
    # Only the two shape and pattern pages are needed during play.
    (out / "shapes.bin").write_bytes(data[0x1c00-0x1a93:0x1e00-0x1a93])
    sound_tables(out)
    source = (HERE / "adapter.c").read_text().replace(
        '#include "../space_invaders_arcade.c"', (GAME / "space_invaders_arcade.c").read_text())
    x16["compile_core"](out, source, ("invaders_reset", "invaders_frame"))
    return x16["package"](HERE, out, "INVADERS.PRG", blocks)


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
