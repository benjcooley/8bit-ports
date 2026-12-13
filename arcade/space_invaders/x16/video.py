"""Convert the verified board graphics into upright VERA tiles and sprites."""

from struct import pack

ORIGIN = 0x1a93
TILES = 0x1000
MAPS = 0x2000
FONT = 0x1e00
WHITE, RED, GREEN = 0xfff, 0xf55, 0x5f7


def build(data, out):
    if len(data) != 0x2000 - ORIGIN:
        raise ValueError("Expected the board's graphics and lettering data")

    def read(offset, size):
        columns = data[offset - ORIGIN:offset - ORIGIN + size]
        if len(columns) != size:
            raise ValueError(f"Bad graphic at ${offset:04x}")
        return columns

    # Pen 1 represents the lowest row, pen 8 the highest. This allows a
    # single sprite to straddle the green filter as it moves down the field.
    sprites = bytearray()
    names = []

    def sprite(name, offset, width):
        columns = read(offset, width).ljust(8 if width <= 8 else 16 if width <= 16 else 32, b"\0")
        if name:
            names.append(f"{name} = {len(sprites) // 32}")
        for bit in reversed(range(8)):
            ink = bit + 1
            row = [ink if col & (1 << bit) else 0 for col in columns]
            sprites.extend(a * 16 + b for a, b in zip(row[::2], row[1::2]))

    for i in range(6):
        sprite("alien_base" if i == 0 else None, 0x1c00 + 16*i, 16)
    sprite("saucer", 0x1d64, 24)
    sprite("blast", 0x1cc0, 16)
    sprite("cannon", 0x1c60, 16)
    sprite("burst_a", 0x1c70, 16)
    sprite("burst_b", 0x1c80, 16)
    sprite("shot", 0x1c90, 1)
    for base in (0x1cee, 0x1ce2, 0x1cd0):
        for i in range(4):
            sprite("bomb_base" if base == 0x1cee and not i else None, base + 3*i, 3)
    # Leave four 32 x 16 sprite slots at $0800..$0bff for the mutable shields.
    assert len(sprites) <= 0x800
    (out / "video.inc").write_text("\n".join(names) + "\n")

    # Use 1bpp text mode. Deduplicate after placing each caption so text
    # starting halfway across a cell needs no shifting on the 65C02.
    tiles = {bytes(8): 0}

    def tile(columns):
        if columns not in tiles:
            tiles[columns] = len(tiles)
        return tiles[columns]

    for digit in range(10):
        index = tile(read(FONT + 8*(26 + digit), 8))
        assert index == 1 + digit
    for half in range(2):
        index = tile(read(0x1c60 + 8*half, 8))
        assert index == 11 + half

    def screen(mode, credit):
        screen_rows = [bytearray(256) for _ in range(32)]

        def stamp(x, y, offset, width):
            screen_rows[31 - y//8][x:x+width] = read(offset, width)

        def label(x, y, offset, count):
            for glyph in read(offset, count):
                stamp(x, y, FONT + glyph*8, 8)
                x += 8

        label(0, 248, 0x1ae5, 27)
        label(136, 8, 0x1fa9, 7)
        if mode == 1:
            screen_rows[29][:224] = bytes([1])*224
        else:
            if mode == 2:
                label(76, 176, 0x1aa6, 9)
            else:
                label(96, 200, 0x1dab, 4)
                label(52, 176, 0x1daf, 15)
                label(28, 144, 0x1ca3, 21)
                for i, (image, text) in enumerate(zip((0x1d64, 0x1c20, 0x1c10, 0x1c00),
                                                      (0x1de0, 0x1dea, 0x1df4, 0x1c99))):
                    y = 120 - i*16
                    stamp(56 if i else 52, y, image, 16 if i else 24)
                    label(80, y, text, 10)
            if credit:
                label(32, 40, 0x1ff3, 5)
                label(72, 40, 0x1ad4, 15)
            else:
                label(64, 40, 0x1f90, 12)

        cells = bytearray()
        for row, columns in enumerate(screen_rows):
            y = 248 - 8*row
            for x in range(0, 256, 8):
                pen = 9 if 192 <= y < 224 else 1
                if 16 <= y < 72 or (y < 16 and 16 <= x < 128):
                    pen = 10
                cells.extend((tile(bytes(columns[x:x+8])), pen))
        return cells

    states = [(0, False), (0, True), (1, False), (2, False), (2, True)]
    maps = b"".join(screen(mode, credit) for mode, credit in states)
    assert len(tiles) <= 256
    patterns = bytearray()
    for columns in tiles:
        for bit in reversed(range(8)):
            patterns.append(sum((col >> bit & 1) << (7-i) for i, col in enumerate(columns)))

    # Palette 0 is white. Palettes 1..8 turn the bottom 1..8 rows green.
    # Only the saucer, its blast and a four-dot shot reach the red strip.
    colors = [0]*256
    for bank in range(10):
        for pen in range(1, 9):
            colors[16*bank + pen] = RED if bank == 9 else GREEN if pen <= bank else WHITE
    colors[9], colors[10] = RED, GREEN
    atlas = sprites.ljust(TILES, b"\0") + patterns.ljust(0x800, b"\0")
    return [(0, bytes(atlas)), (MAPS, maps), (0x1fa00, pack("<256H", *colors))]
