#!/usr/bin/env python3
"""Validate the native port with the repository's real X16 emulator.

Two independent paths are deliberate: `replay` runs the linked game's native
routines in the emulator's banked 65C02 testbench and compares every canonical
state byte with Clang and GCC; `smoke` boots the unmodified distributed PRG via
HostFS, supplies KERNAL text input, and records video/audio/CPU/bank evidence.
Neither path modifies the emulator or attaches to a user's running instance.
"""
from __future__ import annotations

import argparse
import array
import hashlib
import json
import os
from pathlib import Path
import queue
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
import wave

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def labels(path):
    result = {}
    for line in Path(path).read_text().splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[0] == 'al':
            result[parts[2].lstrip('.')] = int(parts[1], 16)
    return result


def prg(path):
    data = Path(path).read_bytes()
    if len(data) < 3:
        raise ValueError(f'Empty PRG: {path}')
    return int.from_bytes(data[:2], 'little'), data[2:]


def isolated_runtime(emulator, output):
    """SDL_GetBasePath controls screenshots/logs, so copy the executable too."""
    runtime = output / 'runtime'
    runtime.mkdir(parents=True, exist_ok=True)
    target = runtime / 'x16emu'
    shutil.copy2(emulator, target)
    return target


def environment():
    return dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy',
                SDL_RENDER_DRIVER='software')


class Testbench:
    """The documented STM/RQM/RUN stdin protocol, with bounded waits.

    A reader thread drains replies while large memory loads are being written;
    otherwise two full pipe buffers can deadlock a perfectly healthy emulator.
    """
    def __init__(self, executable, rom, output):
        self.output = output
        self.lines = queue.Queue()
        self.stderr = (output / 'testbench-stderr.log').open('wb')
        self.transcript = (output / 'testbench-stdout.log').open('w')
        self.command = [str(executable), '-rom', str(rom), '-testbench', '-warp',
                        '-log-file', str(output / 'testbench-emulator.log')]
        self.process = subprocess.Popen(self.command, cwd=output,
                                        env=environment(), stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, stderr=self.stderr,
                                        text=True, bufsize=1)
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()
        self._expect('RDY', 10)

    def _read(self):
        for line in self.process.stdout:
            line = line.strip()
            if line == 'RDY' or re.fullmatch('[0-9a-fA-F]+', line):
                self.lines.put(line)
            else:
                self.transcript.write(line + '\n')
                self.transcript.flush()
                if line.startswith('ERR'):
                    self.lines.put(line)
        self.lines.put(None)

    def _line(self, timeout=10):
        try:
            line = self.lines.get(timeout=timeout)
        except queue.Empty:
            raise TimeoutError('X16 testbench reply timeout; inspect emulator logs') from None
        if line is None:
            raise RuntimeError(f'X16 exited with {self.process.poll()}')
        if line.startswith('ERR'):
            raise RuntimeError(line)
        return line

    def _expect(self, expected, timeout=10):
        line = self._line(timeout)
        if line != expected:
            raise RuntimeError(f'Expected {expected!r}, received {line!r}')

    def batch(self, commands, ready=True):
        if not commands:
            return []
        self.process.stdin.write(''.join(command + '\n' for command in commands))
        self.process.stdin.flush()
        if ready:
            for _ in commands:
                self._expect('RDY')
            return []
        return [int(self._line(), 16) for _ in commands]

    def write(self, address, data):
        data = bytes(data)
        if not 0 <= address <= address + len(data) <= 65536:
            raise ValueError('Memory write crosses CPU address space')
        for start in range(0, len(data), 1024):
            self.batch([f'STM {address+i:04X} {data[i]:02X}'
                        for i in range(start, min(start+1024, len(data)))])

    def read(self, address, length):
        if not 0 <= address <= address + length <= 65536:
            raise ValueError('Memory read crosses CPU address space')
        result = bytearray()
        for start in range(0, length, 1024):
            result.extend(self.batch([f'RQM {address+i:04X}'
                                     for i in range(start, min(start+1024, length))], False))
        return bytes(result)

    def call(self, address):
        self.batch([f'RUN {address:04X}'])

    def write_vera(self, address, data):
        self.write(0x9F25, [0])
        self.write(0x9F20, [address & 255, address >> 8 & 255,
                          0x10 | (address >> 16 & 1)])
        for start in range(0, len(data), 1024):
            self.batch([f'STM 9F23 {value:02X}' for value in data[start:start+1024]])

    def close(self):
        if self.process.poll() is None:
            self.process.stdin.close()
            try:
                self.process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.process.terminate()
                self.process.wait(timeout=3)
        self.reader.join(timeout=1)
        self.process.stdout.close()
        self.transcript.close()
        self.stderr.close()


