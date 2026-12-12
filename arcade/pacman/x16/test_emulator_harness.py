#!/usr/bin/env python3
"""Real X16 hardware-model checks for the native-port validation transport.

These do not depend on the game build. They establish that replay really uses
65C02 instructions, bank switching, and VERA I/O rather than a flat RAM mock.
"""
import tempfile
import unittest
from pathlib import Path
from validate_emulator import ROOT, Testbench, isolated_runtime


class HardwareTransport(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='x16-harness-')
        self.output = Path(self.temp.name)
        self.executable = isolated_runtime(ROOT/'emulator/x16emu', self.output)
        self.bench = Testbench(self.executable, ROOT/'emulator/rom.bin', self.output)
        self.bench.batch(['SST 24', 'SSP FF'])

    def tearDown(self):
        self.bench.close()
        self.temp.cleanup()

    def test_native_65c02_instructions_and_stack_return(self):
        # PHX/PLX and STZ distinguish the target CPU from an NMOS 6502 model.
        code = bytes([0xA2, 0x42, 0xDA, 0xA2, 0x11, 0xFA,
                      0x8E, 0x00, 0x05, 0x9C, 0x01, 0x05, 0x60])
        self.bench.write(0x400, code)
        self.bench.write(0x500, b'\xFF\xFF')
        self.bench.call(0x400)
        self.assertEqual(self.bench.read(0x500, 2), b'\x42\0')
        self.assertEqual(self.bench.batch(['RSP'], False), [0x1FF])

    def test_banked_ram_is_not_flat(self):
        self.bench.batch(['RAM 01'])
        self.bench.write(0xA000, b'\xA5\x5A')
        self.bench.batch(['RAM 02'])
        self.bench.write(0xA000, b'\xC3\x3C')
        self.bench.batch(['RAM 01'])
        self.assertEqual(self.bench.read(0, 1), b'\x01')
        self.assertEqual(self.bench.read(0xA000, 2), b'\xA5\x5A')
        self.bench.batch(['RAM 02'])
        self.assertEqual(self.bench.read(0xA000, 2), b'\xC3\x3C')

    def test_vera_address_auto_increment(self):
        self.bench.write(0x9F25, b'\0')
        self.bench.write(0x9F20, b'\x00\x40\x10')
        self.bench.write(0x9F23, b'\xA5')
        self.bench.write(0x9F23, b'\x5A')
        self.bench.write(0x9F20, b'\x00\x40\x10')
        # CPU reads have side effects; debugger RQM deliberately does not.
        self.bench.write(0x400, bytes([0xAD,0x23,0x9F,0x8D,0x00,0x05,
                                      0xAD,0x23,0x9F,0x8D,0x01,0x05,0x60]))
        self.bench.call(0x400)
        self.assertEqual(self.bench.read(0x500,2), b'\xA5\x5A')

    def test_large_transfers_drain_both_pipes(self):
        self.bench.batch(['RAM 03'])
        payload = bytes(range(256))*32
        self.bench.write(0xA000, payload)
        self.assertEqual(self.bench.read(0xA000,8192),payload)


if __name__ == '__main__':
    unittest.main()
