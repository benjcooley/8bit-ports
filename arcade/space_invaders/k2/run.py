"""Build and play Space Invaders on a Wildbits K2 with a clockwise monitor."""
import argparse
import json
from pathlib import Path
import runpy
import subprocess
from zipfile import BadZipFile

import audio
import graphics

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/space-invaders-k2"
EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"
CC8B = ROOT / "compiler/target/release/cc8b"
PREVIEW = runpy.run_path(str(HERE.parent / "preview/run.py"))


def build(data):
    BUILD.mkdir(parents=True, exist_ok=True)
    source = BUILD / "space-invaders-k2.c"
    binary = source.with_suffix(".bin")
    adapter = (HERE / "adapter.c").read_text()
    for name in ("../space_invaders_arcade.c", "sound.c"):
        adapter = adapter.replace(f'#include "{name}"', (HERE / name).read_text())
    source.write_text(adapter)
    subprocess.run([CC8B, "--target", "65816", "--whole-program", "--link", "-O1",
                    "--stats", "--entry", "k2_game", source, "-o", binary], check=True)
    # The mixer owns $18..$3f and clears the reserved cc8b regions on entry.
    layout = json.loads(binary.with_suffix(".json").read_text())
    if (layout["zero_page_origin"] != 0x40 or layout["zero_page_bytes"] > 0xb0 or
            layout["ram_origin"] != 0x200 or layout["ram_bytes"] > 512 or
            layout["initialized_ram_bytes"]):
        raise ValueError("cc8b storage exceeds the startup clear regions")
    packer = runpy.run_path(str(ROOT / "tools/k2/pack.py"))
    pgz = packer["pack"](binary, "k2_game")
    program = pgz.read_bytes()
    boot = int.from_bytes(program[-6:-3], "little")
    end = boot + 6
    patches = bytearray()
    parts = {**audio.segments(BUILD, boot), **graphics.build(data)}
    for address, block in sorted(parts.items()):
        if end > address or (address < 0xc000 and address + len(block) > 0xc000):
            raise ValueError(f"data overlaps reserved memory at {address:06x}")
        patches += packer["segment"](address, block)
        end = address + len(block)
    pgz.write_bytes(program[:-6] + patches + packer["segment"](0x4000))
    print(f"{pgz} ({pgz.stat().st_size:,} bytes)", flush=True)
    return pgz


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=PREVIEW["ROM"]["ARCHIVE"])
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--build", action="store_true", help="Write the PGZ without opening a window")
    mode.add_argument("--check", action="store_true", help="Replay the emulator against host C")
    args = parser.parse_args()
    try:
        data = PREVIEW["assets"](args.archive)
        pgz = build(data)
        if args.check:
            from check import verify
            verify(data, BUILD, EMU, pgz)
        elif not args.build:
            subprocess.run([EMU, pgz, "--rotate", "right"], check=True)
    except (BadZipFile, OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
