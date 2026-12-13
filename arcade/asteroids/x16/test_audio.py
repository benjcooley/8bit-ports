"""Exercise the assembled VERA PSG adapter with ca65, ld65 and py65."""
import argparse
from itertools import product
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

HERE = Path(__file__).resolve().parent
PSG_BASE = 0x1f9c0
SAMPLE_RATE = 25_000_000 / 512


def read_labels(path):
    return {symbol.lstrip("."): int(address, 16) for _, address, symbol in
            (line.split() for line in path.read_text().splitlines())}


def assemble(work):
    (work / "link.cfg").write_text("""
MEMORY {
    ROM: start=$2000, size=$1000, file=%O;
    RAM: start=$5000, size=$0100, file="";
}
SYMBOLS { ast_audio_events: type=export, value=$0400; }
SEGMENTS {
    CODE: load=ROM;
    RODATA: load=ROM;
    BSS: load=RAM, type=bss, define=yes;
}
""")
    subprocess.run(["ca65", HERE / "audio.s", "-o", "audio.o"], cwd=work, check=True)
    subprocess.run(["ld65", "-C", "link.cfg", "audio.o", "-o", "audio.bin", "-Ln", "audio.lbl"],
                   cwd=work, check=True)
    image = (work / "audio.bin").read_bytes()
    labels = read_labels(work / "audio.lbl")
    print(f"VERA adapter {len(image)} code + table bytes and {labels['__BSS_SIZE__']} BSS bytes")
    return image, labels, 0x2000


def amplitude(code):
    """Approximately linearize VERA's logarithmic gain for slew checks."""
    return code * 4 if code < 4 else 511 * 2 ** ((code - 63) / 12)


