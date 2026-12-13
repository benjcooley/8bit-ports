"""Check every displayed dot of the portrait K2 program against host C."""
from array import array
from pathlib import Path
from math import sqrt
import runpy
import sys
import subprocess
import wave

from PIL import Image, ImageChops

import audio

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def keys(actions):
    # The cold loader takes one refresh for setup before the first input.
    held = 0
    first_reset = actions.index(64) + 1
    controls = ["Left", "Right", "Space", "5", "1", "P", "R"]
    for frame, action in enumerate(actions, 1):
        for bit, name in enumerate(controls):
            mask = 1 << bit
            if not (held ^ action) & mask:
                continue
            # Release aliases with the same key, even on the reset tick.
            if frame <= first_reset:
                name = {"Left": "A", "Right": "D", "1": "Enter"}.get(name, name)
            state = "down" if action & mask else "up"
            yield f"{frame} {name} {state}\n"
            # A quick tap can begin and end in a single poll.
            if name in ("Space", "P", "R", "5") and state == "down":
                yield f"{frame} {name} up\n"
                action ^= mask
        held = action


def check_audio(path, cues):
    with wave.open(str(path), "rb") as stream:
        assert stream.getparams()[:3] == (2, 2, 48000)
        assert stream.getnframes() == (len(cues) + 1) * 800
        data = array("h", stream.readframes(stream.getnframes()))
    if sys.byteorder != "little":
        data.byteswap()
    assert not any(data[:4*1600])
    assert max(map(abs, data[49*1600:57*1600])) < 4  # Pause after the filter settles.
    for bit, name in enumerate(["shots", "steps", "explosions", "hits", "saucers"]):
        count = 0
        for frame, cue in enumerate(cues, 1):
            if cue & (1 << bit):
                start = frame * 1600
                if max(map(abs, data[start:start+3200])) < 128:
                    raise ValueError(f"silent {name} at frame {frame}")
                count += 1
        if not count:
            raise ValueError(f"no {name} in replay")
        print(f"{name} with active audio: {count}", flush=True)


def compare_effect(pcm, start, source):
    # Allow up to one millisecond for game logic and interrupt latency.
    # Compare shape independent of DAC gain. A short square pulse can
    # have the right pitch while still sounding quite unlike a triangle.
    energy = sum(v * v for v in source)
    best = 0
    for delay in range(48):
        begin = start * 800 + delay
        actual = pcm[begin:begin + len(source)]
        scale = sqrt(energy * sum(v * v for v in actual))
        if scale:
            best = max(best, sum(a * b for a, b in zip(actual, source)) / scale)
    if best < 0.90:
        raise ValueError(f"effect at frame {start} correlated only {best:.3f}")
    return best


def check_mixer(build, emu, pgz):
    # A short shot, four unmasked fleet notes, then a reset in mid-shot.
    # Poison both the interrupt's private page and cc8b state before entry.
    script = build / "mixer.keys"
    script.write_text("1 5 down\n1 5 up\n2 1 down\n2 1 up\n20 Space down\n20 Space up\n"
                      "220 Space down\n220 Space up\n222 R down\n222 R up\n")
    segment = runpy.run_path(str(ROOT / "tools/k2/pack.py"))["segment"]
    binary = pgz.read_bytes()
    dirty = build / "dirty.pgz"
    poison = segment(0x18, bytes([0xa5])*0xd8) + segment(0x200, bytes([0x5a])*512)
    dirty.write_bytes(binary[:-6] + poison + binary[-6:])
    before = None
    for target in (pgz, dirty):
        wav, png = build / "mixer.wav", build / "reset.png"
        subprocess.run([emu, target, "--rotate", "right", "--frames", "260",
                        "--keys", script, "--wav", wav, "--png", png], check=True)
        capture = (wav.read_bytes(), png.read_bytes())
        if before is not None and capture != before:
            raise ValueError("dirty RAM changed the audio or reset screen")
        before = capture
    with wave.open(str(wav), "rb") as stream:
        samples = array("h", stream.readframes(stream.getnframes()))
    if sys.byteorder != "little":
        samples.byteswap()
    pcm = samples[::2]
    assert not any(pcm[:1600]) and max(map(abs, pcm[-3200:])) < 4
    effects = list(audio.render(build))
    cases = [(20, 0), (54, 4), (106, 5), (158, 6), (210, 3)]
    scores = [compare_effect(pcm, t, effects[i]) for t, i in cases]
    print(f"Shot and four fleet tones, minimum correlation {min(scores):.3f}. "
          "Poisoned boot and mid-shot reset matched.")


def verify(data, build, emu, pgz):
    check_mixer(build, emu, pgz)
    host = build / "reference"
    subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-I",
                    ROOT / "compiler/include", HERE / "reference.c", "-o", host], check=True)
    route = subprocess.check_output([host, "--controls"], input=data)
    actions, cues = route[::2], route[1::2]
    script = build / "play.keys"
    script.write_text("".join(keys(actions)))
    count = len(actions)
    wav = build / "play.wav"
    command = [emu, pgz, "--rotate", "right", "--frames", str(count+1),
               "--keys", script, "--rgb-frames", "--wav", wav]
    expected = Image.new("RGB", (480, 640))
    size = 480 * 640 * 3
    with subprocess.Popen([host], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as desktop, \
            subprocess.Popen(command, stdout=subprocess.PIPE) as guest:
        desktop.stdin.write(data)
        desktop.stdin.close()
        assert len(guest.stdout.read(size)) == size
        for tick in range(1, count+1):
            image = Image.frombytes("RGB", (224, 256), desktop.stdout.read(224*256*3))
            expected.paste(image.resize((448, 512), Image.Resampling.NEAREST), (16, 64))
            rgb = guest.stdout.read(size)
            if expected.tobytes() != rgb:
                actual = Image.frombytes("RGB", expected.size, rgb)
                delta = ImageChops.difference(expected, actual)
                expected.save(build / "expected.png")
                actual.save(build / "actual.png")
                delta.save(build / "diff.png")
                raise ValueError(f"frame {tick} differs at {delta.getbbox()}")
        assert not desktop.stdout.read(1) and not guest.stdout.read(1)
        assert desktop.wait() == guest.wait() == 0
    print(f"All {count:,} K2 frames matched the desktop", flush=True)
    check_audio(wav, cues)
