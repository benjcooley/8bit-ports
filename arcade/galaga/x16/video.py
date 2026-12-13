"""Convert verified graphics to the upright VERA layout at build time.

Layer 0 holds the moving star field, 4-bit hardware sprites occupy the
middle depth, and the 2-bit text layer covers both. Each of 16 palettes
provides pens 1..3 for tiles and 4..6 for objects. Stars use spare colors.
"""

from struct import iter_unpack, pack


def pen(strip, row):
    bits = strip >> (3 - (row & 3))
    return (bits & 1) | ((bits >> 3) & 2)


def foreground(art, lookup, rgb, palette, out):
    """Convert the PROM's transparency masks into four character sets.

    VERA treats pen 0 as transparent, while the PROM can hide any subset
    of the four pens. Beam tiles need just one ink each. Match those inks
    to existing palette entries and give each mask a separate tile page.
    """
    colors = [lookup[i:i+4] for i in range(0, 256, 4)]
    inks = sorted({row for row in colors if row[0] == 15 and 15 not in row[1:]})
    assert len(inks) == 15
    for index, row in enumerate(inks):
        for p in range(1, 4):
            palette[16*index + p] = rgb[16 + row[p]]

    # Page 0, tiles 128..255 give an opaque fill for solid PROM rows.
    palette[0xf1] = rgb[16]
    pages = [(0, 1, 2, 3)]
    attrib, masks = [], []
    for row in colors:
        if row == bytes(4):
            attrib.append(0xf0)
            masks.append(128)
            continue
        if row in inks:
            page, group = 0, inks.index(row)
        else:
            (target,) = [i for i in row if i != 15]
            group, p = next((i, r.index(target)) for i, r in enumerate(inks) if target in r)
            mapping = tuple(0 if c == 15 else p for c in row)
            if mapping not in pages:
                pages.append(mapping)
            page = pages.index(mapping)
        masks.append(0)
        attrib.append((group << 4) | page)
    assert len(pages) == 4
    with (out / "video.inc").open("w") as f:
        for label, table in (("color_attribute", attrib), ("tile_mask", masks)):
            print(label + ":", file=f)
            for i in range(0, len(table), 16):
                print("    .byte " + ",".join(f"${v:02x}" for v in table[i:i+16]), file=f)

    tiles = bytearray(0x3800)
    tiles[0x800:0x1000] = b"\x55" * 2048
    for page, mapping in enumerate(pages):
        for code in range(128):
            for y in range(8):
                for x in range(8):
                    strip = art[code*16 + (8 if y < 4 else 0) + 7-x]
                    pixel = mapping[pen(strip, y)]
                    tiles[4096*page + 16*code + 2*y + x//4] |= pixel << (6 - 2*(x & 3))
    return bytes(tiles)


def objects(art, lookup, rgb, palette):
    for group in range(15):
        row = lookup[group*4:group*4+4]
        assert row[0] == 15 and 15 not in row[1:]
        for p in range(1, 4):
            palette[16*group + p + 3] = rgb[row[p]]

    def draw(dst, start, code, width, height):
        for y in range(height):
            for x in range(width):
                u = width - 1 - x
                part = (code + 2*(u//16) + y//16) & 127
                offset = (u & 7) + ((u & 8) << 2) + ((y & 12) << 1)
                p = pen(art[64*part + offset], y)
                if p:
                    dst[start + (y * width + x)//2] |= (p + 3) << (4 if x % 2 == 0 else 0)

    small = bytearray(0x4000)
    for code in range(128):
        draw(small, 128*code, code, 16, 16)
    # Fixed 512-byte spacing makes the VERA address simply code << 4
    # in 32-byte units. The loader compresses the unused gaps away.
    wide = bytearray(0x5200)
    for code in (0x20, 0x24, 0x28, 0x2c, 0x44, 0x48):
        draw(wide, 512*(code-0x20), code, 32, 32)
    for code in (0x30, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f):
        draw(wide, 512*(code-0x20), code, 32, 16)
    return bytes(small), bytes(wide)


def background(data, palette):
    dots = list(iter_unpack("<BHB", data))
    assert len(dots) == 220
    inks = {}
    # A single layer can show both star banks using four combinations.
    # Repeat the 320-dot strip once to accommodate all fine scrolls.
    atlas = {bytes(64): 0}
    for choice in range(4):
        field = {}
        for bank in (2 + (choice >> 1), choice & 1):
            for x, y, rgb in dots[bank*55:bank*55+55]:
                i = inks.setdefault(rgb, len(inks))
                color = 0x18 + (i // 8) * 16 + i % 8
                palette[color] = sum(((rgb >> (2*j)) & 3)*5 << (8-4*j) for j in range(3))
                tile = field.setdefault((y//8)*32+x//8, bytearray(64))
                tile[(y % 8)*8+x % 8] = color
        screen = bytearray(0x1400)
        for cell, image in field.items():
            tile = atlas.setdefault(bytes(image), len(atlas))
            screen[2*cell] = screen[2*cell + 0xa00] = tile
        yield 0x14000 + choice*0x2000, bytes(screen)
    assert len(atlas) <= 256 and len(inks) == 32
    yield 0x10000, b"".join(atlas).ljust(0x4000, b"\0")


def build(data, out):
    """Return page-aligned (VRAM address, bytes) uploads, including palette."""
    levels = (0, 2, 4, 6, 9, 11, 13, 15)
    rgb = [(levels[v & 7] << 8) | (levels[(v >> 3) & 7] << 4) | ((v >> 6)*5)
           for v in data[12827:12859]]
    palette = [0] * 256
    tiles = foreground(data[539:4635], data[12859:13115], rgb, palette, out)
    small, wide = objects(data[4635:12827], data[13115:13371], rgb, palette)
    stars = list(background(data[13371:14251], palette))
    return sorted([(0, small), (0x4000, wide), (0xa000, tiles), *stars,
                   (0x1fa00, pack("<256H", *palette))])
