#!/usr/bin/env python3
"""Execute linked native input code with deterministic KERNAL joystick/key replies.

The full-emulator tests cover the real KERNAL/loader/interrupts. These targeted
tests cover held/released keys and every controller direction combination,
including combinations unavailable through this emulator's text-only MCP API.
Requires py65==1.2.0 and a completed `make x16` build.
"""
from collections import deque
import os
from pathlib import Path
import unittest

from py65.devices.mpu65c02 import MPU
from test_audio import Memory
from validate_emulator import labels, prg

BUILD = Path(os.environ.get('X16_BUILD',
             Path(__file__).resolve().parents[4] / 'build/arcade-x16'))


class NativeInputTests(unittest.TestCase):
    def setUp(self):
        self.labels = labels(BUILD / 'pacman.lbl')
        self.memory = Memory(b'', b'')
        origin, code = prg(BUILD / 'PACMAN.PRG')
        self.memory.ram[origin:origin + len(code)] = code
        self.cpu = MPU(memory=self.memory)
        self.cpu.sp = 0xFF
        self.memory.ram[0x070C] = 0xFF  # Initial neutral WASD direction.
        self.joys = [0xFF, 0xFF]
        self.keys = deque()
        # Only these KERNAL entries are replaced; the linked adapter executes.
        self.memory.ram[0xFF56] = self.memory.ram[0xFFE4] = 0x60
        self.memory.ram[0xFFFC:0xFFFE] = bytes([0, 0xF2])
        self.memory.ram[0x0707:0x0709] = bytes([0x23, 0xC1])
        self.memory.ram[0x0314:0x0316] = self.labels['x16_irq'].to_bytes(2, 'little')
        self.memory.ram[0x9F0B] = 0x45
        self.memory.ram[0x9F26] = 9
        self.memory.ram[0x9F3C] = 32
        self.memory.fifo.append(123)

    def frame(self, key=None, *, expect_exit=False):
        if key is not None:
            self.keys.append(ord(key))
        self.cpu.stPushWord(0xF0FF)
        self.cpu.pc = self.labels['x16_input']
        for _ in range(1000):
            if self.cpu.pc == 0xF200:
                self.assertTrue(expect_exit, 'unexpected KERNAL reset')
                self.assertTrue(self.cpu.p & self.cpu.INTERRUPT)
                self.assertEqual(self.memory.ram[:2], bytes(2))
                self.assertEqual(self.memory.ram[0x0314:0x0316], bytes([0x23, 0xC1]))
                self.assertEqual(self.memory.ram[0x9F0E], 0x40)
                self.assertEqual(self.memory.ram[0x9F0B], 5)
                self.assertEqual(self.memory.ram[0x9F25], 0x80)
                self.assertEqual(self.memory.ram[0x9F26], 0)
                self.assertEqual(self.memory.ram[0x9F3C], 0)
                self.assertFalse(self.memory.fifo)
                return
            if self.cpu.pc == 0xF100:
                self.assertFalse(expect_exit, 'exit returned to the game')
                self.assertEqual(self.cpu.sp, 0xFF)
                self.assertEqual(self.memory.ram[0], 1)
                return tuple(self.memory[self.labels[f'arcade_frame__arg{i}']]
                             for i in range(2))
            if self.cpu.pc == 0xFF56:
                self.cpu.a = self.joys[self.cpu.a]
                self.cpu.x, self.cpu.y = 0xFF, 0
            elif self.cpu.pc == 0xFFE4:
                self.cpu.a = self.keys.popleft() if self.keys else 0
            self.cpu.step()
        self.fail('native input did not return')

    def test_all_held_directions_and_release(self):
        for pad in (0, 1):
            for bits in range(16):
                self.joys = [0xFF, 0xFF]
                self.joys[pad] = 0xF0 | bits
                # Independently map active-low R,L,D,U controller switches.
                expected = 0xFF
                for source, destination in ((0, 2), (1, 1), (2, 3), (3, 0)):
                    if not bits & (1 << source):
                        expected &= ~(1 << destination)
                self.assertEqual(self.frame(), (expected, expected))
                self.joys = [0xFF, 0xFF]
                self.assertEqual(self.frame(), (0xFF, 0xFF))

    def test_coin_has_required_two_low_samples_and_releases(self):
        samples = [self.frame('5')] + [self.frame() for _ in range(7)]
        self.assertEqual([p0 for p0, _ in samples], [0xDF]*4 + [0xFF]*4)
        self.assertTrue(all(p1 == 0xFF for _, p1 in samples))

    def test_one_and_two_player_start_pulses(self):
        for key, mask in (('1', 0xDF), ('2', 0xBF)):
            samples = [self.frame(key)] + [self.frame() for _ in range(7)]
            self.assertEqual([p1 for _, p1 in samples], [mask]*4 + [0xFF]*4)
            self.assertTrue(all(p0 == 0xFF for p0, _ in samples))

    def test_wasd_direction_queue_and_controller_override(self):
        for key, mask in zip('WADSwasd', [0xFE, 0xFD, 0xFB, 0xF7,
                                        0xFE, 0xFD, 0xF7, 0xFB]):
            self.assertEqual(self.frame(key), (mask, mask))
            self.assertEqual(self.frame(), (mask, mask))
        self.joys[0] = 0xF7  # Held UP cancels the queued direction.
        self.assertEqual(self.frame(), (0xFE, 0xFE))
        self.joys[0] = 0xFF
        self.assertEqual(self.frame(), (0xFF, 0xFF))

    def test_snes_select_start_and_simultaneous_directions(self):
        self.joys = [0xDF, 0xEF]
        self.assertEqual(self.frame(), (0xDF, 0xDF))
        self.joys = [0xFD, 0xFE]  # Opposite switches are passed through faithfully.
        self.assertEqual(self.frame(), (0xF9, 0xF9))

    def test_escape_exits_during_pad_input(self):
        self.joys[1] = 0xF7
        self.frame('\x1b', expect_exit=True)

    def test_pad_exit_requires_sixty_consecutive_frames_on_physical_port(self):
        self.joys = [0xDF, 0xEF]  # Keyboard SELECT with pad START cannot quit.
        for _ in range(65):
            self.assertEqual(self.frame(), (0xDF, 0xDF))
        self.joys = [0xFF, 0xC7]  # START+SELECT and UP still passes through UP.
        for _ in range(59):
            self.assertEqual(self.frame(), (0xFE, 0xFE))
        self.frame(expect_exit=True)

    def test_cancelled_chord_swallows_staggered_release_and_rearms(self):
        for partial in (0xDF, 0xEF):
            self.joys[1] = 0xCF
            for _ in range(59):
                self.assertEqual(self.frame(), (0xFF, 0xFF))
            for bits in (partial, 0xCF, partial, 0xFF):
                self.joys[1] = bits
                self.assertEqual(self.frame(), (0xFF, 0xFF))
            self.joys[1] = partial
            self.assertEqual(self.frame(), (0xDF, 0xFF) if partial == 0xDF else (0xFF, 0xDF))


if __name__ == '__main__':
    unittest.main(verbosity=2)
