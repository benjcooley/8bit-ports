"""Record a top-five finish as a keyboard-only replay."""
import subprocess

from reference import commands, executable


OPENING = "0 5 down\n1 5 up\n1 1 down\n2 1 up\n"
BEFORE_ATTACK = 1350
KEY = {"L": "Left", "R": "Right", "F": "Space", ".": None}


def replay(data, build, cc="cc", turns=False):
    """Replay a qualifying score or a full alternating game from a cold start."""
    # Begin just before the first dive. The controller chooses
    # at most one control per tick, including a neutral tick to release fire.
    opening, first, command = OPENING, BEFORE_ATTACK, b"clear\n"
    if turns:
        opening = "0 5 down\n0 5 up\n1 5 down\n1 5 up\n2 2 down\n2 2 up\n"
        first, command = 3, b"turns\n"
    program = data + b"".join(commands(opening, first)) + command
    route = subprocess.check_output([executable(build, cc)], input=program).decode("ascii")
    events = [opening]
    held = None
    for frame, action in enumerate(route, first):
        key = KEY[action]
        if held == key:
            continue
        if held:
            events.append(f"{frame} {held} up\n")
        if key:
            events.append(f"{frame} {key} down\n")
        held = key
    return "".join(events), first + len(route)
