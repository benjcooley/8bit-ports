"""Replay a K2 key script through the unmodified desktop preview."""
from pathlib import Path
import shlex
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
FRAME_BYTES = 224 * 288 * 3
SDL_NAMES = {"enter": "Return", "leftshift": "Left Shift", "rightshift": "Right Shift",
             "leftctrl": "Left Ctrl", "rightctrl": "Right Ctrl"}


def commands(keys, count, ticks=()):
    """Apply frame-zero events before tick 1. Save after requested ticks."""
    events = {}
    previous = 0
    for number, line in enumerate(keys.splitlines(), 1):
        fields = line.partition("#")[0].split()
        if not fields:
            continue
        if len(fields) != 3 or not fields[0].isdecimal() or fields[2] not in ("up", "down"):
            raise ValueError(f"Invalid key event on line {number}")
        frame, key, state = fields
        frame = int(frame)
        if frame < previous:
            raise ValueError(f"Out-of-order key event on line {number}")
        previous = frame
        key = SDL_NAMES.get(key.lower(), key)
        events.setdefault(frame, []).append(("+" if state == "down" else "-") + key)
    for frame in range(count):
        for event in events.get(frame, ()):
            yield (event + "\n").encode("ascii")
        yield b"tick\n"
        if frame + 1 in ticks:
            yield b"save\n"


def executable(build, cc):
    build = Path(build)
    build.mkdir(parents=True, exist_ok=True)
    exe = build / "galaga-reference"
    flags = subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True)
    subprocess.run([cc, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / "reference.c",
                    "-o", exe, *shlex.split(flags)], check=True)
    return exe


def _stream(data, keys, ticks, build, cc):
    exe = executable(build, cc)
    # A long key script can fill the stdin pipe while the renderer is blocked
    # on its first output frame. Spool only the commands and assets to disk.
    with tempfile.TemporaryFile(dir=build) as inputs:
        inputs.write(data)
        inputs.writelines(commands(keys, ticks[-1], ticks))
        inputs.seek(0)
        with subprocess.Popen([exe], stdin=inputs, stdout=subprocess.PIPE) as proc:
            for tick in ticks:
                raw = proc.stdout.read(FRAME_BYTES)
                if len(raw) != FRAME_BYTES:
                    raise ValueError(f"Incomplete desktop frame at tick {tick} ({len(raw)} bytes)")
                yield tick, raw
            if proc.stdout.read(1):
                raise ValueError("Extra desktop capture data")
            if proc.wait():
                raise subprocess.CalledProcessError(proc.returncode, proc.args)


def frames(data, keys, count, build, cc="cc"):
    """Stream one 224×288 RGB24 frame per completed tick, starting at tick 1."""
    if not isinstance(count, int) or count < 1:
        raise ValueError("Frame count must be a positive integer")
    for _, raw in _stream(data, keys, range(1, count + 1), build, cc):
        yield raw


def captures(data, keys, ticks, build, cc="cc"):
    """Return packed 224×288 RGB24 bytes for selected completed ticks."""
    ticks = sorted(set(ticks))
    if not ticks or any(not isinstance(t, int) or t < 1 for t in ticks):
        raise ValueError("Capture ticks must be positive integers")
    return dict(_stream(data, keys, ticks, build, cc))
