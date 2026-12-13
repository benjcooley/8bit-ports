"""Build the SDL preview and pass only locally supplied graphics to it."""
import argparse
import hashlib
import os
from pathlib import Path
import shlex
import subprocess
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build" / "dkong-preview"

# Character planes, the top and bottom halves of the two sprite planes,
# then the two color nibbles and tile-color selector. Names may vary.
CHIPS = (
    (2048, 0x15E9C5E9, "976eb1e18c74018193a35aa86cff482ebfc5cc4e"),
    (2048, 0x12C8C95D, "a57ff5a231c45252a63b354137c920a1379b70a3"),
    (2048, 0x59F8054D, "793dba9bf5a5fe76328acdfb90815c243d2a65f1"),
    (2048, 0x672E4714, "92e5d379f4838ac1fa44d448ce7d142dae42102f"),
    (2048, 0xFEAA59EE, "ecf95db5a20098804fc8bd59232c66e2e0ed3db4"),
    (2048, 0x20F2EF7E, "3bc482a38bf579033f50082748ee95205b0f673d"),
    (256, 0xD6412358, "f9c872da2fe8e800574ae3bf483fb3ccacc92eb3"),
    (256, 0xE273EDE5, "b50ec9e1837c00c20fb2a4369ec7dd0358321127"),
    (256, 0xB869B8F5, "c2bdccbf2654b64ea55cd589fd21323a9178a660"),
)


def graphics(path):
    data = bytearray()
    with ZipFile(path) as archive:
        files = {(f.file_size, f.CRC): f for f in archive.infolist()}
        for size, crc, digest in CHIPS:
            entry = files.get((size, crc))
            if entry is None:
                raise SystemExit(f"Missing graphics chip with CRC {crc:08x} in {path}")
            chip = archive.read(entry)
            if hashlib.sha1(chip).hexdigest() != digest:
                raise SystemExit(f"Incorrect graphics chip {entry.filename}")
            data.extend(chip)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/dkong.zip")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--fast", action="store_true", help="fast-forward through the opening")
    modes.add_argument("--check", action="store_true", help="capture the movement test without a window")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    data = graphics(args.archive)
    BUILD.mkdir(parents=True, exist_ok=True)
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    exe = BUILD / "preview"
    subprocess.run([args.cc, "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / "preview.c",
                    "-o", exe, *shlex.split(flags)], check=True)
    mode = ["--check"] if args.check else ["--fast"] if args.fast else []
    result = subprocess.run([exe, *mode], input=data, cwd=BUILD)
    if result.returncode:
        raise SystemExit(result.returncode)
    if args.check:
        print(f"Captures in {BUILD}")


if __name__ == "__main__":
    main()
