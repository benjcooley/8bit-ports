#!/usr/bin/env python3
"""Check direct-start gameplay integration invariants under ordinary C compilers."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile

import run as suite
from verified_reference import ROOT, reference_image

HERE = Path(__file__).resolve().parent


def run(base, sanitize):
    # Read the actual original CALL order and the original timer/clock data.
    # Do not derive expected READY latency from the translated C's constants.
    image = reference_image([(0x0219, 0x0221), (0x08B7, 0x08BF), (0x08EB, 0x090D)])
    order = []
    for address in range(0x08EB, 0x090C, 3):
        assert image[address] == 0xCD, f'expected original CALL at {address:04x}'
        order.append(image[address + 1] | image[address + 2] << 8)
    assert order == [0x1017, 0x1017, 0x13DD, 0x0C42, 0x0E23, 0x0E36,
                     0x0AC3, 0x0BD6, 0x0C0D, 0x0E6C, 0x0EAD]
    assert image[0x090C] == 0xC9
    assert image[0x08B7:0x08BF] == bytes([0xF7, 0x54, 0, 0, 0xF7, 0x54, 6, 0])
    countdown, radix = image[0x08B8], image[0x0219]
    assert countdown >> 6 == 1 and radix == 6
    (base / 'playable_reference.h').write_text(
        f'enum {{ ORIGINAL_ACTIVE_SUBSTEPS = {order.count(0x1017)}, '
        f'ORIGINAL_READY_COUNTDOWN = {countdown}, ORIGINAL_CADENCE_RADIX = {radix}, '
        f'ORIGINAL_READY_FRAMES = {(countdown & 63) * radix} }};\n')
    print('Original active sequence:', ','.join(f'{entry:04x}' for entry in order), flush=True)
    source = HERE.parent / 'pacman_arcade.c'
    print('Production source SHA-256:', hashlib.sha256(source.read_bytes()).hexdigest(), flush=True)
    print('Schedule image SHA-256:', hashlib.sha256(image).hexdigest(), flush=True)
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
                        '-I', str(base), str(HERE / 'test_playable.c'),
                        '-o', str(output)], check=True)
        print('Compiler:', compiler, name, flush=True)
        subprocess.run([str(output)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--output-dir', type=Path)
    args = parser.parse_args()
    if args.output_dir is None:
        with tempfile.TemporaryDirectory(prefix='pacman-playable-') as temporary:
            run(Path(temporary), args.sanitize)
    else:
        base = args.output_dir.resolve()
        base.mkdir(parents=True, exist_ok=True)
        run(base, args.sanitize)


if __name__ == '__main__':
    main()
