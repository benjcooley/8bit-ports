"""Run the assembled X16 input adapter on py65. Requires ca65 and ld65.

Stub the SMC and joystick KERNAL calls. Measured cycles include those
calls' JSR and RTS instructions, excluding work inside the firmware.
"""
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

ORIGIN = 0x2000
SMC_READ, PAD_SCAN, PAD_GET = 0xfec6, 0xff53, 0xff56
LEFT, RIGHT, THRUST, FIRE, HYPERSPACE, COIN, START = (1 << i for i in range(7))
NEUTRAL = (0, 0, 0, 0)  # buttons, exit, restart, pause
KEYS = {
    79: LEFT, 31: LEFT, 89: RIGHT, 33: RIGHT, 83: THRUST, 18: THRUST,
    61: FIRE, 36: HYPERSPACE, 44: HYPERSPACE, 57: HYPERSPACE,
    6: COIN, 2: START, 43: START, 3: 128,
}
REQUESTS = {110: (0, 1, 0, 0), 20: (0, 0, 1, 0), 26: (0, 0, 0, 1)}


def build(directory):
    source = Path(__file__).with_name("input.s").resolve()
    subprocess.run(["ca65", source, "-o", "input.o"], cwd=directory, check=True)
    subprocess.run(["ld65", "-t", "none", "-S", hex(ORIGIN), "-Ln", "input.lbl",
                    "-o", "input.bin", "input.o"], cwd=directory, check=True)
    symbols = {}
    for line in (directory / "input.lbl").read_text().splitlines():
        if line.startswith("al "):
            _, address, name = line.split()
            symbols[name.lstrip(".")] = int(address, 16)
    return (directory / "input.bin").read_bytes(), symbols


def timed_cpu():
    cpu = MPU()
    # py65 1.2.0 gives BRA a single base clock, then adds one for the
    # taken branch. Restore the missing clock locally for W65C02 timings.
    if cpu.cycletime[0x80] == 1:
        cpu.cycletime = list(cpu.cycletime)
        cpu.cycletime[0x80] = 2
    return cpu


class Cabinet:
    def __init__(self):
        with tempfile.TemporaryDirectory() as directory:
            code, self.symbols = build(Path(directory))
        cpu = self.cpu = timed_cpu()
        cpu.memory[ORIGIN:ORIGIN + len(code)] = code
        # Start with dirty RAM, including the cc8b zero-page reservation.
        start = self.symbols["__BSS_RUN__"]
        end = start + self.symbols["__BSS_SIZE__"]
        cpu.memory[start:end] = [0xa5] * (end - start)
        cpu.memory[0x40:0xf0] = [0x55] * 176
        for address in (SMC_READ, PAD_SCAN, PAD_GET):
            cpu.memory[address] = 0x60  # RTS
        self.peak = 0
        self.cycles = 0
        self.init()
        assert not any(cpu.memory[start:end])

    def init(self):
        assert self.tick(entry="input_init") == NEUTRAL

    def tick(self, *events, pad=0, second=0, entry="input_tick"):
        cpu = self.cpu
        start = cpu.processorCycles
        cpu.pc = self.symbols[entry]
        stack = cpu.sp
        cpu.stPushWord(0x0fff)
        reads = scans = gets = 0
        for _ in range(700):
            if cpu.pc == 0x1000:
                assert cpu.sp == stack
                if entry == "input_tick":
                    assert 1 <= reads <= 4 and scans == gets == 1
                    self.cycles = cpu.processorCycles - start
                    self.peak = max(self.peak, self.cycles)
                else:
                    assert not (reads or scans or gets)
                return tuple(cpu.memory[self.symbols[field]] for field in
                             ("buttons", "exit_request", "restart_request", "pause_request"))
            if cpu.pc == SMC_READ:
                assert (cpu.x, cpu.y) == (0x42, 7) and not scans
                value = events[reads] if reads < len(events) else 0
                reads += 1
                if value is None:
                    cpu.p |= cpu.CARRY
                    cpu.a = 110  # An error must not use a stale Escape code.
                else:
                    cpu.a = value
                    cpu.p &= ~cpu.CARRY
            elif cpu.pc == PAD_SCAN:
                scans += 1
            elif cpu.pc == PAD_GET:
                assert scans == 1 and cpu.a == 1
                gets += 1
                cpu.a, cpu.x = pad ^ 255, second ^ 255
            cpu.step()
        raise AssertionError(f"{entry} failed to return, PC=${cpu.pc:04x}")


