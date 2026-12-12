#!/usr/bin/env python3
"""Execute the distributed PRG's complete boot unpacker and inspect every byte.

No KERNAL decompression or file service is substituted: the native loader
stages its own stream across real bank windows and expands graphics through
VERA ports. Stop at the unmodified game's preloaded entry, before it owns RAM.
"""
import json
import os
from pathlib import Path
import unittest

from py65.devices.mpu65c02 import MPU
from test_video import VeraMemory
from validate_emulator import labels, prg

BUILD = Path(os.environ.get('X16_BUILD',
             Path(__file__).resolve().parents[4] / 'build/arcade-x16'))


class BootMemory(VeraMemory):
    def __init__(self):
        super().__init__()
        self.banks = [bytearray([0xA5] * 8192) for _ in range(16)]
        self.ram[2:0x22] = bytes([0x5A] * 32)
        self.ram[0x40:0x55] = bytes([0xC3] * 21)

    def __getitem__(self, address):
        if isinstance(address, int) and 0xA000 <= address < 0xC000:
            return self.banks[self.ram[0]][address - 0xA000]
        return super().__getitem__(address)

    def __setitem__(self, address, value):
        if isinstance(address, int) and 0xA000 <= address < 0xC000:
            self.banks[self.ram[0]][address - 0xA000] = value
        else:
            super().__setitem__(address, value)


class CompleteBootTests(unittest.TestCase):
    def test_boot_restores_every_program_and_asset_byte(self):
        origin, packed = prg(BUILD / 'single/PACMAN.PRG')
        self.assertEqual(origin, 0x0801)
        self.assertLessEqual(origin + len(packed), 0x9F00)
        self.assertEqual(packed[4:10], b'\x9e2061\0')
        symbols = labels(BUILD / 'pacman.lbl')
        boot_symbols = labels(BUILD / 'single.lbl')
        memory = BootMemory()
        memory.ram[origin:origin + len(packed)] = packed
        cpu = MPU(memory=memory)
        cpu.pc = 0x080D
        for steps in range(8_000_000):
            if cpu.pc == symbols['x16_preloaded_entry']:
                break
            if cpu.pc == boot_symbols['x16_unpack_error']:
                self.fail('valid release archive reached the native error handler')
            cpu.step()
        else:
            self.fail(f'boot did not finish: PC=${cpu.pc:04X}')
        self.assertEqual(memory.ram[0], 1)
        self.assertEqual(cpu.sp, 0xFF)
        self.assertTrue(cpu.p & cpu.INTERRUPT)
        self.assertFalse(cpu.p & cpu.DECIMAL)
        _, native = prg(BUILD / 'PACMAN.PRG')
        self.assertEqual(memory.ram[origin:origin + len(native)], native)
        constants_origin, constants = prg(BUILD / 'X16CORE.BIN')
        start = constants_origin - 0xA000
        self.assertEqual(memory.banks[1][start:start + len(constants)], constants)
        self.assertEqual(memory.banks[1][:start], bytes([0xA5] * start))
        self.assertTrue(all(b == 0xA5 for b in memory.banks[1][start + len(constants):]))
        _, waves = prg(BUILD / 'X16WAVE.BIN')
        self.assertEqual(memory.banks[2][:len(waves)], waves)
        self.assertTrue(all(b == 0xA5 for b in memory.banks[2][len(waves):]))
        for name, address in [('X16TILES.BIN', 0), ('X16SPR.BIN', 0x8000),
                              ('X16PAL.BIN', 0x1FA00)]:
            _, expected = prg(BUILD / name)
            self.assertEqual(memory.vram[address:address + len(expected)], expected, name)
        # The bootstrap reuses bank 3 for the palette after expanding the
        # artwork. The staged archive and all unused bank bytes must survive.
        _, artwork = prg(BUILD / 'X16ART.BIN')
        _, palette = prg(BUILD / 'X16PAL.BIN')
        self.assertEqual(memory.banks[3], palette + artwork[len(palette):])
        manifest = json.loads((BUILD / 'single.json').read_text())
        archive = (BUILD / 'packed.bin').read_bytes()
        bank_count = (len(archive) + 8191) // 8192
        self.assertEqual(manifest['codec'], 'lz-interleaved-gamma-v1')
        self.assertEqual(manifest['archive_bytes'], len(archive))
        self.assertEqual(manifest['archive_first_bank'], 4)
        self.assertEqual(manifest['archive_bank_count'], bank_count)
        self.assertEqual(manifest['archive_last_bank'], 3 + bank_count)
        staged = b''.join(memory.banks[4:])
        self.assertEqual(staged[:len(archive)], archive)
        self.assertTrue(all(b == 0xA5 for b in staged[len(archive):]))
        self.assertEqual(memory.banks[0], bytes([0xA5] * 8192))
        self.assertEqual(memory.ram[2:0x22], bytes([0x5A] * 32))
        self.assertEqual(memory.ram[0x40:0x55], bytes([0xC3] * 21))
        print(f'Complete native boot: {len(packed)+2} file bytes, '
              f'{cpu.processorCycles:,} cycles, {steps:,} instructions; '
              'all resident code/constants/graphics/audio bytes match')


if __name__ == '__main__':
    unittest.main(verbosity=2)
