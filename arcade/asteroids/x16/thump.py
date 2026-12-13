"""Build two short, filtered timer waveforms for VERA's mono PCM channel."""
from math import exp

RATE = 25
SAMPLES_PER_SECOND = 25_000_000 / 512 * RATE / 128
GATE = round(SAMPLES_PER_SECOND * 4 / 60)


def pulse(hz, duty):
    """One steady cycle of an AC-coupled square wave through the 3.3k/100nF RC."""
    period = round(SAMPLES_PER_SECOND / hz)
    high = round(period * duty)
    decay = exp(-1 / (SAMPLES_PER_SECOND * .00033))
    # Remove the duty-dependent DC offset. The low half-cycle is long
    # enough for the capacitor to settle to the low rail before a rise.
    low = -156 * high / period
    level = low
    samples = []
    for i in range(period):
        target = low + (156 if i < high else 0)
        level = target + (level - target) * decay
        samples.append(round(level))
    # Begin near a rising zero crossing to avoid an attack click.
    start = min(range(high), key=lambda i: abs(samples[i]))
    return samples[start:] + samples[:start]


def generate(out):
    """Store just one period and a tapered partial cycle per note in the PRG."""
    with (out / "thump.inc").open("w") as f:
        print(f"pcm_speed = {RATE}", file=f)
        # Approximate the 555's two operating points for DAC inputs 0 and 4.
        for name, hz, duty in (("bass_low", 81.62, .395), ("bass_high", 87.49, .516)):
            cycle = pulse(hz, duty)
            count, extra = divmod(GATE, len(cycle))
            tail = cycle[:extra]
            fade = round(.002 * SAMPLES_PER_SECOND)
            assert fade <= extra <= 255 and len(cycle) <= 255
            for i in range(fade):
                tail[-1-i] = round(tail[-1-i] * i / fade)
            print(f".scope {name}\ncycles = {count}", file=f)
            for label, data in (("wave", cycle), ("tail", tail)):
                print(f"{label}:", file=f)
                for i in range(0, len(data), 16):
                    print("    .byte " + ",".join(f"${s & 255:02x}" for s in data[i:i+16]), file=f)
                print(f"{label}_size = * - {label}", file=f)
            print(".endscope", file=f)
