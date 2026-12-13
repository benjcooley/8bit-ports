"""Build the native SDL2 preview and pipe verified display and sound data."""
import argparse
import hashlib
import os
import runpy
from pathlib import Path
import shlex
import subprocess
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/galaga-preview"
# The main program bank at $1000 contains the messages. Only the 539
# message bytes pass to the adapter. The graphics comprise characters,
# two sprite halves, the RGB PROM, then character and sprite lookup PROMs.
CHIPS = (
    (4096, 0xD9232240, "ab202aa259c3d332ef13dfb8fc8580ce2a5a253d"),
    (4096, 0x58B2F47C, "62f1279a784ab2f8218c4137c7accda00e6a3490"),
    (4096, 0xAD447C80, "e697c180178cabd1d32483c5d8889a40633f7857"),
    (4096, 0xDD6F1AFC, "c340ed8c25e0979629a9a1730edc762bd72d0cff"),
    (32, 0x54603C6B, "1a6dea13b4af155d9cb5b999a75d4f1eb9c71346"),
    (256, 0x59B6EDAB, "0281de86c236c88739297ff712e0a4f5c8bf8ab9"),
    (256, 0x4A04BB6B, "cdd4bc1013f5c11984fdc4fd10e2d2e27120c1e5"),
    (4096, 0xD016686B, "44c1a04fba3c7c826ff484185cb881b4b22e6657"),
    (256, 0x7A2815B4, "085ada18c498fdb18ecedef0ea8fe9217edb7b46"),
)


def assets(path):
    with ZipFile(path) as archive:
        files = {(f.file_size, f.CRC): f for f in archive.infolist()}
        parts = []
        for size, crc, digest in CHIPS:
            entry = files.get((size, crc))
            if entry is None:
                raise SystemExit(f"Missing chip with CRC {crc:08x} in {path}")
            data = archive.read(entry)
            if hashlib.sha1(data).hexdigest() != digest:
                raise SystemExit(f"Incorrect chip {entry.filename}")
            parts.append(data)
        parts[0] = parts[0][0x3f1:0x60c]
        stars = runpy.run_path(str(HERE / 'stars.py'))['stars']()
        sound = runpy.run_path(str(HERE / 'sound.py'))['soundtrack'](*parts[-2:])
        return b"".join(parts[:-2]) + stars + sound


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/galaga.zip",
                        help="local data ZIP (default ~/Downloads/galaga.zip)")
    parser.add_argument("--check", action="store_true",
                        help="check video, controls, attract mode and play through stage four entry without a window")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"),
                        help="C compiler executable (default $CC or cc)")
    args = parser.parse_args()
    data = assets(args.archive)
    BUILD.mkdir(parents=True, exist_ok=True)
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    exe = BUILD / "galaga-preview"
    subprocess.run([args.cc, "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / "preview.c",
                    "-o", exe, *shlex.split(flags)], check=True)
    result = subprocess.run([exe, *(["--check"] if args.check else [])], cwd=BUILD, input=data)
    if result.returncode:
        raise SystemExit(result.returncode)
    if args.check:
        print(f"Captures in {BUILD}")


if __name__ == "__main__":
    main()
