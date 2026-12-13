"""Check line geometry, synthetic display lists and optional native SDL play."""
import argparse
import os
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
viewer = runpy.run_path(str(HERE.parent / "preview/run.py"))


def check_geometry(cc):
    for flags in ([], ["-DTEST_PIXEL_WRITES"]):
        exe = viewer["BUILD"] / ("vector_bindings" if flags else "vector_display")
        print("Checking", exe.name, flush=True)
        subprocess.run([cc, "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2", *flags,
                        HERE / "vector_display.c", "-o", exe], check=True)
        subprocess.run([exe], check=True)


def check_frames(exe, bitmap):
    memory = viewer["display_memory"]
    for bad in (b"", b"\xff", bytes(8194)):
        try:
            memory(bad)
        except ValueError:
            continue
        raise AssertionError("Invalid list size accepted")
    assert memory(bytes(8192)) == bytes(8192)

    def render(data, error=None):
        if bitmap.exists():
            bitmap.unlink()
        result = subprocess.run([exe, "--list", bitmap], input=data, capture_output=True, timeout=10)
        if error:
            assert result.returncode > 0 and error in result.stderr, result
            assert not bitmap.exists()
            return
        result.check_returncode()
        bmp = bitmap.read_bytes()
        assert bmp[:2] == b"BM"
        offset, = struct.unpack_from("<I", bmp, 10)
        width, height = struct.unpack_from("<ii", bmp, 18)
        depth, = struct.unpack_from("<H", bmp, 28)
        assert (width, abs(height)) == (1024, 768) and depth in (24, 32)

        def sample(x, y, level):
            # BMP rows are bottom-up for a positive height.
            row = y if height > 0 else -height - 1 - y
            pos = offset + (row * width + x) * (depth // 8)
            assert bmp[pos:pos + 3] == bytes([17 * level]) * 3, (x, y, level)
        return sample

    sample = render(memory(viewer["calibration"]()))
    for level in range(16):
        sample(84 + level * 56, 76, level)
    sample(0, 416, 12)
    sample(1023, 416, 12)
    sample(512, 767, 12)
    sample(512, 416, 14)
    sample(512, 115, 0)

    # Start at (2,3), move blanked to (6,5), then light a line back to (3,5).
    # The next word is the first HALT in the padding.
    sample = render(memory(struct.pack("<6H", 0xa003, 2, 0x9002, 4, 0x9000, 0xd403)))
    sample(2, 3, 0)
    sample(4, 4, 0)
    for x in range(2, 8):
        sample(x, 5, 13 if 3 <= x <= 6 else 0)

    render(b"\x00", b"Incomplete display memory")
    render(bytes(8193), b"Expected exactly one")
    for command, error in ((0xc000, b"overflow"), (0xd000, b"underflow"),
                           (0xe000, b"No halt after 16384")):
        render(memory(struct.pack("<H", command)), error)
    print("Calibration, clipping, blanked moves, padding, input bounds and DVG faults passed")


def check_play(cc, exe, archive, tmp):
    chip = viewer["vector_chip"](archive)
    assert len(chip) == 2048
    # A matching name and length alone cannot authenticate a chip.
    fixture = tmp / "fixture.zip"
    with ZipFile(fixture, "w") as z:
        z.writestr("035127-02.np3", bytes(2048))
    try:
        viewer["vector_chip"](fixture)
    except ValueError:
        pass
    else:
        raise AssertionError("Invalid vector chip accepted")
    bitmap = tmp / "play.bmp"
    subprocess.run([exe, "--play", bitmap], input=chip, check=True, timeout=10)
    opening = bitmap.read_bytes()

    def replay():
        result = subprocess.run([exe, "--check", bitmap], input=chip, capture_output=True,
                                timeout=10, check=True)
        return result.stdout, bitmap.read_bytes()

    summary, closing = replay()
    assert opening != closing
    assert replay() == (summary, closing), "The second scripted game diverged"
    print(summary.decode().strip(), flush=True)
    cabinet = viewer["build"](cc, HERE / "vector_cabinet.c")
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    for flags in ([], ["--paused"]):
        subprocess.run([cabinet, *flags], input=chip, env=env, timeout=10, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--archive", type=Path, help="also test native play with a local data ZIP")
    args = parser.parse_args()
    exe = viewer["build"](args.cc)
    check_geometry(args.cc)
    with tempfile.TemporaryDirectory(dir=viewer["BUILD"]) as tmp:
        check_frames(exe, Path(tmp) / "frame.bmp")
        if args.archive:
            check_play(args.cc, exe, args.archive, Path(tmp))


if __name__ == "__main__":
    main()
