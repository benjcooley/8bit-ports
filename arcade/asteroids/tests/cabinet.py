"""Compare rev 4 power-on, coin scans, paid starts and first wave with C.

Execute the supplied program from RESET. Four NMIs precede each main tick.
A host coin edge represents a valid switch leaving the chute. Check the
physical pulse separately, then inject only that pre-release state. Observe
the English glyph calls, independent of target display placement.
"""
import argparse
import copy
import ctypes
from pathlib import Path
import struct
import subprocess
import tempfile

from py65.devices.mpu6502 import MPU
from rom import ARCHIVE, ROOT, images

HERE = Path(__file__).resolve().parents[1]
COIN, START, START_TWO = 32, 64, 128
PLAYING, SCORES, ATTRACT = 0, 4, 5
WAIT = 0x680c
FONT = " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
NOTICES = {0: "HIGH SCORES", 1: "PLAYER 1", 6: "PUSH START", 9: "1 COIN 1 PLAY"}

# Keep the bridge local to this test. The C compiler owns all struct layout.
BRIDGE = """
#include "asteroids_arcade.c"
uint8_t snapshot[12];

void cabinet_begin(uint8_t credits, uint16_t clock, uint8_t ranked)
{
    asteroid_reset_state();
    asteroid.credits = credits;
    asteroid.tick = (uint8_t)clock;
    asteroid.front_clock = (uint8_t)(clock >> 8);
    high_scores[0] = ranked;
}

uint16_t cabinet_frame(uint8_t buttons)
{
    asteroid_frame(buttons);
    snapshot[0] = asteroid.credits;
    snapshot[1] = asteroid.players;
    snapshot[2] = asteroid.tick;
    snapshot[3] = asteroid.front_clock;
    snapshot[4] = asteroid.status;
    snapshot[5] = asteroid.ready;
    snapshot[6] = asteroid.player;
    snapshot[7] = asteroid.lives;
    snapshot[8] = asteroid.other_lives;
    snapshot[9] = kind[SHIP];
    snapshot[10] = asteroid.rocks;
    snapshot[11] = asteroid.intermission;
    return asteroid.display_end;
}
"""


class Board(bytearray):
    def __setitem__(self, index, value):
        # A read-modify-write of a DIP switch cannot write it back.
        if index == 0x2802:
            return
        if index == 0x3200 and (value ^ self[index]) & 4:
            self[0x200:0x300], self[0x300:0x400] = self[0x300:0x400], self[0x200:0x300]
        super().__setitem__(index, value)


def boot(program, vectors):
    ram = bytearray(65536)
    ram[0x6800:0x8000] = program
    ram[0x5000:0x5800] = vectors
    ram[0xfffa:] = ram[0x7ffa:0x8000]
    ram[0x2800], ram[0x2802] = 2, 1  # One coin per play, three ships, English.
    cpu = MPU(memory=Board(ram), pc=None)
    for _ in range(40000):
        cpu.step()
        if cpu.pc == WAIT:
            ram = cpu.memory
            assert ram[0x70:0x72] == bytes([0, 2])
            assert ram[0x1c] == ram[0x21b] == 0 and ram[0x2f6] == 4
            return cpu
    raise AssertionError(f"RESET stalled at ${cpu.pc:04x}")


def fresh(power_on):
    cpu = copy.copy(power_on)
    cpu.memory = Board(power_on.memory)
    return cpu


def scan(cpu):
    cpu.nmi()
    for _ in range(500):
        cpu.step()
        if cpu.pc == WAIT:
            return
    raise AssertionError(f"Coin scan stalled at ${cpu.pc:04x}")


def check_switch(power_on):
    # Hold the NMI phase fixed. The long-pulse limit depends on $5e & 7.
    for width in (4, 5, 8, 210, 211):
        cpu = fresh(power_on)
        ram = cpu.memory
        for level, count in ((0, 20), (128, width), (0, 128)):
            ram[0x2400] = level
            for sample in range(1, count + 1):
                scan(cpu)
                ram[0x5b] = 0  # Consume the tick signal during this NMI-only probe.
                if level == 128 and sample == 5:
                    assert ram[0x7a] == 26
                if not level and count == 128:
                    valid = 5 <= width <= 210
                    if sample == 8:
                        assert ram[0x77] == (120 if valid else 0)
                    assert ram[0x70] == int(valid and sample == 128), (width, sample)


def board_frame(cpu, buttons, edge):
    ram = cpu.memory
    if edge:
        ram[0x7a] = 26  # Switch high for five samples, now low. See check_switch.
    ram[0x2403] = 128 if buttons & START else 0
    ram[0x2404] = 128 if buttons & START_TWO else 0
    for _ in range(4):
        scan(cpu)
    messages = {}
    for _ in range(60000):
        if cpu.pc == 0x77f6:
            notice = cpu.y
            messages[notice] = ""
        elif cpu.pc == 0x7861:  # Actual glyph indices after language decoding.
            messages[notice] += FONT[(cpu.a >> 1) - 1]
        elif cpu.pc == 0x69eb:  # PLAYER number is appended separately.
            messages[1] += str(cpu.a)
        cpu.step()
        if cpu.pc == WAIT:
            return messages
    raise AssertionError(f"Main loop stalled at ${cpu.pc:04x}")


