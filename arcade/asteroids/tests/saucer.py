"""Compare saucer flights, launch decisions and isolated contacts with rev 4.

Start directly on wave one with seed and tick zero. The board still fires
and both sides advance the random stream. Contact probes inject positions
before the collision pass. Additional probes isolate shot trajectories, aim
and contacts. Analog synthesis and wall time are outside this check.
"""
import argparse
import ctypes
from itertools import product
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu6502 import MPU
from rom import ARCHIVE, ROOT, images

HERE = Path(__file__).resolve().parent


def call(cpu, entry):
    cpu.pc = entry
    cpu.stPushWord(0xfffe)
    for _ in range(10000):
        if cpu.pc == 0xffff:
            assert cpu.sp == 0xff
            return
        cpu.step()
    raise AssertionError(f"Board stalled at ${cpu.pc:04X} from ${entry:04X}")


def siren_value(ram):
    # Only bit 7 reaches either sound control line.
    if not ram[0x3c00] & 128:
        return 0
    return 2 if ram[0x3c02] & 128 else 1


def contacts(host, cpu):
    ram = cpu.memory
    impact = (ctypes.c_uint16 * 13).in_dll(host, "impact")
    host.flight_contact.argtypes = [ctypes.c_uint8] * 4 + [ctypes.c_int16] * 2 + [ctypes.c_uint16]
    host.flight_contact.restype = None

    def place(slot, kind, x, y):
        ram[0x200 + slot] = kind
        ram[0x2af + slot], ram[0x269 + slot] = x & 255, x >> 8
        ram[0x2d2 + slot], ram[0x28c + slot] = y & 255, y >> 8

    def probe(size, shot, ship, rock, dx, dy, score):
        ram[:0x400] = bytes(0x400)
        ram[0x1c], ram[0x57] = 1, 3
        ram[0x52:0x54] = score.to_bytes(2, "little")
        ram[0x2f6:0x2fa] = [int(bool(rock)), 7, 140, 3]
        place(28, size, 2048, 2048)
        place(31, shot, 2048 - dx, 2048 - dy)
        place(27, ship, 2048 + dx, 2048 + dy)
        place(0, rock, 2048 + dx, 2048 + dy)
        call(cpu, 0x7555)  # Enable the siren before the collision.
        call(cpu, 0x69f0)
        call(cpu, 0x7555)
        args = size, shot, ship, rock, dx, dy, score
        host.flight_contact(*args)
        expected = [ram[0x21c], ram[0x21f], ram[0x21b], ram[0x200],
                    ram[0x52] + 256 * ram[0x53], ram[0x57], ram[0x2fa],
                    ram[0x2f6], ram[0x2f7], ram[0x2f9], siren_value(ram),
                    bool(ram[0x3600] & 63), bool(ram[0x68])]
        assert list(impact) == expected, (args, expected, list(impact))
        return ram[0x21c] == 0xa0

    count = 0
    for size, padding in ((1, 19), (2, 37)):
        # Contact radii are in half-units. Check the last accepted and
        # first rejected positions, including the asymmetric negative side.
        for shot, ship, rock, radius in (
                (12, 0, 0, 42 if size == 1 else 72), (0, 1, 0, 42 + padding),
                (0, 0, 1, 42 + padding), (0, 0, 2, 72 + padding), (0, 0, 4, 132 + padding)):
            edge = 2 * radius
            corner = 2 * (radius // 2)
            for dx, dy, hit in ((0, 0, True), (edge + 1, 0, True), (edge + 2, 0, False),
                                (0, -edge - 2, True), (0, -edge - 3, False),
                                (edge, corner - 1, True), (edge, corner, False)):
                # Include a bonus life and a wrap through zero.
                for score in (0, 0x0980, 0x9990):
                    case = size, shot, ship, rock, dx, dy, score
                    assert probe(*case) == hit, case
                    count += 1
    print(f"Rev 4 matched on {count} saucer contacts and near misses, "
          "including scores, lives, timers and sound gates.")


def targeting(host, cpu):
    ram = cpu.memory
    u8, s8, u16 = ctypes.c_uint8, ctypes.c_int8, ctypes.c_uint16
    host.heading.argtypes = [u8, u8]
    host.heading.restype = u8
    for dx, dy in product(range(256), repeat=2):
        cpu.x, cpu.y = dx, dy
        call(cpu, 0x76f0)
        angle = host.heading(dx, dy)
        assert angle == cpu.a, (dx, dy, angle, cpu.a)

    hostile = (u16 * 7).in_dll(host, "hostile")
    host.fire_probe.argtypes = [u16, u8, u8, u8, u16, u16, u16, u16, s8, s8]
    host.fire_probe.restype = None
    host.enemy_contact.argtypes = [u8, u8, ctypes.c_int16, ctypes.c_int16]
    host.enemy_contact.restype = None
    xs, ys = [(u16 * 35).in_dll(host, "position_" + axis) for axis in "xy"]
    vx, vy = [(u8 * 35).in_dll(host, "speed_" + axis) for axis in "xy"]
    kinds = (u8 * 35).in_dll(host, "kind")

    def place(slot, kind, x, y):
        ram[0x200 + slot] = kind
        ram[0x2af + slot], ram[0x269 + slot] = x & 255, x >> 8
        ram[0x2d2 + slot], ram[0x28c + slot] = y & 255, y >> 8

    def compare_slots(label):
        for i in (29, 30):
            x = ram[0x2af + i] + 256 * ram[0x269 + i]
            y = ram[0x2d2 + i] + 256 * ram[0x28c + i]
            actual = kinds[i], xs[i], ys[i], vx[i], vy[i]
            expected = ram[0x200+i], x, y, ram[0x223+i], ram[0x246+i]
            assert actual == expected, (label, i, actual, expected)

    count = 0
    for n, size, score in product(range(256), (1, 2), (0x34, 0x35)):
        seed = (n << 7) | n | 0x100
        x, y = (n * 269) % 8192, (n * 421) % 6144
        target_x, target_y = 8191 - x, 6143 - y
        speed_x = 16 if n & 4 else -16
        speed_y = (-16, 0, 16)[n % 3]
        # Exercise both available slots, the fallback and the full pair.
        for occupied in (0, 1, 2, 3):
            ram[:0x400] = bytes(0x400)
            ram[0x1c], ram[0x5c], ram[0x53], ram[0x2f7] = 1, 4, score, 1
            ram[0x5f:0x61] = seed.to_bytes(2, 'little')
            place(27, 1, target_x, target_y)
            place(28, size, x, y)
            ram[0x23f], ram[0x262] = speed_x & 255, speed_y & 255
            ram[0x21d:0x21f] = [occupied & 1, occupied & 2]
            call(cpu, 0x6b93)
            args = seed, score, size, occupied, target_x, target_y, x, y, speed_x, speed_y
            host.fire_probe(*args)
            expected = [ram[0x5f] + 256 * ram[0x60], ram[0x2f7], ram[0x67] >> 7]
            assert hostile[:3] == expected, (args, hostile[:3], expected)
            compare_slots(args)
            count += 1
        # Move a fresh shot to expiry, including edge wrap and timer ticks.
        if n % 16 == 0:
            ram[0x21d:0x21f] = [0, 0]
            ram[0x2f7] = 1
            ram[0x5f:0x61] = seed.to_bytes(2, 'little')
            call(cpu, 0x6b93)
            host.fire_probe(seed, score, size, 0, target_x, target_y, x, y, speed_x, speed_y)
            for tick in range(4, 73):
                ram[0x5c] = tick
                ram[2:4] = [0, 0x40]
                call(cpu, 0x6f57)
                host.move_probe(tick)
                compare_slots((args, tick))

    cases = 0
    for ship, rock, delta in product((0, 1), (0, 1, 2, 4),
                                     (0, 85, 86, -86, -87, 145, 146, 265, 266)):
        ram[:0x400] = bytes(0x400)
        ram[0x1c], ram[0x57], ram[0x2f6] = 1, 3, int(bool(rock))
        place(0, rock, 2048 + delta, 2048)
        place(27, ship, 2048 + delta, 2048)
        place(29, 13, 2048, 2048)
        call(cpu, 0x69f0)
        host.enemy_contact(ship, rock, delta, 0)
        expected = [ram[0x21d], ram[0x21b], ram[0x200], ram[0x57], ram[0x2fa],
                    ram[0x2f6], ram[0x52] + 256 * ram[0x53]]
        assert hostile[:] == expected, ((ship, rock, delta), hostile[:], expected)
        cases += 1
    print(f"Rev 4 matched all 65,536 headings, {count:,} firing decisions, "
          f"64 trajectories and {cases} hostile contacts and misses.")


def compare(host, program, vectors):
    words = (ctypes.c_uint16 * 4096).in_dll(host, "dvg_words")
    words[2048:3072] = [int.from_bytes(vectors[i:i+2], "little") for i in range(0, 2048, 2)]
    state = (ctypes.c_uint16 * 11).in_dll(host, "flight")
    host.flight_begin.restype = None
    host.flight_tick.restype = None
    host.flight_entry.argtypes = [ctypes.c_uint16] + [ctypes.c_uint8] * 5
    host.flight_entry.restype = None
    ram = bytearray(65536)
    ram[0x5000:0x5800] = vectors
    ram[0x6800:0x8000] = program
    cpu = MPU(memory=ram)

    def check(where):
        size = ram[0x21c]
        seed = ram[0x5f] + (ram[0x60] << 8)
        x = ram[0x2cb] + (ram[0x285] << 8)
        y = ram[0x2ee] + (ram[0x2a8] << 8)
        siren = siren_value(ram)
        expected = [size, ram[0x2f7], ram[0x2f8], ram[0x2fd], ram[0x2f9], seed,
                    x if size else 0, y, ram[0x23f], ram[0x262], siren]
        assert list(state) == expected, (where, expected, list(state))
        return siren

    ram[0x1c] = ram[0x21b] = 1  # One player, active ship
    ram[0x2f5], ram[0x2f8], ram[0x2fd] = 2, 146, 5
    call(cpu, 0x7168)  # Launch the first wave and set the initial countdown.
    host.flight_begin()
    edges = []
    previous = 0
    for tick in range(1, 3201):
        ram[0x5c] = tick & 255
        ram[2:4] = [0, 0x40]  # Empty display list for move and draw.
        call(cpu, 0x6b93)  # Update saucer
        call(cpu, 0x6f57)  # Move, including departure at the horizontal seam
        call(cpu, 0x7555)  # Sound latches
        call(cpu, 0x77b5)  # End-of-tick random draw
        host.flight_tick()
        siren = check(tick)
        if siren != previous:
            edges.append((tick, siren))
            previous = siren
    assert edges == [(508, 2), (1019, 0), (1576, 2), (2087, 0), (2620, 2), (3131, 0)], edges

    def entry(seed, interval, score_high, quiet=0, rocks=4, ship=1):
        ram[:0x400] = bytes(0x400)
        ram[0x1c], ram[0x5c] = 1, 4
        ram[0x5f], ram[0x60] = seed & 255, seed >> 8
        ram[0x53], ram[0x21b], ram[0x2ee] = score_high, ship, 0xa5
        ram[0x2f6:0x2fa] = [rocks, 1, interval, quiet]
        ram[0x2fd] = 6
        call(cpu, 0x6b93)
        call(cpu, 0x7555)
        args = seed, interval, score_high, quiet, rocks, ship
        host.flight_entry(*args)
        return check(args)

    # Exercise both sides, the forced-large cutoff, the interval floor,
    # and the score at which all eligible saucers become small.
    sizes = set()
    for i, interval, score in product(range(256), (146, 134, 128, 32), (0x29, 0x30)):
        # Exercise all 256 possible bytes of each of the first two draws.
        # Bit 8 keeps even the first seed away from the zero fallback.
        seed = i | (i << 7) | 0x100
        sizes.add(entry(seed, interval, score))
    assert sizes == {1, 2}
    # A recent rock break can defer a launch. An absent or exploding
    # player freezes the countdown even if the quiet period has elapsed.
    for quiet, rocks, ship in product((0, 1, 2, 80), (0, 5, 6, 7), (0, 1, 0xa0)):
        entry(0, 146, 0, quiet, rocks, ship)
    print("Rev 4 matched over 3,200 flight ticks and 2,096 launch probes, "
          "including both sizes, steering, departure and siren controls.")
    contacts(host, cpu)
    targeting(host, cpu)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "saucer.so"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include",
                        HERE / "saucer.c", "-o", library], check=True)
        compare(ctypes.CDLL(str(library)), *images(args.archive))


if __name__ == "__main__":
    main()
