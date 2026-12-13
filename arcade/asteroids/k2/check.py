"""Compare every K2 dot and refresh against an independent host-state replay."""
from math import cos, hypot, sin, tau
from pathlib import Path
import struct
import subprocess
import wave

from PIL import Image, ImageChops

GAME = Path(__file__).resolve().parents[1]
ROOT = GAME.parents[2]
# tests/game.c writes one button mask, the byte-packed state, parallel
# position/velocity arrays, object kinds, ten scores and their initials.
SNAPSHOT = struct.Struct("<B41s70s70s70x35s20s30sB12s12s")
KEYS = ("left", "right", "up", "space", "h", "5", "1", "2", "r")
ALTERNATES = ("a", "d", "w", "space", "leftshift", "5", "enter", "2", "r")
PAUSE = 231  # Ten active frames after the first paid countdown.
RESUME = PAUSE + 16


def word(data, offset):
    return data[offset] | data[offset + 1] << 8


def replay(chip, build, cc):
    oracle = build / "oracle"
    subprocess.run([cc, "-std=c99", "-O2", "-I", ROOT / "compiler/include",
                    GAME / "k2/check.c", "-o", oracle], check=True)
    data = subprocess.check_output([oracle], input=chip)
    trace, keys = [], []
    offset = previous = 0
    controls = KEYS
    while offset < len(data):
        buttons, *state = SNAPSHOT.unpack_from(data, offset)
        # Skip the variable-length vector display list after each record.
        offset += SNAPSHOT.size + 2 * word(state[0], 4)
        # Stop during continuous thrust. A repeated make must not resume
        # the game. Neither the host trace nor the held keys advance.
        if len(trace) == PAUSE:
            keys.extend((f"{PAUSE} p down\n", f"{PAUSE+1} p down\n",
                         f"{PAUSE+2} p up\n", f"{RESUME} p down\n", f"{RESUME} p up\n"))
            trace.extend([trace[-1]] * (RESUME - PAUSE))
        if buttons == 255 and not trace:
            buttons = 0  # Initial snapshot, before any input.
        elif buttons == 255:
            buttons = 256  # Warm restart via R, never inject game state.
        for bit, key in enumerate(controls):
            if (buttons ^ previous) & (1 << bit):
                event = "down" if buttons & (1 << bit) else "up"
                keys.append(f"{len(trace)} {key} {event}\n")
        if buttons == 256:
            controls = ALTERNATES
        previous = buttons
        trace.append(state)
    if offset != len(data) or len(trace) < 3300:
        raise SystemExit("Incomplete Asteroids host trace")
    return trace, "".join(keys)


def patterns(atlas):
    images = {}
    for key, pixels in atlas.items():
        size = 16 if len(pixels) == 256 else 32
        grayscale = bytes(17 * index for index in pixels)
        picture = Image.frombytes("L", (size, size), grayscale)
        images[key] = picture, picture.point(lambda value: 255 if value else 0)
    return images


