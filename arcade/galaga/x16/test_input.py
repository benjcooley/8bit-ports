"""Run the assembled Galaga 65C02 controls with synthetic SMC and SNES inputs.

The KERNAL calls return device data directly. The tests check the public
action bits and packed credits that galaga_frame receives on each poll.
"""
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

ORIGIN, FRONT = 0x2000, 0x1500
SMC_READ, PAD_SCAN, PAD_GET = 0xfec6, 0xff53, 0xff56
LEFT, RIGHT, FIRE = 2, 8, 16
ATTRACT, WAIT_START, PLAYING = 1, 2, 3
ACTIONS = {79: LEFT, 31: LEFT, 89: RIGHT, 33: RIGHT, 61: FIRE}
SWITCHES = {6: 0, 48: 0, 2: 1, 43: 1, 3: 2}
NEUTRAL = (0, 0, 0, 0)  # actions, packed credits, exit, restart


def build(directory):
    source = Path(__file__).with_name("input.s").resolve()
    subprocess.run(["ca65", source, "-o", "input.o"], cwd=directory, check=True)
    subprocess.run(["ld65", "-t", "none", "-S", hex(ORIGIN), "-D", "galaga_front=" + hex(FRONT),
                    "-Ln", "input.lbl", "-o", "input.bin", "input.o"], cwd=directory, check=True)
    labels = {}
    for line in (directory / "input.lbl").read_text().splitlines():
        if line.startswith("al "):
            _, address, name = line.split()
            labels[name.lstrip(".")] = int(address, 16)
    return (directory / "input.bin").read_bytes(), labels


def bcd(n):
    return n // 10 * 16 + n % 10


class Cabinet:
    def __init__(self):
        with tempfile.TemporaryDirectory() as tmp:
            code, self.labels = build(Path(tmp))
        cpu = self.cpu = MPU()
        cpu.p |= cpu.INTERRUPT
        cpu.memory[ORIGIN:ORIGIN + len(code)] = code
        for address in (SMC_READ, PAD_SCAN, PAD_GET):
            cpu.memory[address] = 0x60  # RTS
        first = self.labels["__BSS_RUN__"]
        end = first + self.labels["__BSS_SIZE__"]
        cpu.memory[first:end] = [0xa5] * (end - first)
        cpu.memory[0:256] = [0, 0] + [0x55] * 254
        self.reset()
        assert not any(cpu.memory[first:end])

    def reset(self, credits=0):
        assert self.tick(init=True) == NEUTRAL
        self.cpu.memory[self.labels["input_credits"]] = bcd(credits)

    def tick(self, *keys, pad=0, second=0, mode=WAIT_START, init=False):
        cpu = self.cpu
        cpu.memory[FRONT] = mode
        cpu.pc = self.labels["input_init" if init else "input_tick"]
        sp = cpu.sp
        cpu.stPushWord(0x0fff)
        reads = scans = gets = 0
        for _ in range(800):
            if cpu.pc == 0x1000:
                assert cpu.sp == sp and cpu.p & cpu.INTERRUPT and not cpu.p & cpu.DECIMAL
                assert cpu.memory[FRONT] == mode
                assert cpu.memory[:0x38] == [0, 0] + [0x55] * 54
                assert cpu.memory[0x3b:256] == [0x55] * (256 - 0x3b)
                if init:
                    assert not (reads or scans or gets)
                else:
                    assert 1 <= reads <= 4 and scans == gets == 1
                return tuple(cpu.memory[self.labels["input_" + field]]
                             for field in ("actions", "credits", "exit", "restart"))
            if cpu.pc == SMC_READ:
                assert (cpu.x, cpu.y) == (0x42, 7) and not scans
                event = keys[reads] if reads < len(keys) else 0
                reads += 1
                if event is None:
                    cpu.p |= cpu.CARRY
                    cpu.a = 110  # Error must discard stale Escape.
                else:
                    cpu.p &= ~cpu.CARRY
                    cpu.a = event
            elif cpu.pc == PAD_SCAN:
                scans += 1
            elif cpu.pc == PAD_GET:
                assert scans == 1 and cpu.a == 1
                gets += 1
                cpu.a, cpu.x = pad ^ 255, second ^ 255
            cpu.step()
        raise AssertionError(f"Poll stalled at {cpu.pc:#06x}")


