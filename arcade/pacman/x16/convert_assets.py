#!/usr/bin/env python3
"""Convert the game's original ROM art into VERA-native, loadable files.

The 32 four-color lookup palettes occupy two four-color groups in each of
VERA's 16 palette banks. Duplicate art selects the lower or upper group.
Tile copies with an opaque black background let layer 1 hide sprites under
the top and bottom HUD rows. Sprites also need variants for palettes whose
second or third source pixel is transparent, regardless of its color index.
No graphics ROM or converted artwork remains in the CPU address space.
"""

import argparse
import json
from pathlib import Path
import re
import struct

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parent / "pacman_arcade.c"
TILES = 0x00000
SPRITES = 0x08000
MAP0 = 0x14000
MAP1 = 0x15000
PALETTE = 0x1FA00
SPRITE_MASKS = (0, 4, 8)


def read_assets(source=SOURCE):
    text = Path(source).read_text()
    result = {}
    for name, length in (("tiles", 4096), ("sprites", 4096),
                         ("palette", 256), ("hwcolors", 32)):
        match = re.search(r"asset_" + name + r"\[\d+\]\s*=\s*\{([^}]+)", text)
        if not match:
            raise ValueError(f"missing original asset_{name} array")
        values = bytes(int(n, 0) for n in re.findall(r"0x[\da-fA-F]+|\d+", match[1]))
        if len(values) != length:
            raise ValueError(f"asset_{name}: expected {length} bytes, got {len(values)}")
        result[name] = values
    return result


def art_pixel(block, x, y):
    bits = block[7 - x]
    return ((bits >> (3 - y)) & 1) | (((bits >> (7 - y)) & 1) << 1)


def tile_pixel(tiles, image, x, y):
    offset = image * 16 + (8 if y < 4 else 0)
    return art_pixel(tiles[offset:offset + 8], x, y & 3)


def sprite_pixel(sprites, image, x, y):
    offsets = ((40, 8), (48, 16), (56, 24), (32, 0))
    offset = image * 64 + offsets[y // 4][x // 8]
    return art_pixel(sprites[offset:offset + 8], x & 7, y & 3)


def packed(pixels):
    return bytes((a << 4) | b for a, b in zip(pixels[::2], pixels[1::2]))


def compact_art(assets):
    """Original two-bit pixels in the upload order used by unpack_video.s.

    Four pixels per byte, leftmost in bits7:6. The first 4KiB contains the
    256 tiles; the next 4KiB contains the 64 sprites. Palette, opacity and
    transparency variants are generated at startup instead of stored here.
    """
    result = bytearray()
    for name, count, side, decoder in (("tiles", 256, 8, tile_pixel),
                                       ("sprites", 64, 16, sprite_pixel)):
        for image in range(count):
            for y in range(side):
                for x in range(0, side, 4):
                    result.append(sum(decoder(assets[name], image, x + p, y) << (6 - p * 2)
                                      for p in range(4)))
    return bytes(result)


def rgb_component(bits):
    return sum(weight for bit, weight in enumerate((0x21, 0x47, 0x97)) if bits & (1 << bit))


def vera_color(value):
    # Round the resistor-ladder RGB values to VERA's nearest four-bit channel.
    r, g, b = (rgb_component(value & 7), rgb_component((value >> 3) & 7),
               rgb_component((value >> 5) & 6))
    r, g, b = ((channel + 8) // 17 for channel in (r, g, b))
    return bytes(((g << 4) | b, r))


def convert(assets):
    tiles = bytearray()
    for opaque in (False, True):
        for half in (0, 4):
            for image in range(256):
                pixels = [tile_pixel(assets["tiles"], image, x, y)
                          for y in range(8) for x in range(8)]
                tiles.extend(packed([p + half if p else (8 if opaque else 0) for p in pixels]))
    sprites = bytearray()
    for mask in SPRITE_MASKS:
        for half in (0, 4):
            for image in range(64):
                pixels = [sprite_pixel(assets["sprites"], image, x, y)
                          for y in range(16) for x in range(16)]
                sprites.extend(packed([p + half if p and not (mask & (1 << p)) else 0
                                       for p in pixels]))
    palette = bytearray(512)
    address_high = []
    for color in range(32):
        lookup = assets["palette"][color * 4:color * 4 + 4]
        if lookup[0] != 0:
            raise ValueError("source pixel zero must be black/transparent")
        mask = sum(1 << p for p in (1, 2, 3) if lookup[p] == 0)
        disabled = mask == 14
        if not disabled and mask not in SPRITE_MASKS:
            raise ValueError(f"unsupported sprite transparency mask {mask:#x}")
        variant = 0 if disabled else SPRITE_MASKS.index(mask)
        address_high.append(4 + (color & 1) + 2 * variant + (128 if disabled else 0))
        for pixel in (1, 2, 3):
            index = (color >> 1) * 16 + (color & 1) * 4 + pixel
            physical = lookup[pixel] & 15
            palette[index * 2:index * 2 + 2] = vera_color(assets["hwcolors"][physical])
    return bytes(tiles), bytes(sprites), bytes(palette), address_high


def assembly_tables(assets, address_high):
    blank = next(i for i in range(256) if not any(assets["tiles"][i * 16:i * 16 + 16]))
    result = ["; Generated by convert_assets.py; original game art is the source of truth.",
              f"VIDEO_BLANK_TILE = {blank}"]
    tables = {
        "video_palette_attributes": [((c >> 1) << 4) | (c & 1) for c in range(32)],
        "video_sprite_address_high": address_high,
        "video_sprite_flips": [0, 2, 1, 3],
    }
    for label, data in tables.items():
        result.append(label + ":")
        for start in range(0, len(data), 16):
            result.append("    .byte " + ", ".join(f"${n:02x}" for n in data[start:start + 16]))
    return "\n".join(result) + "\n"


def write_assets(output, source=SOURCE):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    assets = read_assets(source)
    tiles, sprites, palette, address_high = convert(assets)
    # This optional single-PRG input is CPU RAM, not a fourth VRAM upload.
    # Keep the existing VERA files and their manifest entries unchanged.
    (output / "X16ART.BIN").write_bytes(struct.pack("<H", 0xA000) + compact_art(assets))
    files = {}
    for name, address, payload in (("X16TILES.BIN", TILES, tiles),
                                   ("X16SPR.BIN", SPRITES, sprites),
                                   ("X16PAL.BIN", PALETTE, palette)):
        (output / name).write_bytes(struct.pack("<H", address & 65535) + payload)
        files[name] = {"vram_address": address, "payload_bytes": len(payload)}
    (output / "video_assets.inc").write_text(assembly_tables(assets, address_high))
    manifest = {"files": files, "map0": MAP0, "map1": MAP1, "source_shadow": 0x16000,
                "width": 224, "height": 288, "sprite_attributes": 0x1FC00}
    (output / "video_assets.json").write_text(json.dumps(manifest, indent=2) + "\n")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="directory for VERA load files and assembly tables")
    parser.add_argument("--source", type=Path, default=SOURCE)
    args = parser.parse_args()
    print(json.dumps(write_assets(args.output, args.source), indent=2))


if __name__ == "__main__":
    main()
