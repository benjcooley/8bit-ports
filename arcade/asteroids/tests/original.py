"""Compare native C and linked 6502 routines with the supplied board program."""
import argparse
import ctypes
import json
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu6502 import MPU
from rom import ARCHIVE, images

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
ENTRY = dict(asteroid_random=0x77b5, asteroid_sine=0x77d5, rock_speed=0x7233,
             ship_controls=0x7086, launch_wave=0x7168, hyperspace=0x6e74)
# Byte lengths for the executed subset of NMOS 6502 addressing modes.
LENGTH = dict(imp=1, acc=1, imm=2, zpg=2, zpx=2, zpy=2, rel=2, inx=2, iny=2,
              abs=3, abx=3, aby=3, ind=3)


class Machine:
    """Report dynamic costs including callees. Count each executed opcode once for size."""
    def __init__(self, base, data, entries):
        self.ram = bytearray(65536)
        self.ram[base:base + len(data)] = data
        self.cpu = MPU(memory=self.ram)
        self.entry = entries
        self.trace = {name: set() for name in ENTRY}
        self.cost = {name: [0, 0, 0] for name in ENTRY}

    def call(self, name, value=0):
        cpu = self.cpu
        cpu.pc = self.entry[name]
        cpu.a = value
        # Two original routines enter immediately after a load or addition.
        cpu.p = cpu.UNUSED | (value & cpu.NEGATIVE) | (0 if value else cpu.ZERO)
        cpu.sp = 0xff
        cpu.stPushWord(0xfffe)  # Stop when the outermost RTS reaches $ffff.
        start = cpu.processorCycles
        trace = self.trace[name]
        count = 0
        while cpu.pc != 0xffff:
            trace.add(cpu.pc)
            cpu.step()
            count += 1
            if count > 20000:
                raise AssertionError(f"{name} failed to return at ${cpu.pc:04x}")
        assert cpu.sp == 0xff
        stats = self.cost[name]
        stats[0] += 1
        stats[1] += count
        stats[2] += cpu.processorCycles - start
        return cpu.a

    def size(self, addresses):
        return sum(LENGTH[self.cpu.disassemble[self.ram[pc]][1]] for pc in addresses)


def build(temp, cc, cc8b):
    so = temp / "probes.so"
    subprocess.run([cc, "-std=c99", "-O2", "-fPIC", "-shared", "-I", ROOT / "compiler/include",
                    HERE / "original.c", "-o", so], check=True)
    host = ctypes.CDLL(str(so))
    flags = [arg for name in ENTRY for arg in ("--entry", name)]
    binary = temp / "probes.bin"
    subprocess.run([cc8b, "--target", "6502", "--whole-program", "--link", *flags,
                    HERE.parent / "asteroids_arcade.c", "-o", binary], check=True)
    layout = json.loads(binary.with_suffix(".json").read_text())
    labels = {name.lstrip("."): int(addr, 16) for _, addr, name in
              (line.split() for line in binary.with_suffix(".lbl").read_text().splitlines())}
    machine = Machine(layout["rom_origin"], binary.read_bytes(), labels)
    return host, machine


