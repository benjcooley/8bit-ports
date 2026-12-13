"""Render the desktop adapter's footfalls and sampled call for VERA at build time."""

from array import array
from math import cos, pi, sin
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
AUDIO_RATE = 48000
FRAME = AUDIO_RATE // 60
VERA_CLOCK = 25000000 / 512 / 128

# The desktop mixer decodes the supplied sample bank and applies the DAC
# filters. Its first call, including the quiet lead-in, ends in frame 31.
# Capture the release in the gap before the second call (frame 41).
SOURCE = r"""
#include <stdio.h>
#include <string.h>
#include "dkong_arcade.c"
enum { HZ = 60 };
#include "preview/audio.h"

int main(void)
{
    if (!fread(music_data, sizeof music_data, 1, stdin) ||
        !fread(sample_data, sizeof sample_data, 1, stdin)) return 1;

    /* First four steps of the held-Right test, with both oscillators
     * running for eight frames before the first switch closes. */
    int16_t pcm[AUDIO_FRAME];
    audio_reset();
    for (int frame = -8; frame < 48; ++frame) {
        walk.gate = frame >= 0 && frame % 12 < 3;
        audio_render(pcm);
        if (!fwrite(pcm, sizeof pcm, 1, stdout)) return 1;
    }

    audio_reset();
    audio_command(DK_AUDIO_TUNE, 15);
    for (int frame = 0; frame < 34; ++frame) {
        audio_render(pcm);
        if (!fwrite(pcm, sizeof pcm, 1, stdout)) return 1;
    }
    return 0;
}
"""


def sample(source, position, cutoff, radius):
    """Windowed sinc low-pass before decimation to the selected FIFO rate."""
    total = weight = 0.0
    for index in range(int(position) - radius + 1, int(position) + radius + 1):
        x = index - position
        phase = 2 * pi * cutoff * x / AUDIO_RATE
        sinc = sin(phase) / phase if phase else 1.0
        window = 0.5 + 0.5 * cos(pi * x / radius)
        total += source[index] * sinc * window
        weight += sinc * window
    return total / weight


def convert(source, start, length, rate, cutoff, radius, divisor, release):
    """Use one gain per sound and taper both ends to silence."""
    data = bytearray()
    for i in range(length):
        value = sample(source, start + i * AUDIO_RATE / (VERA_CLOCK * rate), cutoff, radius)
        fade = min(1.0, i / 4, (length - 1 - i) / release)
        level = round(value * fade / divisor)
        if not -128 <= level < 128:
            raise ValueError("Sound exceeds the signed 8-bit PCM range")
        data.append(level & 255)
    return data


def generate(banks, out: Path):
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "pcm"
        subprocess.run(["cc", "-O2", "-std=c99", "-I", HERE.parent,
                        "-I", ROOT / "compiler/include", "-x", "c", "-", "-o", exe],
                       input=SOURCE.encode(), check=True)
        pcm = array("h")
        pcm.frombytes(subprocess.check_output([exe], input=banks))

    steps = bytearray()
    for step in range(4):
        steps.extend(convert(pcm, (8 + 12 * step) * FRAME, 1024, rate=32, cutoff=5000,
                             radius=24, divisor=75, release=80))
    (out / "walk.bin").write_bytes(steps)

    # Both playlists use selector $FE. Keep both passes of its voiced
    # section, including the different DAC levels at their boundaries.
    call = array("h", [0] * 48) + pcm[56 * FRAME:]
    (out / "call.bin").write_bytes(convert(call, 48, 13 * 256, rate=16, cutoff=2400,
                                           radius=48, divisor=40, release=48))
