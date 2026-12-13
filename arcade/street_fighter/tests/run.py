"""Execute original SFE cabinet interrupts, then compare C and linked targets."""

import argparse
import ctypes as c
from hashlib import sha256
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from zipfile import ZipFile

from unicorn import Uc, UC_ARCH_M68K, UC_MODE_BIG_ENDIAN, UC_HOOK_MEM_WRITE
from unicorn.m68k_const import (UC_CPU_M68K_M68000, UC_M68K_REG_SR, UC_M68K_REG_A7,
                                UC_M68K_REG_PC, UC_M68K_REG_D0)

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
CORE = HERE.parent / "street_fighter_arcade.c"
ENTRIES = ("sf_cabinet_reset", "sf_queue_sound", "sf_cabinet_tick",
           "sf_music_reset", "sf_music_poll")
RAM, IO = 0xff8000, 0xc00000
BANKS = (0x8346c3ca, 0xb40e67ee, 0x2547192b, 0x3a4bfaa8, 0x477c3d5b, 0x79680f4e)
DIGEST = "799875dc9bd9e3277ea0163dca4beded5b808e36cc9db852096b54152a48afe1"
REGIONS = (("sf_pads", 24), ("sf_coins", 16), ("sf_tasks", 32), ("sf_clock", 4),
           ("sf_latched_sticks", 2), ("sf_sound_latch", 2), ("sf_ticks", 2), ("sf_sound", 32))
RESET, QUEUE, TICK = range(3)


def main_image(path):
    """Identify the six SFE chips by CRC and verify the complete big-endian image."""
    with ZipFile(path) as z:
        found = {m.CRC: m for m in z.infolist() if m.file_size == 65536}
        image = bytearray(0x60000)
        for lane in range(2):
            for index, crc in enumerate(BANKS[lane * 3:lane * 3 + 3]):
                if crc not in found:
                    raise ValueError(f"{path} lacks a 64 KiB chip with CRC {crc:08x}")
                image[index * 0x20000 + lane:(index + 1) * 0x20000:2] = z.read(found[crc])
    if sha256(image).hexdigest() != DIGEST:
        raise ValueError("Unexpected SFE program image")
    return bytes(image)


def words(data):
    """Normalize board words to the little-endian test stream."""
    return b"".join(data[i:i+2][::-1] for i in range(0, len(data), 2))