def packed_game_size():
    # Existing canonical probe expands every uint8/16/32 field by value.
    sys.path.insert(0, str(HERE.parent / 'tests'))
    from make_playable_fixture import probe
    _, size = probe((HERE.parent / 'pacman_arcade.c').read_text())
    return size - 24 - 2048


def fixture(output, invincible=False):
    """Independent host compilers agree before the emulator is compared."""
    sys.path.insert(0, str(HERE.parent / 'tests'))
    from make_playable_fixture import probe, compilers
    source = (HERE.parent / 'pacman_arcade.c').read_text()
    extra, snapshot_size = probe(source)
    extra = extra[:extra.index('void playable_action')]
    driver = r'''
#include <stdio.h>
#include <stdlib.h>
static unsigned frame;
static void emit(uint8_t action,uint8_t a,uint8_t b) {
    uint8_t header[4]={action,a,b,(uint8_t)(action==0u||frame%32u==0u)};
    if(action==0u)arcade_boot();else arcade_frame(a,b);
    if(arcade_game.runtime_fault)exit(2);
    if(fwrite(header,1,4,stdout)!=4)exit(3);
    if(header[3]){playable_probe();if(fwrite(playable_output,1,sizeof playable_output,stdout)!=sizeof playable_output)exit(4);}
    ++frame;
}
static void frames(unsigned n,uint8_t a,uint8_t b){while(n--)emit(1u,a,b);}
static void coin(void){frames(3u,0xdfu,0x7fu);frames(20u,0xffu,0x7fu);}
int main(void){
    if(fwrite("X16RPLY1",1,8,stdout)!=8)return 1;
    putchar(sizeof playable_output&255u);putchar(sizeof playable_output>>8);
    emit(0u,255u,127u);frames(1100u,255u,127u);
    coin();if(arcade_game.credits!=1u||arcade_game.game_mode!=2u)return 5;
    frames(1u,255u,95u);frames(360u,255u,127u);
    if(arcade_game.game_mode!=3u||arcade_game.two_players!=0u)return 6;
    frames(90u,254u,127u);frames(90u,253u,127u);
    frames(90u,247u,127u);frames(90u,251u,127u);
    emit(0u,255u,127u);frames(16u,255u,127u);coin();coin();
    if(arcade_game.credits!=2u||arcade_game.game_mode!=2u)return 7;
    frames(1u,255u,63u);frames(400u,255u,127u);
    if(arcade_game.game_mode!=3u||arcade_game.two_players!=1u)return 8;
    return ferror(stdout)?1:0;
}
'''
    path = output / 'host-fixture.c'
    rules = '#define ARCADE_INVINCIBLE 1\n' if invincible else ''
    path.write_text(rules + source + extra + driver)
    streams = []
    compiler_names = compilers()
    for i, cc in enumerate(compiler_names):
        executable = output / f'host-fixture-{i}'
        subprocess.run([cc, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-pedantic', '-I', str(ROOT / 'compiler/include'),
                        str(path), '-o', str(executable)], check=True)
        streams.append(subprocess.check_output([str(executable)]))
    if len(streams) < 2 or any(data != streams[0] for data in streams[1:]):
        raise AssertionError('Independent Clang/GCC canonical fixtures disagree')
    (output / 'expected.bin').write_bytes(streams[0])
    return streams[0], snapshot_size, compiler_names


def canonical(bench, names, game_bytes):
    data = bytearray(bench.read(names['arcade_game'], game_bytes))
    images = bench.read(names['arcade_sprite_output'], 12)
    positions = bench.read(names['arcade_sprite_output_pixel'], 12)
    for index in range(6):
        data.extend(images[index*2:index*2+2])
        data.extend(positions[index*2:index*2+2])
    data.extend(bench.read(names['arcade_video_tiles'], 1024))
    data.extend(bench.read(names['arcade_video_colors'], 1024))
    return bytes(data)


