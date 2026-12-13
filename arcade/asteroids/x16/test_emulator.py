#!/usr/bin/env python3
"""Boot the standalone PRG in a private, headless copy of enhanced x16emu.

Requires Pillow and an emulator with -mcp and -wav. The full run uses the
debugger only to observe RAM. Inputs go through the emulated keyboard.
"""
import argparse
import array
from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import wave

from PIL import Image

ROOT = Path(__file__).resolve().parents[4]
SHIP = 27
CENTER = (0x1060, 0x0c60)
# x16emu VGA scan, including blanking. The CPU and VERA run at 8 and 25 MHz.
CLOCKS_PER_FRAME = 800 * 525 * 8 // 25


def wait_for(description, read, matches, seconds=4):
    deadline = time.monotonic() + seconds
    while True:
        value = read()
        if matches(value):
            return value
        if time.monotonic() >= deadline:
            raise AssertionError(f"Timed out waiting for {description}, last read {value!r}")
        time.sleep(.02)


class Machine:
    def __init__(self, out, port, labels):
        self.out = out
        self.url = f"http://127.0.0.1:{port}"
        self.symbols = {}
        if labels:
            for line in labels.read_text().splitlines():
                if line.startswith("al "):
                    _, address, name = line.split()
                    self.symbols[name.lstrip(".")] = int(address, 16)

    def request(self, path, **fields):
        payload = None if path == "/status" else json.dumps(fields).encode()
        request = urllib.request.Request(self.url + path, payload,
                                         {"Content-Type": "application/json"})
        with urllib.request.urlopen(request, timeout=4) as response:
            result = json.load(response)
        if result.get("status") == "error":
            raise RuntimeError(result)
        return result

    def read(self, symbol, length=1, offset=0):
        address = self.symbols[symbol] + offset
        try:
            return self.request("/debug/read_memory", address=address, length=length)["data"]
        except urllib.error.HTTPError as error:
            if error.code != 404:
                raise
            raise RuntimeError("This emulator lacks /debug/read_memory. Install the enhanced "
                               "build or use --display-only for a limited test.") from error

    def word(self, symbol, offset=0):
        return int.from_bytes(self.read(symbol, 2, offset), "little")

    def state(self):
        # Packed asteroid state exported by cc8b, from credits to confirm_history.
        fields = ("credits", "lives", "tick", "previous", "angle", "vx_fraction",
                  "vy_fraction", "respawn", "warp", "rocks", "wave_size",
                  "intermission", "beat_period", "beat_timer", "beat_latch", "status", "beat_gate",
                  "saucer_timer", "saucer_interval", "saucer_threshold", "saucer_quiet",
                  "rank", "letter", "front_clock", "confirm_history")
        return dict(zip(fields, self.read("asteroid", len(fields), 6)))

    def coordinates(self):
        return self.word("position_x", 2 * SHIP), self.word("position_y", 2 * SHIP)

    def keys(self, text):
        self.request("/keyboard", text=text, typing_rate_ms=100)

    def snapshot(self, name):
        snap = self.request("/snapshot")
        relative = Path(snap["path"]).relative_to("screenshot")
        source = self.out / "runtime/resources/screenshots" / relative
        target = self.out / (name + ".png")
        shutil.copyfile(source, target)
        with Image.open(target) as image:
            picture = image.convert("RGB")
        # x16emu overlays its flashing 8x4 activity LED after scanout. Exclude
        # those 32 pixels from comparisons and keep the saved PNG untouched.
        picture.paste((0, 0, 0), (632, 0, 640, 4))
        return picture, snap.get("data", {}).get("cpu", {}).get("clock_ticks")


