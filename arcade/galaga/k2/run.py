"""Build a cold-load 65816 PGZ from the portable C core and local display assets."""
import argparse
import json
from pathlib import Path
import runpy
import subprocess

from graphics import segments

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/galaga-k2"
EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"
CC8B = ROOT / "compiler/target/release/cc8b"


def build(data):
    BUILD.mkdir(parents=True, exist_ok=True)
    source = BUILD / "galaga-k2.c"
    binary = source.with_suffix(".bin")
    # cc8b resolves its built-in headers. Expand the local includes.
    adapter = (HERE / "adapter.c").read_text()
    for name in ("galaga_arcade.c", "starfield.h", "sound.h"):
        adapter = adapter.replace(f'#include "../{name}"', (GAME / name).read_text())
    source.write_text(adapter)
    subprocess.run([CC8B, "--target", "65816", "--whole-program", "--link", "-O1",
                    "--stats", "--entry", "k2_game", source, "-o", binary], check=True)
    packer = runpy.run_path(str(ROOT / "tools/k2/pack.py"))
    layout = json.loads(binary.with_suffix(".json").read_text())
    if layout["rom_origin"] + layout["rom_bytes"] + 6 > 0xa000:
        raise ValueError("Linked program overlaps the data at $a000")
    # Insert all display segments before the zero-length entry record.
    displays = bytearray()
    limit = 0xa000
    for address, block in sorted([*segments(data), (0xe000, data[14251:])]):
        if address < 0xe000 and address + len(block) > 0xc000:
            raise ValueError("Bank-zero assets overlap the I/O window")
        if address < 0x10000 and address + len(block) > 0xffe0:
            raise ValueError("Bank-zero assets overlap CPU vectors")
        if address < limit or not block:
            raise ValueError(f"Invalid display segment at ${address:06x}")
        displays.extend(packer["segment"](address, block))
        limit = address + len(block)
    pgz = packer["pack"](binary, "k2_game")
    program = pgz.read_bytes()
    pgz.write_bytes(program[:-6] + displays + program[-6:])
    print(f"{pgz} ({pgz.stat().st_size:,} bytes)", flush=True)
    return pgz


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=Path.home() / "Downloads/galaga.zip")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--build", action="store_true", help="Only generate the PGZ")
    mode.add_argument("--check", action="store_true", help="Compare headless game and desktop frames")
    args = parser.parse_args()
    data = runpy.run_path(str(GAME / "preview/run.py"))["assets"](args.archive)
    pgz = build(data)
    if args.check:
        from check import verify
        verify(data, BUILD, EMU, pgz)
    elif not args.build:
        subprocess.run([EMU, pgz, "--rotate", "right"], check=True)


if __name__ == "__main__":
    main()
