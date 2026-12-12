#!/usr/bin/env python3
"""Build bank2's amplitude table from the C game's original waveform PROM."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[4]
CORE = ROOT / "ports/arcade/pacman/pacman_arcade.c"


def original_waveform(cc: str = "cc") -> bytes:
    """Ask an ordinary C compiler to extract the canonical array, without regex."""
    with tempfile.TemporaryDirectory(prefix="x16-waveform-") as directory:
        source = Path(directory) / "waveform.c"
        program = Path(directory) / "waveform"
        source.write_text(
            '#include <stdio.h>\n'
            '#include "pacman_arcade.c"\n'
            'int main(void) { return fwrite(arcade_sound_wavetable, 1, 256, stdout)'
            ' == 256 ? 0 : 1; }\n'
        )
        subprocess.run(
            [cc, "-std=c99", "-O2", "-I", str(CORE.parent), "-I",
             str(ROOT / "compiler/include"), str(source), "-o", str(program)],
            check=True,
        )
        waveform = subprocess.check_output([str(program)])
    if len(waveform) != 256 or any(value > 15 for value in waveform):
        raise ValueError("expected the original 256 four-bit waveform samples")
    return waveform


def amplitude_table(waveform: bytes) -> bytes:
    """Keep exact signed wave*volume products, biased into unsigned bytes."""
    return bytes(
        128 + (waveform[wave * 32 + sample] - 8) * volume
        for wave in range(8)
        for volume in range(16)
        for sample in range(32)
    )


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="KERNAL-loadable bank2 file")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    args = parser.parse_args()
    data = amplitude_table(original_waveform(args.cc))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(b"\x00\xa0" + data)
    print(f"{args.output}: {len(data)} amplitude bytes, load address $A000, RAM bank2")


if __name__ == "__main__":
    main()
