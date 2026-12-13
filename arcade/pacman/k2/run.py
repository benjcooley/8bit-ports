"""Build the native 65816 Pac-Man PGZ, then run or check it in k2emu."""
import argparse
import json
from pathlib import Path
import runpy
import subprocess

from assets import audio, background, graphics


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/pacman-k2"
CC8B = ROOT / "compiler/target/release/cc8b"
EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"


def build(cc):
    BUILD.mkdir(parents=True, exist_ok=True)
    source = BUILD / "pacman-k2.c"
    binary = source.with_suffix(".bin")
    # cc8b supplies its own standard headers. Expand the local include.
    adapter = (HERE / "adapter.c").read_text()
    game = (HERE.parent / "pacman_arcade.c").read_text()
    maze, dots = background(cc, BUILD)
    adapter = adapter.replace('#include "dots.h"', dots)
    source.write_text(adapter.replace('#include "../pacman_arcade.c"', game))
    subprocess.run([CC8B, "--target", "65816", "--whole-program", "--link", "-O1",
                    "--stats", "--entry", "k2_game", source, "-o", binary], check=True)
    layout = json.loads(binary.with_suffix(".json").read_text())
    if layout["zero_page_origin"] < 0x30:
        raise ValueError("Compiler scratch overlaps the mixer")
    entry = layout["exports"]["k2_game"]["entry"]
    boot = layout["rom_origin"] + layout["rom_bytes"]
    # Enable native IRQs. The adapter unmasks only timer 0 after video setup.
    stub = b"\x18\xfb\x58\x20" + entry.to_bytes(2, "little") + b"\xdb"
    if boot + len(stub) > 0x8800 or layout["initialized_ram_bytes"]:
        raise ValueError("Unexpected linked layout")
    obj = BUILD / "mixer.o"
    irq = BUILD / "mixer.bin"
    config = BUILD / "mixer.cfg"
    config.write_text('MEMORY { RAM: start=$e000, size=$1fe0, file=%O; }\n'
                      'SEGMENTS { CODE: load=RAM, type=ro; }\n')
    subprocess.run(["ca65", HERE / "mixer.s", "-o", obj], check=True)
    subprocess.run(["ld65", "-C", config, obj, "-o", irq], check=True)

    segment = runpy.run_path(str(ROOT / "tools/k2/pack.py"))["segment"]
    parts = [(layout["rom_origin"], binary.read_bytes() + stub),
             (0x9800, maze), (0xe000, irq.read_bytes()), (0xffee, b"\x00\xe0"),
             *graphics(), *audio(cc)]
    image = bytearray(b"Z")
    limit = layout["ram_origin"] + layout["ram_bytes"]
    for address, data in sorted(parts):
        if address < limit or not data or address < 0xe000 and address + len(data) > 0xc000:
            raise ValueError(f"Invalid segment at ${address:06x}")
        image.extend(segment(address, data))
        limit = address + len(data)
    image.extend(segment(boot))
    pgz = source.with_suffix(".pgz")
    pgz.write_bytes(image)
    print(f"{pgz} ({len(image):,} bytes including {irq.stat().st_size} mixer bytes)", flush=True)
    return pgz


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc", help="C99 compiler for the embedded sound table")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--build", action="store_true", help="Only build the image")
    mode.add_argument("--check", action="store_true", help="Run the headless K2 and desktop replays")
    args = parser.parse_args()
    pgz = build(args.cc)
    if args.check:
        from check import verify
        verify(BUILD, EMU, pgz, args.cc)
    elif not args.build:
        subprocess.run([EMU, pgz, "--rotate", "right"], check=True)


if __name__ == "__main__":
    main()
