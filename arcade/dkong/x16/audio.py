"""Translate the supplied music tables and effect envelopes to VERA PSG and PCM events."""

from pathlib import Path
import sys

import pcm

CALL = 0xff  # Reserved lead pitch for a PCM event in audio.s.


def sound_banks(archive):
    # Reuse the preview's chip checks and its filter for executable regions.
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    try:
        from preview.run import assets
    finally:
        sys.path.pop(0)
    return assets(archive)[-4096:]


def phrase(bank, index):
    """Return frame lengths, melody and harmony in Hz. Carry rounding error
    through the whole phrase so that short notes preserve the original beat.
    """
    data = iter(bank[0x300:0x4cc].split(b'\0')[index])
    ticks = elapsed = duration = 0

    def pitch(note):
        offset = 0x600 + (note & 15) * 2
        step = int.from_bytes(bank[offset:offset + 2], "big") >> (4 - (note >> 4 & 3))
        # Midpoint of the short pitch slide. The long opening is sustained.
        bend = 1 if index == 10 else 1.0236
        return step * (400000 / 34 / 65536) * bend

    for note in data:
        if note < 128:
            duration = note
            note = next(data)
        harmony = pitch(next(data)) if note & 64 else 0
        ticks += duration
        end = round(ticks * 4096 * 60 / 400000)
        yield end - elapsed, pitch(note), harmony
        elapsed = end


def sweeps():
    """Pitch recurrences from the desktop sound adapter, in DAC timer ticks."""
    pitch = 32
    for _ in range(2):
        while pitch < 256:
            yield 16, 1, pitch << 5
            pitch += pitch >> 2
        pitch &= 255
    pitch = 8
    while True:
        yield 6, 2, pitch << 6
        fifth = pitch + (pitch >> 1)
        if fifth >= 256:
            break
        yield 6, 3, fifth << 6
        yield 6, 2, pitch << 6
        pitch += pitch >> 2
    pitch = 240
    while True:
        pitch -= (pitch >> 2) & 3 or 1
        if pitch < 32:
            break
        yield 17, 1, pitch << 5
    pitch = 64
    for cycle in range(24):
        pitch += pitch >> 2 if cycle < 2 else -((pitch >> 4) + 1)
        if pitch < 40:
            break
        for value in (pitch, 0, pitch + (pitch >> 1), 0):
            yield 18, 3, value << 6


def generate(archive: Path, out: Path):
    banks = sound_banks(archive)
    pcm.generate(banks, out)
    bank = banks[:2048]
    tones = {0: 0}
    tracks = [bytearray() for _ in range(21)]

    def tone(hz):
        # VERA runs a 17-bit phase accumulator at 25 MHz / 512.
        word = round(hz * 131072 * 512 / 25000000)
        return tones.setdefault(word, len(tones))

    def effect(track, duration, hz, volume):
        tracks[track].extend((duration, tone(hz), volume if hz else 0))

    # Track zero means silence. Commands 1..15 preserve the game's numbering.
    for key in (1, 2, 3, 4, 5, 7, 8, 9, 11, 12, 14):
        number = bank[0x500 + key]
        if number >= 16:
            number = bank[0x500 + number]
        for duration, lead, harmony in phrase(bank, number):
            tracks[key].extend((duration, tone(lead), tone(harmony)))

    # Start the full $FE sample at the nearest frame to each dispatch
    # in the desktop sequencer. The quiet first ten frames are in the PCM.
    # Command 7 retains its opening duet and the rest before the first call.
    for key, starts in ((7, (107, 150, 193)), (15, (0, 41, 79))):
        rest = starts[0] - sum(tracks[key][::3])
        if rest:
            tracks[key].extend((rest, 0, 0))
        for start, end in zip(starts, (*starts[1:], starts[-1] + 31)):
            tracks[key].extend((end - start, CALL, 0))

    # A prize and a removed rivet use phrase 8 on a separate voice.
    for duration, lead, _ in phrase(bank, 8):
        effect(13, 5, lead, 60)
        if duration > 5:
            effect(13, duration - 5, lead, 42)

    # Choose a single pitch at each frame boundary. Coarsen the
    # long descending sweep to two-frame steps to keep the track page-sized.
    previous = None
    for key, duration, step in sweeps():
        if previous != key:
            ticks = elapsed = 0
            previous = key
        ticks += duration
        end = round(ticks * 4096 * 60 / 400000)
        if end - elapsed >= (2 if key == 17 else 1):
            effect(key, end - elapsed, step * 400000 / 34 / 65536, 60)
            elapsed = end
    for duration, lead, _ in phrase(bank, 9):
        effect(18, duration, lead, 60)

    # The jump circuit has a rising pitch and a falling amplitude.
    for frame in range(21):
        t = frame / 21
        effect(19, 1, 260 + 940 * t * (2 - t), max(0, 54 - 3 * frame))
    # The stomp circuit filters divided noise. Follow the irregular low
    # fundamental with a triangle instead of feeding raw noise to the DAC.
    for i, hz in enumerate((155, 108, 142, 96, 110, 83, 112, 93, 77, 65)):
        effect(20, 2, hz, (60, 56, 52, 48, 43, 37, 30, 22, 13, 5)[i])

    def table(name, data):
        data = list(data)
        lines = [name + ":"]
        for i in range(0, len(data), 12):
            lines.append("    .byte " + ",".join(data[i:i+12]))
        return lines

    if len(tones) > CALL:
        raise ValueError("Pitch index overlaps the PCM command")
    lines = [f"play_call = {CALL}"]
    for op, name in (("<", "track_lo"), (">", "track_hi")):
        lines += table(name, (f"{op}track_{i}" for i in range(len(tracks))))
    lines += table("pitch_lo", (str(word & 255) for word in tones))
    lines += table("pitch_hi", (str(word >> 8) for word in tones))
    for number, track in enumerate(tracks):
        if len(track) > 255 or 0 in track[::3]:
            raise ValueError(f"Invalid PSG track {number}")
        lines += table(f"track_{number}", map(str, track + b'\0'))
    (out / "music.inc").write_text("\n".join(lines) + "\n")
