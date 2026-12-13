"""Lay out arcade pixels and immutable color attributes in VICKY order."""


def colors(chips):
    # Each of four graphics palettes owns four groups. Their first 16
    # colors change together. Index 16 stays black for the border mask.
    levels = (0, 33, 71, 104, 151, 184, 222, 255)
    # Keep the low group bits in the CLUT number. The pixel stores
    # the high two group bits and the two-bit pen.
    for position in range(256):
        index = (position & 0xc3) | ((position & 12) << 2) | ((position & 48) >> 2)
        rgb = ~((chips[0x3000 + index] << 4) | chips[0x3100 + index]) & 255
        if not index % 4 and rgb:
            raise ValueError("Expected a black backdrop")
        yield bytes(((rgb & 3) * 85, levels[rgb >> 2 & 7], levels[rgb >> 5], 0))


def pixels(chips, strip, line, plane, base):
    pen = ((chips[strip] >> (7 - line)) & 1) | (((chips[strip + plane] >> (7 - line)) & 1) << 1)
    return base + pen if pen else 0


def segments(chips):
    # Rotating the monitor clockwise makes a vertical ROM strip one
    # horizontal VICKY scanline. Keep invisible cells unique and readable.
    screen = bytearray(40 * 32 * 2)
    for row in range(32):
        for column in range(32):
            offset = 2 * (row * 40 + column + 4)
            group = chips[0x3200 + row // 4 * 32 + column] & 15
            screen[offset:offset+2] = bytes((16, (group >> 2) | ((group & 3) << 3)))
    yield 0x9400, b''.join(colors(chips))
    yield 0xa000, screen

    # Four sets of 256 tiles, one set per four-color group in a palette.
    yield 0x10000, bytes(pixels(chips, strip, line, 2048, base)
                         for base in range(0, 16, 4)
                         for strip in range(2048) for line in range(8))

    # A slot's bank and high address byte select its two reflections.
    # With all four orientations available, moving a sprite costs no blit.
    for group in range(4):
        for flip_y in range(2):
            block = bytearray()
            for flip_x in range(2):
                for shape in range(128):
                    for row in range(16):
                        strip = 4096 + shape * 16 + (15 - row if flip_x else row)
                        for column in range(16):
                            y = 15 - column if flip_y else column
                            block.append(pixels(chips, strip + (y // 8) * 2048, y & 7, 4096, group * 4))
            yield ((2 + group * 2 + flip_y) << 16), block

    # The front layer is transparent except at the monitor's margins.
    # Mask the overhang of objects crossing either edge of the picture.
    yield 0xa0000, bytes(64) + bytes([16] * 64)
    yield 0xa0100, b''.join(bytes((int(x < 4 or x >= 36 or y in (0, 29)), 7))
                            for y in range(30) for x in range(40))