def keyboard(cabinet):
    tick = cabinet.tick
    for key in range(256):
        cabinet.init()
        expected = REQUESTS.get(key, (KEYS.get(key, 0), 0, 0, 0))
        assert tick(key) == expected, key
        if key not in KEYS and key not in REQUESTS:
            continue
        held = (KEYS.get(key, 0), 0, 0, 0)
        assert tick() == tick(key) == held  # held key and typematic repeat
        assert tick(key | 128) == NEUTRAL
        assert tick(key, key | 128) == expected
        assert tick() == NEUTRAL
        assert tick(key, key | 128, key, key | 128) == expected
    assert tick(61, 83, 89, 26, 110) == (FIRE | THRUST | RIGHT, 0, 0, 1)
    assert tick(61 | 128, 83 | 128, 89 | 128, 26 | 128) == NEUTRAL
    assert tick(20, 26, 110) == (0, 1, 1, 1)
    cabinet.init()
    for a, b in ((79, 31), (89, 33), (83, 18), (36, 44), (44, 57), (2, 43)):
        assert tick(a, b) == tick(a | 128) == (KEYS[b], 0, 0, 0)
        assert tick(b | 128) == NEUTRAL
    assert tick(None, 61, pad=2) == (LEFT, 0, 0, 0)
    assert tick(79, pad=0x81, second=128) == (LEFT | RIGHT | FIRE | THRUST, 0, 0, 0)
    assert tick(79 | 128, pad=2) == (LEFT, 0, 0, 0)
    assert tick() == NEUTRAL


def controller(cabinet):
    tick = cabinet.tick
    # All first-byte inputs, with every combination of A, X, L, R.
    for first in range(256):
        for second in range(0, 256, 16):
            cabinet.init()
            expected = 0
            if first & 1:
                expected |= RIGHT
            if first & 2:
                expected |= LEFT
            if first & 8 or second & 128:
                expected |= THRUST
            if first & 64:
                expected |= HYPERSPACE
            if first & 128:
                expected |= FIRE
            expected |= {0: 0, 16: START, 32: COIN, 48: 0}[first & 48]
            assert tick(pad=first, second=second) == (expected, 0, 0, bool(second & 64))
    cabinet.init()
    assert tick(second=64) == (0, 0, 0, 1)
    assert tick(second=64) == tick() == NEUTRAL
    assert tick(26, second=64) == (0, 0, 0, 1)
    assert tick(26 | 128, second=64) == NEUTRAL
    # Hold, abort, release one switch, then try again. Only a continuous
    # one-second hold requests an exit. Ignore both releases in any order.
    for release in (16, 32):
        cabinet.init()
        for _ in range(59):
            assert tick(pad=48) == NEUTRAL
        assert tick(pad=release) == tick(pad=48) == tick() == NEUTRAL
        for _ in range(59):
            assert tick(pad=48) == NEUTRAL
        assert tick(pad=48) == (0, 1, 0, 0)
        assert tick(pad=48) == tick(pad=release) == tick() == NEUTRAL
        assert tick(pad=32) == (COIN, 0, 0, 0)


def main():
    cabinet = Cabinet()
    assert cabinet.tick() == NEUTRAL
    idle = cabinet.cycles
    keyboard(cabinet)
    controller(cabinet)
    assert cabinet.cpu.memory[0x40:0xf0] == [0x55] * 176
    print("Input passed 256 key codes, 4096 pad combinations, taps, holds and exit")
    print(f"65C02 cycles excluding firmware, idle {idle}, tested peak {cabinet.peak}")


if __name__ == "__main__":
    main()
