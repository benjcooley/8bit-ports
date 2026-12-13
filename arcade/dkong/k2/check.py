"""Compare K2 RGB frames with the independent upright desktop renderer."""
from array import array
from operator import mul
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile
import wave

from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
BOOT = 1


def reference(build):
    exe = build / 'desktop'
    flags = subprocess.check_output(['sdl2-config', '--cflags', '--libs'], text=True)
    subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I', ROOT / 'compiler/include', HERE / 'reference.c',
                    '-o', exe, *shlex.split(flags)], check=True)
    return exe


def compare(chips, build, emu, pgz, name, keys, count, save):
    events = {}
    script = build / f'{name}.keys'
    shifted = []
    for line in keys.splitlines():
        frame, key, state = line.split()
        frame = int(frame)
        shifted.append(f'{frame + BOOT} {key} {state}\n')
        code = 'Return' if key == 'Enter' else key
        events.setdefault(frame, []).append(('+' if state == 'down' else '-') + code)
    script.write_text(''.join(shifted))
    pcm = build / f'{name}.pcm'
    wav = build / f'{name}.wav'
    command = [emu, pgz, '--rotate', 'right', '--keys', script, '--wav', wav,
               '--frames', str(count + BOOT), '--rgb-frames']
    wanted = Image.new('RGB', (480, 640))
    size = 480 * 640 * 3
    with tempfile.TemporaryFile(dir=build) as commands:
        commands.write(chips)
        for frame in range(count):
            for event in events.get(frame, []):
                commands.write((event + '\n').encode())
            commands.write(b'tick\n')
        commands.seek(0)
        with subprocess.Popen([reference(build), pcm], stdin=commands, stdout=subprocess.PIPE) as host, \
                subprocess.Popen(command, stdout=subprocess.PIPE) as guest:
            if len(guest.stdout.read(BOOT * size)) != BOOT * size:
                raise SystemExit('Incomplete K2 boot')
            for tick in range(1, count + 1):
                frame = host.stdout.read(224 * 256 * 3)
                rgb = guest.stdout.read(size)
                upright = Image.frombytes('RGB', (224, 256), frame)
                wanted.paste(upright.resize((448, 512), Image.Resampling.NEAREST), (16, 64))
                different = rgb != wanted.tobytes()
                if different or tick in save:
                    actual = Image.frombytes('RGB', wanted.size, rgb)
                    screen = build / f'{name}-{tick}.png'
                    actual.save(screen)
                    if different:
                        diff = ImageChops.difference(wanted, actual)
                        wanted.save(screen.with_suffix('.expected.png'))
                        diff.save(screen.with_suffix('.diff.png'))
                        raise SystemExit(f'{name} tick {tick} differs at {diff.getbbox()} in {screen}')
            if host.stdout.read(1) or guest.stdout.read(1) or host.wait() or guest.wait():
                raise SystemExit('Unexpected end of replay stream')
    print(f'{name}: {count} K2 frames matched desktop RGB', flush=True)


PLAY = """5 5 down
7 5 up
23 1 down
28 1 up
1109 Right down
1164 Space down
1167 Space up
1219 Right up"""


# Let the attract sequence run, insert two credits with alternate coin
# bindings, play through the handoff and warm reset into a one-player start.
DEMO = """3030 5 down
3031 5 up
3034 C down
3035 C up
3047 2 down
3048 2 up
8410 R down
8411 R up
8420 C down
8421 C up
8430 Enter down
8431 Enter up"""


def check_audio(build):
    """Check the captured DAC output against the desktop at five cue boundaries."""
    host = array('h')
    host.frombytes((build / 'play.pcm').read_bytes())
    stereo = array('h')
    with wave.open(str(build / 'play.wav')) as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (48000, 2, 2):
            raise ValueError('Unexpected K2 recording format')
        stereo.frombytes(wav.readframes(wav.getnframes()))
    if sys.byteorder != 'little':
        stereo.byteswap()
    guest = stereo[::2]
    if len(guest) != len(host) + BOOT * 800:
        raise ValueError('Audio and video clocks disagree')

    # One silent boot refresh. A cue can start partway into the next
    # refresh depending on dispatch time. Compare every eighth sample
    # across 25 frames and allow up to half a frame of onset skew.
    for start, minimum in ((0, .90), (125, .95), (650, .90), (825, .95), (1175, .75)):
        lo, hi = start * 800, (start + 25) * 800
        target = host[lo:hi:8]
        offset = BOOT * 800

        def dot(a, b):
            return sum(map(mul, a, b))

        def correlation(delay):
            actual = guest[lo+delay:hi+delay:8]
            return dot(actual, target) / max(1, (power * dot(actual, actual)) ** .5)

        power = dot(target, target)
        best = max(correlation(offset + shift) for shift in range(401))
        if best < minimum:
            raise ValueError(f'K2 audio diverged at tick {start} (correlation {best:.3f})')
        print(f'Audio from tick {start} matched with correlation {best:.3f}')


def verify(chips, build, emu, pgz):
    compare(chips, build, emu, pgz, 'play', PLAY, 1420, {1, 10, 120, 450, 900, 1100, 1188})
    check_audio(build)
    compare(chips, build, emu, pgz, 'demo', DEMO, 8650,
            {300, 1630, 3000, 3040, 3080, 4500, 6200, 8100, 8412, 8620})
