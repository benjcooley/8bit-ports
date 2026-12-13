"""Build and run the native SDL preview with local graphics and tables."""
import argparse
import os
from pathlib import Path
import runpy
import shlex
import subprocess
from zipfile import BadZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/space-invaders-preview"
ROM = runpy.run_path(str(HERE.parent / "tests/rom.py"))


def assets(path):
    # Keep the source data addresses used by the C port, without passing
    # the 8080 program to the executable.
    return ROM["image"](path)[0x1a93:]


def build(cc, source=HERE / "preview.c"):
    BUILD.mkdir(parents=True, exist_ok=True)
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    exe = BUILD / source.stem
    subprocess.run([cc, "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                    "-I", ROOT / "compiler/include", source, "-o", exe, *shlex.split(flags)],
                   check=True)
    return exe


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=ROM["ARCHIVE"],
                        help="local data ZIP (default ~/Downloads/invaders.zip)")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--mono", action="store_true", help="remove the colored overlay")
    parser.add_argument("--check", action="store_true", help="run scripted controls without a window")
    parser.add_argument("--bmp", type=Path, help="save an offscreen capture of the final frame")
    args = parser.parse_args()
    try:
        data = assets(args.archive)
    except (OSError, ValueError, BadZipFile) as error:
        parser.error(str(error))
    command = [build(args.cc)]
    if args.check:
        command.append("--check")
    if args.mono:
        command.append("--mono")
    if args.bmp:
        command.extend(["--bmp", args.bmp])
    raise SystemExit(subprocess.run(command, input=data).returncode)


if __name__ == "__main__":
    main()