class PSG:
    def __init__(self, image, labels, origin=0x2000):
        self.labels = labels
        self.events = labels["ast_audio_events"]
        self.bss = range(labels["__BSS_RUN__"], labels["__BSS_RUN__"] + labels["__BSS_SIZE__"])
        self.ram = bytearray([0xa5]) * 65536  # Dirty BSS and event latches.
        self.ram[origin:origin+len(image)] = image
        self.regs = bytearray([0xff]) * 64
        self.cpu = MPU(memory=self)
        self.cycles = []
        self.address = 0

    def __getitem__(self, address):
        assert not 0x9f20 <= address < 0x9f40, "write-only PSG"
        return self.ram[address]

    def __setitem__(self, address, value):
        if address == 0x9f23:
            assert self.ram[0x9f25] == 0
            index = self.address - PSG_BASE
            assert 0 <= index < self.limit, hex(self.address)
            self.regs[index] = value
            if index < 24 and index % 4 == 2:
                assert not value or (value & 0xc0) == 0xc0
                self.ramps[index // 4].append(value & 63)
            self.address += {0x11: 1, 0x31: 4}[self.ram[0x9f22]]
            return
        if address in (0x9f20, 0x9f21, 0x9f22):
            self.ram[address] = value
            self.address = (self.ram[0x9f22] & 1) << 16 | self.ram[0x9f21] << 8 | self.ram[0x9f20]
            return
        assert address == 0x9f25 or 0x100 <= address < 0x200 or self.events <= address < self.events + 6 \
            or address in self.bss, hex(address)
        self.ram[address] = value

    def call(self, routine):
        self.ramps = [[volume & 63] for volume in self.regs[2:24:4]]
        self.limit = 64 if routine in ("init", "stop") else 24
        self.ram[0x9f25] = 1
        self.ram[0x1fe:0x200] = b"\xfe\xff"
        cpu = self.cpu
        cpu.sp, cpu.pc = 0xfd, self.labels["audio_" + routine]
        start = cpu.processorCycles
        while cpu.pc != 0xffff:
            cpu.step()
            assert cpu.processorCycles - start < 35000, "unbounded audio call"
        assert cpu.sp == 0xff and self.ram[0x9f25] == 0
        if routine == "tick":
            self.cycles.append(cpu.processorCycles - start)
        if routine != "pause":
            assert self.ram[self.events:self.events+6] == bytes(6)
        if routine != "init":
            for levels in self.ramps:
                assert levels == sorted(levels, reverse=levels[0] > levels[-1])
                for a, b in zip(levels, levels[1:]):
                    assert abs(amplitude(b) - amplitude(a)) <= 31, (routine, levels)

    def tick(self, events=bytes(6)):
        self.ram[self.events:self.events+6] = bytes(events)
        self.call("tick")
        return [v & 63 for v in self.regs[2:24:4]]

    def pitch(self, channel, hz):
        pos = channel * 4
        word = int.from_bytes(self.regs[pos:pos+2], "little")
        assert word == round(hz * (1 << 17) / SAMPLE_RATE), (channel, hz, word)


def check(chip):
    chip.call("init")
    muted = bytes(chip.regs)
    assert not any(muted[2::4]) and not any(muted[24:])
    assert muted[3:24:4] == bytes.fromhex("c0 bf c0 c0 bf bf")
    assert not any(chip.tick())
    assert all(len(ramp) == 1 for ramp in chip.ramps)
    idle = chip.cycles[-1]
    chip.pitch(0, 470)
    chip.pitch(3, 1000)
    chip.pitch(4, 3000)

    # Full six-voice attack, followed by the independent envelope tails.
    gains = [chip.tick((1, 1, 4, 1, 1, 2))]
    all_on = chip.cycles[-1]
    for n in range(89):
        if n:
            gains.append(chip.tick())
        if n < 16:
            chip.pitch(1, 1050 - 900 * (n + .5) / 16)
        gates = [n == 0, n < 16, n < 63, n < 63, n < 88 and n % 8 < 4, n < 4]
        assert list(map(bool, gains[n])) == gates, n
    for lane in (1, 2, 3, 5):
        levels = [row[lane] for row in gains]
        assert levels == sorted(levels, reverse=True)
    assert len([row for row in gains if row[4]]) == 44

    # Pause keeps the timers. A retrigger restarts the sweep without
    # resetting phase, even while the other effects remain audible.
    chip.tick((1, 1, 2, 1, 1, 1))
    chip.call("pause")
    assert not any(chip.regs[2::4])
    assert all(chip.tick((1, 0, 0, 0, 0, 0)))
    chip.pitch(1, 1050 - 900 * 1.5 / 16)
    chip.tick((1, 1, 0, 0, 0, 0))
    chip.pitch(1, 1050 - 900 * .5 / 16)
    assert all(chip.ramps[1])

    cases = 0
    for events in product(range(2), range(2), (0, 1, 2, 4), range(2), range(2), range(3)):
        chip.call("stop")
        assert chip.regs == muted
        actual = chip.tick(events)
        assert list(map(bool, actual)) == list(map(bool, events)), (events, actual)
        if events[2]:
            chip.pitch(2, 6000 / events[2])
        if events[5]:
            chip.pitch(5, 70 if events[5] == 1 else 88)
        cases += 1
    chip.call("stop")
    assert chip.regs == muted and not any(chip.tick())
    print(f"{cases} event combinations, pitch, gate timing, gain ramps, pause, retrigger and reset passed")
    print(f"Tick clocks at test layout: idle {idle}, all on {all_on}, peak {max(chip.cycles)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prg", type=Path, help="run the linked routines using game.lbl beside the PRG")
    args = parser.parse_args()
    if args.prg:
        data = args.prg.read_bytes()
        labels = read_labels(args.prg.with_name("game.lbl"))
        chip = PSG(data[2:], labels, int.from_bytes(data[:2], "little"))
    else:
        with tempfile.TemporaryDirectory() as tmp:
            chip = PSG(*assemble(Path(tmp)))
    check(chip)


if __name__ == "__main__":
    main()
