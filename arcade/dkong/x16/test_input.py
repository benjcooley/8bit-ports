"""Exercise assembled input.s on py65's 65C02. Requires ca65 and ld65.

Only the SMC and pad calls are stubbed. No game assets or system ROM needed.
"""
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

ORIGIN = 0x2000
SMC_READ, PAD_SCAN, PAD_GET = 0xfec6, 0xff53, 0xff56
NEUTRAL = (0, 0, 0, 0)  # Buttons, cabinet switches, exit, restart


def build(directory):
    source = Path(__file__).with_name("input.s").resolve()
    subprocess.run(["ca65", source, "-o", "input.o"], cwd=directory, check=True)
    subprocess.run(["ld65", "-t", "none", "-S", hex(ORIGIN), "-Ln", "input.lbl",
                    "-o", "input.bin", "input.o"], cwd=directory, check=True)
    labels = {}
    for line in (directory / "input.lbl").read_text().splitlines():
        if line.startswith("al "):
            _, address, name = line.split()
            labels[name.lstrip(".")] = int(address, 16)
    return (directory / "input.bin").read_bytes(), labels


def main():
    with tempfile.TemporaryDirectory() as directory:
        code, labels = build(Path(directory))
    cpu = MPU()
    cpu.memory[ORIGIN:ORIGIN + len(code)] = code
    for address in (SMC_READ, PAD_SCAN, PAD_GET):
        cpu.memory[address] = 0x60  # RTS after supplying the device values

    def tick(*events, pad=0, second=0, entry="tick"):
        cpu.pc = labels["dk_input_" + entry]
        cpu.stPushWord(0x0fff)
        keys = iter(events)
        scanned = False
        for _ in range(600):
            if cpu.pc == 0x1000:
                assert scanned == (entry == "tick")
                return tuple(cpu.memory[labels["dk_input_" + field]]
                             for field in ("buttons", "system", "exit", "restart"))
            if cpu.pc == SMC_READ:
                assert (cpu.x, cpu.y) == (0x42, 7)
                cpu.a = next(keys, 0)
                cpu.p &= ~cpu.CARRY
            elif cpu.pc == PAD_SCAN:
                scanned = True
            elif cpu.pc == PAD_GET:
                assert scanned and cpu.a == 1
                cpu.a, cpu.x = pad ^ 255, second ^ 255  # active low
            cpu.step()
        raise AssertionError(f"Input routine did not return at {cpu.pc:#06x}")

    # Every make and break code from neutral, including unmapped keys.
    movement = {89: 1, 79: 2, 83: 4, 84: 8, 61: 16}
    switches = {6: 128, 48: 128, 2: 4, 43: 4, 3: 8}
    for key in range(256):
        assert tick(entry="init") == NEUTRAL
        expected = (movement.get(key, 0), switches.get(key, 0), key == 110, key == 20)
        assert tick(key) == expected, key

    assert tick(entry="init") == NEUTRAL
    for key, mask in movement.items():
        pressed = (mask, 0, 0, 0)
        assert tick(key) == pressed
        assert tick() == pressed
        assert tick(key) == pressed
        assert tick(key | 128) == NEUTRAL
        assert tick(key, key | 128) == pressed  # tap between scans
        assert tick() == NEUTRAL
    assert tick(89, 61) == (17, 0, 0, 0)  # Right + Space
    assert tick(61 | 128) == (1, 0, 0, 0)
    assert tick(89 | 128, 79) == (2, 0, 0, 0)
    assert tick(79 | 128) == NEUTRAL
    assert tick(6, 48) == (0, 128, 0, 0)  # 5 and C
    assert tick(6 | 128) == (0, 128, 0, 0)
    assert tick(48 | 128) == NEUTRAL
    for key in (2, 43, 3):
        pulse = (0, switches[key], 0, 0)
        assert tick(key, key | 128) == pulse
        for _ in range(3):
            assert tick() == pulse
        assert tick() == NEUTRAL
    assert tick(2, 3) == (0, 12, 0, 0)  # Core rejects both Start switches together.
    assert tick(2 | 128) == (0, 8, 0, 0)
    assert tick(3 | 128, 2) == (0, 4, 0, 0)
    assert tick(entry="init") == NEUTRAL
    assert tick(20) == (0, 0, 0, 1)
    assert tick(20) == NEUTRAL  # R repeat
    assert tick(20 | 128, 20) == (0, 0, 0, 1)
    assert tick(110) == (0, 0, 1, 0)
    assert tick() == (0, 0, 1, 0)  # Escape sticks until reset
    assert tick(entry="stop") == NEUTRAL

    # Sweep the first pad byte with every combination of A and X.
    for pad in range(256):
        for second in (0, 64, 128, 192):
            assert tick(entry="init") == NEUTRAL
            buttons = (pad & 3) | ((pad & 4) << 1) | ((pad & 8) >> 1)
            if second & 128 or pad & 0xc0:
                buttons |= 16
            system = {0: 8 if second & 64 else 0, 16: 4, 32: 128, 48: 0}[pad & 48]
            assert tick(pad=pad, second=second) == (buttons, system, 0, 0), (pad, second)

    assert tick(entry="init") == NEUTRAL
    assert tick(pad=32) == (0, 128, 0, 0)
    assert tick() == NEUTRAL
    assert tick(pad=32) == (0, 128, 0, 0)
    assert tick(second=64) == (0, 8, 0, 0)
    for _ in range(3):
        assert tick() == (0, 8, 0, 0)
    assert tick() == NEUTRAL

    # Select + Start must not trigger either switch on a staggered release.
    assert tick(entry="init") == NEUTRAL
    for _ in range(59):
        assert tick(pad=48) == NEUTRAL
    for pad in (16, 32, 0):
        assert tick(pad=pad) == NEUTRAL
    for _ in range(59):
        assert tick(pad=48) == NEUTRAL
    assert tick(pad=48) == (0, 0, 1, 0)
    print("X16 input passed 256 key events, 1024 pad combinations and held/released controls")


if __name__ == "__main__":
    main()
