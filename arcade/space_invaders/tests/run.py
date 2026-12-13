"""Verify the board routines and replay host inputs on the linked targets."""
import argparse
import json
from pathlib import Path
import subprocess

from rom import ARCHIVE, BUILD, HERE, ROOT, TOOLS, image

TESTS = HERE / "tests"


def host(cc, assets):
    exe = BUILD / f"trace-{cc}"
    subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", TESTS / "trace.c", "-o", exe], check=True)
    return (subprocess.check_output([exe, "--original"]),
            subprocess.check_output([exe], input=assets))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--gcc", default="gcc-16", help="installed GNU C compiler")
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    program = image(args.archive)
    shapes = program[0x1c00:0x1e00]
    original, game = host("clang", shapes)
    if host(args.gcc, shapes) != (original, game):
        raise ValueError("Host instruction cases or gameplay traces differ")
    for name, data in (("invaders.bin", program), ("shapes.bin", shapes),
                       ("original.trace", original), ("game.trace", game)):
        (BUILD / name).write_bytes(data)

    for name in ("original", "native"):
        subprocess.run(["rustc", "--edition", "2021", "-O", TESTS / f"{name}.rs",
                        "-o", BUILD / name], check=True)
    subprocess.run([BUILD / "original", BUILD / "invaders.bin", BUILD / "original.trace"], check=True)
    for cpu in ("6502", "z80", "65816"):
        for mode in ("-O1", "-O0"):
            output = BUILD / f"{cpu}{mode}.bin"
            flags = [mode] if mode == "-O1" else [mode, "--debug-contracts"]
            subprocess.run([TOOLS / "cc8b", "--target", cpu, "--whole-program", "--link",
                            *flags, "--entry", "invaders_reset", "--entry", "invaders_frame",
                            HERE / "space_invaders_arcade.c", "-o", output], check=True)
            if cpu == "65816":
                continue  # Link only. Neither test CPU executes 65816.
            layout = json.loads(output.with_suffix(".json").read_text())
            args_cpu = [str(layout[k]) for k in ("rom_origin", "ram_origin", "ram_bytes")]
            subprocess.run([BUILD / "native", cpu, output, *args_cpu, BUILD / "shapes.bin",
                            BUILD / "game.trace"], check=True)


if __name__ == "__main__":
    main()
