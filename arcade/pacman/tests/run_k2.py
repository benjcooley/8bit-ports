#!/usr/bin/env python3
"""Check 720 game ticks and the final maze in a bare-metal 65816 K2 PGZ."""
import argparse
import json
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/pacman-k2-test"
CC8B = ROOT / "compiler/target/release/cc8b"
EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"
TRACE = 0x8000


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc", help="host C99 compiler")
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    fixture = HERE / "test_k2.c"
    host = BUILD / "reference"
    subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", fixture, "-o", host], check=True)
    reference = subprocess.check_output([host])
    ticks = reference[:720 * 19]
    if (len(reference) != 720 * 19 + 2048 or any(ticks[0::19])
            or not any(ticks[3::19]) or len(set(ticks[6::19])) < 3):
        raise SystemExit("Invalid host trace or missing gameplay")
    (BUILD / "reference.bin").write_bytes(reference)

    # cc8b resolves its built-in headers. Expand just the local C include.
    source = BUILD / "check.c"
    game = (HERE.parent / "pacman_arcade.c").read_text()
    source.write_text(fixture.read_text().replace('#include "../pacman_arcade.c"', game))
    binary = source.with_suffix(".bin")
    subprocess.run([CC8B, "--target", "65816", "--whole-program", "--link",
                    "--entry", "arcade_boot", "--entry", "arcade_start_one_player",
                    "--entry", "arcade_frame", "--entry", "k2_check", source, "-o", binary], check=True)
    layout = json.loads(binary.with_suffix(".json").read_text())
    if (layout["rom_origin"] + layout["rom_bytes"] + 6 > TRACE
            or TRACE + len(reference) > 0xc000):
        raise SystemExit("No room for the reference stream below the K2 I/O window")
    packer = runpy.run_path(str(ROOT / "tools/k2/pack.py"))
    pgz = packer["pack"](binary, "k2_check")
    image = pgz.read_bytes()
    pgz.write_bytes(image[:-6] + packer["segment"](TRACE, reference) + image[-6:])
    subprocess.run([EMU, pgz, "--frames", "600", "--text", "--expect", "OK"], check=True)
    print(f"K2 matched {args.cc} for 720 ticks and the final tile and color maps "
          f"({len(reference):,} bytes).")


if __name__ == "__main__":
    main()
