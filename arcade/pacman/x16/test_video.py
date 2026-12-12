#!/usr/bin/env python3
"""Execute video.s and compare VERA pixels with the unchanged C host renderer.

Requires ca65, ld65, a host C compiler, and py65==1.2.0. Run from any directory:
    python3 ports/arcade/pacman/x16/test_video.py
The tests compile the actual assembly and the existing host.c; neither the
source addressing nor sprite rules are substituted by a second Python port.
"""

from pathlib import Path
import random
import re
import shutil
import subprocess
import tempfile
import unittest

from py65.devices.mpu65c02 import MPU

import convert_assets as art

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
TILE_RAM, COLOR_RAM, SPRITE_RAM, COORD_RAM, FLIP_RAM = 0xA300, 0xA700, 0xAB00, 0xAB20, 0xA010


class VeraMemory:
    """Only the documented VERA address/data ports and display registers."""

    def __init__(self):
        self.ram = bytearray(65536)
        self.vram = bytearray(131072)
        self.address = [0, 0]
        self.increment = [0, 0]
        self.control = 0
        self.display = [[0] * 4 for _ in range(64)]
        self.writes = 0

    def __getitem__(self, address):
        if isinstance(address, slice):
            return self.ram[address]
        if address in (0x9F23, 0x9F24):
            port = address - 0x9F23
            value = self.vram[self.address[port]]
            self.address[port] = (self.address[port] + self.increment[port]) & 0x1FFFF
            return value
        if 0x9F29 <= address <= 0x9F2C:
            return self.display[(self.control >> 1) & 63][address - 0x9F29]
        return self.ram[address]

    def __setitem__(self, address, value):
        if isinstance(address, slice):
            self.ram[address] = value
            return
        value &= 255
        port = self.control & 1
        if address == 0x9F20:
            self.address[port] = (self.address[port] & 0x1FF00) | value
        elif address == 0x9F21:
            self.address[port] = (self.address[port] & 0x100FF) | (value << 8)
        elif address == 0x9F22:
            self.address[port] = (self.address[port] & 0xFFFF) | ((value & 1) << 16)
            if value >> 4 not in (0, 1):
                raise AssertionError("test model only supports adapter's increment0/1")
            self.increment[port] = value >> 4
        elif address in (0x9F23, 0x9F24):
            port = address - 0x9F23
            self.vram[self.address[port]] = value
            self.address[port] = (self.address[port] + self.increment[port]) & 0x1FFFF
            self.writes += 1
        elif address == 0x9F25:
            self.control = value
        elif 0x9F29 <= address <= 0x9F2C:
            self.display[(self.control >> 1) & 63][address - 0x9F29] = value
        self.ram[address] = value