class Board:
    def __init__(self, image):
        self.stack, self.reset_pc = struct.unpack_from(">II", image)
        self.irq = struct.unpack_from(">I", image, 0x64)[0]
        self.cpu = cpu = Uc(UC_ARCH_M68K, UC_MODE_BIG_ENDIAN)
        cpu.ctl_set_cpu_model(UC_CPU_M68K_M68000)
        for start, length in ((0, len(image)), (RAM, 0x8000), (IO, 0x1000)):
            cpu.mem_map(start, length)
        cpu.mem_write(0, image)
        cpu.reg_write(UC_M68K_REG_SR, 0x2700)
        cpu.reg_write(UC_M68K_REG_A7, self.stack)
        self.outputs = []
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.observe, begin=IO, end=IO + 0xfff)

    def observe(self, _, access, address, size, value, context):
        self.outputs.append((address - IO, size, value & ((1 << (8 * size)) - 1)))

    def execute(self, start, end):
        self.cpu.emu_start(start, end, count=30000)
        if (self.cpu.reg_read(UC_M68K_REG_PC) != end or
                self.cpu.reg_read(UC_M68K_REG_A7) != self.stack):
            raise AssertionError(f"Unbalanced or unfinished original path at {start:#x}")

    def reset(self, dips):
        self.cpu.mem_write(IO + 8, bytes([255, 0xc0 | dips]))
        self.cpu.mem_write(IO + 28, b"\xff\xff")
        self.execute(self.reset_pc, 0x3a05a)
        # Skip two unrelated video initialization calls and the calling RTS.
        self.execute(0x3a778, 0x3a794)

    def enqueue(self, command):
        self.cpu.reg_write(UC_M68K_REG_D0, command)
        # Give the producer a real return address outside its body. Its
        # RTS is also reached when initializing the three startup commands.
        self.cpu.reg_write(UC_M68K_REG_A7, self.stack - 4)
        self.cpu.mem_write(self.stack - 4, struct.pack(">I", 0x3a794))
        self.execute(0x3a7f0, 0x3a794)

    def tick(self, inputs, sticks, panel=0):
        p, q, r, s, mode, side, coins, inhibit = inputs
        self.cpu.mem_write(RAM + 0x728, bytes([mode]))
        self.cpu.mem_write(RAM + 0x722, bytes([side]))
        switches = 0xffff ^ ((coins & 3) | ((coins & 12) << 6))
        self.cpu.mem_write(IO, struct.pack(">HH4B", switches, sticks, r, p, s, q))
        self.cpu.mem_write(IO + 12, bytes([0, panel | (128 if inhibit else 0)]))
        self.outputs.clear()
        self.execute(self.irq, 0x3a1cc)  # stop just before RTE
        latch = int.from_bytes(self.cpu.mem_read(IO + 28, 2), "big")
        expected = [] if inhibit else [(26, 1, 0), (28, 2, latch)]
        if self.outputs != expected:
            raise AssertionError(f"Unexpected original device writes {self.outputs}")

    def snapshot(self):
        """Read only named live state. Exclude stack, scratch and unused padding."""
        m = self.cpu.mem_read(RAM, 0x730)
        pressures = b"".join(m[0x690+i:0x6b0:8] for i in range(5))
        strengths = m[0x6b0:0x6b2] + m[0x6da:0x6dc]
        coins = b"".join(m[0x63a+i:0x65a:8] for i in range(4))
        tasks = m[6:262:16] + m[7:263:16]
        # Sound cursors are byte offsets into a word array on the board.
        clock = bytes([m[2], m[0], m[0x65f] // 2, m[0x661] // 2])
        values = m[0x68e:0x690] + self.cpu.mem_read(IO + 28, 2) + m[4:6] + m[0x662:0x682]
        return pressures + strengths + coins + tasks + clock + words(values)


class Cases:
    def __init__(self, board, out):
        self.board, self.out = board, out
        self.counts = [0, 0, 0]
        self.seed = None

    def record(self, op, arg=0, controls=bytes(8)):
        if op == RESET:
            self.board.reset(arg)
        elif op == QUEUE:
            self.board.enqueue(arg)
        else:
            self.board.tick(controls, arg)
        self.counts[op] += 1
        self.out.write(struct.pack("<BBH", op, self.seed is not None, arg) + controls)
        if self.seed is not None:
            self.out.write(self.seed)
            self.seed = None
        self.out.write(self.board.snapshot())

    def run(self):
        # All DIP pairs, including warm restarts with work RAM filled.
        for dips in range(64):
            self.board.cpu.mem_write(RAM, bytes([0xa5]) * 0x8000)
            self.record(RESET, dips)
        # Exercise live histories, saturated coin counters and sound queue wrap.
        for tick in range(4096):
            if tick % 23 < 2 or 300 <= tick < 330:
                self.record(QUEUE, (tick * 257) & 0xffff)
            if tick == 2048:
                self.record(RESET, 0)
            mode = (0, 1, 2, 0x80, 0xc0, 3, 0xff)[(tick // 37) % 7]
            side = (1, 2, 4, 0)[(tick // 9) % 4]
            pads = [(0, 15, 16, 149, 149, 100, 60, 0)[(tick + i) % 8] for i in range(4)]
            coins = sum(1 << i for i, period in enumerate((1, 99, 100, 101))
                        if tick % (period + 1) < period)
            self.record(TICK, tick * 13, bytes([*pads, mode, side, coins, tick % 17 == 0]))
        # All 256 selection values against representative side masks.
        # Explicitly seed latch edges, tick rollover and saturated switches.
        for mode in range(256):
            for side in (0, 1, 2, 3, 4, 5, 6, 7, 255):
                self.board.cpu.mem_write(RAM + 0x690, bytes(32))
                self.board.cpu.mem_write(RAM + 0x63a, bytes([1, 255]))
                self.board.cpu.mem_write(RAM + 0x642, bytes([99, 254]))
                self.board.cpu.mem_write(RAM + 0x64a, bytes([100, 255]))
                self.board.cpu.mem_write(RAM + 4, bytes([255, 255]))
                self.seed = self.board.snapshot()
                self.record(TICK, 0x55aa, bytes([0, 1, 2, 3, mode, side, 0, 0]))
        # Cover every peak/sample pair with four pads per interrupt.
        # Set one preceding decline so a further decline finishes next poll.
        for peak in range(256):
            for sample in range(0, 256, 4):
                self.board.cpu.mem_write(RAM + 0x690, bytes([255, 255, 1, 12, peak, 0, 0, 0]) * 4)
                self.seed = self.board.snapshot()
                self.record(TICK, peak, bytes([*range(sample, sample + 4), 128, 1, 0, 0]))
        # Check the timeout comparison and the wrap of a zero task delay.
        for age in range(256):
            self.board.cpu.mem_write(RAM + 0x690, bytes([255, 255, 2, age, 173, 0, 0, 0]) * 4)
            self.board.cpu.mem_write(RAM + 6, b"".join(
                bytes([(8, 1, 2, 4)[i % 4], age]) + bytes(14) for i in range(16)))
            self.seed = self.board.snapshot()
            self.record(TICK, age, bytes([0, 15, 16, 255, 192, 1, 0, 0]))
        print(f"68000 reference: {self.counts[0]} resets, {self.counts[1]} enqueues, "
              f"{self.counts[2]} interrupts", flush=True)


def host(compiler, temp, data):
    lib = temp / ("cabinet-" + Path(compiler).name + ".so")
    subprocess.run([compiler, "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror", "-fPIC",
                    "-shared", "-I", ROOT / "compiler/include", CORE, "-o", lib], check=True)
    program = c.CDLL(str(lib))
    program.sf_cabinet_tick.restype = c.c_uint8
    fields = [(c.c_ubyte * size).in_dll(program, name) for name, size in REGIONS]
    cabinet = (c.c_ubyte * 8).in_dll(program, "sf_cabinet")
    sticks = c.c_uint16.in_dll(program, "sf_sticks")
    pos, number = 0, 0
    while pos < len(data):
        op, inject, arg = struct.unpack_from("<BBH", data, pos)
        controls = data[pos + 4:pos + 12]
        pos += 12
        number += 1
        if inject:
            for i, field in enumerate(fields):
                chunk = data[pos:pos + len(field)]
                field[:] = words(chunk) if i >= 4 and sys.byteorder == "big" else chunk
                pos += len(field)
        if op == RESET:
            program.sf_cabinet_reset(arg)
        elif op == QUEUE:
            program.sf_queue_sound(arg)
        else:
            cabinet[:] = controls
            sticks.value = arg
            if program.sf_cabinet_tick() != (not controls[7]):
                raise AssertionError(f"Wrong latch strobe on case {number}")
        for i, ((name, size), field) in enumerate(zip(REGIONS, fields)):
            actual = words(bytes(field)) if i >= 4 and sys.byteorder == "big" else bytes(field)
            if actual != data[pos:pos + size]:
                raise AssertionError(f"Case {number} {name}: {actual.hex()} "
                                     f"expected {data[pos:pos + size].hex()}")
            pos += size
    print(f"{compiler}: {number} cabinet snapshots match", flush=True)


def native(compiler, temp, data, debug, runner_name="cabinet", entries=ENTRIES, runner_options=()):
    target = temp / "target"
    subprocess.run(["cargo", "build", "--release", "--locked", "--bin", runner_name,
                    "--manifest-path",
                    HERE / "Cargo.toml", "--target-dir", target], check=True)
    runner = target / "release" / runner_name
    options = ["-O0", "--debug-contracts"] if debug else ["-O1"]
    for entry in entries:
        options.extend(["--entry", entry])
    for cpu in ("6502", "z80", "65816"):
        binary = temp / f"{cpu}.bin"
        subprocess.run([compiler, "--target", cpu, "--whole-program", "--link", *options,
                        CORE, "-o", binary], check=True)
        info = json.loads(binary.with_suffix(".json").read_text())
        if info["initialized_ram_bytes"]:
            raise ValueError("Unexpected RAM initializer")
        layout = ["rom_origin", "ram_origin", "ram_bytes"]
        if cpu == "65816":
            layout.extend(["zero_page_origin", "zero_page_bytes", "code_bytes"])
        subprocess.run([runner, cpu, binary, *(str(info[key]) for key in layout), *runner_options],
                       input=data, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--cc", action="append", help="C99 host compiler, repeat to run several")
    parser.add_argument("--native", action="store_true", help="also replay linked cc8b targets")
    parser.add_argument("--debug-contracts", action="store_true", help="build cc8b at O0 with checks")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    args = parser.parse_args()
    if args.debug_contracts and not args.native:
        parser.error("--debug-contracts requires --native")
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        cases = temp / "cabinet.cases"
        with cases.open("wb") as out:
            Cases(Board(main_image(args.archive)), out).run()
        data = cases.read_bytes()
        for compiler in args.cc or ["cc"]:
            host(compiler, temp, data)
        if args.native:
            native(args.cc8b, temp, data, args.debug_contracts)


if __name__ == "__main__":
    main()
