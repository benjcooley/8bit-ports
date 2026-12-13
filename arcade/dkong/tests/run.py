"""Run game logic checks, optionally against US set 1 or on native targets."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BANKS = (
    ("c_5et_g.bin", "d76ebecfea1af098d843ee7e578e480cd658ac1a"),
    ("c_5ct_g.bin", "acb11a8fbdbb3ab46068385fe465f681e3c824bd"),
    ("c_5bt_g.bin", "c7966261f3a1d3296927e0b6ee1c58039fc53c1f"),
    ("c_5at_g.bin", "3fe3599f6fa7c496f782053ddf7bacb453d197c4"),
)


def program(path):
    image = bytearray()
    with zipfile.ZipFile(path) as archive:
        for name, digest in BANKS:
            if archive.getinfo(name).file_size != 4096:
                raise ValueError(f"Incorrect size for {name}")
            data = archive.read(name)
            if hashlib.sha1(data).hexdigest() != digest:
                raise ValueError(f"Incorrect US set 1 program bank {name}")
            image.extend(data)
    return image


def host(cc, temp, test, data=None, trace=None):
    exe = temp / test
    subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / f"{test}.c", "-o", exe],
                   check=True)
    subprocess.run([exe] + ([trace] if trace else []), input=data, check=True)


def native(cc8b, temp, trace, flags):
    runner = temp / "native"
    subprocess.run(["rustc", "--edition=2021", "-O", HERE / "native.rs",
                    "-o", runner], check=True)
    # cc8b currently supports built-in headers only. Inline the game source
    # so both the host and the target see the same single translation unit.
    source = temp / "selftest.c"
    game = (HERE.parent / "dkong_arcade.c").read_text()
    fixture = (HERE / "test_arcade.c").read_text()
    source.write_text(fixture.replace('#include "../dkong_arcade.c"', game))
    for target in ("6502", "z80"):
        binary = temp / f"{target}.bin"
        subprocess.run([cc8b, *flags, "--target", target, "--whole-program", "--link",
                        "--entry", "dk_reset", "--entry", "dk_test_frame",
                        "--entry", "dk_selftest", source, "-o", binary], check=True)
        layout = json.loads(binary.with_suffix(".json").read_text())
        if layout["initialized_ram_bytes"]:
            raise RuntimeError("Native test runner needs a RAM initializer")
        test = layout["exports"]["dk_selftest"]
        values = (layout["rom_origin"], layout["ram_origin"], layout["ram_bytes"],
                  test["entry"], test["dk_selftest__result"])
        args = [runner, target, binary, *map(str, values)]
        if trace:
            labels = {}
            for line in binary.with_suffix(".lbl").read_text().splitlines():
                kind, address, symbol = line.split()
                if kind == "al":
                    labels[symbol] = int(address, 16)
            tick = layout["exports"]["dk_test_frame"]
            args.extend([trace, str(layout["exports"]["dk_reset"]["entry"]),
                         str(tick["entry"]), str(labels[".dk_tiles"]),
                         str(labels[".dk_sprites"]), str(labels[".dk_stage"])])
            args.extend(str(tick[f"dk_test_frame__arg{i}"]) for i in range(4))
        subprocess.run(args, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, nargs="?", help="path to dkong.zip")
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--native", action="store_true", help="execute both linked targets")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    parser.add_argument("--unoptimized", action="store_true", help="use cc8b -O0 with --native")
    parser.add_argument("--debug-contracts", action="store_true", help="check cc8b assumptions with --native")
    args = parser.parse_args()
    if not args.native and (args.unoptimized or args.debug_contracts):
        parser.error("--unoptimized and --debug-contracts require --native")
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        host(args.cc, temp, "test_arcade")
        host(args.cc, temp, "test_hw")
        print(f"{args.cc} self-test passed", flush=True)
        trace = temp / "cabinet.trace" if args.native and args.rom else None
        if args.rom:
            host(args.cc, temp, "test_rom", program(args.rom), trace)
        if args.native:
            flags = ["-O0"] if args.unoptimized else ["-O1"]
            if args.debug_contracts:
                flags.append("--debug-contracts")
            native(args.cc8b, temp, trace, flags)


if __name__ == "__main__":
    main()