@contextmanager
def boot(out, executable, rom, prg, labels, *, warp=False):
    # SDL_GetBasePath determines where the emulator writes logs and captures.
    # HostFS should see only the release file, never any build inputs.
    runtime = out / "runtime"
    (runtime / "logs").mkdir(parents=True)
    disk = out / "release"
    disk.mkdir()
    binary = shutil.copy2(executable, runtime / "x16emu")
    program = shutil.copy2(prg, disk / prg.name)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    machine = Machine(out, port, labels)
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy",
               SDL_RENDER_DRIVER="software")
    command = [binary, "-rom", rom, "-fsroot", disk, "-startin", disk, "-prg", program,
               "-run", "-joy1", "-mcp", str(port)]
    command += ["-warp", "-sound", "none"] if warp else ["-wav", out / "raw.wav"]
    with (out / "emulator.log").open("wb") as log:
        child = subprocess.Popen(command, cwd=runtime, env=env, stdout=log, stderr=log)

    def ready():
        if child.poll() is not None:
            raise RuntimeError(f"Emulator exited during startup, see {out / 'emulator.log'}")
        try:
            return machine.request("/status")["status"]
        except urllib.error.URLError:
            return None

    try:
        wait_for("x16emu startup", ready, lambda s: s == "running", 10)
        yield machine
    finally:
        if child.poll() is None:
            try:
                machine.request("/shutdown")
                child.wait(timeout=3)
            except (OSError, subprocess.TimeoutExpired):
                child.kill()
                child.wait()


def check_picture(image, *, attract=False):
    assert image.size == (640, 480), image.size
    colors = image.getcolors()
    assert colors and all(r == g == b for _, (r, g, b) in colors), colors
    lit = sum(count for count, rgb in colors if rgb[0] > 0)
    assert 500 < lit < 20000 and max(rgb[0] for _, rgb in colors) >= 200, colors
    if attract:
        assert image.crop((220, 392, 422, 430)).getbbox(), "Price line missing"
    else:
        assert image.crop((296, 216, 344, 264)).getbbox(), "Center ship missing"
    return lit


