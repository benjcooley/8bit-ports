"""Exercise the assembled VERA audio adapter with ca65, ld65 and py65."""
import argparse
from itertools import product
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

import thump

HERE = Path(__file__).resolve().parent
PSG_BASE = 0x1f9c0
SAMPLE_RATE = 25_000_000 / 512
FRAME_RATE = 25_000_000 / (800 * 525)
PSG_BYTES = 7 * 4
SIREN = 5 * 4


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
    thump.generate(work)
    subprocess.run(["ca65", "-I", work, HERE / "audio.s", "-o", "audio.o"], cwd=work, check=True)
    subprocess.run(["ld65", "-C", "link.cfg", "audio.o", "-o", "audio.bin", "-Ln", "audio.lbl"],
                   cwd=work, check=True)
    image = (work / "audio.bin").read_bytes()
    labels = read_labels(work / "audio.lbl")
    print(f"VERA adapter {len(image)} code + table bytes and {labels['__BSS_SIZE__']} BSS bytes")
    return image, labels, 0x2000


def amplitude(code):
    """Approximately linearize VERA's logarithmic gain for slew checks."""
    return code * 4 if code < 4 else 511 * 2 ** ((code - 63) / 12)


class Audio:
    def __init__(self, image, labels, origin=0x2000):
        self.labels = labels
        self.events = labels["ast_audio_events"]
        self.bss = range(labels["__BSS_RUN__"], labels["__BSS_RUN__"] + labels["__BSS_SIZE__"])
        self.ram = bytearray([0xa5]) * 65536  # Dirty BSS and event latches.
        self.ram[origin:origin+len(image)] = image
        self.regs = bytearray([0xff]) * 64
        self.fifo = bytearray()
        self.cpu = MPU(memory=self)
        self.cycles = []
        self.address = 0
        self.scanline = 0

    def __getitem__(self, address):
        if address == 0x9f26:
            return (self.scanline >> 2) & 0x40
        if address == 0x9f28:
            return self.scanline & 255
        assert not 0x9f20 <= address < 0x9f40, "write-only PSG"
        return self.ram[address]

    def __setitem__(self, address, value):
        if address == 0x9f3d:
            assert not self.ram[0x9f3c] and len(self.fifo) < 4095
            self.fifo.append(value)
            return
        if address in (0x9f3b, 0x9f3c):
            if address == 0x9f3b:
                assert not value & 0x70  # Mono 8-bit PCM, never loop.
                if value & 0x80:
                    self.fifo.clear()
            self.ram[address] = value
            return
        if address == 0x9f23:
            assert self.ram[0x9f25] == 0
            index = self.address - PSG_BASE
            assert 0 <= index < self.limit, hex(self.address)
            if self.sweeping:
                assert index in (SIREN, SIREN + 1), index
            if index in (SIREN, SIREN + 1):
                self.pitch_writes.append(index)
            self.regs[index] = value
            if index < PSG_BYTES and index % 4 == 2:
                assert not value or (value & 0xc0) == 0xc0
                self.ramps[index // 4].append(value & 63)
            self.address += {0x11: 1, 0x31: 4}[self.ram[0x9f22]]
            return
        if address in (0x9f20, 0x9f21, 0x9f22):
            self.ram[address] = value
            self.address = (self.ram[0x9f22] & 1) << 16 | self.ram[0x9f21] << 8 | self.ram[0x9f20]
            return
        assert address == 0x9f25 or 0x100 <= address < 0x200 or self.events <= address < self.events + 8 \
            or address in self.bss, hex(address)
        self.ram[address] = value

    def call(self, routine):
        self.ramps = [[volume & 63] for volume in self.regs[2:PSG_BYTES:4]]
        self.limit = 64 if routine in ("init", "stop") else PSG_BYTES
        self.sweeping = routine == "sweep"
        self.pitch_writes = []
        self.ram[0x9f25] = 0 if self.sweeping else 1
        pending = self.ram[self.events:self.events+8]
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
        if routine in ("init", "stop", "tick"):
            beat = pending[5] if routine == "tick" else 0
            pending = bytes((0, 0, 0, 0, 0, beat, 0, 0))
        assert self.ram[self.events:self.events+8] == pending
        if routine != "init":
            for levels in self.ramps:
                assert levels == sorted(levels, reverse=levels[0] > levels[-1])
                for a, b in zip(levels, levels[1:]):
                    assert abs(amplitude(b) - amplitude(a)) <= 31, (routine, levels)

    def tick(self, events=bytes(5)):
        # Only the heartbeat is held. The game sends saucer size every tick.
        self.ram[self.events:self.events+len(events)] = bytes(events)
        self.call("tick")
        pcm = self.ram[0x9f3b] & 15
        assert bool(pcm) == bool(self.ram[0x9f3c])
        gains = [v & 63 for v in self.regs[2:PSG_BYTES:4]]
        gains.insert(5, pcm)  # Return gates in event order.
        return gains

    def sweep(self, line, update):
        self.scanline = line
        self.call("sweep")
        assert self.pitch_writes == ([SIREN, SIREN + 1] if update else []), line

    def siren_hz(self):
        word = int.from_bytes(self.regs[SIREN:SIREN+2], "little")
        return word * SAMPLE_RATE / (1 << 17)

    def pitch(self, channel, hz):
        pos = channel * 4
        word = int.from_bytes(self.regs[pos:pos+2], "little")
        assert word == round(hz * (1 << 17) / SAMPLE_RATE), (channel, hz, word)


def check_siren(chip, size, base, rate):
    """Recover the carrier and sweep rate from PSG register writes."""
    chip.call("stop")
    events = (0, 0, 0, 0, 0, 0, size)
    bins = range(64, 512, 64)
    samples = []
    for frame in range(240):
        if frame == 120:
            # The wait loop still polls during pause. No part of the
            # sweep should play or advance before the next game tick.
            chip.call("pause")
            assert not any(chip.regs[2::4])
            for line in bins:
                chip.sweep(line, False)
        gains = chip.tick(events)
        assert gains[6] and not any(gains[:6])
        assert chip.pitch_writes == [SIREN, SIREN + 1]
        samples.append(chip.siren_hz())
        # Poll every line of the first frame to catch duplicate writes,
        # off-by-one boundaries and the nine-bit wrap near vertical blank.
        for line in range(525) if frame == 0 else bins:
            chip.sweep(line, line in bins)
            if line in bins:
                samples.append(chip.siren_hz())

    # Each game tick advances the phase before the first pitch write.
    # Allow two steps of the 128-entry half-wave table for quantization.
    for i, hz in enumerate(samples):
        phase = ((1 + i / 8) * rate / FRAME_RATE) % 1
        target = base + 1840 * min(phase, 1 - phase)
        assert abs(hz - target) <= 15, (size, i, hz, target)
    assert abs(min(samples) - base) < 1 and abs(max(samples) - base - 920) < 1
    crossings = [i for i in range(1, len(samples)) if samples[i-1] < base + 460 <= samples[i]]
    measured = (len(crossings) - 1) * 8 * FRAME_RATE / (crossings[-1] - crossings[0])
    assert abs(measured - rate) < .01, (size, measured)

    # A busy frame may miss time slots. The pitch should catch up on
    # the next poll and never jump backwards to an earlier slot.
    chip.call("stop")
    chip.tick(events)
    chip.sweep(321, True)
    assert chip.siren_hz() == samples[5]
    chip.sweep(511, True)
    assert chip.siren_hz() == samples[7]
    chip.sweep(0, False)
    assert not any(chip.tick())
    chip.sweep(128, False)
    print(f"Saucer {size} swept {min(samples):.1f} to {max(samples):.1f} Hz at {measured:.3f} Hz")


def check(chip):
    chip.call("init")
    muted = bytes(chip.regs)
    assert not any(muted[2::4]) and not any(muted[PSG_BYTES:])
    assert muted[3:PSG_BYTES:4] == bytes.fromhex("c0 bf c0 c0 bf bf bf")
    assert not any(chip.tick())
    assert all(len(ramp) == 1 for ramp in chip.ramps)
    idle = chip.cycles[-1]
    chip.pitch(0, 470)
    chip.pitch(3, 1000)
    chip.pitch(4, 3000)

    # Full eight-voice attack, followed by the independent envelope tails.
    gains = [chip.tick((1, 1, 4, 1, 1, 2, 2, 1))]
    all_on = chip.cycles[-1]
    for n in range(89):
        if n:
            gains.append(chip.tick(bytes(6)) if n == 4 else chip.tick())
        if n < 16:
            chip.pitch(1, 1050 - 900 * (n + .5) / 16)
            chip.pitch(6, 830 - 570 * (n + .5) / 16)
        gates = [n == 0, n < 16, n < 63, n < 63, n < 88 and n % 8 < 4, n < 4, n == 0, n < 16]
        assert list(map(bool, gains[n])) == gates, n
    for lane in (1, 2, 3, 5, 7):
        levels = [row[lane] for row in gains]
        assert levels == sorted(levels, reverse=True)
    assert len([row for row in gains if row[4]]) == 44

    # Pause keeps the timers. A retrigger restarts the sweep without
    # resetting phase, even while the other effects remain audible.
    chip.tick((1, 1, 2, 1, 1, 1, 1, 1))
    # Simulate a partially played pulse. Pause freezes the unread bytes.
    del chip.fifo[:150]
    unread = bytes(chip.fifo)
    chip.call("pause")
    assert not any(chip.regs[2::4]) and not any(chip.ram[0x9f3b:0x9f3d])
    chip.sweep(256, False)
    assert all(chip.tick((1, 0, 0, 0, 0, 1, 1)))
    assert chip.fifo == unread
    chip.pitch(1, 1050 - 900 * 1.5 / 16)
    chip.tick((1, 1, 0, 0, 0, 0))
    chip.pitch(1, 1050 - 900 * .5 / 16)
    assert all(chip.ramps[1]) and not chip.fifo  # Early gate-off.

    cases = 0
    for events in product(range(2), range(2), (0, 1, 2, 4), range(2), range(2), range(3), range(3), range(2)):
        chip.call("stop")
        assert chip.regs == muted
        actual = chip.tick(events)
        assert list(map(bool, actual)) == list(map(bool, events)), (events, actual)
        if events[2]:
            chip.pitch(2, 6000 / events[2])
        if events[5]:
            rate = SAMPLE_RATE * chip.ram[0x9f3c] / 128
            samples = [v if v < 128 else v - 256 for v in chip.fifo]
            assert abs(len(samples) - rate * 4 / 60) <= .5 and samples[-1] == 0
            rises = [i for i in range(2, len(samples)) if samples[i-1] <= 0 < samples[i]]
            assert len(rises) == 5, (rises, events)
            hz = 4 * rate / (rises[-1] - rises[0])
            assert abs(hz - (81.62 if events[5] == 1 else 87.49)) < .2
            # Sustain the last full cycle at the same energy as the first.
            assert samples[rises[0]:rises[1]] == samples[rises[3]:rises[4]]
        else:
            assert not chip.fifo
        cases += 1
    chip.call("stop")
    assert chip.regs == muted and not any(chip.tick())
    check_siren(chip, 1, 750, 8.25)
    check_siren(chip, 2, 500, 5.75)
    print(f"{cases} event combinations, pitch, gate timing, gain ramps, pause, retrigger and reset passed")
    print(f"Tick clocks at test layout: idle {idle}, all on {all_on}, peak {max(chip.cycles)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prg", type=Path, help="run the linked routines using game.lbl beside the PRG")
    args = parser.parse_args()
    if args.prg:
        data = args.prg.read_bytes()
        labels = read_labels(args.prg.with_name("game.lbl"))
        chip = Audio(data[2:], labels, int.from_bytes(data[:2], "little"))
    else:
        with tempfile.TemporaryDirectory() as tmp:
            chip = Audio(*assemble(Path(tmp)))
    check(chip)


if __name__ == "__main__":
    main()
