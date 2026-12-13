"""Build the SDL preview and load the local graphics and sound tables."""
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

# Character planes (5H low bit, 3P high bit), then both halves of the
# sprite planes, the two color nibbles and tile-color selector.
CHIPS = (
    (2048, 0x12C8C95D, "a57ff5a231c45252a63b354137c920a1379b70a3"),
    (2048, 0x15E9C5E9, "976eb1e18c74018193a35aa86cff482ebfc5cc4e"),
    (2048, 0x59F8054D, "793dba9bf5a5fe76328acdfb90815c243d2a65f1"),
    (2048, 0x672E4714, "92e5d379f4838ac1fa44d448ce7d142dae42102f"),
    (2048, 0xFEAA59EE, "ecf95db5a20098804fc8bd59232c66e2e0ed3db4"),
    (2048, 0x20F2EF7E, "3bc482a38bf579033f50082748ee95205b0f673d"),
    (256, 0xD6412358, "f9c872da2fe8e800574ae3bf483fb3ccacc92eb3"),
    (256, 0xE273EDE5, "b50ec9e1837c00c20fb2a4369ec7dd0358321127"),
    (256, 0xB869B8F5, "c2bdccbf2654b64ea55cd589fd21323a9178a660"),
)


SOUND = (
    (2048, 0x45A4ED06, "144d24464c1f9f01894eb12f846952290e6e32ef"),
    (2048, 0x4743FE92, "6c82b57637c0212a580591397e6a5a1718f19fd2"),
)


def assets(path, sound=True):
    with ZipFile(path) as archive:
        files = {(f.file_size, f.CRC): f for f in archive.infolist()}

        def read(chip):
            size, crc, digest = chip
            entry = files.get((size, crc))
            if entry is None:
                raise SystemExit(f"Missing chip with CRC {crc:08x} in {path}")
            data = archive.read(entry)
            if hashlib.sha1(data).hexdigest() != digest:
                raise SystemExit(f"Incorrect chip {entry.filename}")
            return data

        data = bytearray().join(read(chip) for chip in CHIPS)
        if sound:
            # Retain note, playlist, pitch and waveform data at their
            # original offsets. All executable regions stay zero.
            bank = read(SOUND[0])
            tables = bytearray(2048)
            for start, end in ((0x2c0, 0x4cc), (0x500, 0x533),
                               (0x600, 0x61a), (0x6c0, 0x700)):
                tables[start:end] = bank[start:end]
            data.extend(tables)
            data.extend(read(SOUND[1]))
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/dkong.zip")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--fast", action="store_true", help="fast-forward through the opening")
    modes.add_argument("--elevators", action="store_true", help="start at level two's 50 m card")
    modes.add_argument("--conveyors", action="store_true", help="start at level three's 50 m card")
    modes.add_argument("--attract", action="store_true", help="start at zero credits (5 then 1, or 5 twice then 2)")
    modes.add_argument("--check", action="store_true", help="check graphics and audio without a window or speakers")
    parser.add_argument("--mute", action="store_true", help="skip audio loading and playback")
    parser.add_argument("--invincible", action="store_true", help="start with invincibility on (I toggles)")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    data = assets(args.archive, not args.mute)
    BUILD.mkdir(parents=True, exist_ok=True)
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    exe = BUILD / "preview"
    subprocess.run([args.cc, "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / "preview.c",
                    "-o", exe, *shlex.split(flags)], check=True)
    mode = ["--check"] if args.check else ["--fast"] if args.fast else []
    if args.elevators:
        mode.append("--elevators")
    if args.conveyors:
        mode.append("--conveyors")
    if args.attract:
        mode.append("--attract")
    if args.mute:
        mode.append("--mute")
    if args.invincible:
        mode.append("--invincible")
    result = subprocess.run([exe, *mode], input=data, cwd=BUILD)
    if result.returncode:
        raise SystemExit(result.returncode)
    if args.check:
        print(f"Captures in {BUILD}")


if __name__ == "__main__":
    main()
