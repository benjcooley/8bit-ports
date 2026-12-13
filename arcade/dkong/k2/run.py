"""Build and play the native Donkey Kong K2 PGZ using local display and sound data."""
import argparse
import json
from pathlib import Path
import runpy
import subprocess

import audio
import graphics

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
ROOT = HERE.parents[3]
BUILD = ROOT / 'build/dkong-k2'
EMU = ROOT / 'emulators/wildbitsk2-emu/target/release/k2emu'
CC8B = ROOT / 'compiler/target/release/cc8b'


def program():
    source = BUILD / 'dkong-k2.c'
    binary = source.with_suffix('.bin')
    source.write_text((HERE / 'adapter.c').read_text().replace(
        '#include "../dkong_arcade.c"', (GAME / 'dkong_arcade.c').read_text()))
    subprocess.run([CC8B, '--target', '65816', '--whole-program', '--link', '--stats',
                    '--entry', 'k2_game', source, '-o', binary], check=True)
    layout = json.loads(binary.with_suffix('.json').read_text())
    code = binary.read_bytes()
    entry = layout['exports']['k2_game']['entry']
    # PGZ cold boot supplies zero-filled RAM. Enter native mode, enable
    # timer interrupts and enter the nonreturning game loop.
    boot = layout['rom_origin'] + len(code)
    stub = b'\x18\xfb\x58\x20' + entry.to_bytes(2, 'little') + b'\xdb'
    if (layout['zero_page_origin'] < 0x40 or layout['ram_origin'] < 0x200 or
            layout['initialized_ram_bytes'] or layout['rom_bytes'] != len(code)
            or boot + len(stub) > 0x9400):
        raise ValueError('Linked program overlaps K2 tables, IRQ scratch or stack')
    return boot, (layout['rom_origin'], code + stub)


def mixer():
    cfg = BUILD / 'mixer.cfg'
    obj = BUILD / 'mixer.o'
    binary = BUILD / 'mixer.bin'
    cfg.write_text('MEMORY { IRQ: start=$E000, size=$0400, file=%O; }\n'
                   'SEGMENTS { CODE: load=IRQ, type=ro; }\n')
    subprocess.run(['ca65', HERE / 'mixer.s', '-o', obj], check=True)
    subprocess.run(['ld65', '-C', cfg, obj, '-o', binary], check=True)
    yield 0xe000, binary.read_bytes()
    yield 0xffee, b'\x00\xe0'


def video(chips):
    # VICKY counts consecutive SRAM banks. CPU-side PGZ addresses
    # select four 512 KiB windows, spaced 2 MiB apart.
    for address, block in graphics.segments(chips):
        window, offset = divmod(address, 0x80000)
        yield (window << 21) + offset, block


def build(chips):
    BUILD.mkdir(parents=True, exist_ok=True)
    boot, game = program()
    segment = runpy.run_path(str(ROOT / 'tools/k2/pack.py'))['segment']
    pgz = BUILD / 'dkong-k2.pgz'
    image = bytearray(b'Z')
    limit = 0x200
    for address, block in sorted([game, *mixer(), *video(chips),
                                  *audio.segments(chips, BUILD)]):
        end = address + len(block)
        if (address < limit or not block or end > 0x680000
                or (address & 0x1fffff) + len(block) > 0x80000
                or address < 0xe000 and end > 0xc000):
            raise ValueError(f'Bad K2 segment at ${address:06x}')
        image.extend(segment(address, block))
        limit = end
    image.extend(segment(boot))
    pgz.write_bytes(image)
    print(f'{pgz} ({len(image):,} bytes)', flush=True)
    return pgz


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive', nargs='?', type=Path, default=Path.home() / 'Downloads/dkong.zip')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--build', action='store_true', help='Only package the PGZ')
    mode.add_argument('--check', action='store_true', help='Compare desktop and K2 replays')
    args = parser.parse_args()
    chips = runpy.run_path(str(GAME / 'preview/run.py'))['assets'](args.archive)
    pgz = build(chips)
    if args.check:
        from check import verify
        verify(chips, BUILD, EMU, pgz)
    elif not args.build:
        subprocess.run([EMU, pgz, '--rotate', 'right'], check=True)


if __name__ == '__main__':
    main()
