#!/usr/bin/env python3
"""Execute the runtime probe's actual guard fill across bank/page boundaries."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from py65.devices.mpu65c02 import MPU
from validate_runtime_dump import bank1_tail_poison


class BankMemory:
    def __init__(self, code):
        self.ram = bytearray([0x3C])*65536
        self.banks = [bytearray([0x69])*8192 for _ in range(4)]
        self.ram[0x0400:0x0400+len(code)] = code
        self.ram[0] = 2
        self.writes = []

    def __getitem__(self, address):
        if 0xA000 <= address < 0xC000:
            return self.banks[self.ram[0]][address-0xA000]
        return self.ram[address]

    def __setitem__(self, address, value):
        self.writes.append((address, self.ram[0], value))
        if 0xA000 <= address < 0xC000:
            self.banks[self.ram[0]][address-0xA000] = value
        else:
            self.ram[address] = value


class RuntimeProbeTests(unittest.TestCase):
    def test_native_guard_fill_bounds_empty_partial_and_full_pages(self):
        with tempfile.TemporaryDirectory(prefix='x16-probe-guard-') as temp:
            output = Path(temp)
            (output/'guard.cfg').write_text(
                'MEMORY { CODE:start=$0400,size=$1000,file=%O; }\n'
                'SEGMENTS { CODE:load=CODE,type=ro; }\n')
            for size in (0, 1, 255, 256, 279, 511, 8192):
                with self.subTest(size=size):
                    start = 0xC000-size
                    source = '.setcpu "65C02"\n.segment "CODE"\n'
                    source += bank1_tail_poison(start)+'\n    jmp $0200\n'
                    (output/'guard.s').write_text(source)
                    subprocess.run(['ca65', str(output/'guard.s'), '-o',
                                    str(output/'guard.o')], check=True)
                    subprocess.run(['ld65', '-C', str(output/'guard.cfg'),
                                    '-o', str(output/'guard.bin'),
                                    str(output/'guard.o')], check=True)
                    memory = BankMemory((output/'guard.bin').read_bytes())
                    before = bytes(memory.ram)
                    cpu = MPU(memory=memory, pc=0x0400)
                    for _ in range(50000):
                        if cpu.pc == 0x0200:
                            break
                        cpu.step()
                    else:
                        self.fail('Guard fill did not terminate')
                    self.assertEqual(memory.ram[0], 1)
                    self.assertEqual(memory.ram[1:], before[1:])
                    for bank in (0, 2, 3):
                        self.assertEqual(memory.banks[bank], bytes([0x69])*8192)
                    self.assertEqual(memory.banks[1],
                                     bytes([0x69])*(8192-size)+bytes([0xA5])*size)
                    # Every tail byte is written exactly once; no guard or
                    # scratch writes can hide by restoring their old value.
                    self.assertEqual(memory.writes,
                                     [(0, 2, 1)]+[(address, 1, 0xA5)
                                                  for address in range(start, 0xC000)])

    def test_invalid_guard_start_is_rejected(self):
        for start in (-1, 0, 0x9FFF, 0xC001, 0x10000, 0xBFFF+0.5, None):
            with self.subTest(start=start):
                with self.assertRaises(ValueError):
                    bank1_tail_poison(start)


if __name__ == '__main__':
    unittest.main()
