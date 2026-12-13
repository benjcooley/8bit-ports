"""Run the 65C02 PSG publisher and compare its writes to the verified note bank."""
import argparse
import ctypes
import json
from cmath import exp, pi
from pathlib import Path
import runpy
from struct import unpack_from
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

import audio


HERE = Path(__file__).resolve().parent
CC8B = HERE.parents[3] / "compiler/target/release/cc8b"


class Port:
    """Trace DATA0 writes and reject any access outside the allotted PSG range."""
    def __init__(self):
        self.ram = bytearray(65536)
        self.ram[0] = 8
        self.writes = bytearray()

    def __getitem__(self, key):
        return self.ram[key]

    def __setitem__(self, key, value):
        if key == 0x9f23:
            assert self.ram[0x9f25] == 0
            assert self.ram[0x9f20:0x9f23] == bytes((0xc0, 0xf9, 0x11))
            assert len(self.writes) < 64
            self.writes.append(value)
        else:
            assert (0x100 <= key < 0x200 or 0x3b <= key <= 0x3f
                    or key in (0x9f20, 0x9f21, 0x9f22, 0x9f25)), hex(key)
            self.ram[key] = value


def check(data, work):
    bank = audio.build(data, work)
    original = data[14251:]
    assert len(bank) == len(original) == 4608
    assert bank[:256] == original[:256] and bank[1536:] == original[1536:]
    steps = unpack_from("<256H", original, 512)
    # VERA triangle, half-duty pulse and saw shapes for the eight instruments.
    shapes = (191, 191, 63, 63, 127, 127, 127, 191)
    (work / "audio.cfg").write_text("""
        MEMORY { ROM: start=$2000, size=$1000, file=%O; }
        SEGMENTS { CODE: load=ROM; RODATA: load=ROM; }
        SYMBOLS {
            audio_instrument: type=export, value=$400;
            audio_pitch: type=export, value=$403;
            audio_volume: type=export, value=$406;
            audio_playing: type=export, value=$409;
            audio_blast: type=export, value=$40c;
        }
    """)
    subprocess.run(["ca65", HERE / "audio.s", "-o", "audio.o"], check=True, cwd=work)
    subprocess.run(["ld65", "-C", "audio.cfg", "audio.o", "-o", "audio.bin",
                    "-Ln", "audio.lbl"], check=True, cwd=work)
    labels = {name: int(addr, 16) for _, addr, name in
              (line.split() for line in (work / "audio.lbl").read_text().splitlines())}
    port = Port()
    cpu = MPU(memory=port)
    image = (work / "audio.bin").read_bytes()
    ram = port.ram
    ram[0x2000:0x2000+len(image)] = image
    ram[0xa000:0xa000+len(bank)] = bank
    clocks = []

    def call(name):
        port.writes.clear()
        ram[0x9f25] = 1
        cpu.pc = labels[".audio_" + name]
        cpu.sp = 0xfd
        ram[0x1fe:0x200] = b"\xfe\xff"
        start = cpu.processorCycles
        while cpu.pc != 65535:
            cpu.step()
            assert cpu.processorCycles - start < 10000
        assert cpu.sp == 255 and ram[0x9f25] == 0 and ram[0] == 8
        if name == "publish":
            clocks.append(cpu.processorCycles - start)
            assert len(port.writes) == 16
        else:
            assert port.writes == bytes(64)
        return port.writes

    def publish(voices, blast):
        ram[0x40c] = blast
        for i, (instrument, note, volume, cue) in enumerate(voices):
            ram[0x400+i:0x40c:3] = bytes((instrument, note, volume, cue))
        regs = call("publish")
        for i, (instrument, note, volume, cue) in enumerate(voices):
            step, gain, wave = unpack_from("<HBB", regs, i * 4)
            if not note or not volume:
                assert (step, gain, wave) == (0, 0xc0, 0)
                continue
            hz = steps[note] * 96000 / 65536
            actual = step * (25000000 / 512 / 131072)
            assert abs(actual - hz) < 0.187
            assert wave == shapes[instrument]
            level = volume if cue else volume // 2
            assert gain == bank[256 + 16 * instrument + level]
            assert gain & 0xc0 == 0xc0 and bool(gain & 63) == bool(level)
        step, gain, wave = unpack_from("<HBB", regs, 12)
        period = 7 if blast > 68 else 14 if blast > 48 else 28
        assert abs(step * (25000000 / 512 / 131072) - 48000 / period) < 0.187
        assert gain == bank[800 + blast] and wave == 192
        return bytes(regs)

    call("init")
    for instrument in range(8):
        previous = bytes(3)
        for level in range(16):
            out = publish([(instrument, 1, level, 1)] * 3, 0)
            gains = out[2:12:4]
            assert all(lo <= hi for lo, hi in zip(previous, gains))
            previous = gains
    for note, step in enumerate(steps):
        if note and not step:
            continue
        for group in (0, 3, 6):
            publish([((group+i) & 7, note, 10, group+i) for i in range(3)], 0)
    previous = 0
    for age in range(81):
        out = publish([(0, 0, 0, 0)] * 3, age)
        assert out[14] >= previous
        previous = out[14]
    # The old opening mix put an independent oscillator two octaves
    # above the melody. With one PSG channel per voice the lead should
    # have one dominant pitch, keep its phase, and leave no release tail.
    opening = (7, steps.index(137), 10, 11)
    silent = (0, 0, 0, 0)
    first = publish([opening, silent, silent], 0)
    for _ in range(35):
        assert publish([opening, silent, silent], 0) == first
    assert [v & 63 for v in first[2:16:4]] == [first[2] & 63, 0, 0, 0]
    assert first[2] & 63
    for _ in range(12):
        assert not any(gain & 63 for gain in publish([silent] * 3, 0)[2:16:4])

    # Measure the PSG triangle across one period at 128 phase points.
    assert first[3] == 0xbf
    triangle = list(range(64)) + list(reversed(range(64)))
    def strength(n):
        return abs(sum((v - 31.5) * exp(-2j*pi*n*j/128)
                       for j, v in enumerate(triangle)))
    assert strength(1) > 8 * max(strength(n) for n in range(2, 64))

    call("stop")
    print(f"{len(clocks)} PSG updates, all pitches, 8 instruments, 16 volume levels, "
          f"81 blast levels and reset passed. {len(image)} bytes, peak {max(clocks)} cycles.")


