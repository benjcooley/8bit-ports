"""Run the cabinet sound checks offscreen with SDL's silent dummy device."""
import argparse
import os
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
preview = runpy.run_path(str(HERE.parent / "preview/run.py"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=preview["ARCHIVE"])
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    chip = preview["vector_chip"](args.archive)
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    with tempfile.TemporaryDirectory() as temp:
        test = Path(temp) / "sound"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-I", preview["ROOT"] / "compiler/include", HERE / "sound.c",
                        "-o", test, *shlex.split(flags)], check=True)
        subprocess.run([test], input=chip, check=True, timeout=10,
                       env={**os.environ, "SDL_AUDIODRIVER": "dummy"})


if __name__ == "__main__":
    main()
