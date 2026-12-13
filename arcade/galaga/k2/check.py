"""Compare the actual rotated K2 scanout against independent desktop captures."""
from pathlib import Path
import subprocess

from PIL import Image, ImageChops

from clear import replay
from reference import frames


HERE = Path(__file__).resolve().parent
# The first refresh initializes VICKY and resets the game. A line-zero
# event then starts each game tick, including the first poll of the keys.
BOOT = 1


def shift_keys(keys):
    lines = []
    for line in keys.splitlines():
        fields = line.partition("#")[0].split()
        if fields:
            frame, key, state = fields
            lines.append(f"{int(frame) + BOOT} {key} {state}\n")
    return "".join(lines)


def compare(data, build, emu, pgz, name, keys, count, save):
    """Stop on the first wrong pixel. Only keep a handful of PNG checkpoints."""
    script = build / f"{name}.keys"
    script.write_text(shift_keys(keys))
    command = [emu, pgz, "--rotate", "right", "--keys", script,
               "--frames", str(count + BOOT), "--rgb-frames"]
    wanted = Image.new("RGB", (480, 640))
    size = wanted.width * wanted.height * 3
    with subprocess.Popen(command, stdout=subprocess.PIPE) as guest:
        if len(guest.stdout.read(BOOT * size)) != BOOT * size:
            raise SystemExit("No complete startup frame from k2emu")
        for tick, pixels in enumerate(frames(data, keys, count, build), 1):
            rgb = guest.stdout.read(size)
            if len(rgb) != size:
                raise SystemExit(f"Short K2 frame at {name} tick {tick}")
            # Check every dot including the magnification and all four margins.
            upright = Image.frombytes("RGB", (224, 288), pixels)
            wanted.paste(upright.resize((448, 576), Image.Resampling.NEAREST), (16, 32))
            different = rgb != wanted.tobytes()
            if different or tick in save:
                actual = Image.frombytes("RGB", wanted.size, rgb)
                screen = build / f"{name}-{tick}.png"
                actual.save(screen)
                if different:
                    diff = ImageChops.difference(wanted, actual)
                    wanted.save(screen.with_suffix(".expected.png"))
                    diff.save(screen.with_suffix(".diff.png"))
                    raise SystemExit(f"{name} tick {tick} differs at {diff.getbbox()} in {screen}")
        if tick != count or guest.stdout.read(1) or guest.wait():
            raise SystemExit(f"Unexpected end of {name} stream")
    print(f"{name}: all {count} K2 screens match the desktop", flush=True)


def verify(data, build, emu, pgz):
    compare(data, build, emu, pgz, "cold", "", 330, {1, 194, 330})
    compare(data, build, emu, pgz, "play", (HERE / "play.keys").read_text(), 1800,
            {2, 4, 353, 462, 497, 501, 516, 586, 760, 906, 1345, 1602})
    compare(data, build, emu, pgz, "restart",
            "0 5 down\n0 5 up\n0 5 down\n0 5 up\n0 2 down\n1 2 up\n"
            "480 R down\n481 R up\n484 5 down\n485 5 up\n487 1 down\n488 1 up\n",
            950, {3, 453, 481, 950})
    keys, count = replay(data, build)
    compare(data, build, emu, pgz, "clear", keys, count, {1800, 2500, count})