def main():
    cabinet = Cabinet()
    reset, tick = cabinet.reset, cabinet.tick
    for key in range(256):
        reset()
        assert tick(key) == (ACTIONS.get(key, 0), key in (6, 48), key == 110, key == 20), key
    for key, action in ACTIONS.items():
        reset()
        held = (action, 0, 0, 0)
        assert tick(key) == tick() == tick(key) == held
        assert tick(key | 128) == NEUTRAL
        assert tick(key, key | 128) == held and tick() == NEUTRAL

    reset()
    assert tick(79, 31, 61, 189)[0] == LEFT | FIRE
    assert tick(207)[0] == LEFT  # A is still down.
    assert tick(159, 89, pad=128)[0] == RIGHT | FIRE
    assert tick(217, None) == NEUTRAL
    assert tick(20) == (0, 0, 0, 1) and tick(20) == NEUTRAL
    assert tick(148, 20) == (0, 0, 0, 1)
    assert tick(110) == tick(238) == (0, 0, 1, 0)

    for mode in (ATTRACT, WAIT_START, PLAYING):
        for n in range(100):
            for key, cost in SWITCHES.items():
                reset(n)
                expected = n
                if not cost:
                    expected = min(n + 1, 99)
                elif mode == WAIT_START and n >= cost:
                    expected -= cost
                state = (0, bcd(expected), 0, 0)
                assert tick(key, mode=mode) == state, (mode, n, key)
                assert tick(key, mode=mode) == state  # no typematic
                assert tick(key | 128, mode=mode) == state

    # One committed switch per tick, including a complete two-seat
    # purchase within a single poll. Wrap the circular queue repeatedly.
    reset()
    for _ in range(20):
        assert tick(6, 134, 48, 3, mode=ATTRACT)[1] == 1
        assert tick(176, 131)[1] == 2
        assert tick() == NEUTRAL
    assert tick(6, 134, 2, 130, mode=ATTRACT)[1] == 1
    assert tick() == NEUTRAL
    assert tick(6, 134, 6, 134)[1] == 1
    reset()
    assert tick() == NEUTRAL  # cancels queued coin

    # Four events can carry two complete presses. A full queue keeps
    # the oldest 16 entries and rejects the new arrival. The dispatched
    # entry leaves at most 15 to drain after the last input.
    for n in range(1, 21):
        assert tick(6, 134, 6, 134)[1] == bcd(n)
    for n in range(21, 36):
        assert tick()[1] == bcd(n)
    assert tick()[1] == bcd(35)

    for pad in range(256):
        for second in range(0, 256, 16):
            reset(10)
            buttons = (LEFT if pad & 2 else 0) | (RIGHT if pad & 1 else 0)
            if pad & 0xc0 or second & 128:
                buttons |= FIRE
            expected = {0: 8 if second & 64 else 10, 16: 9, 32: 11, 48: 10}[pad & 48]
            state = (buttons, bcd(expected), 0, 0)
            assert tick(pad=pad, second=second) == state, (pad, second)
            assert tick(pad=pad, second=second) == state  # hold

    reset()
    for _ in range(59):
        assert tick(pad=48) == NEUTRAL
    for pad in (32, 16, 0):
        assert tick(pad=pad) == NEUTRAL  # staggered chord release
    for _ in range(59):
        assert tick(pad=48) == NEUTRAL
    assert tick(pad=48) == (0, 0, 1, 0)
    print("Galaga X16 input passed 256 key codes, 1,500 credit cases, 4,096 pad states, "
          "queued starts, reset and exit")


if __name__ == "__main__":
    main()
