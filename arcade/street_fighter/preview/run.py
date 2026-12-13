"""Build the SDL2 first-round preview with local SFE data."""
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

LAYER_CHIPS = (
    0x72df2bd9, 0x3e99d3d5, 0x23d09d3d, 0xea16df6c,  # map bytes, sf-32/33 and sf-37/36
    0x7f23042e, 0x54ede9f5, 0x92f8b91c, 0xf0649a67,  # front tiles, sf-25/26 and sf-28/29
    0xb1399856, 0x8f4dd71a, 0x96b6ae2e, 0x70c00fb4,  # sf-30/31 and sf-34/35
    0xcee3d292, 0xe0280495, 0x2ea99676, 0xc70b30de,  # back tiles, sf-39/41 and sf-38/40
)
LAYER_DIGEST = "35c5f3849a382c91d3019e896f42c94b6e7a52ba47d9a4bec754746f1ffde489"


def layer_assets(archive, files, main):
    data = b"".join(archive.read(files[crc]) for crc in LAYER_CHIPS)
    data += main[0x1a030:0x1b430]  # ten 256-color banks
    if sha256(data).hexdigest() != LAYER_DIGEST:
        raise ValueError("Expected the SFE scrolling layers and palettes")
    return data


def assets(path):
    with ZipFile(path) as z:
        files = {m.CRC: m for m in z.infolist()}
        # Only data from the main chips, text and scrolling layers
        # go to the SDL process. No instructions are executed.
        main = bytearray(0x20000)
        for lane, crc in enumerate((0x8346c3ca, 0x3a4bfaa8)):
            main[lane::2] = z.read(files[crc])
        data = main[0x141fa:0x15cde] + z.read(files[0x2b09b36d]) + main[0x1b830:0x1b8b0]
        layers = layer_assets(z, files, main)
    if sha256(data).hexdigest() != DIGEST:
        raise ValueError("Expected the SFE menu and character chips")
    return data + layers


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
