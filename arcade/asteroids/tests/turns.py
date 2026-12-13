"""Compare rev 4 Asteroids fields through one- and two-player cabinet runs.

Both cold traces drive the coin switches from RESET with four NMIs per
tick. The seeded and injected traces run the main loop
from the display flip to the next tick wait without NMI or coin hardware.
All compare logical state. Display timing, pixels and audio are excluded.
"""
import argparse
import ctypes
from itertools import product
from pathlib import Path
from struct import pack
import subprocess
import tempfile

from py65.devices.mpu6502 import MPU
from cabinet import COIN, START, START_TWO, board_frame, boot
from rom import ARCHIVE, ROOT, images

HERE = Path(__file__).resolve().parent
LEFT, FIRE, HYPERSPACE = 1, 8, 16
SHARED = ("seat", "tick", "ready", "lives", "other lives", "score lo", "score hi",
          "other lo", "other hi", "angle", "vx fraction", "vy fraction", "warp",
          "beat latch", "beat gate", "beat timer", "seed lo", "seed hi")
BANK = tuple(f"{name}[{i}]" for name in ("kind", "vx", "vy", "x hi", "y hi", "x lo", "y lo")
             for i in range(35)) + ("wave size", "rocks", "saucer timer", "saucer interval",
                                    "quiet", "respawn", "intermission", "beat period", "threshold")


class Board(bytearray):
    """Writing bit two of the cabinet latch selects the active object page."""

    def __setitem__(self, key, value):
        if key == 0x2802:  # DIP readback is unaffected by the board's LSR.
            return
        if key == 0x3200 and (self[key] ^ value) & 4:
            self[0x200:0x300], self[0x300:0x400] = self[0x300:0x400], self[0x200:0x300]
            self.swaps += 1
        super().__setitem__(key, value)

    def __init__(self, program, vectors):
        super().__init__(65536)
        super().__setitem__(0x2802, 1)  # Three ships
        self.cpu = MPU(memory=self)
        self[0x5000:0x5800], self[0x6800:0x8000] = vectors, program
        self.swaps = 0

    def start(self, seed):
        self[0x5f:0x61] = seed.to_bytes(2, "little")
        self[0x71], self[0x70], self[0x2404] = 1, 2, 128
        self.tick(0, 0x683c)  # Start at the cabinet call with two credits.
        self[0x2404] = 0

    def boundary(self, seat, phase, remaining):
        self[0x18], self[0x19], self[0x1c] = seat, 2 * seat, 2
        self[0x6f] = self[0x3200] = 2 | (seat << 2)
        self[0x57 + seat], self[0x58 - seat] = remaining, 1
        active, parked = 0x0123, 0x0990
        self[0x52:0x56] = pack("<HH", parked, active) if seat else pack("<HH", active, parked)
        self[0x5c], self[0x5f:0x61] = phase, (0xcdef).to_bytes(2, "little")
        self[0x61], self[0x64], self[0x65] = 53, 125, 3
        self[0x6d], self[0x6e] = 2, 31
        self[0x32:0x34] = b"\xff\xff"
        for base in (0x200, 0x300):
            self[base+0x84], self[base+0xa7] = 16, 12
            self[base+0xca] = self[base+0xed] = 96
            self[base+0x8c+20] = 1
        self[0x214], self[0x314] = 4, 12
        self[0x223+20], self[0x323+20] = 6, 249
        self[0x269+20], self[0x2af+20] = 3, 32
        self[0x369+20], self[0x3af+20] = 27, 88
        self[0x21c], self[0x23f], self[0x262] = 2, 16, 248
        self[0x2f5:0x2fe] = bytes([6, 1, 34, 122, 38, 128, 0, 31, 7])
        self[0x3f5:0x3fe] = bytes([4, 1, 146, 146, 0, 1, 127, 48, 5])
        self.swaps = 0

    def final_shot(self):
        self[0x57 + self[0x18]] -= 1
        self[0x21b], self[0x2fa] = 0xa0, 129
        self[0x23e] = self[0x261] = 0
        self[0x2f6] += 1
        self[0x200], self[0x21f] = 1, 18
        for slot in (0, 31):
            self[0x269+slot], self[0x2af+slot] = 7, 208
            self[0x28c+slot], self[0x2d2+slot] = 7, 8

    def tick(self, buttons, pc=0x681a):
        self[0x2003] = 128 if buttons & HYPERSPACE else 0
        self[0x2407] = 128 if buttons & 1 else 0
        self[0x2405] = 128 if buttons & 4 else 0
        self.cpu.pc = pc
        for _ in range(10000):
            self.cpu.step()
            if self.cpu.pc == 0x680c and self.cpu.sp == 255:
                return
        raise AssertionError(f"Unfinished tick at ${self.cpu.pc:04x}")

    def shared(self):
        seat = self[0x18]
        # The gameplay score offset at $19 is stale in the name editor.
        here, other = 0x52 + 2 * seat, 0x54 - 2 * seat
        return bytes((seat, self[0x5c], self[0x5a], self[0x57+seat], self[0x58-seat],
                      *self[here:here+2], *self[other:other+2], self[0x61], *self[0x64:0x66],
                      self[0x59], *self[0x6c:0x6f], *self[0x5f:0x61]))


