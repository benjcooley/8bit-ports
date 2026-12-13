"""Compile, link and optionally launch the native Asteroids X16 program."""
import argparse
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess

import graphics
import thump

HERE = Path(__file__).resolve().parent
GAME = HERE.parent / "asteroids_arcade.c"
ROOT = HERE.parents[3]
BUILD = ROOT / "build/asteroids-x16"
CC8B = ROOT / "compiler/target/release/cc8b"
EMU = ROOT / "emulator"
CHIPS = runpy.run_path(str(HERE.parent / "preview/run.py"))
ARCHIVE = CHIPS["ARCHIVE"]


def layout(source, out):
    """Obtain field offsets in the target's packed layout, independent of host padding."""
    probes = source + "\n#include <stddef.h>\n"
    roots = []
    for field in ("score", "lives", "tick", "previous", "angle", "status", "credits", "rank", "letter",
                  "players", "player", "banner"):
        probes += f"uint8_t offset_{field}(void) {{ return offsetof(asteroid_t, {field}); }}\n"
        roots += ["--entry", "offset_" + field]
    (out / "offsets.c").write_text(probes)
    subprocess.run([CC8B, "--target", "6502", "--whole-program", *roots, "offsets.c",
                    "-o", "offsets.s"], cwd=out, check=True)
    asm = (out / "offsets.s").read_text()
    fields = re.findall(r"__eb_fn_offset_(\w+):\s+lda #\$([0-9a-fA-F]+)\s+sta offset_\1__result", asm)
    if {"offset_" + k for k, _ in fields} != set(roots[1::2]):
        raise ValueError("Expected constant field offsets from cc8b")
    header = ".importzp asteroid\n" + "".join(
        f"AST_{key.upper()} = asteroid + ${offset}\n" for key, offset in fields)
    (out / "layout.inc").write_text(header)


def output_dir(video):
    return BUILD if video == "fx" else BUILD / "shaded"


def build(archive=ARCHIVE, cc="cc", out=None, video="fx"):
    chip = CHIPS["vector_chip"](archive)
    out = (out or output_dir(video)).resolve()
    out.mkdir(parents=True, exist_ok=True)
    if not CC8B.exists():
        subprocess.run(["cargo", "build", "--release", "--manifest-path",
                        ROOT / "compiler/Cargo.toml", "--bin", "cc8b"], check=True)
    sine = graphics.generate(chip, out, cc, video)
    thump.generate(out)
    table = "static const uint8_t ast_sine[256] = {" + ",".join(map(str, sine)) + "};\n"
    source = (HERE / "binding.h").read_text() + "\n" + table + GAME.read_text()
    (out / "native.c").write_text(source)
    layout(source, out)
    # Reuse the compiler's whole-program object, including its optimized
    # zero-page locals, and relink it with our BASIC launcher and drivers.
    subprocess.run([CC8B, "--target", "6502", "--whole-program", "--link",
                    "--entry", "asteroid_reset_state", "--entry", "asteroid_update",
                    "native.c", "-o", "core.bin"], cwd=out, check=True)
    core = json.loads((out / "core.json").read_text())
    if core["initialized_ram_bytes"] or not core["zero_page_bss_bytes"]:
        raise ValueError("The startup expects a zero-initialized hot block and BSS")
    modules = ["main", "video", "input", "audio"]
    for name in modules:
        subprocess.run(["ca65", "-I", out, "--bin-include-dir", out, HERE / f"{name}.s",
                        "-o", f"{name}.o"], cwd=out, check=True)
    prg = out / "ASTEROIDS.PRG"
    subprocess.run(["ld65", "-C", HERE / "game.cfg", "-o", prg, "-Ln", "game.lbl",
                    "-m", "game.map", *(s + ".o" for s in modules), "core.o"], cwd=out, check=True)
    print(f"{prg} ({prg.stat().st_size:,} bytes)", flush=True)
    return prg


def launch(prg, emulator=EMU / "x16emu", rom=EMU / "rom.bin"):
    # Keep the emulator's working directory separate from its installation.
    runtime = prg.parent / "player"
    (runtime / "logs").mkdir(parents=True, exist_ok=True)
    exe = runtime / "x16emu"
    shutil.copy2(emulator, exe)
    subprocess.run([exe, "-rom", rom.resolve(), "-fsroot", runtime, "-startin", runtime,
                    "-joy1", "-prg", prg, "-run"], cwd=runtime, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--video", choices=("shaded", "fx"), default="fx",
                        help="shaded pixels or hardware FX lines drawn once at startup")
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--emulator", type=Path, default=EMU / "x16emu")
    parser.add_argument("--rom", type=Path, default=EMU / "rom.bin")
    args = parser.parse_args()
    result = build(args.archive, args.cc, video=args.video)
    if not args.build_only:
        launch(result, args.emulator, args.rom)
