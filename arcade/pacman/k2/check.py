"""Run independent desktop and K2 replays from identical keyboard events."""
from pathlib import Path
import re
import subprocess
import tempfile
import wave

import numpy as np
from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
# Active-low arcade connector masks, independent of the K2 scan codes.
DIRECTIONS = {"up": 1, "w": 1, "left": 2, "a": 2, "right": 4, "d": 4, "down": 8, "s": 8}
ONE = [(15, 24, "5"), (48, 60, "1"), (815, 920, "right"), (910, 945, "d"),
       (960, 1110, "w"), (1140, 1150, "i"), (1220, 1300, "left"),
       (1430, 1440, "i"), (1500, 1501, "r")]
TWO = [(15, 24, "5"), (35, 44, "5"), (66, 76, "2")]


def compare(build, emu, pgz, name, events, count, save):
    script = build / f"{name}.keys"
    script.write_text("".join(f"{tick} {key} {action}\n" for tick, key, action in sorted(
        [(start, key, "down") for start, end, key in events] +
        [(end, key, "up") for start, end, key in events])))
    controls = bytearray()
    practice = 0
    for tick in range(1, count + 1):
        first = second = 0xff
        boot = 0
        for start, end, key in events:
            if start <= tick < end:
                if key in DIRECTIONS:
                    first &= ~DIRECTIONS[key]
                    second &= ~DIRECTIONS[key]
                elif key == "5":
                    first &= ~32
                elif key in ("1", "2"):
                    second &= ~(32 * int(key))
                elif key == "i" and start == tick:
                    practice ^= 2
                elif key == "r" and start == tick:
                    boot = 1
        controls.extend((first, second, practice | boot))

    voices = bytearray()
    players = set()
    most_dots = 0
    expected = Image.new("RGB", (480, 640))
    size = 480 * 640 * 3
    command = [emu, pgz, "--rotate", "right", "--frames", str(count + 1), "--keys", script,
               "--rgb-frames", "--wav", build / f"{name}.wav"]
    with tempfile.TemporaryFile(dir=build) as inputs:
        inputs.write(controls)
        inputs.seek(0)
        with subprocess.Popen([build / "reference"], stdin=inputs, stdout=subprocess.PIPE) as host, \
                subprocess.Popen(command, stdout=subprocess.PIPE) as guest:
            if len(guest.stdout.read(size)) != size:
                raise ValueError("Short boot frame")
            for tick in range(1, count + 1):
                status = host.stdout.read(21)
                if len(status) != 21:
                    raise ValueError(f"Desktop failed at {name} tick {tick}")
                if status[2]:
                    players.add(status[1])
                most_dots = max(most_dots, status[5])
                voices.extend(status[6:])
                source = Image.frombytes("RGB", (224, 288), host.stdout.read(224 * 288 * 3))
                expected.paste(source.resize((448, 576), Image.Resampling.NEAREST), (16, 32))
                raw = guest.stdout.read(size)
                if raw != expected.tobytes():
                    screen = Image.frombytes("RGB", expected.size, raw)
                    diff = ImageChops.difference(expected, screen)
                    expected.save(build / f"{name}-expected.png")
                    screen.save(build / f"{name}-actual.png")
                    raise ValueError(f"{name} tick {tick} differs at {diff.getbbox()}")
                if tick in save:
                    expected.save(build / f"{name}-{tick}.png")
            if guest.stdout.read(1) or host.stdout.read(1) or guest.wait() or host.wait():
                raise ValueError("Unexpected end of RGB replay")
    print(f"{name} matched all {count:,} RGB frames, seats {sorted(players)}, dots {most_dots}", flush=True)
    if name == "two" and players != {0, 1}:
        raise ValueError("Missed the player handoff")
    if name == "one" and not most_dots:
        raise ValueError("Missing gameplay")
    return voices


def check_audio(path, raw):
    # Reconstruct the desktop 96 kHz board output at 60 refreshes/s.
    # Compare spectra below 4 kHz because the 10.5 kHz IRQ and the PSG
    # reconstruction filter intentionally change the upper harmonics.
    data = (HERE.parent / "pacman_arcade.c").read_text()
    table = data.split("arcade_sound_wavetable[256] = {")[1].split("}")[0]
    waves = np.array([int(v, 0) - 8 for v in re.findall(r"0x[\da-fA-F]+|\d+", table)]).reshape(8, 32)
    voices = np.frombuffer(raw, dtype="u1").reshape(-1, 3, 5)[:800]
    steps = voices[:, :, :3] @ np.array([1, 256, 65536])
    base = np.vstack([np.zeros(3, dtype=np.int64), (steps * 1600).cumsum(axis=0)[:-1]])
    phase = (steps[:, None, :] * np.arange(1, 1601)[None, :, None] + base[:, None, :]) & 0xfffff
    board = (waves[voices[:, None, :, 4], phase >> 15] * voices[:, None, :, 3]).sum(axis=2)
    with wave.open(str(path)) as pcm:
        if (pcm.getframerate(), pcm.getnchannels(), pcm.getsampwidth()) != (48000, 2, 2):
            raise ValueError("Unexpected K2 audio format")
        samples = np.frombuffer(pcm.readframes(801 * 800), dtype="<i2")[::2]
    measured = samples[800:].reshape(800, 800)
    for start, end in [(15, 45), (48, 180), (180, 300), (306, 371), (372, 800)]:
        spectra = []
        for track in measured, board:
            span = track[start:end].ravel()
            spectrum = np.abs(np.fft.rfft(span - span.mean()))
            spectra.append(spectrum[1:(end - start) * 4000 // 60])
        match = np.corrcoef(*spectra)[0, 1]
        if not match > .75 or measured[start:end].std() < 80:
            raise ValueError(f"Audio mismatch at {start}..{end}, r={match:.3f}")
        print(f"Audio {start}..{end} matched with spectral correlation {match:.3f}")


def verify(build, emu, pgz, cc):
    subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / "reference.c",
                    "-o", build / "reference"], check=True)
    voices = compare(build, emu, pgz, "one", ONE, 1700, {5, 120, 430, 940, 1400, 1580})
    check_audio(build / "one.wav", voices)
    compare(build, emu, pgz, "two", TWO, 3800, {240, 1200, 1850, 3250})
    compare(build, emu, pgz, "attract", [], 4400, {600, 2000, 4000})
