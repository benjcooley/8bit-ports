"""Compare assembled VERA output with the desktop renderer at 12-bit RGB.

Requires py65==1.2.0, cc, sdl2-config, ca65 and ld65. Supply the same local
archive used for the preview. No graphics or program banks are distributed.
"""

from pathlib import Path
import argparse
import random
import shlex
import subprocess
import tempfile
import sys

from py65.devices.mpu65c02 import MPU

import video

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(HERE.parent))
from preview.run import assets as preview_assets


class Vera:
    """Register subset used by video.s, with two independent address ports."""

    def __init__(self):
        self.ram = bytearray(65536)
        self.vram = bytearray([0xff]) * 131072
        self.addr = [0, 0]
        self.step = [0, 0]
        self.display = [bytearray(4), bytearray(4)]

    def __getitem__(self, a):
        if a == 0x9f20:
            return self.addr[self.ram[0x9f25] & 1] & 255
        if a in (0x9f23, 0x9f24):
            return self.vram[self.advance(a - 0x9f23)]
        return self.ram[a]

    def advance(self, port):
        old = self.addr[port]
        self.addr[port] = (old + self.step[port]) & 0x1ffff
        return old

    def __setitem__(self, a, v):
        port = self.ram[0x9f25] & 1
        if a == 0x9f20:
            self.addr[port] = (self.addr[port] & 0x1ff00) | v
        elif a == 0x9f21:
            self.addr[port] = (self.addr[port] & 0x100ff) | v << 8
        elif a == 0x9f22:
            self.addr[port] = (self.addr[port] & 0xffff) | ((v & 1) << 16)
            self.step[port] = {1: 1, 3: 4, 4: 8, 7: 64}[v >> 4]
        elif a in (0x9f23, 0x9f24):
            address = self.advance(a - 0x9f23)
            assert 0x5000 <= address < 0x5800 or address >= 0x1fa00
            self.vram[address] = v
        elif 0x9f29 <= a <= 0x9f2c:
            self.display[self.ram[0x9f25] >> 1][a - 0x9f29] = v
        else:
            self.ram[a] = v


