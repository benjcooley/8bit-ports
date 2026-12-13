"""Record the two clears and challenge results as a keyboard-only replay."""
import subprocess

from reference import commands, executable


OPENING = "0 5 down\n1 5 up\n1 1 down\n2 1 up\n"
BEFORE_ATTACK = 1350
KEY = {"L": "Left", "R": "Right", "F": "Space", ".": None}


def replay(data, build, cc="cc"):
    """Return (key script, completed tick count), through the results screen."""
    # Begin just before the first dive. The controller chooses
    # at most one control per tick, including a neutral tick to release fire.
    program = data + b"".join(commands(OPENING, BEFORE_ATTACK)) + b"clear\n"
    route = subprocess.check_output([executable(build, cc)], input=program).decode("ascii")
    events = [OPENING]
    held = None
    for frame, action in enumerate(route, BEFORE_ATTACK):
        key = KEY[action]
        if held == key:
            continue
        if held:
            events.append(f"{frame} {held} up\n")
        if key:
            events.append(f"{frame} {key} down\n")
        held = key
    return "".join(events), BEFORE_ATTACK + len(route)
