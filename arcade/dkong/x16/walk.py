"""Render the preview's free-running walk circuit for the VERA PCM FIFO."""

from array import array
from math import cos, pi, sin
from pathlib import Path
import subprocess
import tempfile

PREVIEW = Path(__file__).resolve().parents[1] / "preview"
AUDIO_RATE = 48000
FRAME = AUDIO_RATE // 60
VERA_RATE = (25000000 / 512) * 32 / 128
LENGTH = 1024

# Reproduce the first four steps of preview/check_audio.h's held-Right test.
# Keep both oscillators running through the gaps, including eight silent
# frames before the first attack. Apply the output DC blocker from audio.h.
SOURCE = r"""
#include <stdint.h>
#include <stdio.h>
enum { AUDIO_RATE = 48000, FRAME = AUDIO_RATE / 60 };
#include "footsteps.h"

int main(void)
{
    double bass = 0;
    for (int frame = -8; frame < 48; ++frame) {
        walk.gate = frame >= 0 && frame % 12 < 3;
        for (int i = 0; i < FRAME; ++i) {
            double level = walk_sample();
            bass += 0.003 * (level - bass);
            int16_t pcm = (int16_t)(level - bass);
            if (fwrite(&pcm, sizeof pcm, 1, stdout) != 1) return 1;
        }
    }
    return 0;
}
"""


def sample(source, position):
    """Low-pass the sharp pulses before resampling at 12,207.03125 Hz."""
    total = weight = 0.0
    for index in range(int(position) - 23, int(position) + 25):
        x = index - position
        phase = 2 * pi * 5000 * x / AUDIO_RATE
        sinc = sin(phase) / phase if phase else 1.0
        window = 0.5 + 0.5 * cos(pi * x / 24)
        total += source[index] * sinc * window
        weight += sinc * window
    return total / weight


def generate(out: Path):
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "walk"
        subprocess.run(["cc", "-O2", "-std=c99", "-I", PREVIEW, "-x", "c", "-", "-o", exe],
                       input=SOURCE.encode(), check=True)
        pcm = array("h")
        pcm.frombytes(subprocess.check_output([exe]))

    # Preserve the relative attack strengths with one gain for all steps.
    # Each 84 ms sample includes the three-frame gate and the release.
    # Taper to digital silence before the FIFO drains.
    data = bytearray()
    for step in range(4):
        start = (8 + 12 * step) * FRAME
        for i in range(LENGTH):
            value = sample(pcm, start + i * AUDIO_RATE / VERA_RATE)
            fade = min(1.0, i / 4, (LENGTH - 1 - i) / 80)
            level = round(value * fade / 75)
            if not -128 <= level < 128:
                raise ValueError("Footstep exceeds the signed 8-bit PCM range")
            data.append(level & 255)
    out.write_bytes(data)
