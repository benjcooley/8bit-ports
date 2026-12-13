"""Run the shared self-test as a bare-metal 65816 PGZ on the K2 emulator."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BUILD = ROOT / "build/dkong-k2-test"
CC8B = ROOT / "compiler/target/release/cc8b"
K2EMU = ROOT / "emulators/wildbitsk2-emu/target/release/k2emu"


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    source = BUILD / "selftest.c"
    binary = source.with_suffix(".bin")

    # cc8b resolves built-in headers only. Inline the same fixture used by
    # the host and native tests so the K2 adds only a result display.
    game = (HERE.parent / "dkong_arcade.c").read_text()
    fixture = (HERE / "test_arcade.c").read_text().replace('#include "../dkong_arcade.c"', game)
    probe = (HERE / "test_k2.c").read_text()
    source.write_text(probe.replace('#include "test_arcade.c"', fixture))

    subprocess.run([CC8B, "--target", "65816", "--whole-program", "--link",
                    "--entry", "dk_k2_check", source, "-o", binary], check=True)
    subprocess.run([sys.executable, ROOT / "tools/k2/pack.py", binary,
                    "--entry", "dk_k2_check"], check=True)
    subprocess.run([K2EMU, binary.with_suffix(".pgz"), "--frames", "600",
                    "--text", "--expect", "DK 00"], check=True)


if __name__ == "__main__":
    main()
