#!/usr/bin/env python3
"""Execute audio.s against an independent original-clock oscillator model.

Requires ca65/ld65, an ordinary C compiler, and py65==1.2.0. For example:
  python3 -m venv build/x16-audio-venv
  build/x16-audio-venv/bin/pip install py65==1.2.0
  build/x16-audio-venv/bin/python ports/arcade/pacman/x16/test_audio.py

py65 is a test instrument only; the released game contains native 65C02 code.
"""

from __future__ import annotations

from collections import deque
import copy
import json
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import unittest

from py65.devices.mpu65c02 import MPU

from audio_assets import amplitude_table, original_waveform


HERE = Path(__file__).resolve().parent
REGISTERS = 0xA100
WAVEFORMS = 0xA110
BATCH_SAMPLES = 64


class Memory:
    """Banked memory plus the documented VERA PCM FIFO register behavior."""

    def __init__(self, code: bytes, table: bytes):
        self.ram = bytearray(65536)
        self.banks = [bytearray(8192) for _ in range(8)]
        self.ram[0x2000:0x2000 + len(code)] = code
        self.banks[2][:len(table)] = table
        self.ram[0] = 1
        self.fifo: deque[int] = deque()
        self.output = bytearray()
        self.writes: set[int] = set()
        self.control_writes: list[tuple[int, int]] = []
        self.dropped = 0

    def __getitem__(self, address: int) -> int:
        if 0xA000 <= address < 0xC000:
            return self.banks[self.ram[0]][address - 0xA000]
        if address == 0x9F3B:
            return self.ram[address] | (0x80 if len(self.fifo) == 4096 else 0) | (
                0x40 if not self.fifo else 0
            )
        if address == 0x9F27:
            return (self.ram[address] & ~8) | (8 if len(self.fifo) < 1024 else 0)
        return self.ram[address]

    def __setitem__(self, address: int, value: int) -> None:
        self.writes.add(address)
        if 0xA000 <= address < 0xC000:
            self.banks[self.ram[0]][address - 0xA000] = value
        elif address == 0x9F3D:
            self.output.append(value)
            if len(self.fifo) == 4096:
                self.dropped += 1
            else:
                self.fifo.append(value)
        elif address == 0x9F3B:
            self.control_writes.append((address, value))
            self.ram[address] = value & 0x3F
            if value & 0x80:
                self.fifo.clear()
        else:
            if address in (0x9F3C, 0x9F26):
                self.control_writes.append((address, value))
            self.ram[address] = value


