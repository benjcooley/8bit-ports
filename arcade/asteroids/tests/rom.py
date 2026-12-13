"""Check the local rev 4 board set and round-trip the 6502 image."""
import argparse
from pathlib import Path
import subprocess
from zipfile import ZipFile
from zlib import crc32

HERE = Path(__file__).resolve().parents[1]
ROOT = HERE.parents[2]
BUILD = ROOT / "build/asteroids"
TOOLS = ROOT / "compiler/target/release"
ARCHIVE = Path.home() / "Downloads/asteroid.zip"

# CPU sockets are listed in ascending address order. NP3 belongs to the
# vector bus and C8 is a timing PROM. Neither is a 6502 instruction stream.
CHIPS = (
    ("035145-04e.ef2", 2048, 0xb503eaf7),
    ("035144-04e.h2", 2048, 0x25233192),
    ("035143-02.j2", 2048, 0x312caa02),
    ("035127-02.np3", 2048, 0x8b71fd9e),
    ("034602-01.c8",  256, 0x97953db8),
)


def images(path=ARCHIVE):
    with ZipFile(path) as archive:
        chips = []
        for name, length, check in CHIPS:
            info = archive.getinfo(name)
            if info.file_size != length or info.CRC != check:
                raise ValueError(f"Expected rev 4 {name}, {length} bytes, CRC32 {check:08x}")
            data = archive.read(info)
            if crc32(data) != check:
                raise ValueError(f"Corrupt chip {name}")
            chips.append(data)
    return b"".join(chips[:3]), chips[3]


ROUTINES = {
    0x6800: "power_on", 0x680c: "wait_for_tick", 0x6885: "cabinet_state",
    0x69f0: "test_collisions", 0x6a9d: "copy_fragment", 0x6ad3: "reflect_outline",
    0x6b0f: "resolve_contact", 0x6b93: "update_saucer", 0x6cd7: "fire_player_shot",
    0x6e74: "hyperspace", 0x6ed8: "initialize_players", 0x6efa: "mute_outputs",
    0x6f57: "move_and_draw", 0x703f: "update_ship", 0x7086: "ship_controls",
    0x7125: "limit_ship_velocity", 0x7139: "check_spawn", 0x7168: "launch_wave",
    0x71e8: "center_ship", 0x7203: "rock_velocity", 0x7233: "rock_speed",
    0x724f: "display_score", 0x72fe: "draw_object", 0x7397: "add_score",
    0x745a: "free_rock_slot", 0x750b: "ship_outline", 0x7555: "sound_tick",
    0x75ec: "break_rock", 0x76f0: "aim_angle",
    0x77b5: "asteroid_random", 0x77d2: "cosine",
    0x77d5: "sine", 0x7b65: "nmi", 0x7bd1: "draw_digit",
    0x7c1c: "beam_position", 0x7cf3: "reset", 0x7d45: "append_word",
}

NOTES = {
    0x681a: "Flip the display page before writing the other list.",
    0x6976: "Wait for all four player shots before ending the game.",
    0x6a77: "Axis limits precede a diagonal cut across the corners.",
    0x6ead: "Use the fifth draw for the vertical destination.",
    0x70a0: "Change velocity only on even ticks.",
    0x71ad: "Carry selects which axis begins at the seam.",
    0x7397: "Packed decimal in units of ten points.",
    0x7532: "Look up a first-quadrant outline in the vector chip.",
    0x7659: "BCD score increments in ascending order of rock size.",
    0x76ed: "LDY #0 sets Z. Always branch here, skip the unused byte at $76ef.",
    0x7b77: "Every fourth interrupt releases the main loop.",
    0x7ffa: "NMI, reset and IRQ vectors at the top of the mirrored bus.",
}


def listings(path):
    program, _ = images(path)
    BUILD.mkdir(parents=True, exist_ok=True)
    binary = BUILD / "program.bin"
    binary.write_bytes(program)
    options = ["--target", "6502", "--origin", "0x6800", "--data", "0x76ef:1"]
    for address, name in ROUTINES.items():
        options.extend(["--label", f"{address:#x}={name}"])
    for address, note in NOTES.items():
        options.extend(["--comment", f"{address:#x}={note}"])
    for suffix in ("_raw", ""):
        listing = HERE / f"asteroids_arcade{suffix}.asm"
        rebuilt = BUILD / f"roundtrip{suffix}.bin"
        mode = ["--raw"] if suffix else ["--functions", HERE / "asteroids_arcade.functions.tsv"]
        subprocess.run([TOOLS / "da8b", *options, *mode, binary, "-o", listing], check=True)
        subprocess.run([TOOLS / "as8b", listing, "-o", rebuilt], check=True)
        if rebuilt.read_bytes() != program:
            raise ValueError(f"Reassembled CPU image differs for {listing}")
    print("All five chips verified, both 6,144-byte program listings round-trip")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    listings(parser.parse_args().archive)
