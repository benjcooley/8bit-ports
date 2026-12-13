"""Compare the original SFE country confirmation and round setup with portable C."""
import argparse
from array import array
import ctypes as c
from io import BytesIO
import sys
from tempfile import TemporaryDirectory
from pathlib import Path
from struct import unpack

from unicorn import UC_HOOK_CODE
from unicorn.m68k_const import UC_M68K_REG_A4, UC_M68K_REG_D0, UC_M68K_REG_PC

from front import COIN, INSERT, MENU, FRONT, TEXT, Foreground, build_host
from run import RAM, REGIONS, ROOT, main_image, native, words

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

    def trace(self, players, country, compare):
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
            compare(self, inputs, self.tick_index == 1 - len(ticks))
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


def replay(compiler, temp, program):
    host = build_host(compiler, temp)
    host.sf_game_reset.argtypes = host.sf_game_tick.argtypes = [c.c_uint8]
    host.sf_game_reset.restype = None
    host.sf_game_tick.restype = c.c_uint8
    fields = REGIONS + FRONT + (("sf_round", 6), ("sf_scroll", 4))
    views = {name: (c.c_uint8 * size).in_dll(host, name) for name, size in fields}
    panel = views["sf_cabinet"]
    sticks = c.c_uint16.in_dll(host, "sf_sticks")
    screen = host.menu()
    table = program[0x141fa:0x15cde]
    output = BytesIO()
    frames = 0

    def compare(board, inputs, reset):
        nonlocal frames
        if reset:
            host.sf_game_reset(63)
        coins, starts, direction, pad, other = inputs
        panel[0], panel[1], panel[6] = pad, other, coins
        sticks.value = 0xffff ^ direction
        if not host.sf_game_tick(starts):
            raise AssertionError("Premature end of round introduction")
        read = board.cpu.mem_read
        context = f"{players}P {COUNTRIES[country][0]} tick {board.tick_index}"

        def check(label, actual, expected):
            if actual != expected:
                raise AssertionError(f"{context} {label}: {actual!r} != {expected!r}")

        # The reference uses 68000 pointers. Compare role and descriptor
        # indices so the portable game never needs a board RAM address.
        _, request, _, left, right, enemy = views["sf_round"]
        check("request", request, read(RAM + 0x14b6, 1)[0])
        check("handshake", panel[4], read(RAM + 0x728, 1)[0])
        if board.tick_index >= 0:
            check("layers", host.sf_scene_mask(), read(RAM + 0x682, 1)[0] & 0x68)
            check("scroll", bytes(views["sf_scroll"]), words(read(RAM + 0x688, 4))
                  if sys.byteorder == "little" else read(RAM + 0x688, 4))
            controls = {0: 0, RAM + 0x6b0: 1, RAM + 0x6da: 2, RAM + 0x704: 3}
            actor = board.tasks[MENU].reg_read(UC_M68K_REG_A4)
            for offset, roles in ((0x438, (left, right)), (0xa38, (right, left))):
                pointers = unpack(">II", read(actor + offset, 8))
                check("controllers", roles, tuple(controls[p] for p in pointers))
            descriptor = unpack(">I", read(RAM + 0x716, 4))[0]
            check("opponent", 0 if enemy == 255 else 0x1675e + 0x270 * enemy, descriptor)

        snapshot = board.snapshot()
        cursor = 0
        output.write(bytes([63 if reset else 255, *inputs]))
        for name, size in fields:
            actual = bytes(views[name])
            if sys.byteorder == "big" and name in (
                    "sf_latched_sticks", "sf_sound_latch", "sf_ticks", "sf_sound",
                    "sf_coin_lines", "sf_scroll"):
                actual = words(actual)
            if cursor < len(snapshot):
                check(name, actual, snapshot[cursor:cursor+size])
            output.write(actual)
            cursor += size
        host.sf_draw_game(table)
        actual = c.string_at(screen, 4096)
        cells = array("H", read(TEXT, 4096))
        if sys.byteorder == "little":
            cells.byteswap()
        expected = cells.tobytes()
        if actual != expected:
            i = next(i for i in range(4096) if actual[i] != expected[i]) & ~1
            check(f"text cell {i // 2}", actual[i:i+2], expected[i:i+2])
        frames += 1

    for players in (1, 2):
        for country in range(len(COUNTRIES)):
            RoundSetup(program).trace(players, country, compare)
            if host.sf_game_tick(0) != 0:
                raise AssertionError("Game advanced past the first round boundary")
    print(f"{compiler}: {frames} game ticks and text planes, all eight first-round setups", flush=True)
    return output.getvalue()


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
    program = main_image(args.archive)
    with TemporaryDirectory() as directory:
        temp = Path(directory)
        expected = None
        for compiler in args.cc or ["cc"]:
            data = replay(compiler, temp, program)
            if expected is not None and data != expected:
                raise AssertionError("Host traces disagree")
            expected = data
        if args.native:
            native(args.cc8b, temp, expected, args.debug_contracts, "front",
                   ("sf_game_reset", "sf_game_tick"), ("--round",))


if __name__ == "__main__":
    main()
