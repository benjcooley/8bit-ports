"""Compare isolated cues and the live opening sequence with the verified sound CPU bank."""
import argparse
from pathlib import Path
import runpy
import shlex
import shutil
import subprocess
import tempfile
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--device", action="store_true",
                        help="compare a live SDL output callback during video stalls (muted)")
    args = parser.parse_args()
    # The preview verifies all chips by size, CRC and SHA-1 before conversion.
    data = runpy.run_path(str(HERE.parent / "preview/run.py"))["assets"](args.archive)
    with ZipFile(args.archive) as archive:
        bank = archive.read(next(i for i in archive.infolist() if i.CRC == 0xd016686b))
    with tempfile.TemporaryDirectory() as temp:
        runner = Path(temp) / "sound"
        host = [args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", HERE.parents[3] / "compiler/include"]
        subprocess.run([*host, HERE / "test_sound.c", "-o", runner], check=True)
        subprocess.run([runner], input=bank + data[14251:] + data[:539], check=True)
        if not shutil.which("sdl2-config"):
            if args.device:
                parser.error("--device requires SDL2 development files")
            print("SDL2 development files unavailable. Skipping preview callback check.")
            return
        flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
        subprocess.run([*host, HERE / "test_audio_callback.c", "-o", runner,
                        *shlex.split(flags)], check=True)
        subprocess.run([runner, *(["--device"] if args.device else [])], input=data, check=True)


if __name__ == "__main__":
    main()
