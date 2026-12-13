"""Convert vector contours to VERA FX 4-bpp line commands at build time."""


def canonical(strokes):
    """Reflect before rounding so opposing angles can share one hardware pattern."""
    def flip(f):
        sx, sy = -1 if f & 1 else 1, -1 if f & 2 else 1
        return tuple((sx*x, sy*y, sx*u, sy*v, level) for x, y, u, v, level in strokes)
    return min((flip(f), f) for f in range(4))


def lines(strokes, width, height):
    """Return integer endpoints in the sprite. Each includes both end pixels."""
    for x, y, u, v, level in strokes:
        x, u = (width//2 + p*5//8 for p in (x, u))
        y, v = (height//2 + p*5//8 for p in (y, v))
        assert 1 <= min(x, u) <= max(x, u) < width-1
        assert 1 <= min(y, v) <= max(y, v) < height-1
        yield x, y, u, v, min(15, 7 + level)


def encode(strokes, address, width, height):
    """ADDR1 always steps along the major axis. ADDR0 contributes the minor
    step on fractional carry. FX accepts a 9-bit fraction and an integer bit.
    Byte pitch 4/8/16/32 selects increment code 3/4/5/6 respectively.
    """
    pitch = width // 2
    for x, y, u, v, level in lines(strokes, width, height):
        start = address + y*pitch + x//2
        dx, dy = abs(u-x), abs(v-y)
        horizontal = 4 | (8 if u < x else 0)  # Nibble increment
        vertical = (pitch.bit_length() << 4) | (8 if v < y else 0)
        primary, secondary = (horizontal, vertical) if dx >= dy else (vertical, horizontal)
        major, minor = max(dx, dy), min(dx, dy)
        slope = (minor * 512 + major//2) // major if major else 0
        high = primary | ((x & 1) << 1)
        # Width class and starting nibble select the one-pixel glow offsets.
        flags = (level << 4) | ((pitch.bit_length() - 3) << 1) | (x & 1)
        yield bytes((secondary, flags, start & 255, start >> 8, high,
                     slope & 255, slope >> 8, major+1))
