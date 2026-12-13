"""Compare the foreground tasks and the 2,048 text cells with the SFE chips."""
import argparse
from array import array
from io import BytesIO
import ctypes as c
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from unicorn import UC_HOOK_INTR
from unicorn.m68k_const import UC_M68K_REG_A0, UC_M68K_REG_D0, UC_M68K_REG_PC
from run import Board, CORE, HERE, IO, RAM, REGIONS, ROOT, main_image, native, words

TEXT = 0x800000
COIN, INSERT, MENU = 7, 3, 1
FRONT = (("sf_credit", 11), ("sf_front", 8), ("sf_coin_lines", 2),
         ("sf_cabinet", 8))


class Foreground(Board):
    """Run the real tasks, yielding at the game's three scheduler traps.

    The IRQ decrements the actual task delays. The test scheduler keeps
    the register contexts, resumes slots in order and stops the menu at
    the first country-specific branch. No title-animation task is run.
    """

    slots = (MENU, INSERT, COIN)
    stop_at = 0x3d334

    def __init__(self, image):
        super().__init__(image)
        self.image = image
        self.cpu.mem_map(TEXT, 0x1000)
        self.cpu.mem_map(0xb00000, 0x1000)
        self.cpu.hook_add(UC_HOOK_INTR, self.trap)

    def schedule(self, slot, pc):
        self.tasks[slot] = pc
        self.cpu.mem_write(RAM + 6 + slot * 16, bytes([1, 0]))

    def trap(self, cpu, number, _):
        pc = cpu.reg_read(UC_M68K_REG_PC)
        value = cpu.reg_read(UC_M68K_REG_D0) & 255
        cpu.reg_write(UC_M68K_REG_PC, pc + 2)
        if number == 32:  # start a foreground task
            self.schedule(value, cpu.reg_read(UC_M68K_REG_A0))
        elif number == 33:  # cancel
            cpu.mem_write(RAM + 6 + value * 16, b"\x00")
        elif number == 34:  # sleep
            cpu.mem_write(RAM + 6 + self.slot * 16, bytes([8, value]))
            cpu.emu_stop()
        else:
            raise AssertionError(f"Unexpected trap {number} at {pc:#x}")

    def dispatch(self):
        cabinet = self.cpu.context_save()
        for self.slot in self.slots:
            task = RAM + 6 + self.slot * 16
            if self.cpu.mem_read(task, 1)[0] not in (1, 2):
                continue
            self.cpu.mem_write(task, bytes([4, 0]))
            source = self.tasks[self.slot]
            if isinstance(source, int):
                self.cpu.context_restore(cabinet)
                pc = source
            else:
                self.cpu.context_restore(source)
                pc = self.cpu.reg_read(UC_M68K_REG_PC)
            self.cpu.emu_start(pc, self.stop_at, count=30000)
            end = self.cpu.reg_read(UC_M68K_REG_PC)
            if end == self.stop_at:
                self.cpu.mem_write(task, bytes(2))
            elif end != 0x3a288:
                raise AssertionError(f"Task {self.slot} stalled at {end:#x}")
            self.tasks[self.slot] = self.cpu.context_save()
        self.cpu.context_restore(cabinet)

    def begin(self, dips):
        self.reset(dips)
        self.cpu.mem_write(RAM + 0x6b0, self.image[0x3b26c:0x3b2cc])
        self.cpu.mem_write(RAM + 0x684, b"\x70\x70")
        self.cpu.mem_write(IO + 12, b"\xff\x7f")
        self.cpu.mem_write(TEXT, b"\x10\x3c" * 2048)
        self.tasks = {}
        self.schedule(INSERT, 0x3e336)
        self.schedule(COIN, 0x47144)
        self.dispatch()

    def frame(self, coins, starts, direction, first, second):
        side = self.cpu.mem_read(RAM + 0x722, 1)[0]
        selection = self.cpu.mem_read(RAM + 0x728, 1)[0]
        self.tick((first, second, 0, 0, selection, side, coins, 0), 0xffff ^ direction, 127 ^ starts)
        self.dispatch()


def cases():
    """One-frame switch closures, held inputs and mixed coin ratios."""
    for dips in range(64):
        for chute in range(4):
            yield dips, [(1 << chute, 0, 0, 0, 0) if tick % 6 == 0 else (0, 0, 0, 0, 0)
                         for tick in range(74)]
    idle = (0, 0, 0, 0, 0)
    for credits in (1, 2, 3):
        for starts in (1, 2, 3):
            for pad in range(2):
                ticks = [idle] * 47 + [(1, 0, 0, 0, 0), idle] * credits + [idle] * 72
                ticks += [(0, starts, 0, 0, 0)] + [idle] * 3
                ticks += [(0, 0, d, 0, 0) for d in range(16)]
                ticks += [(0, 0, 0, 0 if pad else value, value if pad else 0)
                          for value in (15, 16, 180, 180, 50, 0, 0)]
                yield 63, ticks


