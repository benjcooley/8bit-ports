"""Build and run the Asteroids C core on a bare-metal Wildbits K2."""
import argparse
from pathlib import Path
import runpy
import subprocess
import sys
from zipfile import BadZipFile

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/asteroids-k2"
EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"
CC8B = ROOT / "compiler/target/release/cc8b"
PREVIEW = runpy.run_path(str(GAME / "preview/run.py"))


def shrink(rows):
    """Reduce the 640-dot beam raster to 320 dots. Keep isolated shots bright."""
    width, height = len(rows[0]) // 2, len(rows) // 2
    side = 16 if max(width, height) <= 16 else 32
    pixels = bytearray(side * side)
    for y in range(height):
        row = (y + (side - height) // 2) * side + (side - width) // 2
        for x in range(width):
            square = rows[2*y][2*x:2*x+2] + rows[2*y+1][2*x:2*x+2]
            pixels[row + x] = (sum(square) + 2 * max(square) + 3) // 6
    return bytes(pixels)


def table(name, values):
    return f"static const uint8_t {name}[{len(values)}] = {{" + ",".join(map(str, values)) + "};\n"


def patterns(chip, cc):
    # Reuse the X16 build's vector reader and bright-corner rasterizer.
    sys.path.insert(0, str(GAME / "x16"))
    try:
        graphics = runpy.run_path(str(GAME / "x16/graphics.py"))
    finally:
        sys.path.pop(0)
    shapes, sine = graphics["extract"](chip, BUILD, cc)
    tables = table("ast_sine", sine)
    banks = {16: bytearray(), 32: bytearray()}
    poses = {}
    atlas = {}
    ids = {}
    for key, strokes in shapes.items():
        pixels = shrink(graphics["raster"](strokes))
        atlas[key] = pixels
        if pixels not in poses:
            # One byte identifies both size and position. The last 64 IDs
            # select 1 KiB images in bank two, the rest pages in bank one.
            size, base, limit = (16, 0, 192) if len(pixels) == 256 else (32, 192, 256)
            index = base + len(banks[size]) // len(pixels)
            if index >= limit:
                raise ValueError(f"Too many distinct {size}-dot patterns")
            poses[pixels] = index
            banks[size].extend(pixels)
        ids[key] = poses[pixels]
    for name in sorted({name for name, _ in ids}):
        count = 1 + max(n for key, n in ids if key == name)
        tables += table(name + "_id", [ids.get((name, i), 0) for i in range(count)])
    print(f"{len(poses)} distinct sprite images, {sum(map(len, banks.values())):,} bytes")
    return tables, banks, atlas


def build(chip, cc):
    BUILD.mkdir(parents=True, exist_ok=True)
    source = BUILD / "asteroids-k2.c"
    binary = source.with_suffix(".bin")
    tables, banks, atlas = patterns(chip, cc)
    # cc8b resolves its built-in headers. Expand the adapter's local includes.
    adapter = (HERE / "adapter.c").read_text()
    for name in ("../x16/binding.h", "../asteroids_arcade.c", "sound.c"):
        adapter = adapter.replace(f'#include "{name}"', (HERE / name).read_text())
    source.write_text(adapter.replace('#include "patterns.h"', tables))
    subprocess.run([CC8B, "--target", "65816", "--whole-program", "--link", "-O1",
                    "--stats", "--entry", "k2_game", source, "-o", binary], check=True)
    packer = runpy.run_path(str(ROOT / "tools/k2/pack.py"))
    pgz = packer["pack"](binary, "k2_game")
    program = pgz.read_bytes()
    images = packer["segment"](0x10000, banks[16]) + packer["segment"](0x20000, banks[32])
    pgz.write_bytes(program[:-6] + images + program[-6:])
    print(f"{pgz} ({pgz.stat().st_size:,} bytes)", flush=True)
    return pgz, atlas


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=PREVIEW["ARCHIVE"])
    parser.add_argument("--cc", default="cc", help="Host compiler for the display-list reader")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--build", action="store_true", help="Build the PGZ without launching")
    mode.add_argument("--check", action="store_true", help="Replay the host tests in the K2 emulator")
    args = parser.parse_args()
    try:
        chip = PREVIEW["vector_chip"](args.archive)
        pgz, atlas = build(chip, args.cc)
        if args.check:
            from check import verify
            verify(chip, atlas, BUILD, EMU, pgz, args.cc)
        elif not args.build:
            subprocess.run([EMU, pgz], check=True)
    except (BadZipFile, OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
