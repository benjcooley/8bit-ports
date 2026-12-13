"""Compare the standalone sound sequencer with the verified sound CPU bank."""
import argparse
from pathlib import Path
import runpy
import subprocess
import tempfile
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    # The preview verifies all chips by size, CRC and SHA-1 before conversion.
    data = runpy.run_path(str(HERE.parent / "preview/run.py"))["assets"](args.archive)
    with ZipFile(args.archive) as archive:
        bank = archive.read(next(i for i in archive.infolist() if i.CRC == 0xd016686b))
    with tempfile.TemporaryDirectory() as temp:
        runner = Path(temp) / "sound"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        HERE / "test_sound.c", "-o", runner], check=True)
        subprocess.run([runner], input=bank + data[14251:], check=True)


if __name__ == "__main__":
    main()