def build_host(compiler, temp):
    source = temp / "menu.c"
    source.write_text('#include "street_fighter_arcade.c"\n#include "preview/screen.h"\n'
                      'const uint16_t *menu(void) { return sf_screen; }\n')
    library = temp / ("front-" + Path(compiler).name + ".so")
    subprocess.run([compiler, "-std=c99", "-Wall", "-Wextra", "-Werror", "-O2", "-shared",
                    "-fPIC", "-I", ROOT / "compiler/include", "-I", CORE.parent,
                    source, "-o", library], check=True)
    host = c.CDLL(str(library))
    host.menu.restype = c.c_void_p
    return host


def check(compiler, temp, image, output):
    host = build_host(compiler, temp)
    screen = host.menu()
    table = image[0x141fa:0x15cde]
    board = Foreground(image)
    fields = [(c.c_ubyte * n).in_dll(host, name) for name, n in REGIONS + FRONT]
    credit, front, lines, panel = fields[-4:]
    sticks = c.c_uint16.in_dll(host, "sf_sticks")
    ticks = confirmations = 0
    for scenario, (dips, sequence) in enumerate(cases()):
        board.begin(dips)
        host.sf_front_reset(dips)
        for tick, inputs in enumerate(sequence):
            coins, starts, direction, pad, other = inputs
            board.frame(*inputs)
            panel[0], panel[1], panel[6] = pad, other, coins
            sticks.value = 0xffff ^ direction
            host.sf_front_tick(starts)
            m = board.cpu.mem_read(RAM, 0x730)
            ref = board.snapshot()
            context = f"case {scenario} frame {tick} inputs {inputs}"
            pos = 0
            for i, (name, size) in enumerate(REGIONS):
                actual = bytes(fields[i])
                if i >= 4 and sys.byteorder == "big":
                    actual = words(actual)
                if actual != ref[pos:pos+size]:
                    raise AssertionError(f"{context} {name}: {actual.hex()} != {ref[pos:pos+size].hex()}")
                pos += size
            expected = m[0x65d:0x65e] + m[0x63e:0x65a:8] + m[0x640:0x65a:8]
            if bytes(credit[:9]) != expected:
                raise AssertionError(f"{context} coins {bytes(credit[:9]).hex()} != {expected.hex()}")
            if bytes(lines) != m[0x684:0x686][::-1]:
                raise AssertionError(f"{context} lines {bytes(lines).hex()} != {m[0x684:0x686].hex()}")
            if (panel[4], panel[5], front[5]) != (m[0x728], m[0x722], m[0x726]):
                raise AssertionError(f"{context} selection {panel[4]}, {panel[5]}, {front[5]}")
            host.sf_draw_menu(table)
            actual = c.string_at(screen, 4096)
            want = board.cpu.mem_read(TEXT, 4096)
            if sys.byteorder == "little":
                swapped = array("H", want)
                swapped.byteswap()
                want = swapped.tobytes()
            if actual != want:
                index = next(i for i in range(4096) if actual[i] != want[i]) & ~1
                raise AssertionError(f"{context} menu {front[0]} at {index:#x}: "
                                     f"{actual[index:index+2].hex()} != {want[index:index+2].hex()}")
            output.write(bytes([dips if tick == 0 else 255, *inputs]))
            output.write(ref + bytes(credit) + bytes(front) + words(m[0x684:0x686]) + bytes(panel))
            ticks += 1
        confirmations += front[0] == 4
    print(f"{compiler}: {ticks} interrupts and full text planes, {confirmations} confirmations",
          flush=True)
    if ticks != 21644 or confirmations != 14:
        raise AssertionError("Incorrect replay length or accepted start count")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--cc", action="append", help="repeat for several host compilers")
    parser.add_argument("--native", action="store_true")
    parser.add_argument("--debug-contracts", action="store_true")
    parser.add_argument("--cc8b", type=Path, default=ROOT / "compiler/target/release/cc8b")
    args = parser.parse_args()
    if args.debug_contracts and not args.native:
        parser.error("--debug-contracts requires --native")
    image = main_image(args.archive)
    with tempfile.TemporaryDirectory() as directory:
        temp = Path(directory)
        expected = None
        for compiler in args.cc or ["cc"]:
            out = BytesIO()
            check(compiler, temp, image, out)
            if expected is not None and expected != out.getvalue():
                raise ValueError("Host traces disagree")
            expected = out.getvalue()
        if args.native:
            native(args.cc8b, temp, expected, args.debug_contracts, "front",
                   ("sf_front_reset", "sf_front_tick"))


if __name__ == "__main__":
    main()
