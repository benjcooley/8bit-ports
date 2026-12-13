"""Compare score insertion for both players, initials and attract timing with rev 4.

Inject the last explosion's handoff and a seeded score table. Run the
original cabinet decisions through screen selection. A separate host check
verifies that the field moves. Display words, board movement, coin hardware,
startup and elapsed CPU time are outside this test.
"""
import argparse
import ctypes
from pathlib import Path
import struct
import subprocess
import tempfile

from py65.devices.mpu6502 import MPU
from rom import ARCHIVE, ROOT, images

HERE = Path(__file__).resolve().parent
WAITING, INITIALS, SCORES, ATTRACT = 2, 3, 4, 5
LEFT, RIGHT, HYPERSPACE = 1, 2, 16


def board_frame(cpu, buttons):
    ram = cpu.memory
    for flag, port in ((LEFT, 0x2407), (RIGHT, 0x2406), (HYPERSPACE, 0x2003)):
        ram[port] = 128 if buttons & flag else 0
    # Begin at INC $5C after the display flip. Select a fixed buffer.
    cpu.pc, cpu.a = 0x6828, 0
    screen = None
    for _ in range(30000):
        if cpu.pc == 0x69cf:
            screen = WAITING  # Last GAME OVER frame, even when a score qualifies.
        elif cpu.pc in (0x684e, 0x6864):
            assert cpu.sp == 255 and ram[0x1c] == 0
            rank = 255 if ram[0x32] == 255 else ram[0x32] // 3
            if screen is None:
                # Compare the post-input state. The board has already
                # drawn the old initials on the tick the editor exits.
                screen = ATTRACT if cpu.pc == 0x684e else SCORES
                if rank != 255:
                    screen = INITIALS
            return [screen, ram[0x5c], ram[0x5d], rank, ram[0x31]]
        cpu.step()
    raise AssertionError(f"Cabinet stalled at ${cpu.pc:04X}")


