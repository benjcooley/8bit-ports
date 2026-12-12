#!/usr/bin/env python3
"""Compare named tables in linked cc8b images with the verified arcade program."""
import argparse
import json
from pathlib import Path
import struct
from zipfile import BadZipFile

from generate_texts import extract
from verified_reference import packed_directions, verified_program_bytes


def reference_tables(full_directions=False):
    """Derive the expected bytes without reading any translated C initializers."""
    rom = verified_program_bytes()

    # Each 42-byte speed record has seven high-word-first 32-bit masks
    # followed by seven ordinary little-endian 16-bit phase timestamps.
    speeds = bytearray()
    for base in range(0x330F, 0x3435, 42):
        for pos in range(base, base + 28, 4):
            speeds.extend(rom[pos + 2:pos + 4] + rom[pos:pos + 2])
        speeds.extend(rom[base + 28:base + 42])

    # Keep the original message numbers, including three non-text entries.
    # The draw and erase routines can sample bytes beyond the next record.
    offsets = [0xFFFF] * 55
    messages = bytearray()
    _, records = extract()
    for record in records:
        offsets[record["index"]] = len(messages)
        messages.extend(rom[record["address"]:record["end"]])

    # The six voice starts and two F0 loop operands are absolute addresses
    # in the arcade program and offsets into the same stream on both ports.
    music_base = 0x3BD4
    music = bytearray(rom[music_base:0x3CE0])

    def music_offset(pos):
        pointer, = struct.unpack_from("<H", rom, pos)
        return struct.pack("<H", pointer - music_base)

    for pos in (0x3C56, 0x3CDC):
        index = pos - music_base
        music[index:index + 2] = music_offset(pos)

    return {
        "arcade_steps": rom[0x32FF:0x3307],
        "arcade_score_awards": rom[0x2B17:0x2B33],
        "arcade_speed_profiles": bytes(speeds),
        "arcade_difficulty_profiles": rom[0x0796:0x0814],
        "arcade_release_profiles": rom[0x0843:0x084F],
        "arcade_elroy_profiles": rom[0x084F:0x0861],
        "arcade_frightened_profiles": rom[0x0861:0x0873],
        "arcade_starvation_profiles": rom[0x0873:0x0879],
        "arcade_maze_stream": rom[0x3435:0x35B2],
        "arcade_pellet_deltas": rom[0x35B5:0x36A5],
        "arcade_frightened_directions": packed_directions(full_directions),
        "arcade_fruit_profiles": rom[0x0EFD:0x0F3C],
        "arcade_message_offsets": struct.pack("<55H", *offsets),
        "arcade_message_data": bytes(messages),
        "arcade_level_selectors": rom[0x0068:0x008D],
        "arcade_fruit_icons": rom[0x3B08:0x3B30],
        "arcade_bonus_thresholds": rom[0x2728:0x272C],
        "arcade_effect_data": rom[0x3B30:0x3BC8],
        "arcade_music_data": bytes(music),
        "arcade_music_start": b"".join(music_offset(i) for i in range(0x3BC8, music_base, 2)),
    }


def table_addresses(path, tables):
    addresses = {}
    for line in path.read_text().splitlines():
        if not line.startswith("al "):
            continue
        _, address, symbol = line.split()
        name = symbol.lstrip(".")
        if name in tables:
            if name in addresses:
                raise ValueError(f"duplicate symbol {name}")
            addresses[name] = int(address, 16)
    missing = tables.keys() - addresses.keys()
    if missing:
        raise ValueError("missing symbols: " + ", ".join(sorted(missing)))
    return addresses


def check_image(path, tables):
    image = path.read_bytes()
    meta = json.loads(path.with_suffix(".json").read_text())
    addresses = table_addresses(path.with_suffix(".lbl"), tables)
    target = meta["target"]
    if target not in ("z80", "nmos6502"):
        raise ValueError(f"unsupported target {target!r}")
    origin = meta["rom_origin"]
    start = meta["rodata_origin"]
    end = start + meta["rodata_bytes"]
    if (len(image) != meta["rom_bytes"] or start != origin + meta["code_bytes"]
            or end != origin + len(image) or not 0 <= origin <= start <= end <= 0x10000):
        raise ValueError("inconsistent ROM, code or read-only data bounds")

    # Sort by linked address so that reordering is fine, but a renamed,
    # missing, overlapping or padded table cannot hide unchecked data.
    cursor = start
    for name, address in sorted(addresses.items(), key=lambda item: item[1]):
        expected = tables[name]
        if address != cursor or address + len(expected) > end:
            raise ValueError(f"{name} at ${address:04x}, expected ${cursor:04x} "
                             f"and {len(expected)} bytes before ${end:04x}")
        offset = address - origin
        actual = image[offset:offset + len(expected)]
        if actual != expected:
            i = next(i for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
            raise ValueError(f"{name}[{i}] at ${address + i:04x}: "
                             f"got ${actual[i]:02x}, expected ${expected[i]:02x}")
        cursor += len(expected)

    # The 6502 linker places compiler-generated switch tables after the
    # last named object. Their addresses are specific to each linked image.
    dispatch = 320 if target == "nmos6502" else 0
    if end - cursor != dispatch:
        raise ValueError(f"{end - cursor} trailing read-only bytes, expected {dispatch}")
    print(f"{path} ({target}): {len(tables)} tables, {cursor - start} bytes match "
          f"the verified program, {dispatch} compiler dispatch bytes excluded")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--full-directions", action="store_true",
                        help="expect images compiled with -DARCADE_FULL_DIRECTIONS=1")
    parser.add_argument("images", metavar="IMAGE.bin", type=Path, nargs="+",
                        help="linked image with adjacent .json and .lbl files")
    args = parser.parse_args()
    try:
        tables = reference_tables(args.full_directions)
    except (OSError, ValueError, BadZipFile) as exc:
        parser.error(str(exc))
    for path in args.images:
        try:
            check_image(path, tables)
        except (OSError, ValueError, KeyError, TypeError) as exc:
            parser.error(f"{path}: {exc}")


if __name__ == "__main__":
    main()
