#!/usr/bin/env python3
"""Execute the bootstrap expander and compare every uploaded graphics byte.

Requires ca65/ld65 and py65==1.2.0, as the other X16 adapter tests do.
"""

from pathlib import Path
import subprocess
import tempfile
import unittest

from py65.devices.mpu65c02 import MPU

import convert_assets as art

HERE = Path(__file__).resolve().parent


class UploadMemory:
    """VERA address0 with byte-increment uploads; no game/graphics emulation."""

    def __init__(self):
        self.ram = bytearray([0xA5]) * 65536
        self.vram = bytearray([0xCD]) * 131072
        self.address = 0
        self.writes = 0

    def __getitem__(self, address):
        return self.ram[address]

    def __setitem__(self, address, value):
        if isinstance(address, slice):
            self.ram[address] = value
            return
        self.ram[address] = value & 255
        if address == 0x9F20:
            self.address = (self.address & 0x1FF00) | value
        elif address == 0x9F21:
            self.address = (self.address & 0x100FF) | (value << 8)
        elif address == 0x9F22:
            assert value >> 4 == 1
            self.address = (self.address & 0xFFFF) | ((value & 1) << 16)
        elif address == 0x9F23:
            self.vram[self.address] = value
            self.address = (self.address + 1) & 0x1FFFF
            self.writes += 1


class UnpackVideoTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="arcade-x16-expand-")
        cls.build = Path(cls.temp.name)
        art.write_assets(cls.build)
        (cls.build / "link.cfg").write_text(
            "MEMORY { BOOT: start=$0400, size=$0400, type=ro, file=%O; }\n"
            "SEGMENTS { BOOTSTRAP: load=BOOT, type=ro; }\n")
        subprocess.run(["ca65", "-o", str(cls.build / "unpack.o"),
                        str(HERE / "unpack_video.s")], check=True)
        subprocess.run(["ld65", "-C", str(cls.build / "link.cfg"),
                        "-o", str(cls.build / "unpack.bin"), str(cls.build / "unpack.o")], check=True)
        cls.code = (cls.build / "unpack.bin").read_bytes()

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def expand(self, source):
        self.assertEqual(len(source), 8192)
        memory = UploadMemory()
        memory[0x0400:0x0400 + len(self.code)] = self.code
        memory[0xA000:0xC000] = source
        memory[0] = 3
        loader = bytes(memory[0x0400:0x0800])
        cpu = MPU(memory=memory)
        cpu.pc = 0x0400
        cpu.sp = 255
        cpu.p = (cpu.p & ~8) | 4     # binary arithmetic, interrupts disabled
        cpu.stPushWord(0x01FF)
        steps = 0
        while cpu.pc != 0x0200:
            cpu.step()
            steps += 1
            self.assertLess(steps, 2000000, "bootstrap did not return")
        self.assertEqual(memory.writes, 81920)
        self.assertEqual(memory.address, 0x14000)
        self.assertEqual(memory.vram[0x14000:], bytes([0xCD]) * (131072 - 81920))
        self.assertEqual(memory[0xA000:0xC000], source)
        self.assertEqual(memory[0], 3)
        self.assertEqual(memory[0x0400:0x0800], loader, "bootstrap must not use loader RAM as scratch")
        self.assertEqual(memory[1:0x60], bytes([0xA5]) * 0x5F)
        self.assertEqual(memory[0x65:0x100], bytes([0xA5]) * (0x100 - 0x65))
        self.assertEqual(cpu.p & 12, 4)
        self.assertLess(cpu.processorCycles, 2400000)
        return memory.vram[:0x14000], cpu.processorCycles

    def test_original_graphics_match_existing_vera_files(self):
        compact = (self.build / "X16ART.BIN").read_bytes()
        self.assertEqual(compact[:2], bytes((0, 0xA0)))
        result, cycles = self.expand(compact[2:])
        expected = ((self.build / "X16TILES.BIN").read_bytes()[2:] +
                    (self.build / "X16SPR.BIN").read_bytes()[2:])
        self.assertEqual(result, expected)
        print(f"\nart bootstrap: {len(self.code)} bytes, {cycles} cycles, "
              f"{cycles / 8000000:.3f}s at 8 MHz, all 81920 output bytes match")

    def test_every_packed_input_byte_in_every_variant(self):
        source = bytes(range(256)) * 32
        result, _ = self.expand(source)
        expected = bytearray()
        mappings = []
        for opaque in (False, True):
            for half in (0, 4):
                mappings.append((8 if opaque else 0, 1 + half, 2 + half, 3 + half))
        for mask in (0, 4, 8):
            for half in (0, 4):
                mappings.append(tuple(p + half if p and not (mask & (1 << p)) else 0
                                      for p in range(4)))
        for variant, mapping in enumerate(mappings):
            raw = source[:4096] if variant < 4 else source[4096:]
            for value in raw:
                pixels = [mapping[(value >> shift) & 3] for shift in (6, 4, 2, 0)]
                expected.extend(((pixels[0] << 4) | pixels[1], (pixels[2] << 4) | pixels[3]))
        self.assertEqual(result, expected)


if __name__ == "__main__":
    unittest.main(verbosity=2)
