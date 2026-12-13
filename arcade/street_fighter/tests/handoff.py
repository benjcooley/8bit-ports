"""Trace the original SFE country confirmation through the first round setup."""
import argparse
from pathlib import Path
from struct import unpack

from unicorn import UC_HOOK_CODE
from unicorn.m68k_const import UC_M68K_REG_A4, UC_M68K_REG_D0, UC_M68K_REG_PC

from front import COIN, INSERT, MENU, Foreground
from run import RAM, main_image

PRESENTATION = 2
IDLE = (0, 0, 0, 0, 0)
# In selector order. Directions, country cue, enemy descriptor, two layer offsets.
COUNTRIES = (
    ("Japan",   (8, 2), 0x8f, 0x169ce, 0x1d40, 0x1800),
    ("China",   (4, 1), 0x92, 0x1711e, 0x2c40, 0x3e00),
    ("U.S.A",   (8, 1), 0x90, 0x16eae, 0x24c0, 0x2b00),
    ("England", (4, 2), 0x91, 0x175fe, 0x33c0, 0x5100),
)


class RoundSetup(Foreground):
    """Resume the original presentation task alongside the original menu."""

    slots = (MENU, PRESENTATION, INSERT, COIN)
    stop_at = 0x3d922

    def __init__(self, image):
        super().__init__(image)
        self.events = []
        for pc in (0x3d334, 0x41334, 0x3a7b6):
            self.cpu.hook_add(UC_HOOK_CODE, self.record, begin=pc, end=pc)

    def record(self, cpu, pc, _size, _data):
        if pc == 0x3d334:
            self.events = [(self.tick_index, "confirm", 0)]
        elif self.events:
            presentation = pc == 0x41334
            value = cpu.reg_read(UC_M68K_REG_D0) & (255 if presentation else 65535)
            self.events.append((self.tick_index, "present" if presentation else "sound", value))

    def trace(self, players, country):
        name, directions, cue, enemy, back, front = COUNTRIES[country]
        self.begin(63)
        # Start from the same ready, zero-credit state as the menu replay.
        # One-frame closures at the first chute and then a first-pad press.
        ticks = [IDLE] * 47 + [(1, 0, 0, 0, 0), IDLE] * players + [IDLE] * 72
        ticks += [(0, players, 0, 0, 0)] + [IDLE] * 3
        ticks += [(0, 0, move, 0, 0) for move in directions]
        ticks += [(0, 0, 0, force, 0) for force in (15, 16, 180, 180, 50, 0, 0)]
        for self.tick_index, inputs in enumerate(ticks + [IDLE] * 414, 1 - len(ticks)):
            self.frame(*inputs)
            if self.events and self.tasks[MENU].reg_read(UC_M68K_REG_PC) == self.stop_at:
                break

        def check(label, actual, expected):
            if actual != expected:
                raise AssertionError(f"{players}P {name} {label}: {actual!r} != {expected!r}")

        check("handoff tick", self.tick_index, 414)
        check("handoff PC", self.tasks[MENU].reg_read(UC_M68K_REG_PC), self.stop_at)
        check("requests", self.events, [
            (0, "confirm", 0), (1, "present", 2), (2, "sound", cue),
            (93, "present", 4), (93, "sound", 0x33), (245, "present", 5),
            (251, "sound", 0x97), (251, "sound", 0x0b),
            (409, "sound", 0x27), (411, "sound", 0x3f),
        ])
        read = self.cpu.mem_read
        check("side and route", read(RAM + 0x722, 7), bytes((3 - players, 0, 0, 0, country, 0, 0)))
        check("layer offsets", unpack(">HH", read(RAM + 0x688, 4)), (back, front))
        check("enemy descriptor", unpack(">I", read(RAM + 0x716, 4))[0], enemy if players == 1 else 0)
        pointers = [0x19610 + 160 * i for i in range(13)] + [0x19110, 0x191b0]
        check("route tables", unpack(">15I", read(RAM + 0x748, 60)),
              tuple(p + 40 * country for p in pointers))
        actors = self.tasks[MENU].reg_read(UC_M68K_REG_A4)
        check("actor base", actors, 0xffe000)
        left, right = RAM + 0x6b0, RAM + (0x704 if players == 1 else 0x6da)
        check("left actor", unpack(">II", read(actors + 0x438, 8)), (left, right))
        check("right actor", unpack(">II", read(actors + 0xa38, 8)), (right, left))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    program = main_image(parser.parse_args().archive)
    for count in (1, 2):
        for index in range(len(COUNTRIES)):
            RoundSetup(program).trace(count, index)
    print("SFE 68000: all 8 routes reached $3d922 at confirmation + 414 ticks")
