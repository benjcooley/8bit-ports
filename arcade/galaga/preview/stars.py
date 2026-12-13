"""Build one reproducible star pattern for the desktop and K2 displays."""

from struct import pack


def stars():
    """Return four banks of 55 dots as X, Y (little endian), six-bit RGB.

    The program drives a separate star generator. Its dot locations are
    not stored in the graphics chips. This pattern approximates that
    hardware with a 17-bit shift register and a 320-dot vertical period.
    """
    state = 1

    def sample(bits):
        nonlocal state
        for _ in range(bits):
            state = (state >> 1) | (((state ^ (state >> 5)) & 1) << 16)
        return state >> (17 - bits)

    result = bytearray()
    for bank in range(4):
        used = set()
        while len(used) < 55:
            x, y = sample(8), sample(9)
            if x >= 224 or y >= 320:
                continue
            # Each bank can use one dot per 16 by 16 background tile.
            tile = (231 - x) // 16, y // 16
            if tile in used:
                continue
            used.add(tile)
            # Thirty-two non-black inks. The low red bit alternates
            # independently of the high bits in the green/blue channels.
            ink = sample(5)
            rgb = (ink << 1) | (1 ^ (ink >> 1 & 1) ^ (ink >> 3 & 1))
            result.extend(pack("<BHB", x, y, rgb))
    return bytes(result)
