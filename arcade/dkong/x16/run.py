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
PCM_BANK = 6  # The packed PRG stages in banks 1 through 5.
PAYLOAD_LIMIT = 0x9f00 - 0x0a00  # End before the first I/O register.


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


def distance_width(distance):
    if distance <= 32:
        return 5
    if distance <= 256:
        return 8
    return 11 if distance <= 2048 else 16


def pack(data):
    """Choose the least costly LZ tokens at each byte, working backwards.

    Each literal costs nine bits. A copy uses a flag, two distance selector
    bits, distance minus one and an interleaved gamma code for length minus
    one. The loader supports 2..256 bytes per copy, including overlapping
    forward copies, so a run of equal bytes can use distance one.
    """
    n = len(data)
    if n > PAYLOAD_LIMIT:
        raise ValueError("Unpacked block exceeds the fixed RAM window")
    cost = [0] * (n + 1)
    choices = [(0, 1)] * n
    for pos in range(n - 1, -1, -1):
        cost[pos] = 9 + cost[pos + 1]
        limit = min(n - pos, 256)
        longest = 1
        while longest < limit:
            # Find the closest match that improves on the previous length.
            # Exclude the current starting byte but allow overlap at the end.
            length = longest + 1
            source = data.rfind(data[pos:pos+length], 0, pos+length-1)
            if source < 0:
                break
            distance = pos - source
            while length < limit and data[pos+length] == data[source+length]:
                length += 1

            # Within each equal-price gamma range only the longest match
            # can win. Dropping the first byte of an encoded suffix never
            # increases its price (the cheapest two-byte copy costs 9 bits).
            width = distance_width(distance)
            size = length
            while size > longest:
                power = (size - 1).bit_length() - 1
                price = 4 + width + 2 * power + cost[pos + size]
                if price < cost[pos]:
                    cost[pos] = price
                    choices[pos] = distance, size
                size = 1 << power
            longest = length

    # Insert each fresh control byte immediately before its first bit is
    # needed. The loader can then read whole literal and offset bytes intact.
    stream = bytearray()
    slot = mask = 0

    def bits(value, count):
        nonlocal slot, mask
        for shift in reversed(range(count)):
            if not mask:
                slot = len(stream)
                stream.append(0)
                mask = 128
            if value >> shift & 1:
                stream[slot] |= mask
            mask >>= 1

    pos = 0
    while pos < n:
        distance, length = choices[pos]
        delta = distance - 1
        if not distance:
            bits(0, 1)
            stream.append(data[pos])
        else:
            width = distance_width(distance)
            if width == 5:
                bits(0b100, 3)
                bits(delta, 5)
            elif width == 8:
                bits(0b101, 3)
                stream.append(delta)
            elif width == 11:
                bits(0b110, 3)
                bits(delta >> 8, 3)
                stream.append(delta & 255)
            else:
                bits(0b111, 3)
                stream.extend(delta.to_bytes(2, "big"))
            code = length - 1
            for shift in reversed(range(code.bit_length() - 1)):
                bits((code >> shift) & 1, 2)  # zero then one more data bit
            bits(1, 1)
        pos += length
    bits(0b111, 3)
    stream.append(255)  # impossible high byte of a distance in fixed RAM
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
        subprocess.run(["ca65", "-D", f"PCM_BANK={PCM_BANK}", "-I", out, "--bin-include-dir", out,
                        HERE / (name + ".s"), "-o", obj], cwd=out, check=True)
        return obj

    objects = [assemble(n) for n in ("main", "input", "audio", "pcm", "video")]
    subprocess.run(["ld65", "-C", HERE / "game.cfg", "-o", "game.bin", "-Ln", "game.lbl",
                    "-m", "game.map", *objects, "core.o"], cwd=out, check=True)
    game = (out / "game.bin").read_bytes()
    pcm = (out / "pcm.bin").read_bytes()
    if not 0 < len(pcm) <= 8192 or len(pcm) % 256:
        raise ValueError("Expected whole PCM pages fitting in one RAM bank")
    packed = pack(graphics) + pack(pcm) + pack(game)
    if len(packed) > PAYLOAD_LIMIT:
        excess = len(packed) - PAYLOAD_LIMIT
        raise ValueError(f"Packed data exceeds the X16 load window by {excess} bytes")
    (out / "payload.bin").write_bytes(packed)
    (out / "payload.inc").write_text(f"PACKED_PAGES = {(len(packed) + 255) // 256}\n"
                                     f"PCM_PAGES = {len(pcm) // 256}\n"
                                     f"VIDEO_PAGES = {len(graphics) // 256}\n")
    release = out / "release"
    release.mkdir(exist_ok=True)
    prg = release / "DKONG.PRG"
    subprocess.run(["ld65", "-C", HERE / "boot.cfg", "-o", prg, "-Ln", "boot.lbl",
                    "-m", "boot.map", assemble("boot")], cwd=out, check=True)
    print(f"{prg} ({prg.stat().st_size} bytes, {len(game)} resident + "
          f"{len(pcm)} banked PCM + {len(graphics)} VRAM)",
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
