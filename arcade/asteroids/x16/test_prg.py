"""Boot the packaged PRG under py65. Model the VERA ports and KERNAL input calls."""
import argparse
from functools import lru_cache
from pathlib import Path
import subprocess
import tempfile

from test_input import timed_cpu, SMC_READ, PAD_SCAN, PAD_GET
import fx
import graphics
import run

PSG, PALETTE, ATTR = 0x1f9c0, 0x1fa00, 0x1fc00
FRAME = 8_000_000 // 60
POLL_ALLOWANCE = 12_000  # Additional firmware budget, see test_input_timing.py.


def word(data, address):
    return data[address] | (data[address + 1] << 8)


class LinePort:
    """VERA FX subset. Track the address in pixels, including odd columns."""

    def __init__(self):
        self.enabled = False
        self.addr = bytearray(3)
        self.count = 0

    @staticmethod
    def step(high):
        pixels = {0: 1, 3: 8, 4: 16, 5: 32, 6: 64}[high >> 4]
        assert bool(high & 4) == (pixels == 1)
        return -pixels if high & 8 else pixels

    def write(self, ctrl, address, value, vram):
        if address == 0x9f22 and not ctrl & 1:
            self.minor = self.step(value)
        elif 0x9f20 <= address <= 0x9f22:
            assert ctrl & 1
            self.addr[address - 0x9f20] = value
        elif address == 0x9f29:
            assert ctrl >> 1 == 3
            self.slope = value
        elif address == 0x9f2a:
            assert ctrl >> 1 == 3
            self.slope |= value << 8
            assert self.slope <= 512
            self.phase = 256
            self.major = self.step(self.addr[2])
            self.pixel = word(self.addr, 0)*2 + ((self.addr[2] & 1) << 17) + (self.addr[2] >> 1 & 1)
        else:
            assert address == 0x9f24
            offset = self.pixel // 2
            assert 0 <= offset < 65536
            mask = 15 if self.pixel & 1 else 240
            vram[offset] = (vram[offset] & ~mask) | (value & mask)
            self.pixel += self.major
            self.phase += self.slope
            if self.phase >= 512:
                self.pixel += self.minor
                self.phase -= 512
            self.count += 1


class Machine:
    def __init__(self, directory):
        prg = (directory / "ASTEROIDS.PRG").read_bytes()
        assert prg[:2] == b"\x01\x08" and prg[6:12] == b"\x9e2061\0"
        self.labels = {name.lstrip("."): int(addr, 16) for _, addr, name in
                       (line.split() for line in (directory / "game.lbl").read_text().splitlines())}
        self.ram = bytearray([0xa5]) * 65536
        self.vram = bytearray([0x55]) * 131072
        self.address = 0
        self.line = LinePort()
        self.ram[0x801:0x801 + len(prg) - 2] = prg[2:]
        self.ram[0x9f27] = 0
        self.ram[0xfffc:0xfffe] = b"\xff\xff"
        for address in (SMC_READ, PAD_SCAN, PAD_GET):
            self.ram[address] = 0x60  # RTS after the stub supplies the input.
        cpu = self.cpu = timed_cpu()
        if cpu.cycletime[0xce] == 3:  # DEC abs in py65 1.2.0
            cpu.cycletime = list(cpu.cycletime)
            cpu.cycletime[0xce] = 6
        cpu.memory = self
        cpu.pc = 2061
        assert cpu.pc == self.labels["ast_boot"]
        while cpu.pc != self.labels["ast_ready"]:
            assert cpu.processorCycles < 3_000_000, hex(cpu.pc)
            cpu.step()
        assert cpu.sp == 255 and not self.line.enabled
        assert self.ram[0x9f29:0x9f2d] == bytes([0x41, 128, 128, 0])
        assert not any(self.vram[ATTR:])
        assert self.vram[PALETTE:PALETTE+32] == bytes(v for i in range(16) for v in (17*i, i))
        print(f"PRG booted in {cpu.processorCycles:,} clocks", flush=True)

    def __getitem__(self, address):
        return self.ram[address]

    def __setitem__(self, address, value):
        if address < 0x9f00:
            self.ram[address] = value
        elif address == 0x9f29 and self.ram[0x9f25] >> 1 == 2:
            assert value in (0, 5)
            self.line.enabled = bool(value)
        elif self.line.enabled and address != 0x9f25:
            self.line.write(self.ram[0x9f25], address, value, self.vram)
        elif address == 0x9f23:
            assert self.ram[0x9f25] == 0
            self.vram[self.address] = value
            self.address += {1: 1, 3: 4}[self.ram[0x9f22] >> 4]
            self.address &= 0x1ffff
        elif 0x9f20 <= address <= 0x9f22:
            shift = 8 * (address - 0x9f20)
            self.address = ((self.address & ~(255 << shift)) | (value << shift)) & 0x1ffff
            self.ram[address] = value
        elif address == 0x9f27:
            self.ram[address] &= ~value
        else:
            assert 0x9f25 <= address < 0x9f40, hex(address)
            self.ram[address] = value

    def read(self, label, size):
        start = self.labels[label]
        return self.ram[start:start + size]

    def frame(self, buttons=0, key=0):
        labels, cpu = self.labels, self.cpu
        ready = labels["ast_ready"]
        assert cpu.pc == ready
        previous = self.read("sprite_list", 472)
        # Reconstruct the physical switches, including simultaneous directions.
        pad = sum(mask for i, mask in enumerate((2, 1, 8, 128, 64, 32, 16)) if buttons & (1 << i))
        start = cpu.processorCycles
        self.ram[0x9f27] = 1
        cpu.step()
        while cpu.pc != ready and cpu.pc != 0xffff:
            if cpu.pc == SMC_READ:
                cpu.a, key = key, 0
                cpu.p &= ~cpu.CARRY
            elif cpu.pc == PAD_GET:
                cpu.a, cpu.x, cpu.y = pad ^ 255, 255, 0
            if cpu.processorCycles - start > 500_000:
                raise AssertionError(f"stalled at ${cpu.pc:04x}")
            cpu.step()
        assert cpu.sp == 255 and not self.ram[0x9f27]
        assert self.vram[ATTR:ATTR+472] == previous
        assert not any(self.vram[ATTR+472:])
        return cpu.processorCycles - start


