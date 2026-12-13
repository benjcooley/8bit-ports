"""Compare Galaga C with supplied chip programs and replay the linked cc8b targets."""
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
# Main CPU banks at $0000, $1000, $2000 and $3000, in address order.
BANKS = (0xAB036C9F, 0xD9232240, 0x753CE503, 0x499FCC76)
SHA256 = "2992f023a015ccbf6e711ed6cfd0efa712e71d30b3fb267ed0c6ce4be0dc7460"


def main_image(path):
    """Accept the local four-bank ZIP or an already assembled flat image."""
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as archive:
            members = {m.CRC: m for m in archive.infolist() if m.file_size == 4096}
            for crc in BANKS:
                if crc not in members:
                    raise ValueError(f"{path}: missing 4096-byte bank {crc:08x}")
            image = b"".join(archive.read(members[crc]) for crc in BANKS)
    else:
        image = path.read_bytes()
    if hashlib.sha256(image).hexdigest() != SHA256:
        raise ValueError(f"{path}: unexpected main CPU image")
    return image


# Export only the public interface. Keep static helpers on cc8b's private ABI.
ROOTS = ("galaga_step_screen", "galaga_clear_screen", "galaga_draw_message",
         "galaga_credit_task", "galaga_init_scores", "galaga_flash_players",
         "galaga_start_prompt", "galaga_begin_game", "galaga_finish_start",
         "galaga_announce_stage", "galaga_begin_badges", "galaga_step_badges",
         "galaga_tick_timers", "galaga_spawn_fighter", "galaga_move_fighter",
         "galaga_fire", "galaga_move_shots", "galaga_reset", "galaga_frame",
         "galaga_formation", "galaga_seed_enemies", "galaga_first_wave",
         "galaga_launch_tick", "galaga_move_flights", "galaga_shot_contacts",
         "galaga_collect_points", "galaga_latch_bounds", "galaga_formation_step")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--native", action="store_true")
    parser.add_argument("--mapped-video", action="store_true",
                        help="redirect tile and color writes to a separate 2 KiB video region")
    parser.add_argument("--debug-contracts", action="store_true")
    parser.add_argument("--unoptimized", action="store_true")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    args = parser.parse_args()
    if not args.native and (args.debug_contracts or args.unoptimized or args.mapped_video):
        parser.error("native compiler options require --native")
    image = main_image(args.rom)
    if args.rom.suffix.lower() == ".zip":
        with zipfile.ZipFile(args.rom) as archive:
            for member in archive.infolist():
                if member.CRC == 0xbb5caae3 and member.file_size == 4096:
                    sub = archive.read(member)
                    if hashlib.sha256(sub).hexdigest() != "a0b63c7983009606a19b7c2e48697a0f48669f977a1a6c21d5ae86f9d96b2620":
                        raise ValueError("Unexpected secondary CPU bank")
                    image += sub
                    break
    if len(image) == 16384:
        print("Main image only. Secondary CPU tests skipped.", flush=True)
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        host = [args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I", ROOT / "compiler/include"]
        recorder = temp / "recorder"
        subprocess.run([*host, HERE / "test_video.c", "-o", recorder], check=True)
        subprocess.run([recorder], check=True)
        pilot = temp / "pilot"
        subprocess.run([*host, HERE / "test_pilot.c", "-o", pilot], check=True)
        oracle = temp / "oracle"
        subprocess.run([*host, HERE / "test_rom.c", "-o", oracle], check=True)
        cases = temp / "cases"
        with cases.open("wb") as out:
            subprocess.run([oracle], input=image, stdout=out if args.native else subprocess.DEVNULL,
                           check=True)
            subprocess.run([pilot], input=image, stdout=out if args.native else subprocess.DEVNULL,
                           check=True)

        def record(name, banks):
            exe = temp / name
            subprocess.run([*host, HERE / f"test_{name}.c", "-o", exe], check=True)
            with (temp / f"{name}.cases").open("wb") as out:
                subprocess.run([exe], input=banks, stdout=out if args.native else subprocess.DEVNULL,
                               check=True)

        record("launch", image[:16384])
        record("formation", image[:16384])
        record("attacks", image[:16384])
        record("session", image[:16384])
        if len(image) > 16384:
            record("flight", image[16384:])
            record("bombs", image)
        if not args.native:
            return
        runner = temp / "native"
        rustc = "rustc"
        if shutil.which("rustup"):
            selected = subprocess.run(["rustup", "which", "rustc"], capture_output=True, text=True)
            if selected.returncode == 0:
                rustc = selected.stdout.strip()
        subprocess.run([rustc, "--edition=2021", "-O", HERE / "native.rs",
                        "-o", runner], check=True)
        options = ["-O0" if args.unoptimized else "-O1"]
        video = []
        if args.mapped_video:
            # Move both planes away from the board addresses and the relocated table.
            base = 0xf400 if args.unoptimized else 0xa000
            options.extend([f"-DEB_HW_TILE_BASE={base}", f"-DEB_HW_COLOR_BASE={base + 1024}"])
            video.append(str(base))
        if args.debug_contracts:
            options.append("--debug-contracts")
        for root in ROOTS:
            options.extend(["--entry", root])
        for cpu in ("z80", "6502"):
            binary = temp / f"{cpu}.bin"
            subprocess.run([args.cc8b, "--whole-program", "--target", cpu, "--link", *options,
                            HERE.parent / "galaga_arcade.c", "-o", binary], check=True)
            layout = json.loads(binary.with_suffix(".json").read_text())
            if layout["initialized_ram_bytes"]:
                raise ValueError("Unexpected RAM initializer")
            with cases.open("rb") as data:
                subprocess.run([runner, cpu, binary, str(layout["rom_origin"]),
                                str(layout["ram_origin"]), str(layout["ram_bytes"]), *video],
                               stdin=data, check=True)


if __name__ == "__main__":
    main()