def compare(host, program, vectors):
    host.attract_begin.argtypes = [ctypes.c_uint16, ctypes.c_uint8]
    host.attract_frame.argtypes = [ctypes.c_uint8]
    host.attract_begin.restype = host.attract_frame.restype = host.attract_before_wrap.restype = None
    state = (ctypes.c_uint8 * 5).in_dll(host, "attract_state")
    scores = (ctypes.c_uint16 * 10).in_dll(host, "high_scores")
    names = (ctypes.c_uint8 * 30).in_dll(host, "initials")
    rock_x = (ctypes.c_uint16 * 27).in_dll(host, "position_x")
    ram = bytearray(65536)
    ram[0x5000:0x5800] = vectors
    ram[0x6800:0x8000] = program
    cpu = MPU(memory=ram)
    frames = 0

    def step(buttons=0):
        nonlocal frames
        expected = board_frame(cpu, buttons)
        host.attract_frame(buttons)
        frames += 1
        where = (frames, buttons, expected, list(state))
        assert list(state) == expected, where
        assert tuple(scores) == struct.unpack_from("<10H", ram, 0x1d), where
        # The ROM stores indexes into a font with ten digits before A.
        assert list(names) == [n - 10 if n else 0 for n in ram[0x34:0x52]], where
        return state[0]

    def begin(score, tick=0, full=False, buttons=0):
        ram[:0x400] = bytes(0x400)
        ram[0x1c], ram[0x2fa], ram[0x5c] = 1, 128, tick
        ram[0x32], ram[0x33], ram[0x71] = 255, 255, 2
        struct.pack_into("<H", ram, 0x52, score)
        host.attract_begin(score, tick)
        scores[:] = [int(str(100 * n), 16) for n in range(10, 0, -1)] if full else [0] * 10
        names[:] = [1 + i % 26 for i in range(30)] if full else [0] * 30
        struct.pack_into("<10H", ram, 0x1d, *scores)
        ram[0x34:0x52] = bytes(n + 10 if n else 0 for n in names)
        assert step(buttons) == WAITING

    def wrap():
        # Inject just the low byte. Both machines must carry into the
        # same high byte and select the screen on the correct tick.
        ram[0x5c] = 255
        host.attract_before_wrap()
        return step()

    # Check every insertion point and equality with each existing score.
    # A tie goes below the existing player. Tying tenth does not qualify.
    for n in range(10, 0, -1):
        for increment in (0, 50):
            begin(int(str(100 * n + increment), 16), full=True)
            assert step() == (ATTRACT if n == 1 and not increment else INITIALS)
    # A blank board with no score goes straight to moving objects.
    begin(0)
    before = list(rock_x)
    assert step() == ATTRACT
    assert list(rock_x) != before
    assert wrap() == ATTRACT
    begin(0, tick=254, full=True)
    before = list(rock_x)
    assert step() == SCORES
    assert list(rock_x) == before
    begin(0, tick=254)
    assert step() == ATTRACT

    # The handoff itself already samples the controls. On a simultaneous
    # confirmation and rotation, it is the new letter that changes.
    begin(2, tick=7, buttons=LEFT)
    assert names[0] == 2
    begin(2, tick=5, buttons=HYPERSPACE)
    step(HYPERSPACE)
    step(HYPERSPACE | LEFT)
    assert state[4] == 1 and list(names[:3]) == [1, 2, 0]

    # Rotate across A, blank and Z in both directions, including held
    # inputs. Confirm once per distinct press, even across multiple ticks.
    begin(2)  # 20 points qualifies on a fresh board.
    for key, length in ((RIGHT, 16), (LEFT, 8), (LEFT | RIGHT, 8), (LEFT, 8)):
        for _ in range(length):
            step(key)
    assert names[0] == 2
    for _ in range(3):
        step()
        step()
        for _ in range(6):
            step(HYPERSPACE)
    assert list(names[:3]) == [2, 1, 1] and state[0] == SCORES

    # With no input, expire the initial $F0 timer and a partially
    # entered name's $F4 timer. Then follow two attract-page changes.
    for confirmed in (0, 1):
        begin(2)
        step()
        for _ in range(3 * confirmed):
            step(HYPERSPACE)
        assert state[4] == confirmed
        for _ in range(16 - 4 * confirmed):
            wrap()
        assert step() == SCORES
        for page in (ATTRACT, SCORES):
            for _ in range(4):
                wrap()
            assert state[0] == page
    # $765c runs after both seats are out. Check both rankings and
    # retained names, including a P2 result displaced from tenth by P1.
    from saucer import call
    host.rank_pair.argtypes = [ctypes.c_uint16, ctypes.c_uint16, ctypes.c_uint8]
    host.rank_pair.restype = None
    rows = (ctypes.c_uint8 * 2).in_dll(host, "player_rows")
    cases = 0
    for first in (0, 0x0100, 0x0150, 0x0300, 0x0750, 0x1000, 0x1001):
        for second in (0, 0x0100, 0x0150, 0x0300, 0x0750, 0x1000, 0x1001):
            for last in (0, 1):
                ram[:0x400] = bytes(0x400)
                ram[0x1c] = 255
                host.attract_begin(0, 0)
                scores[:] = [int(str(100 * n), 16) for n in range(10, 0, -1)]
                names[:] = [1 + i % 26 for i in range(30)]
                struct.pack_into("<10H", ram, 0x1d, *scores)
                ram[0x34:0x52] = bytes(10 + n for n in names)
                struct.pack_into("<2H", ram, 0x52, first, second)
                call(cpu, 0x765c)
                host.rank_pair(first, second, last)
                expected = [255 if n == 255 else n // 3 for n in ram[0x32:0x34]]
                assert rows[:] == expected, (first, second, last, rows[:], expected)
                assert tuple(scores) == struct.unpack_from("<10H", ram, 0x1d)
                assert names[:] == [n - 10 if n else 0 for n in ram[0x34:0x52]]
                cases += 1
    # The player number stays on screen even if the other seat has
    # been eliminated. The final countdown tick resumes the spawn timer.
    turn = (ctypes.c_uint8 * 4).in_dll(host, "turn_state")
    host.turn_begin.argtypes = [ctypes.c_uint8]
    host.turn_begin.restype = host.turn_tick.restype = None
    for seat in (0, 1):
        ram[:0x400] = bytes(0x400)
        ram[0x1c], ram[0x18], ram[0x57 + seat] = 2, seat, 1
        ram[0x2fa], ram[0x2fc] = 128, 48
        host.turn_begin(seat)
        for tick in range(1, 130):
            ram[0x5c] = tick
            ram[2:4] = [0, 0x40]
            call(cpu, 0x6885)
            if not ram[0x5a]:
                call(cpu, 0x703f)
            host.turn_tick()
            expected = [ram[0x18], ram[0x5a], ram[0x2fa], ram[0x2fc]]
            assert turn[:] == expected, (seat, tick, turn[:], expected)
    print("Rev 4 matched 258 bonus-ship ticks including both player prompts.")
    print(f"Rev 4 matched {cases} paired score insertions and initials rows.")
    print(f"Rev 4 matched {frames} injected cabinet ticks, including all ten ranks, "
          "ties, initials, timeouts and attract page changes.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "attract.so"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include",
                        HERE / "attract.c", "-o", library], check=True)
        compare(ctypes.CDLL(str(library)), *images(args.archive))


if __name__ == "__main__":
    main()