def two_player_input(tick):
    """Fixed inputs from game.c's six-turn replay, with real chute pulses.

    Leave room for the physical switch scans before each credit. Reuse the
    replay's paid start time, shot times and hyperspace holds. Neither the
    original program nor the translation can steer this input sequence.
    """
    if tick in (8, 18, 3650):
        return COIN
    if tick == 93:
        return START_TWO
    if 222 <= tick < 283 or 1004 <= tick < 1185:
        return LEFT | (FIRE if tick in (229, 246, 256, 1142, 1151, 1168) else 0)
    if 283 <= tick < 1004 or 1185 <= tick < 2765 or 2956 <= tick < 3394:
        return HYPERSPACE
    if 3587 <= tick <= 3634:
        rotate = LEFT if tick < 3611 else 0
        return rotate | (HYPERSPACE if tick % 8 < 3 else 0)
    if 3651 <= tick < 3690:
        return START
    return 0


def compare(host, program, vectors):
    display = (ctypes.c_uint16 * 4096).in_dll(host, "dvg_words")
    for i in range(1024):
        display[2048+i] = vectors[2*i] | (vectors[2*i+1] << 8)
    host.turns_begin.argtypes = [ctypes.c_uint8] * 3
    host.asteroid_update.argtypes = [ctypes.c_uint8]
    host.asteroid_reset_state.restype = None
    host.turns_start.argtypes = [ctypes.c_uint16]
    host.turns_begin.restype = host.turns_start.restype = host.turns_snapshot.restype = None
    host.turns_final_shot.restype = host.asteroid_update.restype = None
    shared = (ctypes.c_uint8 * len(SHARED)).in_dll(host, "turns_shared")
    active = (ctypes.c_uint8 * len(BANK)).in_dll(host, "turns_active")
    parked = (ctypes.c_uint8 * len(BANK)).in_dll(host, "turns_parked")
    status = (ctypes.c_uint8 * 4).in_dll(host, "turns_status")
    scores = (ctypes.c_uint16 * 10).in_dll(host, "high_scores")
    initials = (ctypes.c_uint8 * 30).in_dll(host, "initials")
    ticks = 0

    def check(group, names, actual, expected):
        if bytes(actual) != expected:
            changes = [f"{key} {a:02x}!={b:02x}" for key, a, b in zip(names, actual, expected) if a != b]
            raise AssertionError(f"{case}, tick {frame}, {group} host!=board: {', '.join(changes)}")

    def snapshot():
        host.turns_snapshot()
        check("shared", SHARED, shared, Board.shared(board))
        check("active", BANK, active, board[0x200:0x2fe])
        check("parked", BANK, parked, board[0x300:0x3fe])

    def step(buttons):
        nonlocal ticks
        board.tick(buttons)
        host.asteroid_update(buttons)
        snapshot()
        ticks += 1

    # No state injection. The board coin switch is closed for eight
    # consecutive samples after twenty at rest. AST_COIN represents the
    # release on tick 8. Keep Start held through the credit posting.
    case, frame = "cold paid", 0
    cpu = boot(program, vectors)
    board = cpu.memory
    host.asteroid_reset_state()
    snapshot()
    for frame in range(1, 481):
        buttons = 0
        if frame == 8:
            buttons = COIN
        elif 9 <= frame <= 42:
            buttons = START
        elif frame == 415:
            buttons = FIRE
        board[0x2400] = 128 if frame in (6, 7) else 0
        board[0x2004] = 128 if buttons & FIRE else 0
        board_frame(cpu, buttons, False)
        host.asteroid_update(buttons)
        snapshot()
        ticks += 1
        assert board[0x70] == status[0] and board[0x1c] == status[1] == int(frame >= 39)
        if frame == 167:
            assert board[0x21b] == 1 and board[0x2f6] == 4
        if frame == 415:
            assert board[0x222] == 18
        if frame == 431:
            assert board[0x222] == 0 and board[0x52] == 2 and board[0x2f6] == 6
    assert board[0x2f6] == 5

    # Stay on the physical coin path through two sets of initials and
    # a second paid game. Include a high score carried across that start.
    case, frame = "cold two-player", 0
    cpu = boot(program, vectors)
    board = cpu.memory
    host.asteroid_reset_state()
    snapshot()
    for frame in range(1, 3851):
        buttons = two_player_input(frame)
        board[0x2400] = 128 if frame in (6, 7, 16, 17, 3648, 3649) else 0
        board[0x2003] = 128 if buttons & HYPERSPACE else 0
        board[0x2004] = 128 if buttons & FIRE else 0
        board[0x2407] = 128 if buttons & LEFT else 0
        board_frame(cpu, buttons, False)
        host.asteroid_update(buttons)
        snapshot()
        ticks += 1
        # The C adapter retains the paid seat count for the initials
        # label. The board counts active seats only until GAME OVER.
        active_players = status[1] if status[2] < 2 else 0
        assert board[0x70] == status[0] and board[0x1c] == active_players, (
            frame, list(status), board[0x70], board[0x1c])
        if frame >= 3634:
            assert list(scores[:2]) == [6, 6] and initials[0] > 1 and initials[3] == 1
            assert board[0x1d:0x31] == pack("<10H", *scores)
            assert board[0x34:0x52] == bytes(code + 10 if code else 0 for code in initials)
        if frame == 3634:
            assert status[2] == 4
        if frame == 3681:
            assert status[1] == 1 and not status[0] and board[0x5a] == 128
        if frame == 3809:
            assert board[0x21b] == 1 and board[0x2f6] == 4

    case, frame = "two credits", 0
    board = Board(program, vectors)
    board.start(0xcdef)
    host.asteroid_reset_state()
    host.turns_start(0xcdef)
    snapshot()
    assert board.swaps == 2 and board[0x2f6] == 0 and board[0x3f6] == 4
    # No further state injection. All six deaths result from the board's
    # own collisions. Confirm both names, three presses per player.
    changes = []
    deaths = []
    for frame in range(1, 6306):
        before = board[0x18]
        lives = sum(board[0x57:0x59])
        confirm = frame > 6275 and (frame - 6276) % 5 >= 2
        step(HYPERSPACE if confirm else 0)
        if sum(board[0x57:0x59]) < lives:
            deaths.append(frame)
        if before != board[0x18]:
            changes.append((frame, board[0x18], board[0x2fa]))
        if frame == 128:
            assert board[0x21b] == 1 and board[0x2f6] == 4
        if frame < 6275:
            assert board[0x1c] == 2
        else:
            assert board[0x1c] == 0 and board[0x57:0x59] == bytes(2)
            assert board[0x1d:0x31] == pack("<10H", *scores)
            assert board[0x34:0x52] == bytes(code + 10 if code else 0 for code in initials)
            assert board[0x31] == status[3]
        if frame in (5085, 6083, 6274):
            assert status[2] == 1  # GAME OVER during the last explosion.
        if frame == 6275:
            assert status[2] == 2  # Final GAME OVER and high-score handoff.
    assert deaths == [893, 1433, 2138, 3678, 5084, 6082]
    assert changes == [(1087, 1, 1), (1627, 0, 16), (2331, 1, 16),
                       (3871, 0, 16), (5277, 1, 16), (6290, 0, 16)]
    assert board.swaps == 8 and board[0x52:0x56] == pack("<HH", 0x12, 0x17)
    assert list(scores[:2]) == [0x17, 0x12] and list(initials[:6]) == [1] * 6

    # Switch both ways, with and without a spare for the outgoing seat.
    # Hit either side of a 64-tick boundary and exercise both tick parities.
    cases = list(product(range(2), (0, 1), (0, 1, 62, 63)))
    for case in cases:
        seat, remaining, phase = case
        board = Board(program, vectors)
        board.boundary(seat, phase, remaining)
        host.turns_begin(seat, phase, remaining)
        for frame in range(1, 480):
            if frame == 134:
                board.final_shot()
                host.turns_final_shot()
            buttons = 5 if frame in (2, 3, 130, 131, 132) else 0
            step(buttons)
            if frame == 1:
                assert board.swaps == 1 and board[0x18] == 1 - seat and board[0x5a] == 128
            if frame == 129:
                assert board[0x21b] == 1 and board[0x5a] == 0
            if frame == 134:
                assert board.shared()[3] == 1 and board.shared()[5:7] == bytes([0, 0x10])
        assert board.swaps == 1 + remaining
        assert board[0x18] == (seat if remaining else 1 - seat)
        assert board[0x21b] == 1 and board[0x5a] == 0
    print(f"Cold paid shot, two six-life sessions, paid restart and {len(cases)} bonus traces matched both fields "
          f"and shared state at three starts and after {ticks:,} ticks.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=ARCHIVE)
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        library = Path(tmp) / "turns.so"
        subprocess.run([args.cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-shared", "-fPIC", "-I", ROOT / "compiler/include",
                        HERE / "turns.c", "-o", library], check=True)
        compare(ctypes.CDLL(str(library)), *images(args.archive))


if __name__ == "__main__":
    main()
