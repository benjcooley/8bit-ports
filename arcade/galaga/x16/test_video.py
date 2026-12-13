"""Compare linked 65C02 video with the SDL renderer at VERA's RGB444 precision."""

import argparse
from pathlib import Path
import random
import runpy
import shlex
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

import video

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
VIDEO = 0x5f3
PROMPT = 0xe10
SCROLL = 0x1020
FRAME = 3 + 513 + 2048


class Vera:
    """Two independent address latches including reverse column stepping."""

    def __init__(self):
        self.ram = bytearray(65536)
        self.vram = bytearray([0xff]) * 131072
        self.address = [0, 0]
        self.step = [0, 0]
        self.display = [bytearray(4), bytearray(4)]

    def __getitem__(self, a):
        if a == 0x9f20:
            return self.address[self.ram[0x9f25] & 1] & 255
        return self.ram[a]

    def __setitem__(self, a, v):
        if a in (0x9f20, 0x9f21, 0x9f22):
            i = self.ram[0x9f25] & 1
            shift = (a-0x9f20) * 8
            self.address[i] = ((self.address[i] & ~(255 << shift)) | (v << shift)) & 0x1ffff
            if a == 0x9f22:
                self.step[i] = {0x10: 1, 0x20: 2, 0x40: 8, 0x78: -64}[v & 0xfe]
        elif a in (0x9f23, 0x9f24):
            i = a - 0x9f23
            dest = self.address[i]
            assert (0xe000 <= dest < 0xe900 and dest % 64 < 56) or dest >= 0x1fc00, hex(dest)
            self.vram[dest] = v
            self.address[i] = (dest + self.step[i]) & 0x1ffff
        elif 0x9f29 <= a <= 0x9f2c:
            self.display[self.ram[0x9f25] >> 1][a - 0x9f29] = v
        else:
            self.ram[a] = v


