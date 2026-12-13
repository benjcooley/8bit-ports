"""Build and launch the native SDL game or a static vector diagnostic."""
import argparse
import hashlib
import math
import os
from pathlib import Path
import shlex
import struct
import subprocess
from zipfile import ZipFile, BadZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/asteroids-vector"
WORDS = 4096
HALT = 0xb000
ARCHIVE = Path.home() / "Downloads/asteroid.zip"


def vector_chip(path):
    """The only input for play is the vector chip 035127-02.np3."""
    with ZipFile(path) as archive:
        for entry in archive.infolist():
            if entry.file_size != 2048 or entry.CRC != 0x8b71fd9e:
                continue
            data = archive.read(entry)
            digest = "459d5b10d9e90b9f88198ce9273e94b902cdc20ebf089ee69e2b93951888f569"
            if hashlib.sha256(data).hexdigest() == digest:
                return data
    raise ValueError(f"Missing or incorrect 035127-02.np3 vector chip in {path}")


def display_memory(stream):
    """Short lists are followed by HALTs. Reject partial or oversized words."""
    if not stream or len(stream) % 2 or len(stream) > WORDS * 2:
        raise ValueError("Supply 1 to 4096 complete little-endian display words")
    return stream + struct.pack("<H", HALT) * (WORDS - len(stream) // 2)


def calibration():
    """Generate vectors at unit scale, including border crossings and all levels."""
    words = []

    def signed_magnitude(delta):
        assert abs(delta) <= 1023
        return abs(delta) | (0x400 if delta < 0 else 0)

    def path(level, points):
        x, y = points[0]
        words.extend((0xa000 | (y & 4095), x & 4095))
        for end_x, end_y in points[1:]:
            words.extend((0x9000 | signed_magnitude(end_y - y),
                          (level << 12) | signed_magnitude(end_x - x)))
            x, y = end_x, end_y

    def box(level, x, y, w, h):
        path(level, [(x, y), (x + w, y), (x + w, y + h), (x, y + h), (x, y)])

    box(7, 32, 32, 959, 703)
    for x in range(64, 961, 64):
        path(2, [(x, 128), (x, 704)])
    for y in range(128, 705, 64):
        path(2, [(64, y), (960, y)])

    def point(radius, i):
        theta = i * math.tau / 96
        return 512 + round(radius * math.cos(theta)), 416 + round(radius * math.sin(theta))

    for radius, level in ((64, 6), (128, 4), (192, 4), (256, 14)):
        path(level, [point(radius, i) for i in range(97)])
    for i in range(0, 96, 3):
        path(6 if i % 12 else 14, [point(32 if i % 12 else 0, i), point(256, i)])
    for x in (64, 832):
        for y in (128, 576):
            box(11, x, y, 128, 128)
            path(11, [(x, y), (x + 128, y + 128)])
            path(11, [(x, y + 128), (x + 128, y)])
    path(12, [(-32, 416), (512, 416), (1056, 416)])
    path(12, [(512, 116), (512, 800)])

    # Sixteen steps run from fully blanked to the brightest visible line.
    for level in range(16):
        x = 64 + level * 56
        box(6, x, 56, 55, 40)
        for y in range(64, 89):
            path(level, [(x + 8, y), (x + 47, y)])
    words.append(HALT)
    return struct.pack(f"<{len(words)}H", *words)


def build(cc, source=HERE / "viewer.c"):
    BUILD.mkdir(parents=True, exist_ok=True)
    flags = ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-I", ROOT / "compiler/include"]
    sdl = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    program = BUILD / source.stem
    subprocess.run([cc, *flags, source, "-o", program, *shlex.split(sdl)], check=True)
    return program


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=ARCHIVE,
                        help="local data ZIP (default ~/Downloads/asteroid.zip)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--paused", action="store_true", help="wait for P on the opening frame")
    mode.add_argument("--check", action="store_true", help="run 300 scripted game frames offscreen")
    mode.add_argument("--calibration", action="store_true", help="display a synthetic alignment chart")
    mode.add_argument("--list", dest="display_list", type=Path, help="1–4096 little-endian DVG words")
    parser.add_argument("--bmp", type=Path, help="save a 1024 × 768 BMP without opening a window")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    try:
        if args.calibration or args.display_list:
            action = "--list"
            if args.display_list:
                with args.display_list.open("rb") as source:
                    memory = display_memory(source.read(WORDS * 2 + 1))
            else:
                memory = display_memory(calibration())
        else:
            action = "--check" if args.check else "--paused" if args.paused else "--play"
            memory = vector_chip(args.archive)
    except (ValueError, OSError, BadZipFile) as error:
        parser.error(str(error))
    command = [build(args.cc), action]
    if args.bmp:
        command.append(args.bmp)
    raise SystemExit(subprocess.run(command, input=memory).returncode)


if __name__ == "__main__":
    main()
