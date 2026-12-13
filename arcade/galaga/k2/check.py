"""Compare rotated K2 frames to the desktop and check mixed audio during play."""
from pathlib import Path
import subprocess
import wave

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


def check_audio(path, count, name):
    # The replay buys a credit before pressing Start. Check the PCM delivered
    # by the emulator, including the refresh of silence before the first key.
    with wave.open(str(path), "rb") as pcm:
        if (pcm.getnchannels(), pcm.getsampwidth(), pcm.getframerate(),
                pcm.getnframes()) != (2, 2, 48000, (count + BOOT) * 800):
            raise SystemExit("Unexpected K2 audio format or duration")
        if any(pcm.readframes(BOOT * 800)):
            raise SystemExit("Audio before the first input")
        windows = (("credit", 1, 4), ("start", 4, 250), ("shot", 461, 473),
                   ("hit", 497, 510), ("formation", 1400, 1800))
        if name == "clear":
            windows = (("opening beam", 2390, 2450), ("tractor lift", 2540, 2590),
                       ("capture music", 2750, 2800), ("rescue", 4250, 4340),
                       ("first place", 11940, 12010), ("final chord", 12545, 12559))
        for cue, first, end in windows:
            pcm.setpos(first * 800)
            if not any(pcm.readframes((end - first) * 800)):
                raise SystemExit(f"Silent K2 audio during {cue}")
    print(f"K2 {name} audio: silent boot and {len(windows)} audible replay windows", flush=True)


def compare(data, build, emu, pgz, name, keys, count, save):
    """Stop on the first wrong pixel. Only keep a handful of PNG checkpoints."""
    script = build / f"{name}.keys"
    script.write_text(shift_keys(keys))
    command = [emu, pgz, "--rotate", "right", "--keys", script,
               "--frames", str(count + BOOT), "--rgb-frames"]
    if name in ("play", "clear"):
        command.extend(["--wav", build / f"{name}.wav"])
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
    if name in ("play", "clear"):
        check_audio(build / f"{name}.wav", count, name)


def verify_turns(data, build, emu, pgz):
    keys, count = replay(data, build, turns=True)
    compare(data, build, emu, pgz, "turns", keys, count,
            {2944, 3450, 3584, 4682, 5080, 5184, 5440, 5634, 6208, 6576, 7074, count})


def verify(data, build, emu, pgz):
    verify_turns(data, build, emu, pgz)
    # Run a full attract cycle, then buy a game during the next card demo.
    compare(data, build, emu, pgz, "cold",
            "6100 5 down\n6101 5 up\n6104 1 down\n6105 1 up\n", 6650,
            {1, 194, 330, 420, 610, 751, 919, 1150, 1300, 1620, 3124, 3999,
             5290, 5800, 6100, 6101, 6105, 6650})
    compare(data, build, emu, pgz, "play", (HERE / "play.keys").read_text(), 1800,
            {2, 4, 353, 462, 497, 501, 516, 586, 760, 906, 1345, 1602})
    compare(data, build, emu, pgz, "restart",
            "0 5 down\n0 5 up\n0 5 down\n0 5 up\n0 2 down\n1 2 up\n"
            "480 R down\n481 R up\n484 5 down\n485 5 up\n487 1 down\n488 1 up\n",
            950, {3, 453, 481, 950})
    # Let enemy fire hit all three fighters, then play another credit.
    compare(data, build, emu, pgz, "idle",
            "0 5 down\n1 5 up\n1 1 down\n2 1 up\n"
            "3000 5 down\n3001 5 up\n3004 1 down\n3005 1 up\n",
            3550, {1361, 1391, 1430, 1467, 1483, 1499, 1515, 1631, 1819, 2337, 2541, 3001, 3550})
    keys, count = replay(data, build)
    compare(data, build, emu, pgz, "clear", keys, count,
            {1800, 2520, 2580, 2720, 2963, 4219, 4300, 4438, 4470, 5000, 5891, 6112, 8160, 8352, 8534,
             10688, 11456, 11904, 12062, 12559, count})