def replay(args, executable):
    names = labels(args.build / 'pacman.lbl')
    expected, snapshot_size, hosts = fixture(args.output, args.invincible)
    game_bytes = packed_game_size()
    bench = Testbench(executable, args.rom, args.output)
    count = snapshots = frames = 0
    started = time.monotonic()
    try:
        # Disable IRQ during isolated subroutine comparisons. Normal boot smoke
        # separately exercises the real loader, IRQ chain, and frame scheduler.
        bench.batch(['SST 24', 'SSP FF', 'RAM 01'])
        origin, data = prg(args.build / 'PACMAN.PRG')
        if origin < 0x801 or origin + len(data) > 0x9F00:
            raise AssertionError('Fixed program overlaps system RAM or I/O')
        bench.write(origin, data)
        bank_origin, bank_data = prg(args.build / 'X16CORE.BIN')
        if not 0xA000 <= bank_origin < bank_origin + len(bank_data) <= 0xC000:
            raise AssertionError('Core data crosses the bank window')
        bench.write(bank_origin, bank_data)
        bss, bss_size = names['__BSS_RUN__'], names['__BSS_SIZE__']
        bench.write(bss, bytes(bss_size))
        # Guards surround allocated core objects. Bank2 is independently filled
        # so a stray bank change cannot silently succeed against zero memory.
        guard_start = max(bss+bss_size, bank_origin+len(bank_data))
        guard = bytes([0xA5]) * (0xC000-guard_start)
        bench.write(guard_start, guard)
        bench.batch(['RAM 02', 'FLM A000 BFFF 5A', 'RAM 01'])
        wave_origin, wave_data = 0xA000, b''
        if args.irq:
            wave_origin, wave_data = prg(args.build/'X16WAVE.BIN')
            bench.batch(['RAM 02'])
            bench.write(wave_origin, wave_data)
            bench.batch(['RAM 01'])
            for name, address in [('X16TILES.BIN',0), ('X16SPR.BIN',0x8000),
                                  ('X16PAL.BIN',0x1FA00)]:
                _, asset = prg(args.build/name)
                bench.write_vera(address, asset)
            bench.write(0x400, bytes(0x400))
            bench.write(names['x16_min_sp'], [255])
        else:
            bench.write(0x200, bytes([0x3C])*0x601)
        zp_guards = [(2, bench.read(2, 0x3E)), (0x55, bench.read(0x55, 0xAB))]
        bench.write(0x100, bytes([0xA5])*256)
        installed = False
        cursor = 10
        while cursor < len(expected):
            action, port0, port1, capture = expected[cursor:cursor+4]
            cursor += 4
            if action == 0:
                bench.call(names['arcade_boot'])
                if args.irq and not installed:
                    bench.call(names['x16_video_init'])
                    bench.call(names['x16_irq_install'])
                    bench.batch(['SST 20'])
                    installed = True
            else:
                bench.write(names['arcade_frame__arg0'], [port0])
                bench.write(names['arcade_frame__arg1'], [port1])
                bench.call(names['arcade_frame'])
                if args.irq:
                    bench.call(names['x16_audio_stage'])
                    bench.call(names['x16_video_present'])
                frames += 1
            if capture:
                wanted = expected[cursor:cursor+snapshot_size]
                actual = canonical(bench, names, game_bytes)
                if actual != wanted:
                    (args.output / 'actual-failed.bin').write_bytes(actual)
                    (args.output / 'expected-failed.bin').write_bytes(wanted)
                    offset = next(i for i,(a,b) in enumerate(zip(actual,wanted)) if a != b)
                    raise AssertionError(f'Record {count}, canonical byte {offset}: X16 {actual[offset]:02x}, host {wanted[offset]:02x}')
                if bench.read(0, 1) != b'\x01':
                    raise AssertionError(f'Core changed RAM bank at record {count}')
                if bench.read(guard_start, len(guard)) != guard:
                    raise AssertionError(f'Core overwrote bank1 tail guard at record {count}')
                if not args.irq:
                    for address, saved in zp_guards:
                        if bench.read(address, len(saved)) != saved:
                            raise AssertionError(f'Core overwrote system zero page at record {count}')
                cursor += snapshot_size
                snapshots += 1
            count += 1
        if bench.read(origin, len(data)) != data:
            raise AssertionError('Core modified fixed executable code')
        if bench.read(bank_origin, len(bank_data)) != bank_data:
            raise AssertionError('Core modified constant bank1 data')
        if not args.irq and bench.read(0x200, 0x601) != bytes([0x3C])*0x601:
            raise AssertionError('Core wrote outside its allocations into low RAM')
        stack = bench.read(0x100,256)
        lowest = next(i for i,value in enumerate(stack) if value != 0xA5)
        if lowest < 128:
            raise AssertionError(f'Native stack consumed more than128 bytes: lowest=${0x100+lowest:04X}')
        irq_metrics = None
        if args.irq:
            irq_metrics = {
                'audio_refills':int.from_bytes(bench.read(names['x16_audio_refills'],2),'little'),
                'audio_underruns':bench.read(names['x16_audio_underruns'],1)[0],
                'min_sp_at_irq_entry':bench.read(names['x16_min_sp'],1)[0],
                'pending_game_ticks':bench.read(names['x16_pending_ticks'],1)[0],
                'vera_video_audio_clocked':False,
            }
            if irq_metrics['min_sp_at_irq_entry'] == 255 or irq_metrics['pending_game_ticks'] == 0:
                raise AssertionError('IRQ replay did not service VIA timer interrupts')
        bench.batch(['RAM 02'])
        expected_bank2 = bytearray([0x5A])*8192
        expected_bank2[wave_origin-0xA000:wave_origin-0xA000+len(wave_data)] = wave_data
        if bench.read(0xA000, 8192) != expected_bank2:
            raise AssertionError('Core wrote outside bank1 into bank2')
        bench.batch(['RAM 01'])
        report = dict(status='passed', frames=frames, records=count,
                      canonical_snapshots=snapshots, canonical_bytes=snapshot_size,
                      elapsed_seconds=round(time.monotonic()-started, 3),
                      host_compilers=hosts, command=bench.command,
                      irq_enabled=args.irq, irq=irq_metrics,
                      stack_lowest_changed_address=0x100+lowest,
                      stack_observed_bytes=256-lowest,
                      checks=['exact canonical host state', 'bank1 preserved',
                              'bank1 tail guard', 'bank2 guard', 'fixed code unchanged',
                              'constant data unchanged', 'stack lower128-byte guard']+
                             ([] if args.irq else ['system zero page preserved','low RAM guard']),
                      scope=('Native core plus video-register writes and VIA timer IRQ in actual X16 testbench. Testbench skips VERA raster/audio clocking; full runtime dump validates those separately.'
                             if args.irq else 'Native core in actual X16 testbench; loader/IRQ/video/audio are tested separately'))
        (args.output / 'replay.json').write_text(json.dumps(report, indent=2)+'\n')
        print(json.dumps(report, indent=2), flush=True)
    finally:
        bench.close()


