"""Compare native video modes and scripted replays with a verified local data set."""
import argparse
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
viewer = runpy.run_path(str(HERE.parent / "preview/run.py"))


def pixels(path):
    data = path.read_bytes()
    assert data[:2] == b"BM"
    offset, = struct.unpack_from("<I", data, 10)
    width, height = struct.unpack_from("<ii", data, 18)
    bits, = struct.unpack_from("<H", data, 28)
    assert (width, abs(height)) == (224, 256) and bits in (24, 32)
    return [data[i:i + 3] for i in range(offset, offset + width * abs(height) * (bits // 8), bits // 8)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=viewer["ROM"]["ARCHIVE"])
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    data = viewer["assets"](args.archive)
    assert len(data) == 0x2000 - 0x1a93
    exe = viewer["build"](args.cc)
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    test = viewer["build"](args.cc, HERE / "display.c")
    subprocess.run([test], input=data, env=env, check=True, timeout=10)
    for bad in (data[:-1], data + b"x"):
        result = subprocess.run([exe, "--check"], input=bad, capture_output=True, timeout=10)
        assert result.returncode > 0 and b"Expected exactly" in result.stderr
    with tempfile.TemporaryDirectory(dir=viewer["BUILD"]) as tmp:
        path = Path(tmp) / "check.bmp"

        def capture(*options):
            result = subprocess.run([exe, "--bmp", path, *options],
                                    input=data, capture_output=True, check=True, timeout=10)
            return result.stdout, pixels(path)

        _, title = capture()
        summary, play = capture("--check")
        assert play != title and capture("--check") == (summary, play)
        _, mono = capture("--check", "--mono")
        black, white = bytes(3), bytes([255] * 3)
        assert set(mono) == {black, white}
        assert len(set(play)) >= 3 and len(set(title)) == 4
        assert [p != black for p in play] == [p != black for p in mono]
        print(summary.decode().strip())
        print("Color overlay, monochrome output, repeated replay and input bounds passed")


if __name__ == "__main__":
    main()
