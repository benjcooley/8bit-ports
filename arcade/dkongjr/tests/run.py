"""Compare the C and optional linked routines with verified local program bytes."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import shutil
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]

# The CPU sees the chip halves/quarters in board address order. Ignore ZIP
# member names and unrelated graphics and sound files.
BANKS = (
    (0xDEA28158, "08baf84ae6f9b40a2c743fe1d8c158c74a40e95a", (0x0000, 0x3000)),
    (0x6FB5FAF6, "ce1cfde71a9e2a8b5896a6301d386f72869a1d2e", (0x2000, 0x4800, 0x1000, 0x5800)),
    (0xD042B6A8, "57ac237d273496b44220b4437118115ef11dbd9f", (0x4000, 0x2800, 0x5000, 0x1800)),
)


def program(path):
    image = bytearray(0x6000)
    with zipfile.ZipFile(path) as archive:
        members = {item.CRC: item for item in archive.infolist() if item.file_size == 8192}
        for crc, digest, offsets in BANKS:
            if crc not in members:
                raise ValueError(f"Missing 8 KiB program chip {crc:08x}")
            data = archive.read(members[crc])
            if hashlib.sha1(data).hexdigest() != digest:
                raise ValueError(f"Wrong program chip for {crc:08x}")
            size = len(data) // len(offsets)
            for index, offset in enumerate(offsets):
                image[offset:offset + size] = data[index * size:(index + 1) * size]
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, help="path to dkongjr.zip")
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--native", action="store_true", help="execute linked Z80 and 6502 code")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    parser.add_argument("--listings", action="store_true", help="round-trip both local listings")
    args = parser.parse_args()
    image = program(args.rom)
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        if args.listings:
            for name in ("dkongjr_arcade.raw.asm", "dkongjr_arcade.asm"):
                binary = temp / "listing.bin"
                subprocess.run([args.cc8b.with_name("as8b"), HERE.parent / name,
                                "-o", binary], check=True)
                if binary.read_bytes() != image:
                    raise ValueError(f"{name} differs from mapped CPU program")
                print(f"{name} matches all {len(image)} program bytes", flush=True)
        hardware = temp / "test_hw"
        subprocess.run([args.cc, "-I", ROOT / "compiler/include", "-std=c99",
                        "-O2", "-Wall", "-Wextra", "-Werror", HERE / "test_hw.c",
                        "-o", hardware], check=True)
        subprocess.run([hardware], check=True)
        exe = temp / "test_rom"
        subprocess.run([args.cc, "-I", ROOT / "compiler/include", "-std=c99",
                        "-O2", "-Wall", "-Wextra", "-Werror", HERE / "test_rom.c",
                        "-o", exe], check=True)
        if not args.native:
            subprocess.run([exe], input=image, check=True)
            return
        program_path = temp / "program.bin"
        program_path.write_bytes(image)
        traces = temp / "traces"
        with traces.open("wb") as output:
            subprocess.run([exe, "--snapshots"], input=image, stdout=output, check=True)
        runner = temp / "native"
        rustc = "rustc"
        if shutil.which("rustup"):
            compiler = subprocess.run(["rustup", "which", "rustc"], capture_output=True, text=True)
            if not compiler.returncode:
                rustc = compiler.stdout.strip()
        subprocess.run([rustc, "--edition=2021", "-O", HERE / "native.rs",
                        "-o", runner], check=True)
        for cpu in ("z80", "6502"):
            variants = [("-O1", []), ("-O0", [])]
            if cpu == "6502":
                variants.append(("-O1", ["-DDKJR_PLAYER_IN_RAM", "--debug-contracts"]))
            for mode, flags in variants:
                suffix = "-ram" if flags else ""
                binary = temp / f"{cpu}{mode}{suffix}.bin"
                subprocess.run([args.cc8b, "--whole-program", "--target", cpu,
                                "--link", mode, *flags, HERE.parent / "dkongjr_arcade.c",
                                "-o", binary], check=True)
                layout = json.loads(binary.with_suffix(".json").read_text())
                if cpu == "6502" and layout["zero_page_bss_bytes"] != (0 if flags else 30):
                    raise ValueError("Player storage differs from requested build")
                print(cpu, mode, suffix, {key: layout[key] for key in
                    ("code_bytes", "rodata_bytes", "bss_bytes", "zero_page_bytes")}, flush=True)
                if layout["initialized_ram_bytes"]:
                    raise ValueError("Unexpected RAM initializer")
                with traces.open("rb") as source:
                    subprocess.run([runner, cpu, binary, str(layout["rom_origin"]),
                                    str(layout["ram_origin"]), str(layout["ram_bytes"]),
                                    *([program_path] if cpu == "z80" and mode == "-O1" else [])],
                                   stdin=source, check=True)


if __name__ == "__main__":
    main()
