#!/usr/bin/env python3
"""Verify integrated display helpers against selected original instructions.

The generated reference image is confined to the test artifact directory.
The C harness includes the actual game source, never copied helper bodies.
"""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

import run as suite
from verified_reference import ROOT, reference_image

HERE = Path(__file__).resolve().parent
CODE = [(0x0008, 0x0028), (0x23ED, 0x2419), (0x24D7, 0x253D),
        (0x2B4A, 0x2BA1), (0x2BCD, 0x2CC1)]
DATA = [(0x36A5, 0x3E60), (0x3B08, 0x3B30)]


def run(base, sanitize):
    image = reference_image(CODE + DATA)
    rows = [','.join(str(value) for value in image[start:start + 16])
            for start in range(0, len(image), 16)]
    ranges = ','.join('{' + str(begin) + ',' + str(end) + '}'
                      for begin, end in CODE)
    (base / 'runtime_reference.h').write_text(
        'static const uint8_t reference[16384] = {\n' + ',\n'.join(rows) +
        '\n};\nstatic const uint16_t code_ranges[][2] = {' + ranges + '};\n')
    source = ROOT / 'ports/arcade/pacman/pacman_arcade.c'
    print('Production source SHA-256:', hashlib.sha256(source.read_bytes()).hexdigest(), flush=True)
    print('Selected image SHA-256:', hashlib.sha256(image).hexdigest(), flush=True)
    configurations = [(compiler, ['-O2'], 'host-' + str(index))
                      for index, compiler in enumerate(suite.compilers())]
    if sanitize:
        clang = shutil.which('clang')
        if clang is None:
            raise RuntimeError('Clang is required for sanitizer validation')
        configurations.append((clang, ['-O1', '-g', '-fsanitize=address,undefined',
                                       '-fno-omit-frame-pointer'], 'sanitized'))
    for compiler, extra, name in configurations:
        output = base / name
        subprocess.run([compiler, '-std=c99', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', *extra, '-I', str(ROOT / 'compiler/include'),
                        '-I', str(base), str(HERE / 'test_runtime.c'),
                        '-o', str(output)], check=True)
        print('Compiler:', compiler, name, flush=True)
        subprocess.run([str(output)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--output-dir', type=Path, help='retain generated test artifacts')
    args = parser.parse_args()
    if args.output_dir is None:
        with tempfile.TemporaryDirectory(prefix='pacman-runtime-') as temporary:
            run(Path(temporary), args.sanitize)
    else:
        output = args.output_dir.resolve()
        output.mkdir(parents=True, exist_ok=True)
        run(output, args.sanitize)


if __name__ == '__main__':
    main()