def frame(snapshot, images):
    """Place raw patterns from host coordinates without reading any guest RAM."""
    state, xs, ys, kinds, scores, names, pieces, dx, dy = snapshot
    status, tick, credits = state[21], state[8], state[6]
    sprites = []

    def put(name, index, x, y):
        sprites.append((images[name, index], x, y))

    def digits(score, x, y):
        for i, digit in enumerate(f"{score:04x}0"):
            put("digit", int(digit), x + 8*i, y)

    def notice(index, x, y):
        for i in range(3):
            put("notice", index + i, x + 30*i, y)

    def initials(row, x, y):
        for i, code in enumerate(names[3*row:3*row+3]):
            if code and not (status == 3 and state[28] == i and tick & 16):
                put("letter", code - 1, x + 8*i, y)

    if status in (0, 1, 5):
        for slot, kind in enumerate(kinds):
            if not kind:
                continue
            if slot == 27 and pieces:
                x = word(xs, 2*slot) * 5 // 128
                y = 239 - word(ys, 2*slot) * 5 // 128
                for i in reversed(range(pieces)):
                    u, v = (struct.unpack_from("b", axis, 2*i+1)[0] for axis in (dx, dy))
                    put("shard", i, x + u*5//16, y - v*5//16)
                continue
            if kind >= 128 and slot != 27:
                key = "blast", (kind - 160) // 4
            elif slot < 27:
                key = "rock", kind
            elif slot == 27:
                key = "thrust" if tick & state[9] & 4 else "ship", state[10]
            elif slot == 28:
                key = "saucer", kind - 1
            else:
                key = "shot", 0
            x = word(xs, 2*slot) * 320 // 8192
            y = 239 - word(ys, 2*slot) * 240 // 6144
            put(*key, x, y)
    if status in (3, 4):
        notice(9, 132, 34)
    if status != 4:
        digits(word(state, 2), 31, 13)
    if state[31] == 2 and status < 4:
        put("letter", 15, 10, 13)
        put("digit", state[35] + 1, 18, 13)
    if state[38]:
        put("notice", 4, 143, 48)
        put("notice", 5, 173, 48)
        put("digit", state[35] + 1, 185, 52)
    if status == 0:
        for i in range(min(11, state[7])):
            put("life", 0, 50 + 6*i, 26)
    elif status in (1, 2):
        notice(0, 138, 39)
    elif status == 3:
        initials(state[27], 152, 93)
        for j, line in enumerate(("LEFT RIGHT", "H TO ENTER")):
            for i, char in enumerate(line):
                if char != " ":
                    put("letter", ord(char) - ord("A"), 124 + 8*i, 140 + 20*j)
    elif status == 4:
        page = tick >> 7 if word(scores, 10) else 0
        if word(scores, 10):
            put("digit", page + 1, 223, 38)
        for i in range(5):
            row = 5*page + i
            score = word(scores, 2*row)
            if not score:
                break
            digits(score, 115, 59 + 26*i)
            initials(row, 185, 55 + 26*i)
    if status in (4, 5):
        put("digit", 1, 113, 208)
        put("notice", 3, 142, 204)
        put("digit", 1, 166, 208)
        put("notice", 4, 194, 204)
        if credits and not tick & 32:
            notice(6, 137, 18)

    assert len(sprites) <= 64
    screen = Image.new("L", (320, 240))
    for (image, mask), x, y in reversed(sprites):
        screen.paste(image, (x - image.width // 2, y - image.height // 2), mask)
    return screen.resize((640, 480), Image.Resampling.NEAREST).convert("RGB")


def check_heartbeat(pcm, trace):
    # After both players finish, start a one-player game. Its first two
    # four-tick gates (byte 22) are clear of shots, thrust and saucers.
    start = next((i for i in range(1, len(trace))
                  if trace[i-1][0][31] == 2 and trace[i][0][31] == 1), len(trace))
    beats = [i for i in range(start, len(trace)) if trace[i][0][22] == 4]
    if len(beats) < 2:
        raise SystemExit("Missing the two heartbeat gates after paid restart")
    for tick, hz in zip(beats, (81.95, 87.73)):
        pcm.setpos(tick * 800)
        samples = struct.unpack("<6400h", pcm.readframes(4 * 800))[::2]
        # A 15-bit periodic PSG pulse gives one rising edge per cycle.
        edges = [i for i in range(1, len(samples)) if samples[i-1] <= 0 < samples[i]]
        if len(edges) < 5:
            raise SystemExit(f"Incomplete {hz} Hz heartbeat at K2 refresh {tick}")
        for a, b in zip(edges, edges[1:]):
            actual = 48000 / (b - a)
            if abs(actual - hz) > 0.3:
                raise SystemExit(f"K2 heartbeat at refresh {tick} was {actual:.2f} Hz, expected {hz} Hz")


def check_enemy_fire(pcm, trace):
    # A successful launch starts at 18 and immediately decrements on
    # that fourth tick. Check the falling tone against the independently
    # selected launch ticks, allowing for other simultaneous voices.
    starts = [i for i, (state, _, _, kinds, *_) in enumerate(trace)
              if state[21] == 0 and state[23] == 10 and not state[8] & 3
              and 17 in kinds[29:31]]
    if len(starts) < 6:
        raise ValueError("Missing saucer fire in the wave replay")
    for t, minimum in ((0, 2000), (4, 1500), (8, 950), (12, 500)):
        step = tau * (830 - 570 * (t + .5) / 16) / 48000
        levels = []
        for tick in starts[:6]:
            pcm.setpos((tick + t) * 800)
            samples = struct.unpack("<1600h", pcm.readframes(800))[::2]
            a = sum(v * cos(i * step) for i, v in enumerate(samples))
            b = sum(v * sin(i * step) for i, v in enumerate(samples))
            levels.append(hypot(a, b) / 400)
        if sorted(levels)[2] < minimum:
            raise ValueError(f"Missing saucer sweep at tick {t} of six shots, levels {levels}")
    print("Six enemy shots matched the expected falling sweep during the wave replay.")


def verify(chip, atlas, build, emu, pgz, cc):
    trace, keys = replay(chip, build, cc)
    script = build / "play.keys"
    script.write_text(keys)
    wav = build / "play.wav"
    images = patterns(atlas)
    command = [emu, pgz, "--keys", script, "--frames", str(len(trace)),
               "--rgb-frames", "--wav", wav]
    saved = set()
    breakup = set()
    with subprocess.Popen(command, stdout=subprocess.PIPE) as guest:
        for number, snapshot in enumerate(trace):
            rgb = guest.stdout.read(640 * 480 * 3)
            expected = frame(snapshot, images)
            if len(rgb) != 640 * 480 * 3:
                raise SystemExit(f"Short K2 video stream at refresh {number}")
            if rgb != expected.tobytes():
                actual = Image.frombytes("RGB", expected.size, rgb)
                actual.save(build / "actual.png")
                expected.save(build / "expected.png")
                diff = ImageChops.difference(expected, actual)
                diff.save(build / "diff.png")
                raise SystemExit(f"K2 refresh {number} differs at {diff.getbbox()} in {build}")
            status = snapshot[0][21]
            count = snapshot[6]
            if count and count not in breakup:
                expected.save(build / f"pieces-{count}.png")
                breakup.add(count)
            if status not in saved or number in (32, 76, 120, 500, 1900, len(trace)-1):
                expected.save(build / f"play-{number}.png")
                saved.add(status)
        if guest.stdout.read(1) or guest.wait():
            raise SystemExit("Unexpected end of K2 video stream")
    assert breakup == set(range(1, 7))
    print(f"All {len(trace):,} K2 frames match the host game trace.")
    with wave.open(str(wav)) as pcm:
        if (pcm.getnchannels(), pcm.getsampwidth(), pcm.getframerate(),
                pcm.getnframes()) != (2, 2, 48000, 800 * len(trace)):
            raise SystemExit("Incorrect K2 audio format or duration")
        if any(pcm.readframes(222 * 800)) or not any(pcm.readframes(800 * (PAUSE - 222))):
            raise SystemExit("Expected silence through PLAYER 1 and audible thrust and fire")
        # The emulator's AC coupling leaves a short exponential tail.
        # Check exact silence in the latter half of the pause.
        midpoint = (PAUSE + RESUME) // 2
        pcm.setpos(midpoint * 800)
        if any(pcm.readframes((RESUME - midpoint) * 800)) or not any(pcm.readframes(1600)):
            raise SystemExit("Expected silence during pause and sound after resume")
        check_heartbeat(pcm, trace)
        check_enemy_fire(pcm, trace)
        pcm.setpos((len(trace) - 768) * 800)
        if any(pcm.readframes(768 * 800)):
            raise SystemExit("Expected silent attract mode")
    print("K2 sound starts on input, mutes during pause, resumes and falls silent in attract.")
    print("Both heartbeat notes matched their expected 81.95 and 87.73 Hz pitches.")
