"""Run the native X16 sound driver on py65 and inspect its VERA writes.

Requires ca65, ld65, py65==1.2.0 and the local archive used by the build.
"""

import argparse
from cmath import exp, pi
from pathlib import Path
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

import audio
import run

HERE = Path(__file__).resolve().parent
FIELDS = ("mode", "music", "tune", "tune_ticks", "coin_sound", "footstep",
          "jump_sound", "fall_sound", "death_sound", "impact", "reward_sound")


class PSG:
    def __init__(self, samples):
        self.samples = samples
        self.ram = bytearray(65536)
        self.ram[0] = 2  # Check that a nonzero caller bank survives uploads.
        self.regs = bytearray([255]) * 64
        self.fifo = bytearray()
        self.levels = [[] for _ in range(6)]
        self.uploads = []

    def __getitem__(self, address):
        if 0xa000 <= address < 0xc000:
            assert self.ram[0] == run.PCM_BANK
            return self.samples[address - 0xa000]
        return self.ram[address]

    def __setitem__(self, address, value):
        if address == 0x9f23:
            assert self.ram[0x9f25] == 0 and self.ram[0x9f21] == 0xf9
            increment = {0x11: 1, 0x31: 4}[self.ram[0x9f22]]
            index = self.ram[0x9f20] - 0xc0
            assert 0 <= index < 64
            if index % 4 == 2 and index < 24:
                self.levels[index // 4].append(value & 63)
            self.regs[index] = value
            self.ram[0x9f20] = (self.ram[0x9f20] + increment) & 255
        elif address == 0x9f3b:
            if value == 0x80:
                self.fifo.clear()
            else:
                rate = self.ram[0x9f3c]
                assert (rate, value, len(self.fifo)) in ((32, 7, 1024), (16, 5, 3328))
                self.uploads.append(bytes(self.fifo))
            self.ram[address] = value
        elif address == 0x9f3c:
            if value:
                assert self.fifo and self.ram[0x9f3b] == 0x80
            self.ram[address] = value
        elif address == 0x9f3d:
            assert not self.ram[0x9f3c] and len(self.fifo) < 4095
            self.fifo.append(value)
        else:
            assert address in (0, 0x30, 0x31, 0x32, 0x33, 0x9f20, 0x9f21, 0x9f22, 0x9f25) or \
                   0x100 <= address < 0x200 or 0x5000 <= address < 0x5100
            self.ram[address] = value


def check(archive, work):
    audio.generate(archive, work)
    (work / "layout.inc").write_text("".join(
        f"DK_{name.upper()} = ${0x400 + index:04x}\n" for index, name in enumerate(FIELDS)))
    (work / "test.cfg").write_text("""
        MEMORY { ROM: start=$2000, size=$3000, file=%O;
                 RAM: start=$5000, size=$100, file="";
                 SAMPLES: start=$a000, size=$2000, file="pcm.bin"; }
        SEGMENTS { CODE: load=ROM; RODATA: load=ROM; BSS: load=RAM, type=bss;
                   PCM: load=SAMPLES; }
    """)
    subprocess.run(["ca65", "-I", work, HERE / "audio.s", "-o", "audio.o"], cwd=work, check=True)
    subprocess.run(["ca65", "-D", f"PCM_BANK={run.PCM_BANK}", HERE / "pcm.s", "-o", "pcm.o"],
                   cwd=work, check=True)
    subprocess.run(["ld65", "-C", "test.cfg", "audio.o", "pcm.o", "-o", "audio.bin",
                    "-Ln", "audio.lbl"], cwd=work, check=True)
    labels = {name: int(addr, 16) for _, addr, name in
              (line.split() for line in (work / "audio.lbl").read_text().splitlines())}
    image = (work / "audio.bin").read_bytes()
    samples = (work / "pcm.bin").read_bytes()
    psg = PSG(samples)
    psg.ram[0x2000:0x2000+len(image)] = image
    cpu = MPU(memory=psg)
    costs = []

    def call(name):
        cpu.pc = labels[".dk_audio_" + name]
        cpu.sp = 0xfd
        psg.ram[0x1fe:0x200] = b"\xfe\xff"
        psg.ram[0x9f25] = 1
        for channel, levels in enumerate(psg.levels):
            levels[:] = [psg.regs[4*channel + 2] & 63]
        uploads = len(psg.uploads)
        before = cpu.processorCycles
        while cpu.pc != 0xffff:
            cpu.step()
            assert cpu.processorCycles - before < 60000
        # Only the single 13-page call upload needs a larger budget.
        if uploads == len(psg.uploads) or len(psg.uploads[-1]) == 1024:
            assert cpu.processorCycles - before < 34000
        assert cpu.sp == 0xff and psg.ram[0x9f25] == 0 and psg.ram[0] == 2
        if name == "tick":
            costs.append(cpu.processorCycles - before)
            # Check the whole transition. The end volume alone would miss
            # a full-scale pop at the leading or trailing edge of a gate.
            for levels in psg.levels:
                if levels[-1] != levels[0]:
                    assert len(levels) >= 33
                ascending = levels[0] <= levels[-1]
                assert levels == sorted(levels, reverse=not ascending)
                gains = [0 if v == 0 else 2 ** ((v - 63) / 12) for v in levels]
                assert all(abs(a-b) < 0.085 for a, b in zip(gains, gains[1:]))

    def tick(mode=3, **args):
        psg.ram[0x400] = mode
        for index, field in enumerate(FIELDS[1:], 1):
            psg.ram[0x400 + index] = args.pop(field, 0)
        assert not args
        call("tick")
        return tuple(psg.regs[i + 2] & 63 for i in range(0, 24, 4))

    def pitch(channel):
        return int.from_bytes(psg.regs[channel*4:channel*4+2], "little")

    call("init")
    assert not any(psg.regs)
    assert not any(tick(mode=1, music=8, footstep=2, impact=3))
    assert tick(mode=2, coin_sound=3)[2]
    for _ in range(25):
        state = tick(mode=2)
    assert not any(state)
    # A repeated loop latch must leave the gate closed between notes.
    gates = [i for i in range(70) if tick(music=8)[0]]
    starts = [i for i in gates if i - 1 not in gates]
    assert starts == [0, 26, 43, 52, 60, 69], starts
    assert pitch(0) == round(640 * 400000 / 34 / 65536 * 1.0236 * 131072 * 512 / 25000000)
    for song in (9, 11, 3, 4):
        assert tick(music=song)[0]
    assert not any(tick(music=10))
    # Each switch uploads one whole footfall on the following frame.
    for step in range(5):
        tick(footstep=3)
        assert len(psg.uploads) == step
        tick(footstep=2)
        assert len(psg.uploads) == step + 1
        tick(footstep=1)
        for _ in range(9):
            tick()
    assert psg.uploads[0] == psg.uploads[4]
    assert b"".join(psg.uploads[:4]) == (work / "walk.bin").read_bytes()
    attacks = []
    for data, pulses in zip(psg.uploads, (21, 23, 19, 22)):
        signed = [v if v < 128 else v - 256 for v in data]
        assert signed[0] == signed[-1] == 0
        # Omit the first gated onset and count the remaining rising edges.
        assert sum(a <= 0 < b for a,b in zip(signed[:609], signed[1:610])) - 1 == pulses
        attacks.append(sum(v*v for v in signed[:203]))
    assert attacks[1] > attacks[0] * 1.2 and attacks[1] > attacks[3] * 1.1
    assert not any(tick(music=11, tune=13, tune_ticks=3))
    assert tick(music=11, tune=13, tune_ticks=2)[3]
    assert not tick(music=11, tune=13, tune_ticks=1)[0]
    state = tick(music=11)
    assert state[0] and state[3]
    # The opening and broken-heart playlists share one recorded sound.
    # Keep the short quiet lead-in, two voiced sections and silent release.
    burst = (work / "call.bin").read_bytes()
    signed = memoryview(burst).cast("b")
    assert signed[0] == 0 and not any(signed[-32:])
    # At the actual FIFO clock the low peak of the desktop call is 47 Hz.
    # Check its strength as well as the much faster voiced oscillations.
    phase = 2j * pi * 47 / (25000000 / 512 * 16 / 128)
    low_peak = 2 * abs(sum(v * exp(i * phase) for i, v in enumerate(signed))) / len(signed)
    assert 12 < low_peak < 14
    quiet = sum(v*v for v in signed[:1000])
    for start in (1050, 2100):
        body = signed[start:start+1000]
        assert sum(v*v for v in body) > 30 * quiet > 0
        assert 290 <= sum((a < 0) != (b < 0) for a, b in zip(body, body[1:])) <= 310

    for cue, length in ((1, 314), (2, 155), (5, 390), (7, 225), (12, 393), (14, 182), (15, 110)):
        starts = []
        gates = []
        for i in range(length+1):
            before = len(psg.uploads)
            state = tick(tune=cue, tune_ticks=max(0, 3-i))
            if len(psg.uploads) != before:
                assert psg.uploads[before:] == [burst]
                starts.append(i)
            if state[0]:
                gates.append(i)
            if cue == 15 or (cue == 7 and i >= 98):
                assert not state[0] and not state[1]
        assert bool(gates) == (cue != 15) and not state[0] and not state[1]
        assert starts == {7: [107, 150, 193], 15: [0, 41, 79]}.get(cue, []), starts
    # A restart during the quiet lead-in must cancel both queued repeats.
    tick(tune=15, tune_ticks=3)
    assert psg.uploads[-1] == burst
    call("stop")
    assert not psg.fifo and not psg.ram[0x9f3c]
    call("init")
    count = len(psg.uploads)
    for _ in range(110):
        assert not any(tick(mode=1))
    assert len(psg.uploads) == count
    assert tick(tune=6, tune_ticks=3)[2]
    assert tick(fall_sound=3)[2]
    assert tick(death_sound=3)[2]
    call("init")
    state = tick(music=4, coin_sound=3, reward_sound=2, footstep=2, impact=3, jump_sound=3)
    assert all(state[i] for i in (0, 2, 3, 4, 5))
    call("stop")
    assert not any(psg.regs)
    print(f"{len(image)} resident + {len(samples)} banked bytes, "
          f"{len(costs)} ticks, {max(costs)} peak cycles across sound tests")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=Path.home() / "Downloads/dkong.zip")
    with tempfile.TemporaryDirectory() as tmp:
        check(parser.parse_args().archive, Path(tmp))