def nibble(data, address, pixel):
    byte = data[address + pixel // 2]
    return (byte >> (0 if pixel & 1 else 4)) & 15


def render_vera(memory, width=224, height=288):
    """Model VERA tiles/sprites, independent of arcade source RAM addressing."""
    vram = memory.vram
    output = bytearray(width * height)

    def layer(base):
        for row in range((height + 7) // 8):
            for column in range((width + 7) // 8):
                pos = base + row * 64 + column * 2
                flags = vram[pos + 1]
                image = vram[pos] | ((flags & 3) << 8)
                palette = flags >> 4
                for y in range(8):
                    py = row * 8 + y
                    if py >= height:
                        continue
                    sy = 7 - y if flags & 8 else y
                    for x in range(8):
                        px = column * 8 + x
                        if px >= width:
                            continue
                        sx = 7 - x if flags & 4 else x
                        pixel = nibble(vram, image * 32, sy * 8 + sx)
                        if pixel:
                            output[py * width + px] = pixel + 16 * palette

    layer(art.MAP0)
    for slot in range(127, -1, -1):
        base = 0x1FC00 + slot * 8
        sprite = vram[base:base + 8]
        if not (sprite[6] & 12):
            continue
        assert sprite[6] & 12 == 8
        assert sprite[7] & 0xF0 == 0x50
        assert not sprite[1] & 0x80
        address = (sprite[0] | ((sprite[1] & 15) << 8)) * 32
        left, top = sprite[2] | ((sprite[3] & 3) << 8), sprite[4] | ((sprite[5] & 3) << 8)
        left = left if left < 512 else left - 1024
        top = top if top < 512 else top - 1024
        for y in range(16):
            py = top + y
            if not 0 <= py < height:
                continue
            sy = 15 - y if sprite[6] & 2 else y
            for x in range(16):
                px = left + x
                if not 0 <= px < width:
                    continue
                sx = 15 - x if sprite[6] & 1 else x
                pixel = nibble(vram, address, sy * 16 + sx)
                if pixel:
                    output[py * width + px] = pixel + (sprite[7] & 15) * 16
    layer(art.MAP1)
    rgba = bytearray()
    for index in output:
        gb, red = vram[art.PALETTE + index * 2:art.PALETTE + index * 2 + 2]
        rgba.extend(((red & 15) * 17, (gb >> 4) * 17, (gb & 15) * 17, 255))
    return bytes(rgba)


class VideoTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="arcade-x16-video-")
        cls.build = Path(cls.temp.name)
        cls.manifest = art.write_assets(cls.build)
        (cls.build / "x16_layout.inc").write_text(f"ARCADE_FLIP_SCREEN = ${FLIP_RAM:04x}\n")
        (cls.build / "link.cfg").write_text('''
MEMORY { ROM: start=$2000, size=$6000, type=ro, file=%O; }
SEGMENTS { CODE: load=ROM, type=ro; RODATA: load=ROM, type=ro; }
SYMBOLS {
  arcade_video_tiles: type=export, value=$a300;
  arcade_video_colors: type=export, value=$a700;
  arcade_sprite_output: type=export, value=$ab00;
  arcade_sprite_output_pixel: type=export, value=$ab20;
}
''')
        subprocess.run(["ca65", "-I", str(cls.build), "-o", str(cls.build / "video.o"),
                        str(HERE / "video.s")], check=True)
        subprocess.run(["ld65", "-C", str(cls.build / "link.cfg"), "-Ln", str(cls.build / "video.lbl"),
                        "-o", str(cls.build / "video.bin"), str(cls.build / "video.o")], check=True)
        cls.code = (cls.build / "video.bin").read_bytes()
        cls.labels = {name: int(value, 16) for value, name in re.findall(
            r"al ([\dA-Fa-f]+) \.([^\n]+)", (cls.build / "video.lbl").read_text())}
        (cls.build / "oracle.c").write_text('''
#define main unused_host_main
#include "host.c"
#undef main
int main(int argc, char **argv) {
    static uint8_t rgba[224u * 288u * 4u];
    unsigned i, image, x, y;
    if (argc > 1) {
        for (image = 0; image < 256; ++image)
            for (y = 0; y < 8; ++y) for (x = 0; x < 8; ++x)
                putchar(arcade_tile_pixel(image, x, y));
        for (image = 0; image < 64; ++image)
            for (y = 0; y < 16; ++y) for (x = 0; x < 16; ++x)
                putchar(arcade_sprite_pixel(image, x, y));
        return 0;
    }
    arcade_game.flip_screen = (uint8_t)getchar();
    if (fread(arcade_video_tiles, 1, 1024, stdin) != 1024) return 2;
    if (fread(arcade_video_colors, 1, 1024, stdin) != 1024) return 2;
    if (fread(arcade_sprite_output, 1, 12, stdin) != 12) return 2;
    if (fread(arcade_sprite_output_pixel, 1, 12, stdin) != 12) return 2;
    arcade_host_render(rgba);
    for (i = 0; i < sizeof rgba; ++i)
        if ((i & 3u) != 3u) rgba[i] = (uint8_t)(((unsigned)rgba[i] + 8u) / 17u * 17u);
    return fwrite(rgba, 1, sizeof rgba, stdout) == sizeof rgba ? 0 : 3;
}
''')
        subprocess.run([shutil.which("clang") or "cc", "-std=c99", "-O2",
                        "-I", str(ROOT / "compiler/include"), "-I", str(HERE.parent),
                        str(cls.build / "oracle.c"), "-o", str(cls.build / "oracle")], check=True)
        cls.original_pixels = subprocess.check_output([str(cls.build / "oracle"), "art"])

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.memory = VeraMemory()
        self.memory[0x2000:0x2000 + len(self.code)] = self.code
        for name, entry in self.manifest["files"].items():
            data = (self.build / name).read_bytes()[2:]
            address = entry["vram_address"]
            self.memory.vram[address:address + len(data)] = data
        self.cpu = MPU(memory=self.memory)

    def call(self, name):
        self.cpu.pc = self.labels[name]
        self.cpu.sp = 255
        self.cpu.p &= ~8
        self.cpu.stPushWord(0x1FFE)
        start = self.cpu.processorCycles
        self.memory.writes = 0
        steps = 0
        while self.cpu.pc != 0x1FFF:
            self.cpu.step()
            steps += 1
            self.assertLess(steps, 1000000, "assembly did not return")
        return self.cpu.processorCycles - start, self.memory.writes

    def scene(self, seed=1, flip=0):
        rng = random.Random(seed)
        self.memory[FLIP_RAM] = flip
        self.memory[TILE_RAM:TILE_RAM + 1024] = rng.randbytes(1024)
        self.memory[COLOR_RAM:COLOR_RAM + 1024] = rng.randbytes(1024)
        self.memory[SPRITE_RAM:SPRITE_RAM + 12] = rng.randbytes(12)
        self.memory[COORD_RAM:COORD_RAM + 12] = rng.randbytes(12)

    def verify_scene(self):
        source = bytes((self.memory[FLIP_RAM],))
        for address, length in ((TILE_RAM, 1024), (COLOR_RAM, 1024), (SPRITE_RAM, 12), (COORD_RAM, 12)):
            source += self.memory[address:address + length]
        expected = subprocess.check_output([str(self.build / "oracle")], input=source)
        actual = render_vera(self.memory)
        if actual != expected:
            i = next(i for i, (a, b) in enumerate(zip(actual, expected)) if a != b)
            self.fail(f"pixel ({i // 4 % 224},{i // 4 // 224}) channel{i % 4}: "
                      f"VERA={actual[i:i + 4]}, host={expected[i:i + 4]}")

    def test_every_original_art_pixel_and_palette(self):
        assets = art.read_assets()
        tiles, sprites, palette, highs = art.convert(assets)
        oracle_tiles = self.original_pixels[:16384]
        oracle_sprites = self.original_pixels[16384:]
        for color in range(32):
            for image in range(256):
                base = (image + (color & 1) * 256) * 32
                for pixel in range(64):
                    original = oracle_tiles[image * 64 + pixel]
                    converted = nibble(tiles, base, pixel)
                    self.assertEqual(converted, original + 4 * (color & 1) if original else 0)
                    opaque = nibble(tiles, base + 16384, pixel)
                    self.assertEqual(opaque, converted if original else 8)
            for image in range(64):
                base = ((highs[color] & 15) * 256 + image * 4) * 32 - art.SPRITES
                for pixel in range(256):
                    original = oracle_sprites[image * 256 + pixel]
                    physical = assets["palette"][color * 4 + original] & 15
                    converted = nibble(sprites, base, pixel)
                    if highs[color] & 128:
                        self.assertEqual(physical, 0)
                    else:
                        self.assertEqual(converted == 0, physical == 0)
                    if converted and not highs[color] & 128:
                        index = (color >> 1) * 16 + converted
                        self.assertEqual(palette[index * 2:index * 2 + 2],
                                         art.vera_color(assets["hwcolors"][physical]))

    def test_init_dirty_scan_and_flipped_frame(self):
        self.scene(seed=1)
        cycles, writes = self.call("x16_video_init")
        self.verify_scene()
        self.assertEqual(self.memory.display[0], [0x71, 77, 77, 0])
        self.assertEqual(self.memory.display[1], [33, 127, 0, 240])
        cycles, writes = self.call("x16_video_present")
        self.assertLess(cycles, 40000)
        self.assertEqual(writes, 96, "unchanged tilemaps must receive no writes")
        print(f"\nvideo adapter: {len(self.code)} bytes; unchanged present {cycles} cycles, {writes} VRAM writes")
        self.memory[FLIP_RAM] = 1
        self.call("x16_video_present")
        self.verify_scene()
        self.assertEqual(self.call("x16_video_present")[1], 96)

    def test_tile_and_palette_updates_cross_all_source_pages(self):
        self.scene(seed=7)
        self.call("x16_video_init")
        for index in (0, 2, 31, 64, 127, 128, 255, 256, 511, 512, 767, 768, 991, 1021, 1023):
            self.memory[TILE_RAM + index] ^= 255
            self.call("x16_video_present")
            self.memory[COLOR_RAM + index] ^= 31
            self.call("x16_video_present")
        self.verify_scene()
        self.assertEqual(self.call("x16_video_present")[1], 96)

    def test_sprite_edges_wrap_flips_transparency_and_priority(self):
        self.scene(seed=19)
        self.call("x16_video_init")
        # Overlapping sprites include pixel2/pixel3 transparent palettes, all
        # four flips, top/bottom clipping, x<0, x>=224, and the y-256 copy.
        for row, column in ((255, 255), (238, 255), (20, 255), (0, 255),
                            (150, 1), (150, 16), (150, 17), (150, 128)):
            for slot, color in enumerate((1, 14, 25, 3, 0, 31)):
                self.memory[SPRITE_RAM + slot * 2] = (slot * 40) | (slot & 3)
                self.memory[SPRITE_RAM + slot * 2 + 1] = color
                self.memory[COORD_RAM + slot * 2] = row
                self.memory[COORD_RAM + slot * 2 + 1] = column
            self.call("x16_video_present")
            self.verify_scene()

    def test_present_preserves_game_and_reserved_memory(self):
        self.scene(seed=42)
        self.memory[0] = 1       # game bank must stay selected
        self.memory[0x22:0x56] = bytes(range(0x34))
        self.memory[0x409:0x800] = bytes([0xA5]) * (0x800 - 0x409)
        self.call("x16_video_init")
        game = bytes(self.memory.ram[0xA000:0xC000])
        zp = bytes(self.memory.ram[0x22:0x56])
        work = bytes(self.memory.ram[0x409:0x800])
        self.call("x16_video_present")
        self.assertEqual(self.memory[0], 1)
        self.assertEqual(self.memory.ram[0xA000:0xC000], game)
        self.assertEqual(self.memory.ram[0x22:0x56], zp)
        self.assertEqual(self.memory.ram[0x409:0x800], work)
        self.memory[TILE_RAM + 128] ^= 1
        cycles, writes = self.call("x16_video_present")
        self.assertLess(cycles, 40000)
        self.assertEqual(writes, 100, "one visible change writes shadow2 + map2 + sprites96")

    def test_scaled_display_fits_every_pixel_and_masks_rounding_margin(self):
        self.scene(seed=21)
        # Place sprites across the right boundary: the wider scaled window
        # must not reveal their pixels at source x224 or225.
        for slot in range(6):
            self.memory[SPRITE_RAM + slot * 2] = (slot * 40) | (slot & 3)
            self.memory[SPRITE_RAM + slot * 2 + 1] = 1 + slot * 2
            self.memory[COORD_RAM + slot * 2] = 20
            self.memory[COORD_RAM + slot * 2 + 1] = 80 + slot * 24
        self.call("x16_video_init")
        self.verify_scene()
        _, hscale, vscale, _ = self.memory.display[0]
        hstart, hstop, vstart, vstop = self.memory.display[1]
        left, right, top, bottom = hstart * 4, hstop * 4, vstart * 2, vstop * 2
        self.assertEqual(hscale, vscale, "hardware scaling must preserve aspect ratio")
        source_x = [(x - left) * hscale // 128 for x in range(left, right)]
        source_y = [(y - top) * vscale // 128 for y in range(top, bottom)]
        self.assertEqual(set(x for x in source_x if x < 224), set(range(224)))
        self.assertEqual(set(y for y in source_y if y < 288), set(range(288)))
        visible_width = sum(x < 224 for x in source_x)
        visible_height = sum(y < 288 for y in source_y)
        self.assertEqual((visible_width, visible_height), (373, 479))
        self.assertLessEqual(abs(left + visible_width / 2 - 320), 1.5)
        self.assertLessEqual(abs(top + visible_height / 2 - 240), 0.5)
        source_width, source_height = max(source_x) + 1, max(source_y) + 1
        rendered = render_vera(self.memory, source_width, source_height)
        black = bytes((0, 0, 0, 255))
        for y in range(source_height):
            for x in range(source_width):
                if x >= 224 or y >= 288:
                    start = (y * source_width + x) * 4
                    self.assertEqual(rendered[start:start + 4], black,
                                     f"rounding margin leaked art at source{x},{y}")

    def test_asset_headers_and_vram_ranges(self):
        ranges = []
        for name, entry in self.manifest["files"].items():
            data = (self.build / name).read_bytes()
            self.assertEqual(int.from_bytes(data[:2], "little"), entry["vram_address"] & 65535)
            self.assertEqual(len(data), entry["payload_bytes"] + 2)
            ranges.append((entry["vram_address"], entry["vram_address"] + len(data) - 2))
        ranges.extend(((art.MAP0, art.MAP0 + 4096), (art.MAP1, art.MAP1 + 4096),
                       (0x16000, 0x16800), (0x1FC00, 0x20000)))
        for previous, following in zip(sorted(ranges), sorted(ranges)[1:]):
            self.assertLessEqual(previous[1], following[0])


if __name__ == "__main__":
    unittest.main(verbosity=2)
