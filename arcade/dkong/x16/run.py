"""Build one X16 PRG from the native C core and local graphics/sound data."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess

import audio
import video

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
GAME = HERE.parent / "dkong_arcade.c"
CC8B = ROOT / "compiler/target/release/cc8b"
BUILD = ROOT / "build/dkong-x16"
EMU = ROOT / "emulator"
ARCHIVE = Path.home() / "Downloads/dkong.zip"


def layout(out):
    """Ask cc8b for packed field offsets. Host C can pad the score words."""
    fields = """mode phase credits no_credits input frame idle_counter random
        screen palette coin_sound footstep jump_sound fall_sound death_sound
        reward_sound impact tune tune_ticks music active.lives active.level
        active.extra_life""".split()
    probe = out / "offsets.c"
    source = GAME.read_text() + "\n#include <stddef.h>\n"
    roots = []
    for field in fields:
        name = "offset_" + field.split(".")[-1]
        source += f"uint8_t {name}(void) {{ return offsetof(dk_game_t, {field}); }}\n"
        roots.extend(["--entry", name])
    probe.write_text(source)
    asm = out / "offsets.s"
    subprocess.run([CC8B, "--whole-program", "--target", "6502", *roots, probe, "-o", asm],
                   check=True)
    # Accept only a compile-time constant from every probe.
    offsets = re.findall(r"__eb_fn_offset_(\w+):\s+lda #\$([0-9a-fA-F]+)\s+sta offset_\1__result",
                         asm.read_text())
    if {name for name, value in offsets} != {f.split(".")[-1] for f in fields}:
        raise RuntimeError("Cannot read cc8b's packed dk_game_t offsets")
    header = ".import dk_game\n"
    for name, value in offsets:
        header += f"DK_{name.upper()} = dk_game + ${value}\n"
    (out / "layout.inc").write_text(header)


def pack(data):
    """Literal runs and forward copies from earlier positions in this block."""
    stream, literals = bytearray(), bytearray()

    def flush():
        if literals:
            stream.append(len(literals))
            stream.extend(literals)
            literals.clear()

    pos = 0
    while pos < len(data):
        # Overlap is legal. A single zero followed by a copy can clear a run.
        size, source = 3, None
        while size < 130 and pos + size < len(data):
            found = data.rfind(data[pos:pos + size + 1], 0, pos + size)
            if found < 0:
                break
            source = found
            size += 1
        if source is None:
            literals.append(data[pos])
            if len(literals) == 127:
                flush()
            pos += 1
        else:
            flush()
            stream.append(128 + size - 3)
            stream.extend(source.to_bytes(2, "little"))
            pos += size
    flush()
    stream.append(0)
    return stream


def build(archive=ARCHIVE, out=BUILD, *, invincible=False):
    # Use the core's practice switch only in a real game. Attract mode
    # depends on its scripted death. Keep practice artifacts separate.
    defines = []
    if invincible:
        out = out / "practice"
        defines = ["-DDK_INVINCIBLE=(dk_game.mode == DK_PLAYING)"]
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    if not CC8B.exists():
        subprocess.run(["cargo", "build", "--release", "--manifest-path",
                        ROOT / "compiler/Cargo.toml", "--bin", "cc8b"], check=True)
    layout(out)
    audio.generate(archive, out)
    [(base, graphics)] = video.assets(archive)
    if base != 0 or len(graphics) != 0x6000:
        raise ValueError("Expected one 24 KiB VERA block at address zero")
    # --link selects the optimized zero-page frame layout. Relink that same
    # object with the X16 startup and adapters in the fixed RAM window.
    subprocess.run([CC8B, "--target", "6502", "--whole-program", "--link", *defines,
                    "--entry", "dk_reset", "--entry", "dk_frame", "--entry", "dk_run_task",
                    "--entry", "dk_idle", GAME, "-o", out / "core.bin"], check=True)

    def assemble(name):
        obj = name + ".o"
        subprocess.run(["ca65", "-I", out, "--bin-include-dir", out, HERE / (name + ".s"),
                        "-o", obj], cwd=out, check=True)
        return obj

    objects = [assemble(n) for n in ("main", "input", "audio", "pcm", "video")]
    subprocess.run(["ld65", "-C", HERE / "game.cfg", "-o", "game.bin", "-Ln", "game.lbl",
                    "-m", "game.map", *objects, "core.o"], cwd=out, check=True)
    game = (out / "game.bin").read_bytes()
    packed = pack(graphics) + pack(game)
    (out / "payload.bin").write_bytes(packed)
    (out / "payload.inc").write_text(f"PACKED_PAGES = {(len(packed) + 255) // 256}\n"
                                     f"VIDEO_PAGES = {len(graphics) // 256}\n")
    release = out / "release"
    release.mkdir(exist_ok=True)
    prg = release / "DKONG.PRG"
    subprocess.run(["ld65", "-C", HERE / "boot.cfg", "-o", prg, "-Ln", "boot.lbl",
                    "-m", "boot.map", assemble("boot")], cwd=out, check=True)
    print(f"{prg} ({prg.stat().st_size} bytes, {len(game)} resident + {len(graphics)} VRAM)",
          flush=True)
    return prg


def launch(prg):
    # The emulator writes logs next to its executable. Keep the installation
    # clean and give the program a directory containing just the release.
    runtime = prg.parents[1] / "player"
    (runtime / "logs").mkdir(parents=True, exist_ok=True)
    exe = runtime / "x16emu"
    shutil.copy2(EMU / "x16emu", exe)
    subprocess.run([exe, "-rom", EMU / "rom.bin", "-fsroot", prg.parent, "-startin", prg.parent,
                    "-joy1", "-prg", prg, "-run"], cwd=runtime, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, default=ARCHIVE, nargs="?")
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--invincible", action="store_true",
                        help="build a separate practice PRG with invincibility during play")
    args = parser.parse_args()
    program = build(args.archive, invincible=args.invincible)
    if not args.build_only:
        launch(program)