def http(port, path, body=None):
    data = None if body is None else json.dumps(body).encode()
    request = urllib.request.Request(f'http://127.0.0.1:{port}{path}', data,
                                     {'Content-Type': 'application/json'})
    with urllib.request.urlopen(request, timeout=12) as response:
        result = json.load(response)
    if result.get('success') is False or result.get('status') == 'error':
        raise RuntimeError(f'{path}: {result}')
    return result


def captured_audio(raw, output):
    """Recover *only* RIFF sizes after old MCP shutdown skips WAV finalization.

    The source recording is retained verbatim, and all captured PCM bytes are
    copied unchanged. No synthesis, resampling, or silence removal occurs here.
    """
    data = raw.read_bytes()
    if data[:4] != b'RIFF' or data[8:16] != b'WAVEfmt ' or data[36:40] != b'data':
        raise ValueError('Unexpected emulator WAV format')
    channels, rate, _, align, bits = struct.unpack_from('<HIIHH', data, 22)
    payload = data[44:]
    payload = payload[:len(payload)//align*align]
    target = output / 'audio.wav'
    with wave.open(str(target), 'wb') as wav:
        wav.setnchannels(channels); wav.setsampwidth(bits//8); wav.setframerate(rate)
        wav.writeframes(payload)
    samples = array.array('h', payload)
    if sys.byteorder != 'little': samples.byteswap()
    return dict(path=str(target), raw_path=str(raw), channels=channels,
                sample_rate=rate, sample_frames=len(payload)//align,
                nonzero_samples=sum(sample != 0 for sample in samples),
                peak=max(map(abs, samples), default=0),
                riff_sizes_recovered=True, pcm_unchanged=True)


def smoke(args, executable):
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0)); port = sock.getsockname()[1]
    command = [str(executable), '-rom', str(args.rom), '-fsroot', str(args.build),
               '-startin', str(args.build), '-prg', str(args.build/'PACMAN.PRG'),
               '-run', '-mcp', str(port), '-gif', str(args.output/'video.gif'),
               '-wav', str(args.output/'audio-raw.wav'), '-log-file',
               str(args.output/'smoke-emulator.log')]
    report = {'command': command, 'checkpoints': [], 'input': [],
              'limitations': ['MCP special keys and direct memory endpoints are unavailable in this emulator build; text input uses the real KERNAL queue.',
                              'MCP CPU register/cycle JSON uses a stale register-structure ABI and is unreliable; only images and bank accessor results are used.']}
    log = (args.output/'smoke-stderr.log').open('wb')
    process = subprocess.Popen(command, cwd=args.output, env=environment(),
                               stdout=log, stderr=subprocess.STDOUT)
    started = time.monotonic()
    try:
        deadline = started+10
        while True:
            if process.poll() is not None:
                raise RuntimeError(f'Emulator exited during startup: {process.returncode}')
            try:
                http(port, '/status'); break
            except urllib.error.URLError:
                if time.monotonic() >= deadline: raise TimeoutError('MCP startup') from None
                time.sleep(.05)
        def capture(name):
            snapshot = http(port, '/snapshot', {})
            relative = snapshot['path'].removeprefix('screenshot/')
            source = executable.parent/'resources/screenshots'/relative
            target = args.output/f'{name}.png'
            shutil.copy2(source, target)
            snapshot.update(name=name, screenshot=str(target),
                            cpu_fields_reliable=False,
                            elapsed_seconds=round(time.monotonic()-started, 3))
            report['checkpoints'].append(snapshot)
            print(f'Captured {name}: {snapshot.get("data", {}).get("memory", {})}', flush=True)
        def type_text(text):
            http(port, '/api/keyboard/type', {'text':text})
            report['input'].append({'text':text,'seconds':round(time.monotonic()-started,3)})
        time.sleep(args.boot_wait); capture('attract')
        for _ in range(args.players):
            type_text('5'); time.sleep(1)
        capture('credit')
        type_text(str(args.players)); time.sleep(5); capture('ready-or-play')
        for direction in 'wasd':
            type_text(direction); time.sleep(1)
        capture('playing')
        report['status'] = 'captured'
    finally:
        if process.poll() is None:
            try: http(port, '/shutdown', {})
            except (OSError, RuntimeError): pass
            try: process.wait(timeout=4)
            except subprocess.TimeoutExpired:
                process.terminate(); process.wait(timeout=3)
        log.close()
        report['emulator_exit_code'] = process.returncode
        if process.returncode != 0:
            report['limitations'].append('Existing emulator MCP shutdown exited abnormally; retain raw capture and recover WAV sizes without changing PCM.')
        raw = args.output/'audio-raw.wav'
        if raw.exists(): report['audio'] = captured_audio(raw, args.output)
        (args.output/'smoke.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({'status':report['status'],
                      'checkpoints':[item['screenshot'] for item in report['checkpoints']],
                      'audio':report.get('audio'),
                      'report':str(args.output/'smoke.json')}, indent=2), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['replay','smoke'])
    parser.add_argument('--build', type=Path, default=ROOT/'build/arcade-x16')
    parser.add_argument('--output', type=Path, default=ROOT/'build/x16-native-validation')
    parser.add_argument('--emulator', type=Path, default=ROOT/'emulator/x16emu')
    parser.add_argument('--rom', type=Path, default=ROOT/'emulator/rom.bin')
    parser.add_argument('--boot-wait', type=float, default=4)
    parser.add_argument('--invincible', action='store_true',
                        help='Compare a practice build with the same host collision rules')
    parser.add_argument('--players', type=int, choices=[1,2], default=1,
                        help='Smoke-test a paid one- or two-player start')
    parser.add_argument('--irq', action='store_true',
                        help='Replay with VIA timer interrupts; testbench does not clock VERA/audio')
    args = parser.parse_args()
    for name in ('build','output','emulator','rom'):
        setattr(args, name, getattr(args,name).resolve())
    args.output.mkdir(parents=True, exist_ok=True)
    executable = isolated_runtime(args.emulator, args.output)
    provenance = {name: {'path':str(path),'sha256':sha256(path)} for name,path in
                  [('emulator',args.emulator),('rom',args.rom),('prg',args.build/'PACMAN.PRG')]}
    for path in sorted(args.build.glob('*.BIN')):
        provenance[path.name] = {'path':str(path),'sha256':sha256(path)}
    (args.output/'provenance.json').write_text(json.dumps(provenance,indent=2)+'\n')
    (replay if args.mode=='replay' else smoke)(args, executable)


if __name__ == '__main__':
    main()
