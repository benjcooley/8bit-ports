"""Verify the 8080 shooter set and round-trip both local assembly listings."""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import subprocess
from zipfile import ZipFile

HERE = Path(__file__).resolve().parents[1]
ROOT = HERE.parents[2]
BUILD = ROOT / "build/space-invaders"
TOOLS = ROOT / "compiler/target/release"
ARCHIVE = Path.home() / "Downloads/invaders.zip"
SOCKETS = (("h", 0x734f5ad8), ("g", 0x6bfaca4a), ("f", 0x0ccead96), ("e", 0x14e538b0))
DIGEST = "7446e0994117596de5206519e693f8875ff3455e0be121d5cb975c3bcc224c4e"


def image(path=ARCHIVE):
    parts = []
    with ZipFile(path) as archive:
        for socket, check in SOCKETS:
            matches = [info for info in archive.infolist()
                       if info.file_size == 2048 and info.CRC == check]
            if len(matches) != 1:
                raise ValueError(f"Expected one 2 KiB invaders.{socket} chip in {path}. "
                                 "Use the 8080 arcade set. spaceinv.zip is the pinball set.")
            parts.append(archive.read(matches[0]))
    program = b"".join(parts)
    if sha256(program).hexdigest() != DIGEST:
        raise ValueError("Unexpected 8080 program revision")
    return program


# The dispatch loop pushes $026f as a synthetic return before jumping
# through the handler pointers copied from the object templates at $1b00.
LABELS = {
    0x0000: "reset_vector", 0x0008: "mid_screen", 0x0010: "end_screen",
    0x0082: "restore_interrupt", 0x0100: "draw_alien", 0x0141: "select_alien",
    0x017a: "alien_position", 0x01a1: "next_sweep", 0x01c0: "fill_rack",
    0x01d9: "move_rack", 0x01e4: "restore_templates", 0x0248: "dispatch_objects",
    0x026f: "next_object", 0x033b: "live_player", 0x0381: "move_right",
    0x038e: "move_left", 0x1400: "paint_shifted", 0x1424: "erase_columns",
    0x1439: "paint_columns", 0x1452: "erase_shifted", 0x1474: "set_shift",
    0x17c0: "read_controls", 0x17cd: "check_tilt", 0x18d4: "cold_start",
    0x1947: "display_credits", 0x1956: "initialize_display", 0x1a06: "check_half",
    0x1a32: "copy_block", 0x1a47: "screen_address", 0x1a5c: "clear_bitmap",
}
HANDLERS = ("update_player", "player_shot", "rolling_shot", "plunger_shot", "squiggly_or_saucer")
NOTES = {
    0x0037: "Adjust the credit count to packed decimal on coin release.",
    0x0155: "The 55 slots run from the bottom row upwards.",
    0x0183: "Subtract eleven slots per row and advance sixteen pixels.",
    0x026e: "Indirect dispatch. The handler pops its object pointer.",
    0x0368: "Right takes priority when both direction bits are set.",
    0x1408: "Write each column to the external shift register.",
    0x1a47: "H contains horizontal position. L counts pixels from the bottom.",
}


def shared_opcodes(listing):
    # The toolchain can reassemble the common instruction encodings in
    # Z80 notation. Reject every opcode whose 8080 length or meaning
    # diverges. Do not scan operands or graphics for these byte values.
    different = {0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38, 0xcb, 0xd9, 0xdd, 0xed, 0xfd}
    for line in listing.splitlines():
        match = re.search(r"; \$([0-9a-f]{4})  ([0-9a-f]{2})(?: |$)", line)
        if match and int(match[2], 16) in different:
            raise ValueError(f"Unexpected opcode on decoded 8080 path at ${match[1]}")
        if " stopped:" in line:
            raise ValueError(line)


def listings(path):
    program = image(path)
    BUILD.mkdir(parents=True, exist_ok=True)
    binary = BUILD / "invaders.bin"
    binary.write_bytes(program)
    labels = dict(LABELS)
    for index, name in enumerate(HANDLERS):
        pointer = 0x1b13 + index * 16
        labels[int.from_bytes(program[pointer:pointer+2], "little")] = name
    options = ["--target", "z80", "--data", "0x1a93:0x56d", "--data", "0x1a11:33"]
    for address, name in labels.items():
        options.extend(["--label", f"{address:#x}={name}"])
    for address, note in NOTES.items():
        options.extend(["--comment", f"{address:#x}={note}"])
    for suffix in ("_raw", ""):
        listing = HERE / f"space_invaders_arcade{suffix}.asm"
        rebuilt = BUILD / f"roundtrip{suffix}.bin"
        mode = ["--raw"] if suffix else ["--functions", HERE / "space_invaders_arcade.functions.tsv"]
        subprocess.run([TOOLS / "da8b", *options, *mode, binary, "-o", listing], check=True)
        text = listing.read_text()
        shared_opcodes(text)
        header, body = text.split("\n", 1)
        listing.write_text(header + "\n; Board CPU: Intel 8080. Using Z80 notation for as8b.\n" + body)
        subprocess.run([TOOLS / "as8b", listing, "-o", rebuilt], check=True)
        if rebuilt.read_bytes() != program:
            raise ValueError(f"Reassembled image differs for {listing}")
    print("Four chips verified. Both listings reassembled to the original 8192 bytes.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    listings(parser.parse_args().archive)
