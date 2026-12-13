"""Pack desktop sound cues and a two-chip attenuation curve for the K2 IRQ."""
from array import array
import io
import math
import os
from operator import mul
from pathlib import Path
import struct
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
RATE = 8400


def cues(chips, build):
    exe = build / 'render-sound'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2',
                    '-I', ROOT / 'compiler/include', HERE / 'sound.c', '-o', exe], check=True)
    raw = io.BytesIO(subprocess.check_output([exe], input=chips[-4096:]))
    while line := raw.readline():
        cue, count = map(int, line.split())
        samples = array('h')
        samples.frombytes(raw.read(2 * count))
        if len(samples) != count or not any(samples):
            raise ValueError(f'Missing audio for cue {cue}')
        yield cue, samples


def filter_bank():
    # The two clocks are in the ratio 40:7. Precompute the seven
    # fractional delays of a windowed low-pass filter before decimation.
    for phase in range(7):
        kernel = []
        for offset in range(-18, 19):
            x = offset - phase / 7
            a = 2 * math.pi * 3350 / 48000 * x
            kernel.append((math.sin(a) / a if a else 1) * (1 + math.cos(math.pi * x / 19)))
        yield [v / sum(kernel) for v in kernel]


def convert(samples):
    taps = list(filter_bank())
    padded = array('h', [0] * 18) + samples + array('h', [0] * 19)
    count = round(len(samples) * RATE / 48000)
    pcm = bytearray()
    for i in range(count):
        start, phase = divmod(i * 40, 7)
        value = sum(map(mul, taps[phase], padded[start:start+37]))
        fade = min(1, i / 6, (count - 1 - i) / 20)
        pcm.append(max(-42, min(42, round(value * fade / 190))) & 255)
    return pcm


def attenuators():
    # Resetting periodic noise forces the negative pin. Pick two volume
    # levels whose mean is as close as possible to the desired voltage.
    gains = [10**(-i / 10) for i in range(15)] + [0.]
    pairs = [(a + b, i, j) for i, a in enumerate(gains) for j, b in enumerate(gains) if i <= j]
    for code in range(256):
        signed = code if code < 128 else code - 256
        target = .86 - .85 * math.tanh(signed / 36)
        _, left, right = min(pairs, key=lambda entry: abs(entry[0] - target))
        yield 0xf0 | left
        yield 0xf0 | right


def segments(chips, build):
    table = bytearray(8 * 25)
    bank = 64
    start = 0
    for cue, samples in cues(chips, build):
        pcm = convert(samples)
        if not 0 < len(pcm) <= 65535:
            raise ValueError(f'Cue {cue} cannot fit a 64 KiB bank')
        if start + len(pcm) > 65535:
            start = 0
            bank += 1
        end = start + len(pcm)
        loop = cue in (3, 4, 8, 9, 11)
        struct.pack_into('<HBBH', table, cue * 8, start, bank, loop, end)
        yield (bank << 16) + start, pcm
        start = end
    yield 0xe400, table
    yield 0xe500, bytes(attenuators())
