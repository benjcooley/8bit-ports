#!/usr/bin/env python3
"""Check embedded art against published IDs and the optional local fixture.

Metadata: MAME src/mame/pacman/pacman.cpp, ROM_START(pacman), retrieved
2026-12-11. No ROM data is downloaded by this check.
"""
import hashlib
from pathlib import Path
import re
import zlib

HERE = Path(__file__).resolve().parent
ARCADE = HERE.parent
IDENTITIES = {
    "asset_tiles": (4096, "0c944964", "06ef227747a440831c9a3a613b76693d52a2f0a9"),
    "asset_sprites": (4096, "958fedf9", "4a937ac02216ea8c96477d4a15522070507fb599"),
    "asset_hwcolors": (32, "2fc650bd", "8d0268dee78e47c712202b0ec4f1f51109b1f2a5"),
    "asset_palette": (256, "3eb3a8e4", "19097b5f60d1030f8b82d9f1d3a241f93e5c75d6"),
}

def extract(source, name):
    match = re.search(r"static const uint8_t " + name + r"\[\d+\] = \{(.*?)\n\};", source, re.S)
    assert match, name
    return bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]+)", match[1]))

def main():
    embedded = (ARCADE / "pacman_arcade.c").read_text()
    fixture = ARCADE.parents[2] / "tests/fixtures/pacman/pacman.c"
    original = fixture.read_text() if fixture.exists() else None
    for name, (length, crc, sha1) in IDENTITIES.items():
        data = extract(embedded, name)
        if original is not None:
            assert data == extract(original, name), name + " differs from the desktop fixture"
        assert len(data) == length
        assert f"{zlib.crc32(data):08x}" == crc, name + " CRC32"
        assert hashlib.sha1(data).hexdigest() == sha1, name + " SHA1"
        print(name, length, "bytes; original Pac-Man CRC32/SHA1 verified")

if __name__ == "__main__":
    main()
