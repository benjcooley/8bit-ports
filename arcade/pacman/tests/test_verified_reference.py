"""Exercise the oracle reader with synthetic banks and no game files or Git history."""
from dataclasses import replace
import hashlib
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

import verified_reference as reader


class ProgramTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.archive = self.root / "Downloads/pacman.zip"
        self.flat = self.root / "build/rom-analysis/pacman_arcade.bin"
        self.banks = [bytes([n]) * 4096 for n in range(1, 5)]
        self.image = b"".join(self.banks)
        identities = [(i * 4096, f"{zlib.crc32(bank):08x}", hashlib.sha1(bank).hexdigest())
                      for i, bank in enumerate(self.banks)]
        program = replace(reader.PROGRAMS["pacman"]["maincpu"], chips=tuple(
            (int(crc, 16), 4096, (address,)) for address, crc, _ in identities))
        for change in (patch.object(reader, "ROOT", self.root),
                       patch.object(reader, "PROGRAM_BANKS", identities),
                       patch.object(reader, "PROGRAMS", {"pacman": {"maincpu": program}}),
                       patch.dict(os.environ, {"HOME": str(self.root)})):
            change.start()
            self.addCleanup(change.stop)
        os.environ.pop("PACMAN_ROM", None)

    def test_sources_and_ranges(self):
        self.flat.parent.mkdir(parents=True)
        self.flat.write_bytes(self.image)
        self.assertEqual(reader.verified_program_bytes(), self.image)
        self.flat.write_bytes(b"truncated")
        self.archive.parent.mkdir()
        with zipfile.ZipFile(self.archive, "w") as archive:
            for i in reversed(range(4)):
                archive.writestr(f"chip-{i}", self.banks[i])
        expected = bytearray(len(self.image))
        expected[4095:4097] = self.image[4095:4097]
        self.assertEqual(reader.reference_image([(4095, 4097)]), expected)
        os.environ["PACMAN_ROM"] = str(self.flat.relative_to(self.root))
        with self.assertRaisesRegex(ValueError, "16384"):
            reader.verified_program_bytes()
        os.environ["PACMAN_ROM"] = str(self.root / "absent.bin")
        with self.assertRaises(FileNotFoundError):
            reader.verified_program_bytes()

    def test_every_bank_checked_even_outside_selected_range(self):
        self.flat.parent.mkdir(parents=True)
        self.flat.write_bytes(self.image[:-1] + b"!")
        with self.assertRaisesRegex(ValueError, "3000"):
            reader.reference_image([(0, 1)])
        self.flat.write_bytes(self.image)
        address, crc, _ = reader.PROGRAM_BANKS[-1]
        reader.PROGRAM_BANKS[-1] = (address, crc, "0" * 40)
        with self.assertRaisesRegex(ValueError, "3000"):
            reader.reference_image([(0, 1)])

    def test_missing_inputs_explain_the_override(self):
        with self.assertRaisesRegex(FileNotFoundError, "PACMAN_ROM"):
            reader.verified_program_bytes()


if __name__ == "__main__":
    unittest.main()
