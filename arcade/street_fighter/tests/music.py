"""Compare FM initialization and command filtering to the supplied music CPU."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
TOOLS = ROOT / "compiler/target/release"
DIGEST = "6fa722eaf990fc11dff20754baddfe76727dcae7ef78bc0b43a18090be879ab1"
PORTS = """#include <stdint.h>
volatile uint8_t sf_music_select;
volatile uint8_t sf_music_data;
#define EB_HW_AUDIO_COMMAND(reg, value) do { sf_music_select = (reg); sf_music_data = (value); } while (0)
"""


def run(*args):
    subprocess.run(args, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--cc8b", type=Path, default=TOOLS / "cc8b")
    args = parser.parse_args()
    with ZipFile(args.archive) as archive:
        for member in archive.infolist():
            if member.file_size != 32768:
                continue
            chip = archive.read(member)
            if sha256(chip).hexdigest() == DIGEST:
                break
        else:
            raise SystemExit("Expected the verified sf-02.bin music processor program")

    with TemporaryDirectory() as tmp:
        build = Path(tmp)
        program = build / "music.bin"
        program.write_bytes(chip)
        # Stop at cue dispatch. No sequencer data is treated as code.
        raw = build / "music.raw.asm"
        run(TOOLS / "da8b", "--target", "z80", "--raw",
            "--entry", "0", "--entry", "0x66",
            "--entry", "0x70", "--entry", "0x19d", "--data", "0x1b4:0x7e4c",
            program, "-o", raw)
        run(TOOLS / "as8b", raw, "-o", build / "roundtrip.bin")
        if (build / "roundtrip.bin").read_bytes() != chip:
            raise SystemExit("Music chip round trip failed")

        host = build / "host"
        run(args.cc, "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", ROOT / "compiler/include", HERE / "music_host.c", "-o", host)
        data = build / "host.bin"
        data.write_bytes(subprocess.check_output([host]))

        # Use two volatile byte ports so the linked check observes real
        # stores without adding a software trace buffer to the game.
        core = build / "bound.c"
        core.write_text(PORTS + (HERE.parent / "street_fighter_arcade.c").read_text())
        targets = []
        for cpu in ("z80", "6502", "65816"):
            binary = build / f"{cpu}.bin"
            run(args.cc8b, "--target", cpu, "--whole-program", "-O1", "--link",
                "--entry", "sf_music_reset", "--entry", "sf_music_poll", core, "-o", binary)
            info = json.loads(binary.with_suffix(".json").read_text())
            if info["initialized_ram_bytes"]:
                raise SystemExit("Unexpected initialized data")
            layout = ["rom_origin", "ram_origin", "ram_bytes"]
            if cpu == "65816":
                layout.extend(["zero_page_origin", "zero_page_bytes", "code_bytes"])
            targets.extend([cpu, binary, *(str(info[key]) for key in layout)])
        target = build / "target"
        run("cargo", "build", "--locked", "--release", "--bin", "music",
            "--manifest-path", HERE / "Cargo.toml", "--target-dir", target)
        runner = target / "release" / "music"
        run(runner, program, data, *targets)
        print("Music checks passed for both resets, cabinet handoff and 65,536 latch pairs")


if __name__ == "__main__":
    main()
