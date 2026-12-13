"""Link a resident cc8b game, package VRAM uploads and run it in x16emu."""
from pathlib import Path
import runpy
import shutil
import subprocess

SHARED = Path(__file__).resolve().parent
ROOT = SHARED.parents[2]
CC8B = ROOT / "compiler/target/release/cc8b"
DATA_BANK = 8
codec = runpy.run_path(str(SHARED / "pack.py"))
pack = codec["pack"]


def compile_core(out, source, functions):
    if not CC8B.is_file():
        subprocess.run(["cargo", "build", "--release", "--manifest-path",
                        ROOT / "compiler/Cargo.toml", "--bin", "cc8b"], check=True)
    (out / "core.c").write_text(source)
    entries = [arg for name in functions for arg in ("--entry", name)]
    subprocess.run([CC8B, "--target", "6502", "--whole-program", "--link", "-O1",
                    "--stats", *entries, "core.c", "-o", "core.bin"], cwd=out, check=True)


def package(here, out, filename, blocks, bank=b""):
    """Link the four board adapters and core using the common game layout."""
    if len(bank) > 8192 or len(bank) % 256:
        raise ValueError("Banked data must occupy whole pages in one RAM bank")
    if not blocks:
        raise ValueError("At least one graphics block is required")
    (out / "bank.bin").write_bytes(bank)

    def assemble(name):
        obj = f"{name}.o"
        source = (SHARED if name == "boot" else here) / f"{name}.s"
        subprocess.run(["ca65", "-D", f"DATA_BANK={DATA_BANK}", "-I", out, "-I", SHARED,
                        "--bin-include-dir", out, source, "-o", obj],
                       cwd=out, check=True)
        return obj

    def link(name, objects, target):
        subprocess.run(["ld65", "-C", SHARED / f"{name}.cfg", "-o", target,
                        "-Ln", f"{name}.lbl", "-m", f"{name}.map", *objects],
                       cwd=out, check=True)

    objects = [assemble(module) for module in ("main", "input", "audio", "video")]
    link("game", objects + ["core.o"], "game.bin")
    game = (out / "game.bin").read_bytes()

    # The first pass of the loader stages all compressed bytes in banks
    # 1 onward. Each upload expands to the same fixed RAM before the program.
    uploads = []
    end = 0
    packed = bytearray()
    for address, block in blocks:
        if (address < end or not block or address % 256 or len(block) % 256 or
                address + len(block) > 0x20000):
            raise ValueError(f"Invalid VRAM block at ${address:05x}")
        uploads.append(((address >> 8) & 255, 16 | (address >> 16), len(block) // 256))
        packed.extend(pack(block))
        end = address + len(block)
    with (out / "uploads.inc").open("w") as f:
        for name, values in zip(("vram_mid", "vram_high", "vram_pages"), zip(*uploads)):
            print(f"{name}: .byte " + ", ".join(map(str, values)), file=f)
    video_size = len(packed)
    if bank:
        packed.extend(pack(bank))
    packed.extend(pack(game))
    if len(packed) > codec["PAYLOAD_LIMIT"]:
        raise ValueError(f"Packed image exceeds fixed RAM by {len(packed)-codec['PAYLOAD_LIMIT']} bytes")
    (out / "payload.bin").write_bytes(packed)
    (out / "payload.inc").write_text(f"PACKED_PAGES = {(len(packed)+255)//256}\n"
                                     f"VIDEO_BLOCKS = {len(blocks)}\n"
                                     f"DATA_PAGES = {len(bank)//256}\n")
    release = out / "release"
    release.mkdir(exist_ok=True)
    prg = release / filename
    link("boot", [assemble("boot")], prg)
    print(f"{prg} ({prg.stat().st_size:,} bytes, {len(game):,} resident, "
          f"{video_size:,} compressed graphics)", flush=True)
    return prg


def launch(prg, emulator, rom):
    player = prg.parents[1] / "player"
    (player / "logs").mkdir(parents=True, exist_ok=True)
    exe = player / "x16emu"
    # Replace by rename so relaunching cannot truncate a running executable.
    temp = player / "x16emu.new"
    shutil.copy2(emulator, temp)
    temp.replace(exe)
    subprocess.run([exe, "-rom", rom.resolve(), "-fsroot", prg.parent, "-startin", prg.parent,
                    "-joy1", "-abufs", "8", "-prg", prg, "-run"], cwd=player, check=True)
