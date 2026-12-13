"""Check the portable heartbeat against the supplied rev 4 instructions.

Inject ship, hyperspace and rock states at logical tick boundaries. Compare
the latch, gate, gap, period and sound events. The mixer and wall clock are
outside this test.
"""
import argparse
import ctypes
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


def trace(host, program, phases):
    state = (ctypes.c_uint8 * 6).in_dll(host, "beat_state")
    host.asteroid_reset_state()
    ram = bytearray(65536)
    ram[0x6800:0x8000] = program
    cpu = MPU(memory=ram)
    ram[0x1c], ram[0x57], ram[0x2f5] = 1, 3, 2  # One player, three lives
    call(cpu, 0x6929)  # Initialize latch, timer and period.
    # One silent tick reloads the gap during the board's no-rock intro.
    # Align the start of play with the port's direct start at tick zero.
    call(cpu, 0x7555)
    tick = 0
    edges = []
    for length, ship, warp, rocks in phases:
        if not ram[0x2f6] and rocks:
            call(cpu, 0x7168)  # Launch resets the period, preserving the gap.
            assert ram[0x2f6] == rocks
        for _ in range(length):
            tick += 1
            ram[0x5c] = tick & 255
            ram[0x21b], ram[0x59], ram[0x2f6] = ship, warp, rocks
            before = ram[0x3a00]
            call(cpu, 0x6885)  # Cabinet updates the period before sound.
            call(cpu, 0x7555)
            after = ram[0x3a00]
            # Repeated writes of the muted latch are silent.
            changed = before != after
            value = {0x10: 1, 0x14: 2, 0x00: 0, 0x04: 0}[after]
            if changed:
                edges.append((tick, value))
            expected = [*ram[0x6c:0x6f], ram[0x2fc], int(changed), value if changed else 0]
            host.beat_frame(ship, warp, rocks)
            assert list(state) == expected, (tick, ship, warp, rocks, expected, list(state))
    return edges


def compare(host, program):
    host.asteroid_reset_state.restype = None
    host.beat_frame.argtypes = [ctypes.c_uint8] * 3
    host.beat_frame.restype = None
    # Each phase supplies ticks, ship, hyperspace flag and remaining rocks.
    edges = trace(host, program, [(3200, 1, 0, 4)])
    assert edges[:6] == [(48, 1), (52, 0), (100, 2), (104, 0), (151, 1), (155, 0)]
    for (start, _), (end, off) in zip(edges[::2], edges[1::2]):
        assert end - start == 4 and off == 0
    starts = [tick for tick, value in edges if value and tick > 2560]
    assert len(starts) > 50 and all(b - a == 12 for a, b in zip(starts, starts[1:]))

    # Cut a pulse short, let the clock run through death and respawn, then
    # cross a wave boundary after the period has shortened.
    edges = trace(host, program, [(49, 1, 0, 4), (70, 0xa0, 0, 4), (20, 0, 0, 4),
                                  (100, 1, 0, 4), (128, 1, 0, 0), (100, 1, 0, 6)])
    assert edges[:2] == [(48, 1), (50, 0)]
    for warp in (1, 128):
        edges = trace(host, program, [(47, 1, 0, 4), (6, 0, warp, 4)])
        assert edges == [(48, 1), (52, 0)]
    print("Heartbeat matched rev 4 through the speed floor, death, respawn, "
          "wave change and both hyperspace flags.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "heartbeat.so"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include",
                        HERE / "heartbeat.c", "-o", library], check=True)
        program, _ = images(args.archive)
        compare(ctypes.CDLL(str(library)), program)


if __name__ == "__main__":
    main()
