"""Pack the preview's verified display data for a sideways K2 tilemap and sprites."""
from collections import defaultdict
from struct import iter_unpack, pack


def pen(strip, row):
    bits = strip >> (3 - (row & 3))
    return (bits & 1) | ((bits >> 3) & 2)


def tilemap():
    """Map every board address once, including the 16 invisible corner cells."""
    address = [None] * 1024
    # Opaque black frame. A sprite entering the playfield cannot leak into it.
    screen = bytearray([128, 7] * (40 * 30))
    for y in range(28):
        for x in range(36):
            if x < 2:
                cell = 0x3c0 + x * 32 + y + 2
            elif x >= 34:
                cell = (x - 34) * 32 + y + 2
            else:
                cell = (y + 2) * 32 + x - 2
            offset = 2 * ((y + 1) * 40 + x + 2)
            address[cell] = 0xb600 + offset
            screen[offset:offset+2] = bytes(2)
    spare = 0xb600 + len(screen)
    for i, value in enumerate(address):
        if value is None:
            address[i] = spare
            spare += 2
    if len(set(address)) != 1024 or spare != 0xbf80:
        raise ValueError("Rotated tile map lost a board cell")
    return pack("<1024H", *address), screen


def tile_sets(art, lookup, cluts):
    # One physical tile set can share four palettes as long as every
    # transparent pen agrees. Pen zero need not be the transparent one.
    groups = defaultdict(list)
    for i in range(0, 256, 4):
        colors = lookup[i:i+4]
        group = groups[tuple(c == 15 for c in colors)]
        if colors not in group:
            group.append(colors)
    attributes = {}
    tiles = bytearray()
    for mask, choices in groups.items():
        for first in range(0, len(choices), 4):
            bank = len(tiles) // 8192
            if bank >= 8:
                raise ValueError("Too many tile sets")
            base = 4 + bank * 4
            for palette, colors in enumerate(choices[first:first+4]):
                attributes[colors] = bank | (palette << 3)
                for i, index in enumerate(colors):
                    cluts[palette][base + i] = 16 + index
            pens = [0 if clear else base + i for i, clear in enumerate(mask)]
            for code in range(128):
                for y in range(8):
                    for x in range(8):
                        strip = art[16 * code + y + (8 if x < 4 else 0)]
                        tiles.append(pens[pen(strip, x)])
    return bytes(attributes[lookup[i:i+4]] for i in range(0, 256, 4)), tiles


def picture(art, code, flags, base):
    """Rotate one object left. Wide points labels occupy a padded 32×32 square."""
    size = 32 if flags & 8 else 16
    height = 32 if flags & 4 else 16
    image = bytearray(size * size)
    for y in range(size):
        u = size - y - 1 if flags & 2 else y
        for x in range(height):
            v = height - x - 1 if flags & 1 else x
            part = (code + 2 * (u // 16) + v // 16) & 127
            offset = (u & 7) + ((u & 8) << 2) + ((v & 12) << 1)
            color = pen(art[64 * part + offset], v)
            if color:
                image[size * y + x] = base + color
    return image


def star_planes(dots, palette):
    """Prepack four selectable maps for the two layers behind the sprites.

    The 16-dot layers share set 7 with the 8-dot foreground. Its 16-dot
    tile 32 aliases the border. Tile 33 stays transparent, leaving tiles
    34 through 253 for stars. Only one dot per tile needs a load record
    since cold-loaded SRAM begins cleared.
    """
    if len(dots) != 4 * 55 * 4:
        raise ValueError("Expected four banks of 55 stars")
    maps = [bytearray([33, 7] * (40 * 15)) for _ in range(4)]
    colors = {}
    for i, (x, y, rgb) in enumerate(iter_unpack("<BHB", dots)):
        ink = colors.setdefault(rgb, len(colors))
        if x >= 224 or y >= 320 or rgb >= 64 or ink >= 32:
            raise ValueError("Bad star coordinate or ink")
        clut, index = divmod(ink, 8)
        entry = 256 * clut + 4 * (56 + index)
        palette[entry:entry + 3] = bytes(((rgb >> shift) & 3) * 85 for shift in (4, 2, 0))
        line = 231 - x
        tile = 34 + i
        offset = (line & 15) * 16 + (y & 15)
        yield 0x1e000 + 256 * tile + offset, bytes([56 + index])
        # Repeat the strip once so that arbitrary fine scroll never
        # exposes an empty edge. Column 20 starts the second copy.
        screen = maps[i // 55]
        cell = 2 * ((line // 16) * 40 + y // 16)
        if screen[cell] != 33:
            raise ValueError("Two stars occupy the same tile in a bank")
        screen[cell:cell + 2] = screen[cell + 40:cell + 42] = bytes([tile, 7 | (clut << 3)])
    for bank, screen in enumerate(maps):
        yield 0x30000 + bank * 0x800, screen


def segments(data):
    """Yield PGZ segments in CPU address space. VICKY sees contiguous RAM."""
    messages, chars, objects = data[:539], data[539:4635], data[4635:12827]
    rgb, tiles, sprites = data[12827:12859], data[12859:13115], data[13115:13371]
    cluts = [[None] * 64 for _ in range(4)]
    inks, atlas = tile_sets(chars, tiles, cluts)
    cells, screen = tilemap()
    yield 0xa000, messages
    yield 0xa300, inks
    yield 0xae00, cells
    yield 0xa800, bytes([0x24, inks[0]]) * 32
    yield 0xb600, screen
    yield 0x10000, atlas
    yield 0x20000, bytes([1]) * 64  # set 7, tile 128, opaque border
    # A quartet shares the same pens across CLUTs. All sprite shades used
    # in the opening wave have transparent pen zero. Shade 15 is unused.
    small = bytearray()
    for group in range(4):
        base = 40 + 4 * group
        for palette in range(4):
            ink = 4 * group + palette
            colors = sprites[4 * ink:4 * ink + 4]
            if ink < 15 and (colors[0] != 15 or 15 in colors[1:]):
                raise ValueError("Unexpected sprite transparency")
            for i, index in enumerate(colors):
                cluts[palette][base + i] = index
        for flags in range(4):
            for code in range(128):
                small.extend(picture(objects, code, flags, base))
        # A full blast spans four tiles. The fighter uses $20..$2c,
        # enemies use $44/$48. Wide score labels occupy half that height.
        blasts = (0x20, 0x24, 0x28, 0x2c, 0x44, 0x48)
        for code in (*blasts, 0x30, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f):
            flags = 12 if code in blasts else 8
            yield 0x400000 + (group << 16) + (code - 0x20) * 1024, picture(
                objects, code, flags, base)
    yield 0x200000, small
    levels = (0, 33, 71, 104, 151, 184, 222, 255)
    blue = (0, 81, 174, 255)
    palette = bytearray()
    for clut in cluts:
        for entry in clut:
            value = 0 if entry is None else rgb[entry]
            palette.extend((blue[value >> 6], levels[(value >> 3) & 7], levels[value & 7], 0))
    yield from star_planes(data[13371:14251], palette)
    yield 0xa400, palette
