"""Create private listings next to the source using the verified local chips."""
import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from capstone import Cs, CS_ARCH_M68K, CS_MODE_BIG_ENDIAN, CS_MODE_M68K_000

from music import DIGEST as MUSIC_DIGEST
from run import CORE, ROOT, main_image

TOOLS = ROOT / "compiler/target/release"
# Keep the PC-relative switch mask table at $3a114 out of the instruction stream.
RANGES = ((0x3a000, 0x3a114), (0x3a11c, 0x3a1ce), (0x3a318, 0x3a378),
          (0x3a3c4, 0x3a510), (0x3a768, 0x3a816), (0x3a902, 0x3a91e))
NOTES = {
    0x141ea: "Coin ratios, two bytes per setting",
    0x3a000: "Reset and service mode check",
    0x3a030: "Two DIP selectors set the four coin ratios",
    0x3a078: "Interrupt entry. Choose the active pressure pads.",
    0x3a0f2: "Scan all four coin switches",
    0x3a114: "Four switch masks, indexed in reverse",
    0x3a11c: "Early exit after pad and coin sampling",
    0x3a160: "Publish one sound word. Empty slots hold $ffff.",
    0x3a19e: "Wake sleeping tasks",
    0x3a318: "Apply a ratio to paired slots",
    0x3a330: "Count a pulse on release unless the switch timed out",
    0x3a3c4: "First pad, player one",
    0x3a3d4: "First pad, player two",
    0x3a46a: "Second pad, player one",
    0x3a47a: "Second pad, player two",
    0x3a768: "Start audio",
    0x3a796: "Queue three startup commands",
    0x3a7f0: "Append a sound command unconditionally",
    0x3a902: "Fill sixteen words",
}


def cabinet(image):
    # da8b has no 68000 assembler yet. Preserve every byte in dc.b lines
    # and put decoded instructions beside their exact encodings.
    decoder = Cs(CS_ARCH_M68K, CS_MODE_BIG_ENDIAN | CS_MODE_M68K_000)
    instructions = {}
    for start, end in RANGES:
        cursor = start
        for ins in decoder.disasm(image[start:end], start):
            if ins.address != cursor or cursor & 1 or ins.mnemonic.startswith("dc."):
                raise ValueError(f"Unexpected instruction boundary at {cursor:#x}")
            instructions[cursor] = (ins.size, f"{ins.mnemonic} {ins.op_str}".rstrip())
            cursor += ins.size
        if cursor != end:
            raise ValueError(f"Stopped early at {cursor:#x}")
    if set(NOTES) - {0x141ea, 0x3a114} - instructions.keys():
        raise ValueError("Annotation is outside the verified instructions")

    for raw in (True, False):
        lines = ["; CPU: 68000", "    org $000000"]
        pc = 0
        boundaries = iter(sorted({s for s, _ in RANGES} | {0x141ea, len(image)}))
        boundary = next(boundaries)
        while pc < len(image):
            if pc == boundary:
                boundary = next(boundaries)
            if not raw and pc in NOTES:
                lines.append(f"\n; {NOTES[pc]}")
            size, text = instructions.get(pc, (min(16, boundary - pc), ""))
            values = ",".join(f"${x:02x}" for x in image[pc:pc + size])
            lines.append(f"    dc.b {values}  ; ${pc:06x} {text}".rstrip())
            pc += size
        listing = CORE.with_suffix(".raw.asm" if raw else ".asm")
        listing.write_text("\n".join(lines) + "\n")
        restored = bytes(int(x[1:], 16) for line in listing.read_text().splitlines()
                         if line.startswith("    dc.b ") for x in line.split()[1].split(","))
        if restored != image:
            raise ValueError("Listing lost bytes")
    print(f"68000: {len(instructions)} instructions decoded, {len(image)} bytes preserved")


def music(archive):
    with ZipFile(archive) as z:
        chip = z.read("sf-02.bin")
    if sha256(chip).hexdigest() != MUSIC_DIGEST:
        raise ValueError("Unexpected music program")
    with TemporaryDirectory() as directory:
        program = Path(directory) / "music.bin"
        rebuilt = Path(directory) / "assembled.bin"
        program.write_bytes(chip)
        for raw in (True, False):
            path = CORE.with_suffix(".music.raw.asm" if raw else ".music.asm")
            options = ["--raw"] if raw else []
            subprocess.run([TOOLS / "da8b", "--target", "z80", *options,
                            "--entry", "0", "--entry", "0x38", "--entry", "0x66",
                            "--label", "0x70=music_reset", "--label", "0x19d=poll_latch",
                            "--data", "0x1b4:0x7e4c", program, "-o", path], check=True)
            subprocess.run([TOOLS / "as8b", path, "-o", rebuilt], check=True)
            if rebuilt.read_bytes() != chip:
                raise ValueError(f"Music round trip failed for {path.name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    cabinet(main_image(args.archive))
    music(args.archive)
