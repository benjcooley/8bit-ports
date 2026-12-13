"""Convert the user's verified shape and lettering bytes to VICKY patterns."""

# Source dots use the cabinet's lower left origin. With a clockwise
# portrait display, (x, y) appears at VICKY (287-y, 231-x).
WHITE, GREEN, RED = 1, 2, 3
TILE_WIDTH = 40


def color(y):
    return GREEN if 16 <= y < 72 else RED if 192 <= y < 224 else WHITE


def panel(data, playing, over, paid):
    """Static playfield and notices. The program adds all numbers and reserves."""
    pixels = bytearray(320 * 240)

    def stamp(x, y, offset, width):
        for col in range(width):
            bits = data[offset + col]
            for bit in range(8):
                if bits & (1 << bit):
                    pixels[(231 - x - col) * 320 + 287 - y - bit] = color(y + bit)

    def label(x, y, offset, count):
        for col in range(count):
            stamp(x + 8*col, y, 0x1e00 + 8 * data[offset + col], 8)

    label(0, 248, 0x1ae5, 27)
    label(136, 8, 0x1fa9, 7)
    if playing:
        for x in range(224):
            pixels[(231 - x) * 320 + 271] = GREEN
    else:
        if over:
            label(76, 176, 0x1aa6, 9)
        else:
            label(96, 200, 0x1dab, 4)
            label(52, 176, 0x1daf, 15)
            label(28, 144, 0x1ca3, 21)
            shapes = [0x1d64, 0x1c20, 0x1c10, 0x1c00]
            points = [0x1de0, 0x1dea, 0x1df4, 0x1c99]
            for row in range(4):
                y = 120 - row * 16
                stamp(56 if row else 52, y, shapes[row], 16 if row else 24)
                label(80, y, points[row], 10)
        if paid:
            label(32, 40, 0x1ff3, 5)
            label(72, 40, 0x1ad4, 15)
        else:
            label(64, 40, 0x1f90, 12)
    return pixels


def rotated(columns, shades, side):
    """One eight-dot-high shape, turned so each column becomes a scanline."""
    image = bytearray(side * side)
    for row, bits in enumerate(reversed(columns)):
        for bit, ink in enumerate(shades):
            if bits & (1 << bit):
                image[side * row + 7 - bit] = ink
    return bytes(image)


def build(source):
    # Index by the original offsets during conversion. The verifier passes
    # only the final 1,389 bytes of data and none of the original CPU code.
    data = bytes(0x1a93) + source
    segments = {0x6000: data[0x1c00:0x1e00]}
    tiles = {bytes(64): 0}
    for digit in range(10):
        char = 0x1e00 + 8 * (26 + digit)
        tiles[rotated(data[char:char+8], [WHITE]*8, 8)] = digit + 1
    for part in range(2):
        char = 0x1c60 + 8 * part
        tiles[rotated(data[char:char+8], [GREEN]*8, 8)] = part + 11
    if len(tiles) != 13:
        raise ValueError("expected ten digits and two reserve tiles")

    # Five 40-by-30 tile maps fit in separate 4 KiB regions in bank zero.
    # Set one selects the independent writable shield tiles at $e000.
    for index in range(5):
        playing = index == 4
        pixels = panel(data, playing, index in (2, 3), index & 1)
        screen = bytearray()
        for row in range(30):
            for column in range(TILE_WIDTH):
                if playing and column in (28, 29):
                    screen.extend((row * 2 + column - 28, 1))
                else:
                    start = row * 2560 + column * 8
                    tile = b''.join(pixels[start+i:start+i+8] for i in range(0, 2560, 320))
                    screen.extend((tiles.setdefault(tile, len(tiles)), 0))
        segments[0x7000 + index * 4096] = screen
    segments[0x10000] = b''.join(tiles)

    # A single DMA at the start of each wave restores both the pixels
    # and the 88 words used for dirty-column comparison.
    pristine = bytearray(30 * 128)
    shield = data[0x1d20:0x1d4c]
    addresses = bytearray()
    for i in range(88):
        row = 231 - (32 + i // 22 * 45 + i % 22)
        base = (row // 8) * 128 + (row % 8) * 8
        addresses.extend((0xe000 + base).to_bytes(2, "little"))
        for half in range(2):
            start = base + 64 * (1 - half)
            bits = shield[(i % 22) * 2 + half]
            for bit in range(8):
                pristine[start + 7 - bit] = GREEN if bits & (1 << bit) else 0
    segments[0x6200] = addresses
    segments[0x14000] = pristine + shield * 4

    # Precolor all 8-dot projectiles, including the intermediate cases
    # when a projectile straddles a color boundary. The larger shapes
    # move on whole eight-dot rows and only need solid-color patterns.
    variants = {}
    shades = bytearray(256)
    for y in range(24, 217):
        strip = tuple(color(y + bit) for bit in range(8))
        shades[y] = variants.setdefault(strip, len(variants))
    segments[0x6300] = shades
    bases, patterns = bytearray(512), bytearray()
    atlases = {8: {}, 16: {}, 32: {}}
    shapes = {i: 16 for i in range(0, 0x90, 16)}
    shapes.update({0xc0: 16, 0x90: 1, 0x164: 24})
    for address in (0xd0, 0xe2, 0xee):
        for pose in range(4):
            shapes[address + 3 * pose] = 3
    for offset, width in shapes.items():
        base = (offset & 255) * 2
        bases[base:base+2] = (0x6600 + len(patterns)).to_bytes(2, "little")
        side = 8 if width < 8 else 16 if width == 16 else 32
        atlas = atlases[side]
        for strip in variants:
            if side > 8:
                strip = (strip[0],) * 8
            image = rotated(data[0x1c00 + offset:0x1c00 + offset + width], strip, side)
            patterns.append(atlas.setdefault(image, len(atlas)))
    segments[0x6400] = bases
    segments[0x6600] = patterns
    for side, base in ((8, 0x18000), (16, 0x20000), (32, 0x24000)):
        segments[base] = b''.join(atlases[side])
    return segments