def check_corners():
    straight = [(-8, 0, 0, 0, 7), (0, 0, 8, 0, 7)]
    right = [straight[0], (0, 0, 0, -8, 7)]
    acute = [straight[0], (0, 0, -4, -8, 7)]
    closed = acute + [(-4, -8, -8, 0, 7)]
    assert fx.corners(right) == fx.corners(acute) == {(0, 0)}
    assert fx.corners(closed) == {(-8, 0), (0, 0), (-4, -8)}
    assert not fx.corners(straight)
    assert not fx.corners([straight[0], (0, 0, 4, -8, 7)])  # Obtuse.
    assert not fx.corners([straight[0], (0, 0, 0, 0, 7)])   # Dot.
    # Reversing the second leg gives identical coverage without a join.
    separate = [straight[0], (0, -8, 0, 0, 7)]
    assert not fx.corners(separate)
    # Lifting the beam and returning to the same coordinate also
    # separates the legs, even though the lit endpoints still match.
    lifted = [straight[0], fx.Stroke(0, 0, 0, -8, 7, moved=True)]
    assert not fx.corners(lifted)
    assert graphics.raster(lifted) == graphics.raster(separate)
    bright, plain = (graphics.raster(path) for path in (right, separate))
    assert bright != plain
    assert all(0 <= a-b <= 4 for row, reference in zip(bright, plain)
               for a, b in zip(row, reference))
    for path, flags in ((right, [0, 8]), (closed, [8, 8, 8]), (separate, [0, 0]), (lifted, [0, 0])):
        commands = fx.encode(path, 0, *graphics.dimensions(path))
        assert [record[1] & 8 for record in commands] == flags


def fx_patterns(machine, outlines):
    """Compare the entire uploaded atlas with the math of the DVG endpoints.
    Compute each point independently of register encoding or incremental carry.
    """
    assert machine.line.count
    atlas = {}
    shapes = {}
    offset = 0
    for key, strokes in outlines.items():
        contour, flip = fx.canonical(strokes)
        if contour not in atlas:
            w, h = graphics.dimensions(contour)
            pixels = [bytearray(w) for _ in range(h)]
            points = []
            corners = fx.corners(contour)
            for stroke, (x, y, u, v, level) in zip(contour, fx.lines(contour, w, h)):
                dx, dy = abs(u - x), abs(v - y)
                length = max(dx, dy)
                slope = int(512 * min(dx, dy) / length + .5) if length else 0
                for step in range(length + 1):
                    other = (step * slope + 256) // 512
                    a, b = (step, other) if dx >= dy else (other, step)
                    col = x + (a if u >= x else -a)
                    row = y + (b if v >= y else -b)
                    if step and step == length and stroke[2:4] in corners:
                        continue  # The adjoining stroke owns this point.
                    sharp = step == 0 and stroke[:2] in corners
                    points.append((row, col, level, sharp))
                assert (col, row) == (u, v)
            # Match the four ordered halo passes before the bright centers.
            for dr, dc in ((0, -1), (0, 1), (-1, 0), (1, 0)):
                for row, col, _, sharp in points:
                    pixels[row+dr][col+dc] = 7 if sharp else 4
            for row, col, level, sharp in points:
                pixels[row][col] = 15 if sharp else level
            data = graphics.pack(pixels)
            assert machine.vram[offset:offset+len(data)] == data, key
            offset += len(data)
            atlas[contour] = pixels
        rows = atlas[contour]
        if flip & 2:
            rows = rows[::-1]
        shapes[key] = [r[::-1] for r in rows] if flip & 1 else rows
    assert machine.vram[offset:PSG] == bytes([0x55]) * (PSG-offset)
    print(f"{len(atlas)} FX patterns, {offset:,} bytes verified, {machine.line.count:,} pixel writes")
    return shapes


