"""Convert the verified graphics ROMs to the X16's native VERA layout."""

from pathlib import Path
import sys


def assets(archive: Path) -> list[tuple[int, bytes]]:
    """Return VRAM upload ranges, excluding the program and sound chips."""
    # Keep the archive checks and chip order shared with the desktop preview.
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    try:
        from preview.run import assets as read_chips
    finally:
        sys.path.pop(0)
    chips = read_chips(archive, False)
    video = bytearray(0x6000)
    # Each arcade plane is stored in vertical strips from right to left.
    # VERA consumes the high bits first, four 2-bit pixels per tile byte.
    for tile in range(256):
        for y in range(8):
            for x in range(8):
                strip = tile * 8 + 7 - x
                low = (chips[strip] >> (7 - y)) & 1
                high = (chips[2048 + strip] >> (7 - y)) & 1
                video[tile * 16 + y * 2 + x // 4] |= (low | high << 1) << (6 - 2 * (x % 4))

    # Sprites are 16x16. Each plane is split into upper and lower halves.
    # Pack two pixels per byte, leaving pen 0 transparent for VERA.
    for image in range(128):
        for y in range(16):
            for x in range(16):
                strip = 4096 + (y // 8) * 2048 + image * 16 + 15 - x
                low = (chips[strip] >> (7 - y % 8)) & 1
                high = (chips[4096 + strip] >> (7 - y % 8)) & 1
                pen = low | high << 1
                video[0x1000 + image * 128 + y * 8 + x // 2] |= pen << (4 if x % 2 == 0 else 0)

    # The color PROM is addressed by screen position. Its lookup never
    # changes, so each frame can upload only the map's low (tile) bytes.
    for column in range(28):
        for row in range(32):
            group = chips[0x3200 + ((29 - column) // 4) * 32 + row] & 15
            video[0x5001 + row * 64 + 2 * column] = group << 4

    # Quantize the preview's resistor weights to 4-bit channels. Each PROM
    # group occupies the first four entries in a 16-entry VERA offset.
    levels = (0, 2, 4, 6, 9, 11, 13, 15)
    for i in range(256):
        rgb = ~((chips[0x3000 + i] << 4) | chips[0x3100 + i]) & 255
        if i % 4 == 0 and rgb:
            raise ValueError("The VERA backdrop requires black pen zero")
        at = 0x5800 + (i // 4) * 32 + 2 * (i % 4)
        video[at] = (levels[(rgb >> 2) & 7] << 4) | ((rgb & 3) * 5)
        video[at + 1] = levels[rgb >> 5]
    return [(0, bytes(video))]