def render(vram, regs):
    """Reconstruct the unscaled VERA field from the two maps and 128 slots."""
    out = bytearray(224 * 288)
    background = regs[0x9f2e] << 9
    scroll = regs[0x9f32] | regs[0x9f33] << 8
    for y in range(288):
        row = (y + scroll) // 8
        for x in range(0, 224, 8):
            addr = background + row * 64 + x // 4
            tile = vram[addr] + 256 * vram[addr+1]
            base = 0x10000 + 64*tile + (y + scroll) % 8 * 8
            out[224*y+x:224*y+x+8] = vram[base:base+8]

    for i in reversed(range(128)):
        offset = 0x1fc00 + 8*i
        lo, hi, xl, xh, yl, yh, flags, size = vram[offset:offset+8]
        if not flags & 12:
            continue
        assert (flags & 12) == 8 and hi < 16
        width, height = 8 << (size >> 4 & 3), 8 << (size >> 6)
        for y in range(height):
            py = (yl + 256*yh + y) & 1023
            if py >= 288:
                continue
            v = height-1-y if flags & 2 else y
            start = (lo + 256*hi)*32 + width//2*v
            for x in range(width):
                px = (xl + 256*xh + x) & 1023
                if px < 224:
                    u = width-1-x if flags & 1 else x
                    pen = vram[start + u//2] >> (0 if u & 1 else 4) & 15
                    if pen:
                        out[224*py+px] = pen + 16*(size & 15)

    for y in range(288):
        for x in range(224):
            addr = 0xe000 + 64*(y//8) + 2*(x//8)
            tile = vram[addr] + ((vram[addr+1] & 3) << 8)
            byte = vram[0xa000 + 16*tile + (y & 7)*2 + (x % 8)//4]
            pen = byte >> (6 - 2*(x % 4)) & 3
            if pen:
                out[224*y+x] = pen + (vram[addr+1] & 0xf0)
    palette = [vram[0x1fa00+2*i:0x1fa02+2*i] for i in range(256)]
    return b"".join(palette[index] for index in out)


def build(tmp):
    (tmp / "test.cfg").write_text(f"""
MEMORY {{ ROM: start=$2000, size=$2000, type=ro, file=%O; }}
SEGMENTS {{ CODE: load=ROM, type=ro; RODATA: load=ROM, type=ro; }}
SYMBOLS {{
    galaga_video: type=export, value={VIDEO};
    galaga_prompt: type=export, value={PROMPT};
    star_scroll: type=export, value={SCROLL};
    star_bank: type=export, value={SCROLL + 2};
}}
""")
    subprocess.run(["ca65", "-I", ".", HERE / "video.s", "-o", "video.o"], cwd=tmp, check=True)
    subprocess.run(["ld65", "-C", "test.cfg", "-Ln", "video.lbl", "-o", "video.bin", "video.o"],
                   cwd=tmp, check=True)
    (tmp / "oracle.c").write_text(r"""
#define main preview_main
#include "preview/preview.c"
#undef main
int main(int argc, char **argv)
{
    if (!load()) return 1;
    if (argc > 1) {
        reset();
        for (unsigned i = 0; i < 3400; ++i) {
            if (i == 450) key_down(SDLK_5);
            if (i == 460) key_down(SDLK_1);
            int save = (i % 100 == 42);
            if (save) {
                putchar(star_scroll & 255);
                putchar(star_scroll >> 8);
                putchar(galaga_clock.frame);
                fwrite(&galaga_prompt, 1, sizeof galaga_prompt, stdout);
            }
            tick(i % 10 == 0 ? EB_ACTION_PRIMARY : 0);
            if (save) fwrite(galaga_video, 1, sizeof galaga_video, stdout);
        }
        return 0;
    }
    uint8_t head[3];
    while (fread(head, 3, 1, stdin)) {
        star_scroll = head[0] + 256 * head[1];
        galaga_clock.frame = head[2];
        if (!fread(&galaga_prompt, sizeof galaga_prompt, 1, stdin) ||
            !fread(galaga_video, sizeof galaga_video, 1, stdin)) return 2;
        draw_sprite_layer();
        draw_tiles();
        for (int y = 0; y < HEIGHT; ++y)
            for (int x = 0; x < WIDTH; ++x) {
                uint32_t color = pixels[y][x];
                unsigned r = ((color >> 16 & 255) + 8) / 17;
                unsigned g = ((color >> 8 & 255) + 8) / 17;
                unsigned b = ((color & 255) + 8) / 17;
                putchar(g * 16 + b);
                putchar(r);
            }
    }
    return 0;
}
""")
    flags = shlex.split(subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True))
    subprocess.run(["cc", "-std=c99", "-O2", "-I", GAME, "-I", ROOT / "compiler/include",
                    "oracle.c", "-o", "oracle", *flags], cwd=tmp, check=True)


def synthetic():
    rng = random.Random(16)
    blank = bytes([0x24])*1024 + bytes(1024)
    for n in range(8):
        slots = bytearray(513)
        for i in range(64):
            code = 64*(n & 1) + i
            slots[129+2*i:131+2*i] = bytes((code, (i+n) % 15))
            slots[257+2*i:259+2*i] = bytes((17+25*(i % 8), 40+26*(i//8)))
            slots[385+2*i] = n >> 1
        yield bytes((0, 0, 8*n)) + slots + blank
    for flags in range(4):
        slots = bytearray(513)
        for i, code in enumerate((0x20, 0x24, 0x28, 0x2c, 0x44, 0x48, 0x30, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f)):
            slots[129+2*i:131+2*i] = bytes((code, i))
            slots[257+2*i:259+2*i] = bytes(((1, 49, 80, 243)[i % 4], 32+90*(i//4)))
            slots[385+2*i] = (12 if i < 6 else 8) | flags
        yield bytes((63, 1, 8*flags)) + slots + blank
    for i in range(4):
        yield bytes((i, 1, 8*i)) + bytes(513) + rng.randbytes(2048)


def verify(archive, tmp):
    assets = runpy.run_path(str(GAME / "preview/run.py"))["assets"](archive)
    bus = Vera()
    for address, block in video.build(assets, tmp):
        bus.vram[address:address+len(block)] = block
    build(tmp)
    cpu = MPU(memory=bus)
    labels = {name: int(addr, 16) for _, addr, name in
              (line.split() for line in (tmp / "video.lbl").read_text().splitlines())}
    program = (tmp / "video.bin").read_bytes()
    bus.ram[0x2000:0x2000+len(program)] = program
    trace = subprocess.check_output([tmp / "oracle", "capture"], input=assets)
    assert len(trace) == FRAME * 34
    frames = [trace[i:i+FRAME] for i in range(0, len(trace), FRAME)] + list(synthetic())
    expected = subprocess.check_output([tmp / "oracle"], input=assets + b"".join(frames))
    clocks = []
    for n, frame in enumerate(frames):
        bus.ram[SCROLL:SCROLL+2] = frame[:2]
        phase = (frame[2] >> 3) & 3
        bus.ram[SCROLL+2] = phase ^ (phase >> 1)
        bus.ram[PROMPT:PROMPT+513] = frame[3:516]
        bus.ram[VIDEO:VIDEO+2048] = frame[516:]
        start = cpu.processorCycles
        for name in ([".video_sprites", ".video_tiles"] if n else [".video_init"]):
            cpu.pc = labels[name]
            cpu.sp = 255
            cpu.stPushWord(0x1ffe)
            while cpu.pc != 0x1fff:
                cpu.step()
                assert cpu.processorCycles - start < 80000
        clocks.append(cpu.processorCycles - start)
        assert bus.ram[0x9f25] == 0
        assert list(bus.display[0]) == [0x71, 77, 77, 0]
        assert list(bus.display[1]) == [33, 126, 1, 240]
        assert bus.ram[0x9f2d] == 0x83 and bus.ram[0x9f2f] == 0x80
        assert bus.ram[0x9f34:0x9f37] == bytes([0x41, 0x70, 0x50])
        image = render(bus.vram, bus.ram)
        reference = expected[n*len(image):(n+1)*len(image)]
        if image != reference:
            at = next(i for i, (a, b) in enumerate(zip(image, reference)) if a != b) // 2
            raise AssertionError(f"frame {n} at ({at % 224},{at // 224})")
    print(f"{len(frames)} frames, {len(frames)*224*288:,} RGB444 pixels matched SDL")
    print(f"65C02 video clocks: boot {clocks[0]}, play {min(clocks[1:34])}..{max(clocks[1:34])}, "
          f"synthetic peak {max(clocks[34:])}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/galaga.zip")
    with tempfile.TemporaryDirectory() as directory:
        verify(parser.parse_args().archive, Path(directory))
