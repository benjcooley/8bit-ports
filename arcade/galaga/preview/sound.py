"""Translate the local sound bank's note tables to compact voice events."""
from struct import pack_into, unpack_from


def word(data, offset):
    return unpack_from("<H", data, offset)[0]


def notes(data, index, tempo):
    """Sound CPU $0581. Each pair holds octave/note and a duration multiplier."""
    start = word(data, 0x779 + 2 * index)
    attack, decay, wave = data[start:start+3]
    pos = start + 3
    while data[pos] != 255:
        note, units = data[pos:pos+2]
        pitch = word(data, 0x6da + 2 * (note & 15)) >> (note >> 4)
        pos += 2
        yield units * tempo, pitch, wave, attack, decay


def pulse(data):
    """$00e5. Ramp the formation voice through each 32-step half cycle."""
    for half in (0x6f4, 0x704):
        for tick in range(256):
            index, age = divmod(tick, 34)
            slope = word(data, half + 2 * index)
            base = word(data, half + 32 + 2 * index)
            pitch = ((base + slope * (age + 1)) & 65535) >> 8
            yield 1, pitch, 0, 0, 0


def soundtrack(data, waves):
    # Bytes 0..137 index three tracks per request. Keep frequencies in two
    # native forms so neither target divides or decodes octaves mid-frame.
    buffer = bytearray(1536)
    buffer[256:512] = waves
    pitches = {0: 0}
    tracks = {}
    # K2 reserves 4608 bytes. Reuse the gap between the last cue's
    # pointers and the waveforms for short tracks before growing the tail.
    next_short = 23 * 6

    def store(cue, channel, events):
        nonlocal next_short
        stream = bytearray()
        for length, pitch, wave, attack, decay in events:
            if not stream:
                stream.extend((wave, attack, decay))
            index = pitches.setdefault(pitch, len(pitches))
            if index >= 256:
                raise ValueError("Sound pitch table overflow")
            stream.extend((length, index))
        stream.append(0)
        key = bytes(stream)
        if key not in tracks:
            if next_short + len(stream) <= 256:
                tracks[key] = next_short
                buffer[next_short:next_short + len(stream)] = stream
                next_short += len(stream)
            else:
                tracks[key] = len(buffer)
                buffer.extend(stream)
        pack_into("<H", buffer, cue * 6 + channel * 2, tracks[key])

    store(0, 0, pulse(data))
    for cue in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22):
        start = 0x734 + cue * 3
        first, count, channel = data[start:start+3]
        for i in range(count):
            part = list(notes(data, first + i, data[0x7d7 + cue]))
            # $04c3..$04e1 enables successive parts of the results canon
            # when the previous voice has advanced past its first note.
            if cue == 14 and i:
                part.insert(0, (part[0][0] * i, 0, *part[0][2:]))
            store(cue, channel + i, part)
    for pitch, index in pitches.items():
        if pitch:
            # Four low frequency bits are zero. WSG increments its 20-bit
            # phase at 96 kHz. One K2 square cycle uses 32 divider periods.
            frequency = pitch * 96000 / 65536
            divider = min(1023, max(1, round(3579500 / (32 * frequency))))
            pack_into("<H", buffer, 512 + index * 2, pitch)
            pack_into("<H", buffer, 1024 + index * 2, divider)
    if len(buffer) > 4608:
        raise ValueError("Sound data no longer fits in the reserved K2 block")
    return bytes(buffer).ljust(4608, b"\0")
