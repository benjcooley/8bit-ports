"""Build timer-driven K2 voices from the shared desktop effects model."""
from array import array
import math
from pathlib import Path
import shlex
import struct
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
RATE = 7875  # 25.2 MHz / 3,200 dots, exactly four scanlines
SOURCE = 48000
TICKS = (12, 6, 30, 4, 4, 4, 4, 60, 32, 24)


def render(out):
    exe = out / "render-effects"
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    subprocess.run(["cc", "-std=c99", "-O2", "-I", ROOT / "compiler/include",
                    HERE / "effects.c", "-o", exe, *shlex.split(flags)], check=True)
    pcm = array("h", subprocess.check_output([exe]))
    if len(pcm) != sum(TICKS) * 800:
        raise ValueError("unexpected desktop effect lengths")
    start = 0
    for length in TICKS:
        yield pcm[start:start+length*800]
        start += length*800


def resample(wave, loop):
    # A windowed low pass suppresses aliases from the noise and the
    # upper harmonics of the descending shots. Only 21 fractional sample
    # positions occur in the 48,000 to 7,875 conversion.
    kernel = {}
    for i in range(round(len(wave) * RATE / SOURCE)):
        origin, rem = divmod(i * SOURCE, RATE)
        if rem not in kernel:
            taps = []
            for j in range(-28, 29):
                x = j - rem / RATE
                theta = 2 * math.pi * 3000 * x / SOURCE
                window = 0.5 + 0.5 * math.cos(math.pi * x / 29)
                taps.append(window * (math.sin(theta) / theta if theta else 1))
            kernel[rem] = [v / sum(taps) for v in taps]
        if loop:
            value = sum(wave[(origin+j) % len(wave)] * tap
                        for j, tap in enumerate(kernel[rem], -28))
        else:
            value = sum(wave[origin+j] * tap for j, tap in enumerate(kernel[rem], -28)
                        if 0 <= origin+j < len(wave))
            # Taper the first millisecond to avoid a step when starting a voice.
            value *= min(i / 8, 1)
        yield round(value / 64)


def levels():
    # The two noise pins rest at negative polarity. Select the closest
    # pair of 2 dB attenuators, leaving headroom for overlapping effects.
    gains = [10 ** (-i / 10) for i in range(15)] + [0.0]
    pairs = [(x+y, i, j) for i, x in enumerate(gains) for j, y in enumerate(gains) if i <= j]
    for i in range(2048):
        signed = i if i < 1024 else i - 2048
        target = 0.95 - 0.94 * math.tanh(signed / 91)
        _, left, right = min(pairs, key=lambda pair: abs(pair[0] - target))
        yield 0xf0 | left
        yield 0xf0 | right


def segments(out, boot):
    # Bank three starts with an index of 16-bit offsets. Entries 1..10
    # select the effects and entry 11 is the stop command.
    samples = bytearray()
    index = [0]
    for cue, wave in enumerate(render(out), 1):
        index.append(32 + len(samples))
        for sample in resample(wave, cue == 8):
            samples.extend(struct.pack("<h", sample))
    index.append(32 + len(samples))
    bank = struct.pack("<12H", *index).ljust(32, b"\0") + samples
    if len(bank) > 0xf000:
        raise ValueError("effect data overlaps PSG lookup")
    obj, irq = out / "mixer.o", out / "mixer.bin"
    subprocess.run(["ca65", "-D", f"BOOT={boot}", HERE / "mixer.s", "-o", obj], check=True)
    subprocess.run(["ld65", "-t", "none", "-S", "0x4000", "-o", irq, obj], check=True)
    return {0x4000: irq.read_bytes(), 0xffee: b"\x04\x40",
            0x30000: bank, 0x3f000: bytes(levels())}