def render(vram):
    """Decode VERA's 2 bpp layer and 4 bpp sprites in native field pixels."""
    out = bytearray(224 * 256)
    for y in range(256):
        for x in range(224):
            cell = 0x5000 + (y // 8) * 64 + (x // 8) * 2
            row = 16 * vram[cell] + (y % 8) * 2
            pen = (vram[row + (x % 8) // 4] >> (6 - 2 * (x % 4))) & 3
            if pen:
                out[y * 224 + x] = pen | (vram[cell + 1] & 0xf0)

    for base in range(0x1fff8, 0x1fbff, -8):
        lo, hi, xl, xh, yl, yh, flags, size = vram[base:base + 8]
        if not flags & 12:
            continue
        assert flags & 12 == 12 and size >> 4 == 5 and hi < 16
        address = (lo | hi << 8) * 32
        for y in range(16):
            py = (yl + 256 * yh + y) & 1023
            if py >= 256:
                continue
            row = address + (15 - y if flags & 2 else y) * 8
            for x in range(16):
                px = (xl + 256 * xh + x) & 1023
                if px < 224:
                    col = 15 - x if flags & 1 else x
                    pen = (vram[row + col // 2] >> (0 if col & 1 else 4)) & 15
                    if pen:
                        out[py * 224 + px] = pen | (size & 15) << 4

    colors = [vram[0x1fa00 + 2*i:0x1fa02 + 2*i] for i in range(256)]
    return b"".join(colors[pixel] for pixel in out)


def build(directory):
    # Cross page boundaries in the source buffers, including near the end.
    (directory / "layout.inc").write_text("DK_PALETTE = $0400\n")
    (directory / "link.cfg").write_text("""
MEMORY { ROM: start=$2000, size=$2000, type=ro, file=%O; }
SEGMENTS { CODE: load=ROM, type=ro; }
SYMBOLS {
  dk_tiles: type=export, value=$05f3;
  dk_sprites: type=export, value=$09f3;
}
""")
    subprocess.run(["ca65", "-I", ".", HERE / "video.s", "-o", "video.o"], cwd=directory, check=True)
    subprocess.run(["ld65", "-C", "link.cfg", "-Ln", "video.lbl", "-o", "video.bin", "video.o"],
                   cwd=directory, check=True)
    (directory / "oracle.c").write_text(r"""
#define main preview_main
#include "preview/preview.c"
#undef main
static void snapshot(void) {
    putchar(dk_game.palette);
    fwrite(dk_tiles, sizeof dk_tiles, 1, stdout);
    fwrite(dk_sprites, sizeof dk_sprites, 1, stdout);
}
int main(int argc, char **argv) {
    if (!load_graphics()) return 1;
    if (argc > 1) {
        /* Exercise the preview's own character and sprite lists. Visit
         * all four board types via the normal height and spawn handlers. */
        power_on();
        tick(0, 0);
        snapshot();
        insert_credit();
        if (!press_start()) return 3;
        for (int i = 0; i < 200; ++i) tick(0, 0);
        snapshot();
        invincible = 1;
        for (int stage = 0; stage <= 6; ++stage) {
            if (stage) dk_advance_board(dk_game.screen == 4);
            if (!fast_forward() || dk_game.phase != PLAY) return 4;
            snapshot();
            for (int i = 0; i < 900; ++i) play_step(0);
            snapshot();
        }
        return dk_game.screen != 2;
    }
    while (fread(&dk_game.palette, 1, 1, stdin)) {
        if (!fread(dk_tiles, sizeof dk_tiles, 1, stdin) ||
            !fread(dk_sprites, sizeof dk_sprites, 1, stdin)) return 2;
        draw();
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = 0; x < WIDTH; ++x) {
                uint32_t rgb = screen[y][x];
                unsigned r = ((rgb >> 16 & 255) + 8) / 17;
                unsigned g = ((rgb >> 8 & 255) + 8) / 17;
                unsigned b = ((rgb & 255) + 8) / 17;
                putchar(g * 16 + b);
                putchar(r);
            }
    }
    return 0;
}
""")
    flags = shlex.split(subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True))
    subprocess.run(["cc", "-std=c99", "-O2", "-I", HERE.parent, "-I", ROOT / "compiler/include",
                    "oracle.c", "-o", "oracle", *flags], cwd=directory, check=True)


def scenes():
    rng = random.Random(16)
    # One copy of every sprite and flip, including two overlapping slots.
    # Vary the palette independently from the image number.
    for start in range(0, 512, 64):
        sprites = bytearray(384)
        for index in range(64):
            image = start + index
            flags = (image >> 8) * 128 | (index % 16)
            x = 23 + 22 * (index % 10)
            y = 8 + 30 * (index // 10)
            sprites[index * 4:index * 4 + 4] = bytes([x, image & 255, flags, y])
        sprites[-4:] = bytes([23, 22, 14, 8])
        yield bytes([start // 128]) + bytes(range(256)) * 4 + sprites
    # Exercise clipping, vertical wrap and all 128 hardware slots, then
    # ensure the adapter disables every stale sprite on a blank frame.
    sprites = bytearray()
    for i in range(96):
        x = 23 + 2 * i
        y = i % 8 if i < 32 else 224
        sprites.extend([x, i, i & 15, y])
    yield bytes([1]) + rng.randbytes(1024) + sprites
    yield bytes([1]) + rng.randbytes(1024) + bytes(384)
    for bank in range(4):
        yield bytes([bank]) + rng.randbytes(1408)


def verify(archive, directory):
    build(directory)
    memory = Vera()
    for offset, data in video.assets(archive):
        memory.vram[offset:offset + len(data)] = data
    code = (directory / "video.bin").read_bytes()
    memory.ram[0x2000:0x2000 + len(code)] = code
    labels = {name: int(addr, 16) for _, addr, name in
              (line.split() for line in (directory / "video.lbl").read_text().splitlines())}
    cpu = MPU(memory=memory)
    graphics = preview_assets(archive, False)
    trace = subprocess.check_output([directory / "oracle", "capture"], input=graphics)
    record = 1 + 1024 + 384
    assert len(trace) == 16 * record
    frames = [trace[i:i + record] for i in range(0, len(trace), record)] + list(scenes())
    expected = subprocess.check_output([directory / "oracle"], input=graphics + b"".join(frames))
    clocks = []
    for n, frame in enumerate(frames):
        memory.ram[0x400] = frame[0]
        memory.ram[0x5f3:0xb73] = frame[1:]
        cpu.pc = labels[".dk_video_present" if n else ".dk_video_init"]
        cpu.sp = 255
        cpu.stPushWord(0x1ffe)
        start = cpu.processorCycles
        while cpu.pc != 0x1fff:
            cpu.step()
            assert cpu.processorCycles - start < 65000
        clocks.append(cpu.processorCycles - start)
        assert memory.ram[0x9f25] == 0
        assert list(memory.display[0]) == [0x51, 71, 71, 0]
        assert list(memory.display[1]) == [29, 130, 4, 235]
        assert list(memory.ram[0x9f2d:0x9f34]) == [1, 40, 0, 0, 0, 0, 0]
        image = render(memory.vram)
        reference = expected[n * len(image):(n + 1) * len(image)]
        if image != reference:
            at = next(i for i, (a, b) in enumerate(zip(image, reference)) if a != b) // 2
            raise AssertionError(f"frame {n} at ({at % 224},{at // 224})")
    print(f"{len(frames)} 224x256 frames match the RGB444 preview")
    print(f"Video cycles: {min(clocks[:16])}..{max(clocks[:16])} in 16 game captures, "
          f"{min(clocks[16:])}..{max(clocks[16:])} in 14 synthetic frames")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/dkong.zip")
    with tempfile.TemporaryDirectory() as temp:
        verify(parser.parse_args().archive, Path(temp))