def compare(host, program, vectors):
    power_on = boot(program, vectors)
    check_switch(power_on)
    host.cabinet_begin.argtypes = [ctypes.c_uint8, ctypes.c_uint16, ctypes.c_uint8]
    host.cabinet_begin.restype = None
    host.cabinet_frame.argtypes = [ctypes.c_uint8]
    host.cabinet_frame.restype = ctypes.c_uint16
    snapshot = (ctypes.c_uint8 * 12).in_dll(host, "snapshot")
    words = (ctypes.c_uint16 * 4096).in_dll(host, "dvg_words")
    words[0x800:0xc00] = struct.unpack("<1024H", vectors)
    font_calls = words[0xb6a:0xb6a + len(FONT)]
    glyphs = {key: [font_calls[FONT.index(ch)] for ch in text] for key, text in NOTICES.items()}
    ticks = 0

    def scenario(inputs, credits=0, clock=0, ranked=0):
        nonlocal ticks
        cpu = fresh(power_on)
        ram = cpu.memory
        ram[0x70], ram[0x5c], ram[0x5d], ram[0x1d] = credits, clock & 255, clock >> 8, ranked
        host.cabinet_begin(credits, clock, ranked)
        previous = 0
        for step, buttons in enumerate(inputs, 1):
            context = (credits, clock, ranked, step, buttons)
            before = ram[0x1c]
            messages = board_frame(cpu, buttons, buttons & ~previous & COIN)
            previous = buttons
            end = host.cabinet_frame(buttons)
            ticks += 1
            assert 0 < end < 0x800 and words[end - 1] == 0xb000
            page = PLAYING if ram[0x1c] else SCORES if 0 in messages else ATTRACT
            expected = [ram[0x70], ram[0x1c], ram[0x5c], ram[0x5d], page, ram[0x5a],
                        ram[0x18], ram[0x57], ram[0x58], ram[0x21b], ram[0x2f6], ram[0x2fb]]
            assert snapshot[:] == expected, (context, snapshot[:], expected)
            # A successful start abandons the price line in the old list.
            if not before and ram[0x1c]:
                assert messages.pop(9) == NOTICES[9] and ram[0x5a] == 128
            output = words[:end]
            for key, calls in glyphs.items():
                shown = any(output[i:i + len(calls)] == calls
                            for i, word in enumerate(output) if word == calls[0])
                assert shown == (key in messages), (context, NOTICES[key], messages)
                if shown:
                    assert messages[key] == NOTICES[key], (context, messages)
        return ram

    # Every binary credit count and both start levels, including priority.
    for credits in range(256):
        for buttons in (0, START, START_TWO, START | START_TWO):
            scenario([buttons], credits)
    for clock in (30, 62, 254, 1022, 2046, 65534):
        scenario([0] * 4, credits=1, clock=clock, ranked=1)
    for credits in (98, 99, 254, 255):
        ram = scenario([COIN] * 32, credits)
        assert ram[0x70] == (credits + 1) & 255
    # Check releases around the first payment and a credit earned in play.
    # A held start cannot interrupt an already paid game.
    for gap in (29, 30, 31):
        inputs = [COIN] + [0] * (gap - 1) + [COIN] + [0] * 31
        ram = scenario(inputs)
        assert ram[0x70] == 2
    ram = scenario([START] + [START | COIN] * 32, credits=1)
    assert ram[0x70] == 1 and ram[0x1c] == 1 and ram[0x5a] == 96
    # A second accepted pulse releases any pending credit. Holding start
    # spends it on the first eligible tick. Check the full first countdown.
    for start in (START, START_TWO):
        inputs = [COIN | start, start] + [start] * 30
        if start == START_TWO:
            inputs[2] |= COIN
            inputs.extend([start] * 2)
        ram = scenario(inputs + [START | START_TWO] * 129)
        assert ram[0x1c] == (1 if start == START else 2)
        assert ram[0x70] == 0 and ram[0x21b] == 1 and ram[0x2f6] == 4
    print(f"Rev 4 matched {ticks} cabinet ticks, all 1024 credit/start combinations, "
          "five raw coin windows, English notices and both paid first waves.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "cabinet.c"
        library = Path(tmp) / "cabinet.so"
        source.write_text(BRIDGE)
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include",
                        "-I", HERE, source, "-o", library], check=True)
        compare(ctypes.CDLL(str(library)), *images(args.archive))


if __name__ == "__main__":
    main()
