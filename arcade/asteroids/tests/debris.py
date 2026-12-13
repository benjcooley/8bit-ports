"""Compare rev 4 ship breakup offsets and lit vector strokes with C.

Exercise the original $7465 directly, then let $6f57 advance the ship
through repeated stages on both tick parities. Compare unrounded beam
coordinates in board units before clipping. This excludes rasterization,
subpixel CRT effects, blank path timing and display refresh timing.
"""
import argparse
import ctypes
from pathlib import Path
import struct
import subprocess
import tempfile

from py65.devices.mpu6502 import MPU
from ending import call
from rom import ARCHIVE, ROOT, images

GAME = Path(__file__).resolve().parents[1]
BRIDGE = """
#include <stdint.h>
#include "asteroids_arcade.c"

void breakup_begin(uint16_t x, uint16_t y)
{
    position_x[SHIP] = x;
    position_y[SHIP] = y;
    kind[SHIP] = 0xa0;
}

uint16_t breakup_probe(uint8_t phase, uint8_t tick)
{
    asteroid.display_end = 0;
    if (phase) {
        kind[SHIP] = phase;
        scatter_ship();
        draw_debris();
    } else {
        asteroid.tick = tick;
        move_objects();
        display_objects(0);
    }
    return asteroid.display_end;
}
"""


def signed_position(value):
    return (value + 2048) % 4096 - 2048


def displacement(bits, scale):
    # DVG uses sign and magnitude. These strokes and moves have exact
    # integer lengths, so a discarded fractional bit is a test failure.
    length, remainder = divmod(bits & 1023, 1 << (9 - scale))
    assert remainder == 0
    return -length if bits & 1024 else length


def strokes(words, origin, y_bias=0):
    """Decode just LABS, VCTR and SVEC. Ignore the blank return path."""
    x, y = origin
    lines = []
    stream = iter(words)
    for first in stream:
        opcode = first >> 12
        if opcode == 10:
            second = next(stream)
            assert second >> 12 == 0
            x, y = signed_position(second), signed_position(first) - y_bias
            continue
        if opcode == 15:
            scale = 2 + 2 * ((first >> 3) & 1) + ((first >> 11) & 1)
            dx = displacement((first & 7) << 8, scale)
            dy = displacement(first & 0x700, scale)
            brightness = (first >> 4) & 15
        else:
            assert opcode <= 9
            second = next(stream)
            dx, dy = displacement(second, opcode), displacement(first, opcode)
            brightness = second >> 12
        if brightness:
            lines.append((x, y, x + dx, y + dy, brightness))
        x += dx
        y += dy
    return lines


def compare(host, program, vectors):
    ram = bytearray(65536)
    ram[0x5000:0x5800], ram[0x6800:0x8000] = vectors, program
    cpu = MPU(memory=ram)
    display = (ctypes.c_uint16 * 4096).in_dll(host, "dvg_words")
    display[0x800:0xc00] = struct.unpack("<1024H", vectors)
    x, y = [(ctypes.c_uint16 * 6).in_dll(host, "debris_" + axis) for axis in "xy"]
    count = ctypes.c_uint8.in_dll(host, "debris_count")
    ship = (ctypes.c_uint8 * 35).in_dll(host, "kind")
    host.breakup_begin.argtypes = [ctypes.c_uint16, ctypes.c_uint16]
    host.breakup_begin.restype = None
    host.breakup_probe.argtypes = [ctypes.c_uint8, ctypes.c_uint8]
    host.breakup_probe.restype = ctypes.c_uint16
    samples = lines = 0

    def begin(px, py):
        ram[0x21b] = 0xa0
        ram[0x2ca], ram[0x284] = px & 255, px >> 8
        ram[0x2ed], ram[0x2a7] = py & 255, py >> 8
        host.breakup_begin(px, py)
        return px >> 3, py >> 3

    def check(origin, phase, tick):
        nonlocal samples, lines
        ram[2:4] = b"\x00\x40"
        ram[0x5c] = tick
        if phase:
            ram[0x21b] = phase
        call(cpu, 0x7465 if phase else 0x6f57)
        end = ram[2] + 256 * ram[3]
        assert 0x4000 <= end <= 0x4050 and not end & 1
        reference = struct.unpack(f"<{(end - 0x4000) // 2}H", ram[0x4000:end])
        # The original $72fe adds 128 to ship Y in a 1024-high beam
        # coordinate system. The C adapter uses a 768-high playfield.
        expected = strokes(reference, origin, 0 if phase else 128)
        length = host.breakup_probe(phase, tick)
        actual = strokes(display[:length], origin)
        where = (samples, origin, phase, tick)
        assert ship[27] == ram[0x21b], (where, ship[27], ram[0x21b])
        offsets = struct.unpack_from("<12H", ram, 0x7d)
        assert (*x, *y) == offsets, (where, (*x, *y), offsets)
        assert count.value == len(expected), (where, count.value, len(expected))
        assert actual == expected, (where, actual, expected)
        samples += 1
        lines += len(actual)

    # Both initialization phases overwrite only the whole byte. Sweep
    # each possible remainder, including all carries and borrows.
    origin = begin(0x1060, 0x0c60)
    for phase in (0xa0, 0xa1):
        for fraction in range(256):
            word = 0x5a00 | fraction
            x[:] = y[:] = [word] * 6
            struct.pack_into("<12H", ram, 0x7d, *([word] * 12))
            check(origin, phase, 0)
            assert count.value == 6

    # Reset the accumulators once. Subsequent deaths inherit every
    # fractional byte from the previous one. Exercise all four edges.
    x[:] = y[:] = [0] * 6
    ram[0x7d:0x95] = bytes(24)
    for death, position in enumerate(((0x1060, 0x0c60), (0, 0), (8191, 6143),
                                      (0, 6143), (8191, 0), (4131, 3045))):
        origin = begin(*position)
        parity = death & 1
        for tick in range(parity, 192):
            check(origin, 0, tick)
            assert count.value == 6 - ((tick + 1) // 32)
        assert not ship[27] and not count.value
    print(f"Rev 4 ship breakup matched {samples:,} updates and {lines:,} lit strokes "
          "across both initial phases, all fractional bytes and six deaths.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "debris.so"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include", "-I", GAME,
                        "-x", "c", "-", "-o", library], input=BRIDGE, text=True, check=True)
        compare(ctypes.CDLL(str(library)), *images(args.archive))


if __name__ == "__main__":
    main()
