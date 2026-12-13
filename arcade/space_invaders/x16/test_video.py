"""Run the assembled video adapter on 65C02 and compare against upright SDL pixels."""

import argparse
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile

from py65.devices.mpu65c02 import MPU

import video

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
VARIABLES = {"invaders": (0x55, 35), "alien_x": (0x302, 55), "alien_y": (0x343, 55),
             "alien_image": (0x38c, 55), "shield": (0x3d9, 176), "bomb_x": (0x500, 3),
             "bomb_y": (0x510, 3), "bomb_pose": (0x520, 3)}
PIXELS = 224*256


class Vera:
    """Keep VERA's two display control banks and the ADDR0 auto-increment."""

    def __init__(self):
        self.ram = bytearray([0xa5])*65536
        self.vram = bytearray([0xff])*131072
        self.display = [bytearray(4), bytearray(4)]
        self.address = 0
        self.writes = 0

    def __getitem__(self, addr):
        if addr == 0x9f20:
            return self.address & 255
        return self.ram[addr]

    def __setitem__(self, addr, value):
        if 0x9f20 <= addr <= 0x9f22:
            assert self.ram[0x9f25] == 0
            shift = (addr-0x9f20)*8
            self.address = ((self.address & ~(255 << shift)) | value << shift) & 0x1ffff
            if addr == 0x9f22:
                self.step = {0x10: 1, 0x20: 2, 0x40: 8, 0x58: -16}[value & 0xfe]
        elif addr == 0x9f23:
            dest = self.address
            sprites = dest >= 0x1fc00
            shields = 0x800 <= dest < 0xc00 and dest % 16 < 11
            text = 0x2000 <= dest < 0x4800 and dest % 64 < 56 and dest % 2 == 0
            assert sprites or shields or text, hex(dest)
            self.vram[dest] = value
            self.writes += 1
            self.address = (dest + self.step) & 0x1ffff
        elif 0x9f29 <= addr <= 0x9f2c:
            self.display[self.ram[0x9f25] >> 1][addr - 0x9f29] = value
        else:
            self.ram[addr] = value

    def render(self):
        assert list(self.display[0]) == [0x51, 71, 71, 0]
        assert list(self.display[1]) == [29, 130, 5, 236]
        assert self.ram[0x9f25] == 0 and self.ram[0x9f2d] == 0
        assert self.ram[0x9f2f:0x9f34] == bytes([8, 0, 0, 0, 0])
        out = bytearray(PIXELS)
        base = self.ram[0x9f2e] << 9
        for y in range(256):
            for x in range(0, 224, 8):
                addr = base + y//8*64 + x//4
                glyph, ink = self.vram[addr:addr+2]
                row = self.vram[0x1000 + 8*glyph + y % 8]
                if row:
                    for bit in range(8):
                        if row & (128 >> bit):
                            out[y*224 + x + bit] = ink
        for slot in reversed(range(128)):
            addr = 0x1fc00 + 8*slot
            lo, hi, x, xh, y, yh, flags, size = self.vram[addr:addr+8]
            if not flags & 12:
                continue
            assert flags == 8 and hi == xh == yh == 0 and slot < 66
            width, height = 8 << (size >> 4 & 3), 8 << (size >> 6)
            for v in range(height):
                for u in range(width):
                    pen = self.vram[lo*32 + (v*width + u)//2] >> (0 if u & 1 else 4) & 15
                    if pen and x+u < 224 and y+v < 256:
                        out[(y+v)*224 + x+u] = pen + 16*(size & 15)
        palette = self.vram[0x1fa00:0x1fc00]
        return b"".join(palette[i*2:i*2+2] for i in out)


def build(tmp):
    symbols = "".join(f"{name}: type=export, value={addr}, addrsize={'zp' if addr < 256 else 'abs'};\n"
                      for name, (addr, _) in VARIABLES.items())
    (tmp / "video.cfg").write_text("""
MEMORY { ROM: start=$2000, size=$2000, type=ro, file=%O;
         RAM: start=$0600, size=$1000, type=rw, file=""; }
SEGMENTS { CODE: load=ROM, type=ro; RODATA: load=ROM, type=ro; BSS: load=RAM, type=bss; }
SYMBOLS { """ + symbols + "}\n")
    subprocess.run(["ca65", "-I", ".", HERE / "video.s", "-o", "video.o"], cwd=tmp, check=True)
    subprocess.run(["ld65", "-C", "video.cfg", "-Ln", "video.lbl", "-o", "video.bin", "video.o"],
                   cwd=tmp, check=True)
    (tmp / "oracle.c").write_text(r"""
#define main preview_main
#include "preview/preview.c"
#undef main
#include "tests/pilot.h"
#include <stddef.h>
static void save(void)
{
    assert(offsetof(invaders_t, saucer_step) == 34);
    fwrite(&invaders, 35, 1, stdout);
    fwrite(alien_x, sizeof alien_x, 1, stdout);
    fwrite(alien_y, sizeof alien_y, 1, stdout);
    fwrite(alien_image, sizeof alien_image, 1, stdout);
    fwrite(shield, sizeof shield, 1, stdout);
    fwrite(bomb_x, sizeof bomb_x, 1, stdout);
    fwrite(bomb_y, sizeof bomb_y, 1, stdout);
    fwrite(bomb_pose, sizeof bomb_pose, 1, stdout);
    for (unsigned y = 0; y < ROWS; ++y) {
        for (unsigned x = 0; x < COLUMNS; ++x) {
            uint32_t c = frame[y][x];
            putchar(((c >> 8 & 255) + 8) / 17 * 16 + ((c & 255) + 8) / 17);
            putchar(((c >> 16 & 255) + 8) / 17);
        }
    }
}
int main(void)
{
    assert(fread(graphics, sizeof graphics, 1, stdin) == 1);
    invaders_reset();
    step(0); save();
    step(INV_COIN); save();
    step(INV_START); save();
    for (unsigned i = 0; i < 3200; ++i) {
        step(pilot());
        if (i % 100 == 25) save();
    }
    assert(invaders.wave == 2);
    /* Exercise every mixed green/white row, all bomb poses, shield
     * columns, the two cannon bursts, and the maximum sprite count. */
    invader_wave();
    invaders.score = 9999;
    invaders.credits = 99;
    invaders.lives = 4;
    invaders.shot_x = 67;
    invaders.saucer_step = 1;
    invaders.saucer_x = 200;
    invaders.blast_x = 100;
    invaders.blast_y = 208;
    invaders.blast_timer = 1;
    for (unsigned n = 0; n < 16; ++n) {
        invaders.shot_y = 184 + (n % 9)*4;
        invaders.death_timer = n;
        for (unsigned i = 0; i < 3; ++i) {
            bomb_pose[i] = n % 4;
            bomb_x[i] = 20 + 24*i;
            bomb_y[i] = 63 + n;
        }
        for (unsigned i = 0; i < 88; ++i) shield[i] = 1u << ((n+i) & 15);
        memset(frame, 0, sizeof frame);
        invader_draw();
        compose();
        save();
    }
    invaders.credits = 0;
    invader_finish();
    step(0); save();
    step(INV_COIN); save();
    invaders.death_timer = 1;
    step(0); save();
    return 0;
}
""")
    flags = shlex.split(subprocess.check_output(["sdl2-config", "--cflags", "--libs"], text=True))
    subprocess.run(["cc", "-std=c99", "-O2", "-include", "assert.h", "-I", GAME,
                    "-I", ROOT / "compiler/include", "oracle.c", "-o", "oracle", *flags],
                   cwd=tmp, check=True)


def verify(archive, tmp):
    assets = runpy.run_path(str(GAME / "preview/run.py"))["assets"](archive)
    bus = Vera()
    for address, block in video.build(assets, tmp):
        bus.vram[address:address+len(block)] = block
    build(tmp)
    trace = subprocess.check_output([tmp / "oracle"], input=assets)
    cpu = MPU(memory=bus)
    labels = {name: int(addr, 16) for _, addr, name in
              (line.split() for line in (tmp / "video.lbl").read_text().splitlines())}
    program = (tmp / "video.bin").read_bytes()
    bus.ram[0x2000:0x2000+len(program)] = program
    clocks, writes = [], []
    pos = 0
    while pos < len(trace):
        for addr, size in VARIABLES.values():
            bus.ram[addr:addr+size] = trace[pos:pos+size]
            pos += size
        start = cpu.processorCycles
        bus.writes = 0
        cpu.pc = labels[".video_tick" if clocks else ".video_init"]
        cpu.sp = 255
        cpu.stPushWord(0x1ffe)
        while cpu.pc != 0x1fff:
            cpu.step()
            assert cpu.processorCycles - start < 90000
        clocks.append(cpu.processorCycles - start)
        writes.append(bus.writes)
        image = bus.render()
        reference = trace[pos:pos+2*PIXELS]
        if image != reference:
            at = next(i for i, (a, b) in enumerate(zip(image, reference)) if a != b) // 2
            raise AssertionError(f"frame {len(clocks)-1} at ({at % 224},{at // 224})")
        pos += len(image)
    assert len(clocks) == 54
    print(f"{len(clocks)} frames, {len(clocks)*PIXELS:,} unscaled RGB444 pixels matched SDL")
    print(f"{len(program)} loaded video bytes, {max(writes)} peak VRAM writes, "
          f"65C02 clocks: boot {clocks[0]}, play {min(clocks[2:35])}..{max(clocks[2:35])}, "
          f"synthetic peak {max(clocks[35:])}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", nargs="?", type=Path, default=Path.home() / "Downloads/invaders.zip")
    with tempfile.TemporaryDirectory() as directory:
        verify(parser.parse_args().archive, Path(directory))
