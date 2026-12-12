"""Test-only Pac-Man program loader. See REFERENCE_PROVENANCE.md."""
from pathlib import Path
import hashlib
import os
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[4]

PROGRAM_BANKS = (
    (0x0000, "c1e6ab10", "e87e059c5be45753f7e9f33dff851f16d6751181"),
    (0x1000, "1a6fb2d4", "674d3a7f00d8be5e38b1fdc208ebef5a92d38329"),
    (0x2000, "bcdd1beb", "8e47e8c2c4d6117d174cdac150392042d3e0a881"),
    (0x3000, "817d94e3", "d4a70d56bb01d27d094d73db8667ffb00ca69cb9"),
)


def _read_program(path):
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as archive:
            # ZIP order and file names vary. Only read the four expected
            # banks, then use the same full-bank checks as a flat image.
            members = {(item.CRC, item.file_size): item for item in archive.infolist()
                       if not item.is_dir()}
            image = bytearray(0x4000)
            for address, crc, _ in PROGRAM_BANKS:
                member = members.get((int(crc, 16), 0x1000))
                if member is None:
                    raise ValueError(f"{path}: missing 4096-byte bank {crc} at ${address:04x}")
                image[address:address + 0x1000] = archive.read(member)
            return bytes(image)
    return path.read_bytes()


def verified_program_bytes():
    """An explicit input is authoritative. Never hide a failed check by falling back."""
    if "PACMAN_ROM" in os.environ:
        # Use the same base path from Rust, Python and game-local Make targets.
        path = ROOT / Path(os.environ["PACMAN_ROM"]).expanduser()
    else:
        candidates = (Path.home() / "Downloads/pacman.zip",
                      ROOT / "build/rom-analysis/pacman_arcade.bin")
        path = next((candidate for candidate in candidates if candidate.exists()), None)
    if path is None:
        raise FileNotFoundError(
            "Pac-Man program unavailable. Set PACMAN_ROM to a local ZIP or 16 KiB "
            "program image, or provide ~/Downloads/pacman.zip or "
            "build/rom-analysis/pacman_arcade.bin.")
    image = _read_program(path)
    if len(image) != 0x4000:
        raise ValueError(f"{path}: expected 16384 program bytes, got {len(image)}")
    for address, crc, sha1 in PROGRAM_BANKS:
        bank = image[address:address + 0x1000]
        if f"{zlib.crc32(bank):08x}" != crc or hashlib.sha1(bank).hexdigest() != sha1:
            raise ValueError(f"{path}: program bank CRC32 or SHA1 mismatch at ${address:04x}")
    return image


def reference_image(ranges):
    """Validate every bank before copying the selected ranges into a zeroed image."""
    program = verified_program_bytes()
    image = bytearray(len(program))
    for begin, end in ranges:
        if not 0 <= begin <= end <= len(image):
            raise ValueError(f"invalid program range {begin:#x}..{end:#x}")
        image[begin:end] = program[begin:end]
    return image


def verified_rng_bytes():
    return verified_program_bytes()[:0x2000]


def packed_directions(full_directions=False):
    """Pack the verified bytes consumed by $2929, low pair first."""
    source = verified_rng_bytes()
    if not full_directions:
        # Store each of the first 1,024 draws by the new word's low ten
        # bits. Reading the first 1,024 program bytes instead is incorrect.
        slots = [None] * 1024
        state = 0
        for _ in range(len(slots)):
            state = (5 * state + 1) & 0x1FFF
            slot = state & 0x3FF
            if slots[slot] is not None:
                raise ValueError(f"direction slot {slot} was visited twice")
            slots[slot] = source[state]
        source = slots
    return bytes(sum((source[start + bit] & 3) << (bit * 2) for bit in range(4))
                 for start in range(0, len(source), 4))


if __name__ == "__main__":
    for mode in ("compact", "full"):
        packed = packed_directions(full_directions=mode == "full")
        print(mode, "direction data:", len(packed), "bytes, SHA256", hashlib.sha256(packed).hexdigest())
    print("Four complete 4 KiB program banks match independent MAME CRC32 and SHA1.")
