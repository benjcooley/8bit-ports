"""Compare the last-ship cabinet decision and English GAME OVER with rev 4.

Inject post-collision states. Run the board's cabinet, player update and
movement routines in their original order up to the high-score handoff.
No close contacts, hostile shots, audio, coin inputs or initials entry
are exercised. Compare logical tick boundaries only. Instruction timings
and screen refresh timings are outside the scope of this test.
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


def board_tick(cpu):
    ram = cpu.memory
    ram[0x5c] = (ram[0x5c] + 1) & 255
    ram[2:4] = [0, 0x40]  # Empty display page at $4000
    call(cpu, 0x6885)  # Cabinet state reads the lives and shots before motion.
    end = ram[2] + 256 * ram[3]
    words = [ram[i] + 256 * ram[i+1] for i in range(0x4000, end, 2)]
    if words:
        # The board includes a blank relative vector of length zero after
        # the absolute position. Compare every visible word with the C list.
        assert len(words) == 13 and words[2:4] == [0x7000, 0]
        del words[2:4]
    terminal = ram[0x1c] == 255
    if not terminal:
        call(cpu, 0x703f)  # Update player, including the respawn timer.
        call(cpu, 0x6f57)  # Advance the explosion and expire existing shots.
    return words, [bool(words), terminal, ram[0x2fa], ram[0x21b], *ram[0x21f:0x223]]


def compare(host, program, vectors):
    display = (ctypes.c_uint16 * 4096).in_dll(host, "dvg_words")
    state = (ctypes.c_uint8 * 8).in_dll(host, "ending_state")
    host.ending_begin.argtypes = [ctypes.c_uint8] * 4
    host.ending_begin.restype = None
    host.ending_frame.restype = ctypes.c_uint16
    for i in range(1024):
        display[0x800+i] = vectors[2*i] + 256 * vectors[2*i+1]

    # Confirm the original call indices at (400,628), scale 1. An empty
    # cabinet list must also mean there is no GAME OVER in the port.
    title = [0xa274, 0x1190] + [display[0xb6a + i] for i in (17, 11, 23, 15, 0, 25, 32, 15, 28)]
    ram = bytearray(65536)
    ram[0x5000:0x5800] = vectors
    ram[0x6800:0x8000] = program

    def probe(lives, tick, mask, lifetime, steps):
        cpu = MPU(memory=ram)
        ram[:0x400] = bytes(0x400)
        ram[0x1c] = 1  # One player
        ram[0x2f6], ram[0x200], ram[0x269] = 1, 4, 4  # One distant rock
        ram[0x57], ram[0x5c] = lives, tick
        call(cpu, 0x71e8)  # Center the player, as in the host fixture.
        ram[0x21b], ram[0x2fa] = 0xa0, 0x81
        for i in range(4):
            ram[0x21f+i] = lifetime if mask & (1 << i) else 0
        host.ending_begin(lives, tick, mask, lifetime)
        for step in range(1, steps+1):
            message, expected = board_tick(cpu)
            length = host.ending_frame()
            frame = display[:length]
            where = (lives, tick, mask, lifetime, step)
            actual = list(state)
            assert expected == actual, (where, expected, actual)
            if message:
                assert message == title, (where, message)
            hits = sum(frame[i:i+len(title)] == title for i in range(length))
            assert hits == bool(message), (where, hits, frame)
            if expected[1]:
                assert not lives and step == steps and expected[2] == 16, where
        if steps > 5:  # Full trace through the score handoff or respawn
            if lives:
                assert not state[1] and state[2] == 0 and state[3] == 1, where
            else:
                assert state[1] and state[3] == 0, where

    # For each tick phase, check both sides of the last life decision and
    # every combination of occupied player shot slots. A lifetime of one
    # expires on the next multiple of four, after the cabinet test.
    # Include the following tick when the cabinet first observes expiry.
    for lives, tick, mask in product(range(2), range(4), range(16)):
        probe(lives, tick, mask, 1, 5 - tick)
    # From a fresh explosion, 96 odd ticks empty the ship slot. The timer
    # drops to $80 on the next tick. The following cabinet call ends play.
    # A surviving player uses that same call to load and decrement a
    # 16-tick respawn timer, so play resumes 15 additional ticks later.
    for lives, tick, mask in product(range(2), range(4), (0, 15)):
        probe(lives, tick, mask, 18, 193 + (tick & 1) + 15*lives)
    print("128 last-ship cases and 16 full explosion traces matched the board, "
          "including shot expiry, GAME OVER lettering, score handoff and respawn.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "ending.so"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include",
                        HERE / "ending.c", "-o", library], check=True)
        compare(ctypes.CDLL(str(library)), *images(args.archive))


if __name__ == "__main__":
    main()
