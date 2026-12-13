"""Rasterize the board's DVG strokes once and pack VERA 4-bpp sprites."""
import math
from pathlib import Path
import subprocess

import fx

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def extract(chip, out, cc):
    program = out / "shapes"
    subprocess.run([cc, "-O2", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    "-I", ROOT / "compiler/include", HERE / "shapes.c", "-o", program],
                   check=True)
    lines = subprocess.check_output([program], input=chip).decode("ascii").splitlines()
    sine = bytes(map(int, lines.pop(0).split()))
    if len(sine) != 256:
        raise ValueError("Expected one sine value per angle")
    shapes = {}
    for line in lines:
        if line.startswith("@"):
            _, name, index = line.split()
            strokes = shapes[name, int(index)] = []
        else:
            x, y, u, v, intensity, moved = map(int, line.split())
            if name in ("notice", "letter"):
                # Shift the baseline to the center of one or four glyphs.
                center = 44 if name == "notice" else 8
                x, u, y, v = x - center, u - center, y + 12, v + 12
            strokes.append(fx.Stroke(x, y, u, v, intensity, bool(moved)))
    return shapes, sine


def dimensions(strokes):
    def dimension(axis):
        radius = max(abs(line[i]) for line in strokes for i in (axis, axis+2))
        return next(n for n in (8, 16, 32, 64) if n >= radius * 1.25 + 4)

    return dimension(0), dimension(1)


def raster(strokes):
    """Scale 1024x768 to 640x480 with a bright core and a narrow halo."""
    width, height = dimensions(strokes)
    pixels = [bytearray(width) for _ in range(height)]
    for x, y, u, v, intensity, *_ in strokes:
        x, u = (p * 0.625 + (width - 1) / 2 for p in (x, u))
        y, v = (p * 0.625 + (height - 1) / 2 for p in (y, v))
        dx, dy = u - x, v - y
        span = dx * dx + dy * dy
        for row in range(max(0, int(min(y, v))-2), min(height, int(max(y, v))+4)):
            for col in range(max(0, int(min(x, u))-2), min(width, int(max(x, u))+4)):
                a, b = col - x, row - y
                t = max(0.0, min(1.0, (dx*a + dy*b)/span)) if span else 0
                d2 = (a-t*dx)**2 + (b-t*dy)**2
                power = min(20, 2.6 * intensity) if span else 27
                level = power * math.exp(-d2 * (1.8 if span else 1.1)) + 3*math.exp(-d2*0.45)
                pixels[row][col] = max(pixels[row][col], min(15, round(level)))
    # A brief dwell at a sharp turn brightens the beam. Keep the small
    # halo visible even where the center has already reached white.
    for x, y in fx.corners(strokes):
        x = x * .625 + (width - 1) / 2
        y = y * .625 + (height - 1) / 2
        for row in range(round(y)-1, round(y)+2):
            for col in range(round(x)-1, round(x)+2):
                d2 = (row-y)**2 + (col-x)**2
                pixels[row][col] = min(15, pixels[row][col] + round(4*math.exp(-1.3*d2)))
    return pixels


def pack(pixels):
    return bytes((row[i] << 4) | row[i+1] for row in pixels for i in range(0, len(row), 2))


def compress(data):
    """Skip transparent runs. Each nonzero count encodes up to 127 bytes."""
    stream = bytearray()
    i = 0
    while i < len(data):
        start = i
        if data[i:i+2] == b"\0\0":
            while i < len(data) and i-start < 127 and not data[i]:
                i += 1
            stream.append(128 | (i-start))
        else:
            while i < len(data) and i-start < 127 and data[i:i+2] != b"\0\0":
                i += 1
            stream.append(i-start)
            stream.extend(data[start:i])
    stream.append(0)
    return stream


def generate(chip, out, cc, video):
    shapes, sine = extract(chip, out, cc)
    data = bytearray()
    patterns = {}
    attributes = []
    frames = {}
    vram = 0
    for key, strokes in shapes.items():
        w, h = dimensions(strokes)
        if video == "fx":
            # Use the line helper once per distinct contour, including dots.
            contour, flip = fx.canonical(strokes)
            if contour not in patterns:
                patterns[contour] = vram // 32
                for command in fx.encode(contour, vram, w, h):
                    data.extend(command)
                vram += w*h//2
            address = patterns[contour]
        else:
            # VERA reflects both axes around the half-pixel sprite center.
            pixels = raster(strokes)
            bits = pack(pixels)
            if (w, h, bits) not in patterns:
                address = vram // 32
                for flip in reversed(range(4)):
                    rows = pixels[::-1] if flip & 2 else pixels
                    if flip & 1:
                        rows = [row[::-1] for row in rows]
                    patterns[w, h, pack(rows)] = address, flip
                data += bits
                vram += len(bits)
            address, flip = patterns[w, h, bits]
        attr = (address & 255, address >> 8, 12 | flip,
                ((w.bit_length()-4) << 4) | ((h.bit_length()-4) << 6), w//2, h//2)
        if attr not in attributes:
            attributes.append(attr)
        frames[key] = attributes.index(attr)

    if video == "fx" and not 256 <= vram < 65536:
        raise ValueError("FX startup uses a single VRAM bank and a page count")
    if vram > 0x1f9c0 or len(attributes) > 256:
        raise ValueError("Sprite memory or one-byte pattern index exceeded")
    packed = data + bytes(1) if video == "fx" else compress(data)
    (out / "sprites.bin").write_bytes(packed)
    tables = [f"pattern_bytes = {vram}"]
    if video == "fx":
        tables.append("USE_FX = 1")
    def table(label, values):
        tables.append(label + ":")
        for i in range(0, len(values), 16):
            tables.append("    .byte " + ",".join(str(v) for v in values[i:i+16]))
    for name, count in (("ship", 256), ("thrust", 256), ("blast", 24),
                        ("rock", 32), ("digit", 10), ("life", 1), ("shot", 1),
                        ("saucer", 2), ("shard", 6), ("letter", 26), ("notice", 12)):
        table(name + "_id", [frames.get((name, i), 0) for i in range(count)])
    for label, values in zip(("image_lo", "image_hi", "flip_depth", "size_bits",
                              "half_width", "half_height"), zip(*attributes)):
        table(label, values)
    (out / "sprites.inc").write_text("\n".join(tables) + "\n")
    print(f"{len(attributes)} sprite poses, {vram} VRAM bytes, {len(packed)} packed bytes")
    return sine