def check_pixels(build, screenshot, tick):
    """Replay the opening without inputs. Compare x16emu's scanout to the
    65C02/VRAM model, including clipping, flips, shading and slot priority.
    """
    from test_prg import Machine as Board, word

    board = Board(build)
    for _ in range(tick):
        board.frame()
    records = board.read("sprite_list", 472)
    expected = bytearray(640 * 480)
    for slot in reversed(range(59)):
        item = records[slot*8:slot*8+8]
        if not item[6] & 12:
            continue
        start = word(item, 0) * 32
        width, height = 8 << (item[7] >> 4 & 3), 8 << (item[7] >> 6)
        for y in range(height):
            row = (word(item, 4) + y) % 1024
            if row >= 480:
                continue
            v = height-1-y if item[6] & 2 else y
            for x in range(width):
                col = (word(item, 2) + x) % 1024
                if col >= 640:
                    continue
                u = width-1-x if item[6] & 1 else x
                packed = board.vram[start + (v*width + u)//2]
                level = (packed if u & 1 else packed >> 4) & 15
                if level:
                    expected[row*640+col] = level*17
    with Image.open(screenshot) as original:
        actual = original.convert("RGB").getchannel("R").tobytes()
    # Ignore the emulator's activity indicator, just as in snapshot().
    for i, level in enumerate(expected):
        if i >= 640*4 or i % 640 < 632:
            assert actual[i] == level, (i % 640, i // 640, level, actual[i])
    return len(expected) - 32


def cold(state):
    return (state["status"] == 5 and not state["credits"] and not state["lives"]
            and state["rocks"] == 4 and state["tick"] >= 2)


def paid_start(machine):
    machine.keys("5")
    wait_for("validated credit", machine.state, lambda s: s["credits"] == 1)
    machine.keys("1")
    wait_for("PLAYER 1", machine.state,
             lambda s: s["status"] == 0 and s["lives"] == 3 and not s["rocks"])
    wait_for("first wave", machine.state, lambda s: s["lives"] == 3 and
             s["rocks"] == s["wave_size"] == 4 and not s["credits"], 8)


def exercise(machine):
    def paused():
        return machine.read("ast_paused")[0]

    # The board must already be running before the first input event.
    opening = wait_for("silent attract field", machine.state, cold, 10)
    assert not paused()
    wait_for("motion without input", machine.state,
             lambda s: (s["tick"] - opening["tick"]) % 256 >= 12)
    machine.keys("p")
    wait_for("pause", paused, bool)
    time.sleep(.1)  # Let VERA scan out the final frame before comparing.
    before = machine.state()
    still, _ = machine.snapshot("paused")
    lit = check_picture(still, attract=True)
    assert machine.read("kind", 1, SHIP) == [0]
    time.sleep(.25)
    assert machine.state() == before
    assert machine.snapshot("paused-again")[0] == still, "Video changed during pause"

    machine.keys("p")
    wait_for("resume", paused, lambda flag: flag == 0)
    paid_start(machine)
    assert machine.coordinates() == CENTER
    time.sleep(.15)
    machine.keys("`LEFT``UP``SPACE`")
    wait_for("shot", lambda: machine.read("kind", 4, SHIP + 4), any)
    moving = machine.state()
    assert moving["angle"] != 0, moving
    wait_for("thrust", machine.coordinates, lambda xy: xy != CENTER)
    time.sleep(.15)
    assert machine.snapshot("playing")[0] != still
    machine.keys("5")
    wait_for("in-game credit", machine.state, lambda s: s["credits"] == 1)
    machine.keys("h")
    warp = wait_for("credit and hyperspace", machine.state,
                    lambda s: s["credits"] == 1 and s["warp"] != 0)
    time.sleep(.15)
    machine.keys("r")
    wait_for("reset to attract", machine.state, cold)
    paid_start(machine)
    assert machine.coordinates() == CENTER and machine.read("kind", 5, SHIP) == [1, 0, 0, 0, 0]
    return {"first_tick": opening["tick"], "paused": before, "playing": moving,
            "hyperspace": warp, "lit_pixels": lit}


def cadence(machine):
    # Bracket the snapshots with counter reads because real scanout and
    # CPU execution continue while the emulator encodes each PNG.
    def sample(name):
        low = machine.word("ast_frames")
        image, cycles = machine.snapshot(name)
        high = machine.word("ast_frames")
        return low, high, cycles, image

    first = sample("restart")
    # Three clean beats after a restart, including both pitches and a return.
    wait_for("174 frames", lambda: machine.word("ast_frames"), lambda n: n >= first[1] + 174, 7)
    last = sample("coasting")
    assert last[3] != first[3], "Rocks did not move"
    elapsed = last[2] - first[2]
    expected = elapsed / CLOCKS_PER_FRAME
    assert last[0] - first[1] - 1 <= expected <= last[1] - first[0] + 1, (first, last)
    overruns = machine.word("ast_overruns")
    assert overruns == 0, overruns
    return {"frames": last[1], "overruns": overruns, "clock_delta": elapsed,
            "expected_frame_delta": round(expected, 2),
            "frame_delta_bounds": [last[0] - first[1], last[1] - first[0]]}


def game_over(machine):
    """Let three ships collide naturally. No shortcuts or writes to game RAM."""
    wait_for("cold boot", machine.state, cold, 10)
    paid_start(machine)
    for lives in (3, 2, 1, 0):
        wait_for(f"{lives} ships", machine.state, lambda s: s["lives"] == lives, 90)
    wait_for("final explosion", machine.state, lambda s: s["status"] == 1)
    machine.snapshot("explosion")
    final = wait_for("initials", machine.state, lambda s: s["status"] == 3, 10)
    assert final["respawn"] == 0x10 and final["credits"] == final["lives"] == final["rank"] == 0
    # GAME OVER waits for friendly shots. The saucer and its shots
    # survive on the silent field behind the score editor.
    assert machine.read("kind", 1, SHIP) == [0]
    assert machine.read("kind", 4, SHIP + 4) == [0]*4
    score = machine.word("asteroid", 2)
    assert f"{score:04X}".isdecimal() and score > 0, score
    assert machine.word("high_scores") == score
    assert machine.read("initials", 3) == [1, 0, 0]

    # Let the actual initials timeout expire. No edits to the idle clock.
    time.sleep(.1)
    editor, _ = machine.snapshot("initials")
    assert editor.crop((200, 260, 440, 360)).getbbox(), "Missing entry controls"
    machine.keys("1")  # A start with no credit must leave the table intact.
    wait_for("high scores", machine.state, lambda s: s["status"] == 4, 90)
    time.sleep(.1)
    scores, _ = machine.snapshot("high-scores")
    assert scores != editor and scores.crop((200, 100, 440, 150)).getbbox()
    wait_for("attract mode", machine.state, lambda s: s["status"] == 5, 30)
    time.sleep(.1)
    moving, _ = machine.snapshot("insert-coin")
    actors = machine.read("position_x", 70), machine.read("position_y", 70)
    time.sleep(.1)
    assert actors != (machine.read("position_x", 70), machine.read("position_y", 70))
    assert moving != scores and moving.crop((200, 404, 440, 455)).getbbox()
    machine.keys("5")
    wait_for("credit", machine.state, lambda s: s["credits"] == 1 and s["status"] in (4, 5))
    assert machine.word("asteroid", 2) == score
    machine.keys("1")
    wait_for("next game", machine.state, lambda s: s["lives"] == 3 and
             s["credits"] == s["status"] == 0 and s["rocks"] == s["wave_size"] == 4)
    # In warp mode VERA can still be showing the PLAYER 1 banner
    # after the game has spawned the ship. Wait for visible scanout.
    image = wait_for("next game scanout", lambda: machine.snapshot("next-game")[0],
                     lambda frame: frame.crop((296, 216, 344, 264)).getbbox())
    check_picture(image)
    assert machine.coordinates() == CENTER
    assert machine.word("asteroid", 2) == 0 and machine.read("kind", 1, SHIP) == [1]
    assert machine.word("high_scores") == score
    assert machine.word("ast_overruns") == 0
    return {"final_score": f"{score:04X}0", "initials": final, "frames": machine.word("ast_frames")}


def audio(out, start, end):
    # /shutdown may leave RIFF size fields unpatched. Save only the emulator's
    # gameplay interval as a valid WAV, excluding the BASIC startup chime.
    raw = (out / "raw.wav").read_bytes()
    assert raw[8:12] == b"WAVE" and raw[36:40] == b"data"
    assert raw[20:24] == b"\x01\x00\x02\x00" and raw[34:36] == b"\x10\0"
    pcm = raw[start:end]
    samples = array.array("h", pcm)
    if sys.byteorder != "little":
        samples.byteswap()
    peak = max(map(abs, samples), default=0)
    assert peak > 100 and sum(value != 0 for value in samples) > 1000, peak
    with wave.open(str(out / "game.wav"), "wb") as wav:
        wav.setnchannels(2)
        wav.setsampwidth(2)
        wav.setframerate(int.from_bytes(raw[24:28], "little"))
        wav.writeframes(pcm)
    return peak


def check_heartbeat(path):
    """Measure the audio reaching the emulator's mixer after restart."""
    with wave.open(str(path), "rb") as wav:
        rate = wav.getframerate()
        stereo = array.array("h", wav.readframes(wav.getnframes()))
    if sys.byteorder != "little":
        stereo.byteswap()
    samples = stereo[::2]
    # Exclude audio still being flushed at reset. Short zero crossings
    # within an oscillation do not separate two beats.
    spans = []
    for i in range(rate // 4, len(samples)):
        if abs(samples[i]) < 100:
            continue
        if not spans or i - spans[-1][1] > rate // 100:
            spans.append([i, i])
        spans[-1][1] = i
    assert len(spans) == 3, spans
    # The free-running cabinet clock shortens the gap on 64-tick
    # boundaries. Keyboard timing can place the first pulse either side.
    for a, b, gaps in zip(spans, spans[1:], ((51, 52), (50, 51))):
        spacing = (b[0] - a[0]) / rate
        assert any(abs(spacing - gap * CLOCKS_PER_FRAME / 8_000_000) < .004
                   for gap in gaps), spacing
    notes = []
    for (start, end), expected in zip(spans, (81.62, 87.49, 81.62)):
        note = samples[start:end+1]
        assert .063 < len(note) / rate < .069, len(note) / rate
        # Use interior positive crossings so the attack and release
        # cannot bias the period. The former fade lost most late energy.
        crossings = [i for i in range(rate // 250, len(note) - rate // 250)
                     if note[i-1] <= 0 < note[i]]
        assert len(crossings) >= 4, crossings
        hz = rate * (len(crossings) - 1) / (crossings[-1] - crossings[0])
        assert abs(hz - expected) < .6, hz
        half = len(note) // 2
        power = sum(x*x for x in note[half:]) / sum(x*x for x in note[:half])
        assert .75 < power < 1.25, power
        notes.append(round(hz, 2))
    return notes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emulator", type=Path, default=ROOT / "emulator/x16emu")
    parser.add_argument("--rom", type=Path, default=ROOT / "emulator/rom.bin")
    parser.add_argument("--build", type=Path, default=ROOT / "build/asteroids-x16")
    parser.add_argument("--output", type=Path, default=ROOT / "build/asteroids-x16-verify")
    parser.add_argument("--display-only", action="store_true",
                        help="Legacy MCP, check the moving attract screen without RAM or keyboard access")
    parser.add_argument("--compare-pixels", action="store_true",
                        help="check the paused picture against the py65 replay")
    parser.add_argument("--game-over", action="store_true",
                        help="run a second boot at warp speed through three deaths, coin and start")
    args = parser.parse_args()
    if args.display_only and (args.compare_pixels or args.game_over):
        parser.error("pixel comparisons and game-over checks need full MCP")
    prg = args.build / "ASTEROIDS.PRG"
    labels = None if args.display_only else args.build / "game.lbl"
    report = {"sha256": {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in (args.emulator, args.rom, prg)}}
    args.output.mkdir(parents=True, exist_ok=True)
    out = Path(tempfile.mkdtemp(dir=args.output.resolve()))
    print(f"Evidence in {out}", flush=True)
    with boot(out, args.emulator, args.rom.resolve(), prg, labels) as machine:
        capture = out / "raw.wav"
        if args.display_only:
            time.sleep(2)
            start = capture.stat().st_size
            opening, _ = machine.snapshot("opening")
            report["lit_pixels"] = check_picture(opening, attract=True)
            time.sleep(1.5)
            assert machine.snapshot("coasting")[0] != opening
            report["skipped"] = ["keyboard", "RAM", "VSYNC", "paid-game audio"]
        else:
            report.update(exercise(machine))
            start = capture.stat().st_size
            report.update(cadence(machine))
        end = capture.stat().st_size
        if not args.display_only:
            machine.keys("`ESC`")
            time.sleep(1)
            basic, _ = machine.snapshot("exit")
            blue = sum(count for count, (r, g, b) in basic.getcolors() if b > max(r, g))
            assert blue > 640 * 480 * .9, "Did not return to the blue BASIC screen"
    if not args.display_only:
        report["audio_peak"] = audio(out, start, end)
        report["heartbeat_hz"] = check_heartbeat(out / "game.wav")
    if args.compare_pixels:
        report["pixels_checked"] = check_pixels(args.build, out / "paused.png",
                                                 report["paused"]["tick"])
    if args.game_over:
        # Keep keyboard timing, cadence and WAV capture at normal speed.
        with boot(out / "ending", args.emulator, args.rom.resolve(), prg, labels, warp=True) as machine:
            report["game_over"] = game_over(machine)
    summary = json.dumps(report, indent=2)
    (out / "report.json").write_text(summary + "\n")
    print(summary)


if __name__ == "__main__":
    main()