class Reference:
    """Advance the original 96kHz phase one tick at a time, then sample it.

    This deliberately does not use assembly's 7/8 increments, scaled phase,
    biased amplitude table, or byte mixing. Integer sample timestamps are
    taken directly from the ratio of the original and VERA clocks.
    """

    def __init__(self, waveform: bytes):
        self.waveform = waveform
        self.phase = [0, 0, 0]
        self.time = 0
        self.source_ticks = 0
        self.registers = bytes(16)
        self.waves = bytes(3)

    def stage(self, registers: bytes, waves: bytes) -> None:
        self.registers = registers
        self.waves = waves

    def samples(self, count: int) -> bytes:
        frequency = []
        for voice in range(3):
            offset = voice * 5
            frequency.append(sum(
                (self.registers[offset + nibble] & 15) << (nibble * 4)
                for nibble in range(0 if voice == 0 else 1, 5)
            ))
        output = bytearray()
        for _ in range(count):
            self.time += 1
            end_tick = self.time * 96000 * 2048 // 25000000
            while self.source_ticks < end_tick:
                self.source_ticks += 1
                for voice in range(3):
                    self.phase[voice] = (self.phase[voice] + frequency[voice]) % (1 << 20)
            mixed = sum(
                (self.waveform[(self.waves[voice] & 7) * 32 + self.phase[voice] // 32768] - 8)
                * (self.registers[voice * 5 + 5] & 15)
                for voice in range(3)
            )
            output.extend(struct.pack("<h", mixed * 64))
        return bytes(output)


def voice_registers(frequencies: list[int], volumes: list[int]) -> bytes:
    registers = bytearray(16)
    for voice, frequency in enumerate(frequencies):
        for nibble in range(0 if voice == 0 else 1, 5):
            registers[voice * 5 + nibble] = (frequency >> (nibble * 4)) & 15
        registers[voice * 5 + 5] = volumes[voice]
    return bytes(registers)


class NativeAudioTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.directory = tempfile.TemporaryDirectory(prefix="x16-audio-test-")
        directory = Path(cls.directory.name)
        (directory / "x16_layout.inc").write_text(
            f"X16_AUDIO_REGISTERS = ${REGISTERS:04X}\n"
            f"X16_AUDIO_WAVEFORM = ${WAVEFORMS:04X}\n"
        )
        (directory / "audio.cfg").write_text(
            'MEMORY { MAIN: start=$2000, size=$2000, type=rw, file=%O; }\n'
            'SEGMENTS { CODE: load=MAIN, type=ro; }\n'
        )
        subprocess.run(["ca65", "-I", str(directory), str(HERE / "audio.s"),
                        "-o", str(directory / "audio.o")], check=True)
        subprocess.run(["ld65", "-C", str(directory / "audio.cfg"),
                        "-o", str(directory / "audio.bin"), "-Ln",
                        str(directory / "audio.lbl"), str(directory / "audio.o")], check=True)
        cls.code = (directory / "audio.bin").read_bytes()
        cls.labels = {
            line.split()[2].removeprefix("."): int(line.split()[1], 16)
            for line in (directory / "audio.lbl").read_text().splitlines()
        }
        cls.waveform = original_waveform()
        cls.table = amplitude_table(cls.waveform)
        cls.irq_cycles: list[int] = []
        cls.stage_cycles: list[int] = []
        cls.samples_checked = 0

    @classmethod
    def tearDownClass(cls) -> None:
        result = {
            "code_bytes": len(cls.code),
            "bank2_table_bytes": len(cls.table),
            "samples_compared": cls.samples_checked,
            "pcm_hz": 25000000 / 2048,
            "irq_samples": BATCH_SAMPLES,
            "irq_cycles_min": min(cls.irq_cycles),
            "irq_cycles_max": max(cls.irq_cycles),
            "irq_ms_max_at_8mhz": max(cls.irq_cycles) / 8000,
            "audio_cpu_percent_max": max(cls.irq_cycles) / BATCH_SAMPLES * (25000000 / 2048) / 8000000 * 100,
            "stage_cycles_max": max(cls.stage_cycles),
        }
        print(json.dumps(result, indent=2))
        cls.directory.cleanup()

    def setUp(self) -> None:
        self.memory = Memory(self.code, self.table)
        self.cpu = MPU(memory=self.memory)
        self.reference = Reference(self.waveform)
        self.call("x16_audio_init")

    def call(self, entry: str) -> int:
        self.cpu.stPushWord(0x01FF)
        self.cpu.pc = self.labels[entry]
        start = self.cpu.processorCycles
        instructions = 0
        while self.cpu.pc != 0x0200:
            self.cpu.step()
            instructions += 1
            self.assertLess(instructions, 100000, f"{entry} failed to return")
        return self.cpu.processorCycles - start

    def stage(self, registers: bytes, waves: bytes) -> None:
        self.memory.banks[1][0x100:0x110] = registers
        self.memory.banks[1][0x110:0x113] = waves
        self.stage_cycles.append(self.call("x16_audio_stage"))
        self.reference.stage(registers, waves)

    def render(self) -> None:
        # Start below AFLOW. Hardware consumes while servicing; this focused
        # arithmetic test captures only synthesized bytes, not DAC timing.
        self.memory.fifo = deque([0] * (1024 - BATCH_SAMPLES * 2))
        start = len(self.memory.output)
        self.irq_cycles.append(self.call("x16_audio_irq"))
        actual = self.memory.output[start:]
        expected = self.reference.samples(BATCH_SAMPLES)
        self.assertEqual(actual, expected)
        self.assertEqual(len(self.memory.fifo), 1024)
        self.assertEqual(self.memory[0x9F27] & 8, 0)
        self.assertEqual(self.memory.dropped, 0)
        for voice in range(3):
            address = 0x624 + voice * 3
            native_phase = int.from_bytes(self.memory.ram[address:address + 3], "little")
            self.assertEqual(native_phase, self.reference.phase[voice] << 4)
        remainder = int.from_bytes(self.memory.ram[0x76:0x78], "little")
        self.assertEqual(remainder, (self.reference.time * 24576) % 3125)
        type(self).samples_checked += BATCH_SAMPLES

    def test_initialization_and_register_contract(self) -> None:
        self.assertLessEqual(len(self.code), 1024)
        self.assertEqual(self.labels["x16_audio_batch_samples"], BATCH_SAMPLES)
        self.assertEqual(len(self.memory.fifo), 1024)
        self.assertEqual(set(self.memory.fifo), {0})
        self.assertEqual(self.memory.control_writes[:2], [(0x9F3C, 0), (0x9F3B, 0xAF)])
        self.assertEqual(self.memory[0x9F3B], 0x2F)
        self.assertEqual(self.memory[0x9F3C], 32)
        self.assertEqual(self.memory[0x9F26] & 8, 8)
        self.assertEqual(self.memory[0], 1)
        self.assertEqual(len(self.table), 4096)
        for wave in range(8):
            for volume in range(16):
                row = self.table[(wave * 16 + volume) * 32:(wave * 16 + volume + 1) * 32]
                self.assertEqual(list(row), [128 + (value - 8) * volume
                                             for value in self.waveform[wave * 32:(wave + 1) * 32]])
        self.render()

    def test_all_waves_volumes_and_voice_positions(self) -> None:
        for voice in range(3):
            for wave in range(8):
                for volume in range(16):
                    volumes = [0, 0, 0]
                    volumes[voice] = volume
                    waves = bytearray(3)
                    waves[voice] = wave
                    self.stage(voice_registers([0x7F31, 0x13770, 0xAD90], volumes), waves)
                    self.render()

    def test_frequency_boundaries_and_no_phase_reset(self) -> None:
        for frequency in [0, 1, 15, 16, 255, 256, 4095, 4096, 65535, 65536, 0x7FFFF, 0xFFFFF]:
            self.stage(voice_registers([frequency] * 3, [15] * 3), bytes([0, 3, 7]))
            self.render()
        # Full rational-clock period, changing volume leaves running phases.
        self.stage(voice_registers([0xABCDE, 0x12340, 0xFFF0], [1, 0, 15]), bytes([6, 4, 2]))
        for _ in range(50):
            self.render()

    def test_random_presented_register_stream(self) -> None:
        randomizer = random.Random(0x82_126)
        for _ in range(192):
            self.stage(bytes(randomizer.randrange(256) for _ in range(16)),
                       bytes(randomizer.randrange(256) for _ in range(3)))
            self.render()

    def test_irq_memory_banks_decimal_and_vera_addresses(self) -> None:
        self.stage(voice_registers([0x12345, 0x23450, 0x34560], [15, 7, 9]), bytes([1, 4, 7]))
        for address in range(0x40, 0x70):
            self.memory.ram[address] = address ^ 0xA5
        for address in range(0x9F20, 0x9F3B):
            self.memory.ram[address] = address & 255
        self.memory.writes.clear()
        old_banks = [bytes(bank) for bank in self.memory.banks]
        self.memory[0] = 5
        self.cpu.p |= self.cpu.DECIMAL
        self.render()
        self.assertEqual(self.memory[0], 5)
        self.assertFalse(self.cpu.p & self.cpu.DECIMAL)
        self.assertEqual(old_banks, [bytes(bank) for bank in self.memory.banks])
        for address in range(0x40, 0x70):
            self.assertEqual(self.memory[address], address ^ 0xA5)
        self.assertFalse(self.memory.writes & set(range(0x9F20, 0x9F3B)))
        allowed = {0, 0x9F3D} | set(range(0x70, 0x7A)) | set(range(0x100, 0x200)) | set(range(0x600, 0x63E))
        self.assertLessEqual(self.memory.writes, allowed)

    def test_empty_fifo_diagnostic_and_bounded_recovery(self) -> None:
        self.memory.fifo.clear()
        self.assertEqual(self.memory[0x9F27] & 8, 8)
        batches = 1024 // (BATCH_SAMPLES * 2)
        for batch in range(batches):
            self.call("x16_audio_irq")
            self.assertEqual(len(self.memory.fifo), (batch + 1) * BATCH_SAMPLES * 2)
            self.assertEqual(self.memory[0x9F27] & 8, 8 if batch < batches - 1 else 0)
        self.assertEqual(self.memory[self.labels["x16_audio_underruns"]], 1)
        self.assertEqual(self.memory[self.labels["x16_audio_refills"]], batches)
        self.assertEqual(self.memory.dropped, 0)

    def test_interrupts_during_staging_publish_whole_voices(self) -> None:
        old_registers = voice_registers([0x1257, 0x17320, 0x278A0], [2, 8, 15])
        new_registers = voice_registers([0xABCDE, 0x1230, 0xFEDC0], [15, 3, 0])
        self.stage(old_registers, bytes([2, 5, 7]))
        self.memory.banks[1][0x100:0x110] = new_registers
        self.memory.banks[1][0x110:0x113] = bytes([6, 0, 4])
        self.cpu.p &= ~self.cpu.INTERRUPT
        self.cpu.stPushWord(0x01FF)
        self.cpu.pc = self.labels["x16_audio_stage"]
        instruction = 0
        interrupts = 0
        while self.cpu.pc != 0x0200:
            # Exercise interruptions throughout scratch calculation and after
            # publication, but respect the actual PHP/SEI/PLP critical section.
            if instruction % 13 == 0 and not self.cpu.p & self.cpu.INTERRUPT:
                saved = (self.cpu.pc, self.cpu.a, self.cpu.x, self.cpu.y, self.cpu.p, self.cpu.sp)
                active = bytes(self.memory.ram[0x600:0x612])
                old_model = copy.deepcopy(self.reference)
                new_model = copy.deepcopy(self.reference)
                new_model.stage(new_registers, bytes([6, 0, 4]))
                expected_old = old_model.samples(BATCH_SAMPLES)
                expected_new = new_model.samples(BATCH_SAMPLES)
                self.memory.fifo = deque([0] * (1024 - BATCH_SAMPLES * 2))
                start = len(self.memory.output)
                self.cpu.p |= self.cpu.INTERRUPT
                self.call("x16_audio_irq")
                actual = bytes(self.memory.output[start:])
                self.assertIn(actual, (expected_old, expected_new))
                self.reference = old_model if actual == expected_old else new_model
                self.assertEqual(bytes(self.memory.ram[0x600:0x612]), active)
                self.assertEqual(self.cpu.sp, saved[5])
                self.cpu.pc, self.cpu.a, self.cpu.x, self.cpu.y, self.cpu.p, self.cpu.sp = saved
                interrupts += 1
                type(self).samples_checked += BATCH_SAMPLES
            self.cpu.step()
            instruction += 1
            self.assertLess(instruction, 2000)
        self.assertGreater(interrupts, 20)
        self.reference.stage(new_registers, bytes([6, 0, 4]))
        self.render()


if __name__ == "__main__":
    unittest.main(verbosity=2)
