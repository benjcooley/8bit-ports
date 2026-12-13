"""Run native gameplay and collision checks against the local set's shape pages."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from rom import ARCHIVE, ROOT, image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=ARCHIVE)
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    shapes = image(args.archive)[0x1c00:0x1e00]
    with tempfile.TemporaryDirectory() as work:
        binary = Path(work) / "game"
        subprocess.run([args.cc, "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
                        "-I", ROOT / "compiler/include", Path(__file__).with_suffix(".c"),
                        "-o", binary], check=True)
        subprocess.run([binary], input=shapes, check=True)


if __name__ == "__main__":
    main()