def compare_sequencer(data, work):
    """Compare host C on the original table to cc8b after the PSG repack.

    Both use the shared sound.h. The independent comparisons against the
    board's sound CPU are in ../tests/test_sound.c.
    """
    source = work / "voices.c"
    source.write_text("""
        #include <string.h>
        #include "sound.h"

        void fill(const uint8_t *data) { memcpy(sound_data, data, AUDIO_BYTES); }
        void reset(void) { sound_reset(); }
        void request(uint8_t n, uint8_t value) { sound_request(n, value); }
        void tick(uint8_t *out) {
            sound_tick();
            memcpy(out, audio_instrument, 3);
            memcpy(out+3, audio_pitch, 3);
            memcpy(out+6, audio_volume, 3);
            memcpy(out+9, audio_playing, 3);
            out[12] = audio_blast;
        }
    """)
    library = work / "voices.so"
    subprocess.run(["cc", "-std=c99", "-O2", "-I", HERE.parent, "-shared", "-fPIC",
                    source, "-o", library], check=True)
    host = ctypes.CDLL(str(library))
    host.fill.argtypes = [ctypes.c_char_p]
    host.request.argtypes = [ctypes.c_uint8, ctypes.c_uint8]
    host.tick.argtypes = [ctypes.POINTER(ctypes.c_uint8)]
    host.fill.restype = host.reset.restype = host.request.restype = host.tick.restype = None
    host.fill(data[14251:])
    expected = (ctypes.c_uint8 * 13)()

    native = work / "native.c"
    native.write_text("#define SOUND_TABLE ((const uint8_t *)0xa000u)\n"
                      + (HERE.parent / "sound.h").read_text())
    program = native.with_suffix(".bin")
    subprocess.run([CC8B, "--target", "6502", "--whole-program", "--link", "-O1",
                    "--entry", "sound_reset", "--entry", "sound_request", "--entry", "sound_tick",
                    native, "-o", program], check=True)
    layout = json.loads(native.with_suffix(".json").read_text())
    symbols = {name[1:]: int(addr, 16) for _, addr, name in
               (line.split() for line in native.with_suffix(".lbl").read_text().splitlines())}
    ram = bytearray(65536)
    cpu = MPU(memory=ram)
    start = layout["rom_origin"]
    ram[start:start+layout["rom_bytes"]] = program.read_bytes()
    ram[0xa000:0xb200] = audio.build(data, work)
    registers = [symbols["audio_" + name] + i for name in
                 ("instrument", "pitch", "volume", "playing") for i in range(3)]
    registers.append(symbols["audio_blast"])

    def call(name, *args):
        proc = layout["exports"][name]
        for i, value in enumerate(args):
            ram[proc[f"{name}__arg{i}"]] = value
        cpu.pc = proc["entry"]
        cpu.sp = 0xfd
        ram[0x1fe:0x200] = b"\xfe\xff"
        before = cpu.processorCycles
        while cpu.pc != 65535:
            cpu.step()
            assert cpu.processorCycles - before < 50000
        assert cpu.sp == 255
        return cpu.processorCycles - before

    costs = []
    long_cues = {0: 520, 9: 520, 11: 830, 12: 1500, 13: 520, 16: 520, 20: 520}
    for cue in range(26):
        call("sound_reset")
        host.reset()
        events = {0: (cue, 2 if cue == 12 else 1)}
        if cue == 11:
            events[131] = (24, 2)   # Two coins interrupt the opening music.
        if cue in (0, 5, 6, 9, 16, 17):
            events[145] = (cue, 0)
        for tick in range(long_cues.get(cue, 201)):
            if tick in events:
                host.request(*events[tick])
                call("sound_request", *events[tick])
            host.tick(expected)
            costs.append(call("sound_tick"))
            actual = bytes(ram[pos] for pos in registers)
            assert actual == bytes(expected), (cue, tick, list(actual), list(expected))
    print(f"All {len(costs):,} sequencer ticks matched the host, 13 registers each. "
          f"Mean {sum(costs)//len(costs):,}, peak {max(costs):,} cycles in the isolated build.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/galaga.zip")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        data = runpy.run_path(str(HERE.parent / "preview/run.py"))["assets"](args.archive)
        check(data, Path(tmp))
        compare_sequencer(data, Path(tmp))