class Port:
    """Use the same field probes for host globals and exported cc8b symbols."""
    def __init__(self, host, native, vectors):
        self.native = native
        self.host = host

        def array(name, length, element=ctypes.c_uint8):
            view = element * length
            if native:
                return view.from_buffer(native.ram, native.entry[name])
            return view.in_dll(host, name)

        self.fields = tuple((ctypes.c_uint8 * 14).in_dll(host, "probe_fields"))
        self.state = array("asteroid", max(self.fields[:10]) + 1)
        self.vx, self.vy = (array("speed_" + axis, 32) for axis in "xy")
        self.x, self.y = (array("position_" + axis, 32, ctypes.c_uint16) for axis in "xy")
        self.kind = array("kind", 32)
        words = array("dvg_words", 4096, ctypes.c_uint16)
        for i in range(1024):
            words[0x800 + i] = vectors[i * 2] | vectors[i * 2 + 1] << 8

    def call(self, name, arg=None):
        returns = name not in ("ship_controls", "launch_wave", "hyperspace")
        if self.native:
            m = self.native
            if arg is not None:
                m.ram[m.entry[name + "__arg0"]] = arg
            m.call(name)
            return m.ram[m.entry[name + "__result"]] if returns else None
        fn = getattr(self.host, "probe_" + name)
        fn.restype = ctypes.c_uint8 if returns else None
        fn.argtypes = [] if arg is None else [ctypes.c_uint8]
        return fn() if arg is None else fn(arg)

    def seed(self, value):
        index = self.fields[0]
        self.state[index:index + 2] = (value & 255, value >> 8)

    def random(self, seed):
        self.seed(seed)
        result = self.call("asteroid_random")
        i = self.fields[0]
        return result, *self.state[i:i + 2]

    def steer(self, bits, tick, angle, vx, vy):
        _, frame, direction, fx, fy, _, _, _, _, _, ship, left, right, thrust = self.fields
        self.state[frame], self.state[direction] = tick, angle
        self.vx[ship], self.state[fx] = (vx >> 8) & 255, vx & 255
        self.vy[ship], self.state[fy] = (vy >> 8) & 255, vy & 255
        self.call("ship_controls", (left if bits & 1 else 0) | (right if bits & 2 else 0)
                  | (thrust if bits & 4 else 0))
        return self.state[direction], self.vx[ship], self.state[fx], self.vy[ship], self.state[fy]

    def jump(self, seed, rocks):
        start, rocks_at = self.fields[0], self.fields[6]
        warp, timer, ship = self.fields[8:11]
        self.seed(seed)
        self.state[rocks_at], self.state[warp], self.state[timer] = rocks, 0, 0
        self.kind[ship], self.vx[ship], self.vy[ship] = 1, 11, 249
        self.x[ship], self.y[ship] = 0x1000 | (seed & 255), 0x0c00 | (seed >> 8)
        self.call("hyperspace")
        return (*self.state[start:start+2], self.state[warp], self.state[timer],
                self.kind[ship], self.vx[ship], self.vy[ship], self.x[ship], self.y[ship])

    def wave(self, seed, previous):
        start, _, _, _, _, size, rocks, period = self.fields[:8]
        self.seed(seed)
        self.state[size] = previous
        for i in range(27):
            self.x[i], self.y[i], self.kind[i] = i, 255 - i, 0
        self.call("launch_wave")
        active = [(self.kind[i], self.vx[i], self.vy[i], self.x[i], self.y[i])
                  for i in range(27) if self.kind[i]]
        return (*self.state[start:start + 2], self.state[size], self.state[rocks],
                self.state[period], active)


