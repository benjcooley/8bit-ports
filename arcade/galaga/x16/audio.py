"""Map each Galaga voice to a single VERA oscillator at the original pitch."""
from cmath import exp, pi
from math import sqrt
from struct import unpack_from


def stereo_gain(amplitude):
    """A zero gain keeps both outputs enabled so the PSG holds oscillator phase."""
    if amplitude <= 0:
        return 0xc0
    gains = [0, 4, 8, 12] + [round(511 * 2**((i-63)/12)) for i in range(4, 64)]
    return 0xc0 | min(range(1, 64), key=lambda i: abs(gains[i] - 511 * amplitude))


def instrument(wave):
    """Match the low harmonics without adding separately pitched voices.

    A saw carries even and odd harmonics. A square has a strong third
    harmonic. Prefer a triangle when neither exceeds a quarter of the
    fundamental, including the lead instrument of the opening tune.
    """
    def strength(n):
        return abs(sum(v * exp(-2j*pi*n*j/32) for j, v in enumerate(wave)))

    threshold = strength(1) / 4
    if strength(2) > threshold:
        shape = 0x7f
    elif strength(3) > threshold:
        shape = 0x3f
    else:
        shape = 0xbf

    # Match loudness relative to the original sine (RMS about 5).
    # A half-duty pulse is louder than the saw and triangle at equal gain.
    center = sum(wave) / 32
    rms = sqrt(sum((v-center)**2 for v in wave) / 32)
    return shape, rms / 5 * (18.5 / 31.5 if shape == 0x3f else 1)


def build(data, out):
    """Reuse the waveform and pitch pages inside the shared 4,608-byte bank.

    The track offsets and all note, duration and envelope bytes stay intact.
    Split phase increments into low/high pages for eight-bit indexing.
    """
    original = data[14251:]
    if len(original) != 4608:
        raise ValueError("Bad Galaga sound table size")
    table = bytearray(original)
    table[256:1536] = bytes(1280)
    for index in range(8):
        start = 256 + 32 * index
        shape, weight = instrument(original[start:start+32])
        table[768 + index] = shape
        for level in range(16):
            table[256 + 16 * index + level] = stereo_gain(weight * level / 15)
    for age in range(81):
        table[800 + age] = stereo_gain(age / 80) if age else 0
    # WSG has an effective 16-bit accumulator at 96 kHz. VERA uses a
    # 17-bit accumulator at 25 MHz / 512. Round once per original pitch.
    for index, pitch in enumerate(unpack_from("<256H", original, 512)):
        step = round(pitch * 96000 * 2 * 512 / 25000000)
        if step > 65535:
            raise ValueError("A Galaga note exceeds the VERA frequency range")
        table[1024 + index] = step & 255
        table[1280 + index] = step >> 8
    return bytes(table)
