"""Build the sound checks and use only the silent SDL dummy driver."""
import argparse
import os
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
preview = runpy.run_path(str(HERE.parent / "preview/run.py"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=preview["ROM"]["ARCHIVE"])
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    data = preview["assets"](args.archive)
    binary = preview["build"](args.cc, HERE / "audio.c")
    subprocess.run([binary], input=data, check=True, timeout=10,
                   env={**os.environ, "SDL_AUDIODRIVER": "dummy"})


if __name__ == "__main__":
    main()
