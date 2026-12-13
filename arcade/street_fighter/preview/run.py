"""Build the SDL2 cabinet and country selection preview with local SFE data."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import shlex
import subprocess
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/street-fighter-preview"
DIGEST = "7a32e4d66d3d35e691699c966334c5133023222579ff1feaf1d1b9534f191fcf"


def assets(path):
    with ZipFile(path) as z:
        files = {m.CRC: m for m in z.infolist()}
        # First pair of main chips. Only send text descriptors, characters
        # and the 16 four-color palettes to the SDL process.
        main = bytearray(0x20000)
        for lane, crc in enumerate((0x8346c3ca, 0x3a4bfaa8)):
            main[lane::2] = z.read(files[crc])
        data = main[0x141fa:0x15cde] + z.read(files[0x2b09b36d]) + main[0x1b830:0x1b8b0]
    if sha256(data).hexdigest() != DIGEST:
        raise ValueError("Expected the SFE menu and character chips")
    return data


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/sf.zip")
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    data = assets(args.archive)
    BUILD.mkdir(parents=True, exist_ok=True)
    exe = BUILD / "street-fighter-preview"
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-I",
                    ROOT / "compiler/include", HERE / "preview.c", *shlex.split(flags),
                    "-o", exe], check=True)
    subprocess.run([exe, *(["--check"] if args.check else [])], input=data, cwd=BUILD, check=True)


if __name__ == "__main__":
    main()
