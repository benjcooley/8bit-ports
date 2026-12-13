"""Exercise the packaged PRG with x16emu's CPU and synthetic I/O."""
import argparse
from pathlib import Path
import runpy
import subprocess
import tempfile


def check(run, modes):
    # Compare the exact packaged program, including the loader, to host C.
    # This check needs the emulator source and its generated CPU tables.
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=run.ARCHIVE)
    parser.add_argument("--cpu", type=Path, default=run.EMU / "src/cpu",
                        help="x16emu CPU source directory, including generated tables")
    args = parser.parse_args()
    archive = args.archive
    assets = runpy.run_path(str(run.GAME / "preview/run.py"))["assets"](archive)
    cpu = args.cpu
    prg = run.build(archive)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        with (tmp / "labels.h").open("w") as header:
            for line in (run.BUILD / "game.lbl").read_text().splitlines():
                kind, address, name = line.split()
                if kind == "al" and name[1:].isidentifier():
                    print(f"#define at_{name[1:]} 0x{address}", file=header)
        replay = tmp / "replay"
        subprocess.run(["cc", "-std=c11", "-O3", "-I", run.ROOT / "compiler/include",
                        "-I", tmp, "-I", cpu, run.HERE / "test_prg.c", cpu / "fake6502.c",
                        "-o", replay], check=True)
        for mode in modes:
            subprocess.run([replay, prg, mode], input=assets, check=True)