def check_sprites(machine, shapes):
    """Undo VERA reflection, then compare every visible sprite with its DVG strokes."""
    check_corners()

    @lru_cache(None)
    def pattern(address, width, height, flip):
        pixels = machine.vram[address:address + width*height//2]
        dots = bytes(p for b in pixels for p in (b >> 4, b & 15))
        rows = [dots[i:i+width] for i in range(0, len(dots), width)]
        if flip & 1:
            rows = [row[::-1] for row in rows]
        return rows[::-1] if flip & 2 else rows

    def check():
        state = machine.read("asteroid", 41)
        xs, ys = (machine.read("position_" + axis, 70) for axis in "xy")
        records = machine.read("sprite_list", 472)
        expected = {}
        status, tick, credits = state[21], state[8], state[6]

        def digits(slot, score, x, y):
            for i, digit in enumerate(f"{score:04x}0"):
                expected[slot+i] = (x+15*i, y, "digit", int(digit))

        def notice(slot, index, x, y):
            for i in range(3):
                expected[slot+i] = (x+60*i, y, "notice", index+i)

        def prompt(slot):
            expected[slot] = (226, 417, "digit", 1)
            expected[slot+1] = (284, 409, "notice", 3)
            expected[slot+2] = (332, 417, "digit", 1)
            expected[slot+3] = (388, 409, "notice", 4)
            if credits and not tick & 32:
                notice(slot+4, 6, 275, 36)

        def initials(slot, row, x, y):
            text = machine.read("initials", 30)[3*row:3*row+3]
            for i, code in enumerate(text):
                if status == 3 and state[28] == i and tick & 16:
                    continue
                if code:
                    expected[slot+i] = (x+15*i, y, "letter", code-1)

        pieces = machine.read("debris_count", 1)[0]
        for slot, kind in enumerate(machine.read("kind", 35)):
            if status in (2, 3, 4) or not kind:
                continue
            x = word(xs, 2*slot)*5//64
            y = 479 - word(ys, 2*slot)*5//64
            if slot == 27 and pieces:
                first = (51 if status == 0 else 43) + (2 if state[31] == 2 else 0)
                for j, part in enumerate(reversed(range(pieces))):
                    dx, dy = ((machine.read("debris_" + axis, 12)[2*part+1] ^ 128) - 128
                              for axis in "xy")
                    expected[first+j] = (x + dx*5//8, y - dy*5//8, "shard", part)
                continue
            if kind >= 128 and slot != 27:
                name, number = "blast", (kind-160)//4
            elif slot < 27:
                name, number = "rock", kind
            elif slot == 27:
                name, number = "thrust" if state[8] & state[9] & 4 else "ship", state[10]
            elif slot == 28:
                name, number = "saucer", kind-1
            else:
                name, number = "shot", 0
            expected[slot] = (x, y, name, number)
        if status in (0, 1, 2, 5):
            digits(35, word(state, 2), 62, 27)
        if status == 0:
            for i in range(min(11, state[7])):
                expected[40+i] = (100+11*i, 52, "life", 0)
        elif status in (1, 2):
            notice(40, 0, 277, 79)
        elif status == 3:
            notice(0, 9, 265, 69)
            initials(3, state[27], 305, 186)
            digits(6, word(state, 2), 62, 27)
            for row, text in enumerate(("LEFT RIGHT", "H TO ENTER")):
                for i, char in enumerate(text):
                    if char != " ":
                        expected[11+10*row+i] = (250+15*i, 281+40*row, "letter", ord(char)-ord("A"))
        elif status == 4:
            notice(0, 9, 265, 69)
            scores = machine.read("high_scores", 20)
            page = tick >> 7 if word(scores, 10) else 0
            if word(scores, 10):
                expected[3] = (447, 77, "digit", page+1)
            slot = 4
            for i in range(5):
                row = 5*page+i
                score = word(scores, 2*row)
                if not score:
                    break
                digits(slot, score, 230, 119+52*i)
                initials(slot+5, row, 370, 111+52*i)
                slot += 8
            prompt(slot)
        else:
            assert status == 5
            prompt(40)
        if state[31] == 2 and status < 4:
            marker = (51, 43, 43, 31)[status]
            expected[marker] = (20, 27, "letter", 15)
            expected[marker+1] = (35, 27, "digit", state[35]+1)
        if state[38]:
            marker = 53 if state[31] == 2 else 51
            expected[marker] = (286, 96, "notice", 4)
            expected[marker+1] = (346, 96, "notice", 5)
            expected[marker+2] = (370, 104, "digit", state[35]+1)
        for i in range(59):
            attr = records[8*i:8*i+8]
            if i not in expected:
                assert attr[6] == 0
                continue
            x, y, name, number = expected[i]
            w, h = 8 << (attr[7] >> 4 & 3), 8 << (attr[7] >> 6)
            assert word(attr, 2) == (x - w//2) % 1024, (i, x, w, attr)
            assert word(attr, 4) == (y - h//2) % 1024, (i, y, h, attr)
            assert attr[6] & 12 == 12 and not attr[7] & 15
            actual = pattern(word(attr, 0)*32, w, h, attr[6] & 3)
            assert actual == shapes[name, number], (i, name, number, attr)
        return len(expected)
    return check


def crowded_frame(machine, check):
    """Synthetic load, separate from the unmodified input replays.

    Force 216 rock pairs through both axis checks. The player, six
    shots and a large saucer all miss on the diagonal. Start the siren
    and a PCM beat together, with all 51 sprites visible.
    """
    ram, labels = machine.ram, machine.labels
    state = labels["asteroid"]
    ram[state+21] = 0  # Inject a playing cabinet after reset.
    ram[state+31] = 1
    ram[state+7] = 11
    ram[state+8] = 1  # Tick two applies thrust and advances all six shots.
    ram[state+15] = 27
    ram[state+19] = 1  # Trigger the beat.
    ram[state+22] = 0  # No pulse in progress.
    for i in range(35):
        ram[labels["kind"]+i] = 4 if i < 27 else 1 if i == 27 else 2 if i == 28 else 18
        for axis in "xy":
            ram[labels["speed_"+axis]+i] = 6
            coord = labels["position_"+axis] + 2*i
            value = 2248 if i < 27 else 2506 if 28 <= i <= 30 else 2000
            ram[coord:coord+2] = value.to_bytes(2, "little")
    clocks = machine.frame(5)  # Left and thrust
    assert machine.read("kind", 35) == bytes([4]*27 + [1, 2] + [18]*6)
    assert check() == 51 and machine.ram[0x9f3c] and machine.vram[PSG+22]
    print(f"Injected 216 near misses, 51 sprites, {clocks:,} clocks plus firmware.")
    assert clocks + POLL_ALLOWANCE < FRAME


def check_score_pages(machine, check):
    """Fill all ten ranks, then exercise both halves of the scoreboard."""
    ram, labels = machine.ram, machine.labels
    state = labels["asteroid"]
    ram[state+7] = 0
    ram[state+21] = 4
    ram[state+27] = 255
    ram[state+29] = 0xf0
    for i in range(10):
        score = labels["high_scores"] + 2*i
        ram[score:score+2] = (0x9000 - i * 0x1000 + 1).to_bytes(2, "little")
    name = labels["initials"]
    ram[name:name+30] = bytes(1 + i % 26 for i in range(30))
    for tick in (0, 128):
        ram[state+8] = tick
        machine.frame()
        assert check() == 48
    machine.frame(key=20)  # Reset clears both table and field.
    assert not any(machine.read("high_scores", 20)) and not any(machine.read("initials", 30))


def verify(out, archive, cc, video):
    chip = run.CHIPS["vector_chip"](archive)
    machine = Machine(out)
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        source = run.HERE.parent / "tests/game.c"
        subprocess.run([cc, "-std=c99", "-O2", "-I", run.ROOT / "compiler/include", source,
                        "-o", tmp / "oracle"], check=True)
        trace = subprocess.check_output([tmp / "oracle"], input=chip)
        outlines, sine = graphics.extract(chip, tmp, cc)
        if video == "fx":
            shapes = fx_patterns(machine, outlines)
        else:
            assert machine.line.count == 0
            shapes = {key: graphics.raster(lines) for key, lines in outlines.items()}
        assert "dvg_words" not in machine.labels
        assert machine.read("ast_sine", 256) == sine
    check = check_sprites(machine, shapes)
    times, count, audible = [], 0, set()
    offset = 0
    release = 0
    for frame in range(7826):
        buttons = trace[offset]
        offset += 1
        if frame and buttons == 255:
            machine.frame(key=20)  # R restarts the game without resetting RAM.
            release = 148
        elif frame:
            key, release = release, 0
            # Select + Start on one pad is the exit chord. Use keyboard
            # 5 for a coin inserted while the pad's Start is held.
            if buttons & 128:
                assert not key
                key, release = 3, 131
                buttons &= ~128
            if buttons & 32 and buttons & 64:
                assert not key
                key, release = 6, 134
                buttons &= ~32
            times.append(machine.frame(buttons, key=key))
        length = word(trace, offset + 4)
        for name, size in (("asteroid", 41), ("position_x", 70), ("position_y", 70),
                           ("speed_x", 35), ("speed_y", 35), ("kind", 35),
                           ("high_scores", 20), ("initials", 30),
                           ("debris_count", 1), ("debris_x", 12), ("debris_y", 12)):
            actual = machine.read(name, size)
            wanted = trace[offset:offset+size]
            if name == "asteroid":
                # Only the desktop emits a display list. Its cursor stays zero on VERA.
                wanted = wanted[:4] + bytes(2) + wanted[6:]
                # The latch is part of the independent host trace. VERA
                # should play PCM only while that gate is asserted.
                assert bool(machine.ram[0x9f3c]) == bool(wanted[20] & 16), frame
                if machine.ram[0x9f3c]:
                    audible.add(5)
            assert actual == wanted, (frame, name, actual[:25], wanted[:25])
            offset += size
        offset += length * 2  # Validate the sprite output instead of desktop beam words.
        count += check()
        # The silent cabinet pages must stay silent even if enemy fire
        # is visible. None of these states expose the thrust or siren.
        if machine.read("asteroid", 41)[21] >= 2:
            assert not any(machine.vram[PSG+2:PSG+28:4]) and not machine.ram[0x9f3c], "Sound remained active after GAME OVER"
        saucer = machine.read("kind", 35)[28]
        sounding = bool(machine.vram[PSG+4*5+2] & 63)
        assert sounding == (saucer in (1, 2) and machine.read("asteroid", 41)[21] < 2)
        if machine.vram[PSG+26]:
            audible.add(7)
        if sounding:
            audible.add(6)
        for i in range(5):
            if machine.vram[PSG+4*i+2] & 63:
                audible.add(i)
        if frame % 500 == 0:
            print(f"Snapshot {frame} verified", flush=True)
    assert offset == len(trace) and {0, 1, 2, 3, 5, 6, 7} <= audible
    assert word(machine.read("ast_frames", 2), 0) == 7825
    assert not any(machine.read("ast_overruns", 2))
    state = machine.read("asteroid", 41)
    machine.frame(key=26)
    machine.frame(key=154)
    assert machine.read("asteroid", 41) == state and not any(machine.vram[PSG+2:PSG+28:4]) and not machine.ram[0x9f3c]
    machine.frame(key=26)
    assert machine.read("asteroid", 41) != state
    machine.frame(key=20)
    machine.frame(key=148)
    crowded_frame(machine, check)
    check_score_pages(machine, check)
    machine.frame(key=110)
    assert machine.cpu.pc == 0xffff and not any(machine.vram[PSG+2:PSG+64:4])
    assert not machine.ram[0x9f3c]
    print(f"7,826 matching snapshots, {count:,} visible sprites. Pause, resume, exit passed.")
    print(f"Mean {sum(times)/len(times):,.0f}, peak {max(times):,} clocks, excluding firmware. "
          f"With poll allowance {max(times)+POLL_ALLOWANCE:,}/{FRAME:,}")
    assert max(times) + POLL_ALLOWANCE < FRAME


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, nargs="?", default=run.ARCHIVE)
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--video", choices=("fx", "shaded"), default="fx")
    parser.add_argument("--built", action="store_true", help="verify the existing PRG and label file")
    args = parser.parse_args()
    if not args.built:
        run.build(args.archive, args.cc, video=args.video)
    verify(run.output_dir(args.video), args.archive, args.cc, args.video)
