"""Build K2 video and waveform tables from the artwork embedded in the game."""
from collections import defaultdict
from pathlib import Path
import runpy
import subprocess


GAME = Path(__file__).resolve().parents[1]
ART = runpy.run_path(str(GAME / "x16/convert_assets.py"))
WAVES = runpy.run_path(str(GAME / "x16/audio_assets.py"))


def graphics():
    art = ART["read_assets"]()
    component = ART["rgb_component"]
    colors = [bytes((component((v >> 5) & 6), component((v >> 3) & 7),
                     component(v & 7), 0)) for v in art["hwcolors"]]
    palette = bytearray(1024)  # first 64 BGRx entries from each of four CLUTs

    def pens(clut, base, inks):
        start = 256 * clut + 4 * base
        palette[start:start + 16] = b"".join(colors[i] for i in inks)

    # Each bank selects four pens in all four CLUTs. The original ink
    # byte becomes a VICKY attribute with no conversion on read or write.
    groups = defaultdict(dict)
    for index in range(32):
        inks = bytes(v & 15 for v in art["palette"][4*index:4*index+4])
        pens(index >> 3, 4 * (1 + (index & 7)), inks)
        if any(inks):
            mask = tuple(bool(v) for v in inks)
            groups[mask].setdefault(inks, []).append(index)

    tile = ART["tile_pixel"]
    raw = bytes(tile(art["tiles"], image, 7-y, x)
                for image in range(256) for y in range(8) for x in range(8))
    if any(raw[-64:]):
        raise ValueError("Expected a blank final tile for the transparent cutout")
    for bank in range(8):
        atlas = bytes(v + 4 * (bank + 1) for v in raw)
        # A hole in the opaque foreground exposes the playfield. Tile
        # $ff in set 0 is an unused blank. Tile $40 is ordinary opaque black.
        if bank == 0:
            atlas = atlas[:-64] + bytes(64)
        yield 0x10000 + bank * 16384, atlas
    frame = bytearray([0x40, 0] * (40 * 30))
    for y in range(1, 29):
        start = 2 * (40*y + 4)
        frame[start:start + 64] = bytes([255, 0] * 32)
    yield 0xb000, frame

    # The high two bits of a logical pose select reflections, before
    # turning the graphics left. Share each atlas across four palettes
    # with identical transparency. A black pen is transparent on sprites.
    sprite = ART["sprite_pixel"]
    raw = bytes(sprite(art["sprites"], image & 63,
                       y if image & 128 else 15-y, 15-x if image & 64 else x)
                for image in range(256) for y in range(16) for x in range(16))
    banks, modes = bytearray(32), bytearray(32)
    bank = 0
    for mask, palettes in groups.items():
        choices = list(palettes.items())
        for start in range(0, len(choices), 4):
            if bank >= 7:
                raise ValueError("Too many sprite color groups")
            base = 36 + 4 * bank
            for clut, (inks, indices) in enumerate(choices[start:start+4]):
                pens(clut, base, inks)
                for index in indices:
                    # K2 CPU banks $20..$27 appear as VICKY banks 8..15.
                    banks[index] = 8 + bank
                    modes[index] = 0x49 | clut << 1
            mapping = bytes(base + i if visible else 0 for i, visible in enumerate(mask))
            yield 0x200000 + bank * 65536, bytes(mapping[v] for v in raw)
            bank += 1
    yield 0x8800, palette
    yield 0x8c00, banks + modes


def audio(cc):
    # A page contains a full cycle at a given volume. The top eight phase
    # bits select the waveform's five-bit sample index and three unused bits.
    waveform = WAVES["original_waveform"](cc)
    yield 0x30000, bytes(round((value - 128) / 3) & 255
                         for value in WAVES["amplitude_table"](waveform) for _ in range(8))
    # Combine the two 2 dB attenuators in mono. A reset periodic noise
    # register drives a negative output, so decreasing gain raises voltage.
    gains = [10 ** (-i / 10) for i in range(15)] + [0.]
    pairs = [(a + b, i, j) for i, a in enumerate(gains) for j, b in enumerate(gains) if i <= j]
    dac = bytearray()
    for i in range(256):
        signed = i if i < 128 else i - 256
        target = 1 - signed / 120
        _, left, right = min(pairs, key=lambda pair: abs(target - pair[0]))
        dac.extend((0xf0 | left, 0xf0 | right))
    yield 0x38000, dac


def background(cc, build):
    """Run the desktop map builder. Specialize each fixed dot address once."""
    helper = build / "maze"
    subprocess.run([cc, "-std=c99", "-O2", "-I", GAME.parents[2] / "compiler/include",
                    Path(__file__).with_name("maze.c"), "-o", helper], check=True)
    data = subprocess.check_output([helper])
    maze, deltas = data[:-240], data[-240:]
    if len(maze) != 1792:
        raise ValueError("Expected 896 background cells")
    # Generate straight-line scatter code. A late-stage restore has the
    # same fixed budget as a fresh maze, even when most bits are clear.
    dots = []
    cell = 0
    for i, delta in enumerate(deltas):
        if i % 8 == 0:
            dots.append(f"    bits = saved[{i // 8}];")
        cell += delta
        if not 64 <= cell < 960 or maze[(cell - 64) * 2] != 0x40:
            raise ValueError("Misplaced pellet")
        dots.append(f"    if (bits & {128 >> (i % 8)}u) EB_HW_TILE_WRITE({cell}u, 16u);")
    return maze, "\n".join(dots)