def compare(board, ports):
    mem = board.ram
    for name in ("rock_speed", "asteroid_sine"):
        for value in range(256):
            expected = board.call(name, value)
            for label, port in ports.items():
                result = port.call(name, value)
                assert result == expected, (label, name, value, result, expected)

    # All angles, switches and frame parities at rest, in motion and
    # against both velocity limits. Include an exact -64 integer speed.
    for vx, vy in ((0, 0), (301, -1307), (-16384, 16383), (16382, -16383)):
        for switches in range(16):
            buttons, tick = switches & 7, switches >> 3
            mem[0x2407] = (buttons & 1) << 7
            mem[0x2406] = (buttons & 2) << 6
            mem[0x2405] = (buttons & 4) << 5
            for angle in range(256):
                mem[0x5c], mem[0x61] = tick, angle
                mem[0x23e], mem[0x64] = (vx >> 8) & 255, vx & 255
                mem[0x261], mem[0x65] = (vy >> 8) & 255, vy & 255
                board.call("ship_controls")
                expected = tuple(mem[i] for i in (0x61, 0x23e, 0x64, 0x261, 0x65))
                for label, port in ports.items():
                    args = buttons, tick, angle, vx, vy
                    result = port.steer(*args)
                    assert result == expected, (label, "controls", args, result, expected)

    # Start each wave after the delay expires and with the saucer gone.
    # Seed the fractional positions to expose which bytes survive a wrap.
    for size in (2, 4, 6, 8, 10, 11):
        for seed in range(0, 65536, 257):
            mem[0x5f:0x61] = seed.to_bytes(2, "little")
            mem[0x2f5] = size
            for i in range(27):
                mem[0x2af + i], mem[0x2d2 + i] = i, 255 - i
            board.call("launch_wave")
            active = [(mem[0x200+i], mem[0x223+i], mem[0x246+i],
                       mem[0x269+i] * 256 + mem[0x2af+i], mem[0x28c+i] * 256 + mem[0x2d2+i])
                      for i in range(27) if mem[0x200+i]]
            expected = (*mem[0x5f:0x61], mem[0x2f5], mem[0x2f6], mem[0x2fc], active)
            for label, port in ports.items():
                result = port.wave(seed, size)
                assert result == expected, (label, "wave", size, seed, result, expected)

    # Compare all seeds, retaining one seed per raw Y draw so every
    # possible rock count also tests each failure threshold and tie.
    mem[0x1c], mem[0x2003] = 1, 128
    samples = {}

    def jump(seed, rocks):
        mem[0x5f:0x61] = seed.to_bytes(2, "little")
        mem[0x2f6], mem[0x59], mem[0x2fa] = rocks, 0, 0
        mem[0x21b], mem[0x23e], mem[0x261] = 1, 11, 249
        mem[0x284], mem[0x2a7] = 16, 12
        mem[0x2ca], mem[0x2ed] = seed & 255, seed >> 8
        board.call("hyperspace")
        expected = (*mem[0x5f:0x61], mem[0x59], mem[0x2fa], mem[0x21b],
                    mem[0x23e], mem[0x261], mem[0x284]*256 + mem[0x2ca],
                    mem[0x2a7]*256 + mem[0x2ed])
        for label, port in ports.items():
            result = port.jump(seed, rocks)
            assert result == expected, (label, "hyperspace", seed, rocks, result, expected)
        samples.setdefault(mem[0x5f] & 31, seed)

    for seed in range(65536):
        jump(seed, seed % 28)
    assert len(samples) == 32
    for seed in samples.values():
        for rocks in range(28):
            jump(seed, rocks)

    for seed in range(65536):
        mem[0x5f:0x61] = seed.to_bytes(2, "little")
        expected = (board.call("asteroid_random"), *mem[0x5f:0x61])
        for label, port in ports.items():
            result = port.random(seed)
            assert result == expected, (label, "random", seed, result, expected)


def report(board, native):
    print("Each pair is board/cc8b, including subroutines and RTS. Caller setup excluded.")
    print("Routine             Cases   Bytes reached   Mean instructions   Mean cycles")
    for name in ENTRY:
        n, ops, clocks = board.cost[name]
        m, instructions, cycles = native.cost[name]
        assert n == m
        print(f"{name:<18} {n:6}   {board.size(board.trace[name]):4}/{native.size(native.trace[name]):<4}"
              f"       {ops/n:7.1f}/{instructions/n:<7.1f}   {clocks/n:7.1f}/{cycles/n:<7.1f}")
    unique = [machine.size(set().union(*machine.trace.values())) for machine in (board, native)]
    print(f"Distinct instruction bytes reached, shared helpers counted once: {unique[0]}/{unique[1]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    args = parser.parse_args()
    program, vectors = images(args.archive)
    board = Machine(0x6800, program, ENTRY)
    board.ram[0x5000:0x5800] = vectors
    with tempfile.TemporaryDirectory() as directory:
        host, native = build(Path(directory), args.cc, args.cc8b)
        compare(board, {args.cc: Port(host, None, vectors), "cc8b": Port(host, native, vectors)})
        report(board, native)


if __name__ == "__main__":
    main()
