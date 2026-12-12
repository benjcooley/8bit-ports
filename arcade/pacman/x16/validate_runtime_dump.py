#!/usr/bin/env python3
"""Measure the complete running X16 application using an explicit test PRG copy.

The unmodified release PRG is never overwritten. A small appended 65C02 probe
poisons unused memory, observes the real frame counter, and exits through the
emulator's documented $FFFF dump boundary. Unlike -testbench, normal execution
clocks video, PCM, VIA, and KERNAL interrupts. Every patch is recorded in JSON.
"""
import argparse
import json
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import tempfile
import time
import wave

from validate_emulator import ROOT, environment, http, isolated_runtime, labels, prg, sha256


def bank1_tail_poison(start):
    """Emit a bounded bank-1 guard fill, including an empty or whole-bank tail.

    Each indexed loop writes at most 256 bytes. A full chunk terminates when
    Y wraps; a partial final chunk has an explicit count. Chunk bases need not
    be page aligned, and no loop can write outside [start, $C000).
    """
    if not isinstance(start, int) or not 0xA000 <= start <= 0xC000:
        raise ValueError('Bank-1 tail start must be within $A000..$C000')
    lines = ['    lda #1', '    sta $00', '    lda #$a5']
    for chunk, address in enumerate(range(start, 0xC000, 256)):
        size = min(256, 0xC000-address)
        label = f'poison_bank1_{chunk}'
        lines += ['    ldy #0', f'{label}:', f'    sta ${address:04X},y',
                  '    iny']
        if size < 256:
            lines += [f'    cpy #{size}']
        lines += [f'    bne {label}']
    return '\n'.join(lines)


def prepare(build, output, frames, single=False):
    names = labels(build/'pacman.lbl')
    origin, original = prg(build/'PACMAN.PRG')
    core_origin, constants = prg(build/'X16CORE.BIN')
    guard_start = core_origin+len(constants)
    poison = bank1_tail_poison(guard_start)
    # The single-file bootstrap must finish before poisoning scratch RAM or the
    # stack. Its final JMP enters the same five-byte prologue at this entry.
    entry = names['x16_preloaded_entry' if single else 'x16_entry']
    loop = names['x16_loop']
    if original[entry-origin:entry-origin+5] != bytes([0x78,0xD8,0xA2,0xFF,0x9A]):
        raise AssertionError('Startup prologue changed; update probe explicitly')
    pending = names['x16_pending_ticks']
    if original[loop-origin:loop-origin+3] != bytes([0xAD,pending&255,pending>>8]):
        raise AssertionError('Main-loop observation point changed; update probe explicitly')
    probe_origin = origin+len(original)
    source = f'''.setcpu "65C02"
.segment "CODE"
.export probe_entry, loop_probe
frame_count = ${names['x16_frame_count']:04X}
started = $0780
elapsed = $0784
probe_entry:
    sei
    cld
    ldx #$ff
    txs
    lda #$a5
    ldx #0
poison_stack:
    sta $0100,x
    inx
    bne poison_stack
    stz started
{poison}
    lda #2
    sta $00
    stz $22
    lda #$b0
    sta $23
    ldx #16
    ldy #0
    lda #$5a
poison_bank2:
    sta ($22),y
    iny
    bne poison_bank2
    inc $23
    dex
    bne poison_bank2
    ldx #$ff
    txs
    jmp ${entry+5:04X}
loop_probe:
    php
    pha
    lda started
    bne check_frame
    inc started
    stz $9fb8
check_frame:
    lda frame_count+1
    cmp #>{frames}
    bcc resume
    bne finished
    lda frame_count
    cmp #<{frames}
    bcc resume
finished:
    sei
    lda $9fb8
    sta elapsed
    lda $9fb9
    sta elapsed+1
    lda $9fba
    sta elapsed+2
    lda $9fbb
    sta elapsed+3
    jmp $ffff
resume:
    pla
    plp
    lda ${pending:04X}
    rts
'''
    (output/'probe.s').write_text(source)
    (output/'probe.cfg').write_text(f'MEMORY {{ TEST: start=${probe_origin:04X},size=${0x9F00-probe_origin:04X},file=%O; }}\nSEGMENTS {{ CODE: load=TEST,type=ro; }}\n')
    subprocess.run(['ca65',str(output/'probe.s'),'-o',str(output/'probe.o')],check=True)
    subprocess.run(['ld65','-C',str(output/'probe.cfg'),'-o',str(output/'probe.bin'),
                    '-Ln',str(output/'probe.lbl'),str(output/'probe.o')],check=True)
    probe_labels = labels(output/'probe.lbl')
    instrumented = bytearray(original)
    target = probe_labels['probe_entry']
    instrumented[entry-origin:entry-origin+5] = bytes([0x4C,target&255,target>>8,0xEA,0xEA])
    target = probe_labels['loop_probe']
    instrumented[loop-origin:loop-origin+3] = bytes([0x20,target&255,target>>8])
    instrumented.extend((output/'probe.bin').read_bytes())
    path = output/'PACMAN-PROBE.PRG'
    path.write_bytes(struct.pack('<H',origin)+instrumented)
    return path, names, origin, bytes(instrumented), core_origin, constants, guard_start


def package_probe(build, output, raw_probe, packager):
    """Package a test-only native image and expose only its PRG to HostFS."""
    staging = Path(tempfile.mkdtemp(prefix='probe-build-', dir=output))
    for name in ('pacman.lbl', 'X16CORE.BIN', 'X16ART.BIN',
                 'X16PAL.BIN', 'X16WAVE.BIN'):
        shutil.copyfile(build/name, staging/name)
    shutil.copyfile(raw_probe, staging/'PACMAN.PRG')
    result = subprocess.run([str(packager), '--package-only', str(staging)],
                            check=True, capture_output=True, text=True)
    (output/'package-probe.log').write_text(result.stdout+result.stderr)
    filesystem = staging/'single'
    if sorted(path.name for path in filesystem.iterdir()) != ['PACMAN.PRG']:
        raise AssertionError('Standalone test HostFS must contain only PACMAN.PRG')
    return filesystem/'PACMAN.PRG', filesystem, staging


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build',type=Path,default=ROOT/'build/arcade-x16')
    parser.add_argument('--output',type=Path,default=ROOT/'build/x16-runtime-dump')
    parser.add_argument('--frames',type=int,default=1200)
    parser.add_argument('--paid',type=int,choices=[1,2],
                        help='Use real-time MCP keyboard input to buy a game during the run')
    parser.add_argument('--single',action='store_true',
                        help='Repack the probe and boot with only one PRG available; --build remains the raw build directory')
    parser.add_argument('--packager',type=Path,
                        help='X16 driver executable (default: BUILD/driver/release/arcade_x16)')
    parser.add_argument('--emulator',type=Path,default=ROOT/'emulator/x16emu')
    parser.add_argument('--rom',type=Path,default=ROOT/'emulator/rom.bin')
    args=parser.parse_args()
    if args.packager is None:
        args.packager = args.build / 'driver/release/arcade_x16'
    if not 1<=args.frames<=65535:parser.error('--frames must fit a nonzero word')
    for name in ('build','output','emulator','rom','packager'):setattr(args,name,getattr(args,name).resolve())
    args.output.mkdir(parents=True,exist_ok=True)
    executable=isolated_runtime(args.emulator,args.output)
    production = args.build/('single/PACMAN.PRG' if args.single else 'PACMAN.PRG')
    production_hash = sha256(production)
    raw_hash = sha256(args.build/'PACMAN.PRG')
    raw_probe,names,origin,code,core_origin,constants,guard_start=prepare(
        args.build,args.output,args.frames,args.single)
    path, filesystem, staging = raw_probe, args.build, None
    if args.single:
        path, filesystem, staging = package_probe(args.build,args.output,raw_probe,args.packager)
    previous=set(args.output.glob('dump*.bin'))
    command=[str(executable),'-rom',str(args.rom),'-fsroot',str(filesystem),
             '-startin',str(filesystem),'-prg',str(path),'-run','-dump','CRBV',
             '-gif',str(args.output/'runtime.gif'),'-wav',str(args.output/'runtime.wav'),
             '-log-file',str(args.output/'runtime-emulator.log')]
    port=None
    if args.paid:
        with socket.socket() as sock:
            sock.bind(('127.0.0.1',0));port=sock.getsockname()[1]
        command += ['-mcp',str(port)]
    else:
        command += ['-warp']
    report={'command':command,'production_prg_sha256':production_hash,
            'production_raw_prg_sha256':raw_hash,
            'emulator_sha256':sha256(args.emulator),'rom_sha256':sha256(args.rom),
            'instrumented_prg_sha256':sha256(path),'frames_requested':args.frames,
            'instrumented_raw_prg_sha256':sha256(raw_probe),
            'single_file':args.single,'filesystem':str(filesystem),
            'filesystem_entries':sorted(p.name for p in filesystem.iterdir()),
            'probe_entry_symbol':'x16_preloaded_entry' if args.single else 'x16_entry',
            'paid_players':args.paid,'input':[],
            'instrumentation':'Appended native probe, five-byte startup JMP and three-byte loop JSR. Production code unchanged elsewhere; loop adds four stack bytes while observing. Neither emulator nor release PRG modified. Single-file probes begin after unpacking and compare resident code with the instrumented raw image.'}
    if staging:
        report['probe_package_build']=str(staging)
        report['packager_sha256']=sha256(args.packager)
    started=time.monotonic()
    with (args.output/'runtime-stderr.log').open('wb') as log:
        process=subprocess.Popen(command,cwd=args.output,env=environment(),stdout=log,stderr=log)
        try:
            if args.paid:
                events=[(4+i,'5') for i in range(args.paid)]
                events += [(4+args.paid,str(args.paid)),(9,'w'),(11,'a'),(13,'s'),(15,'d')]
                for second,text in events:
                    delay=started+second-time.monotonic()
                    if delay>0:time.sleep(delay)
                    if process.poll() is not None:
                        raise AssertionError('Runtime ended before paid input sequence')
                    http(port,'/api/keyboard/type',{'text':text})
                    report['input'].append({'text':text,'seconds':round(time.monotonic()-started,3)})
            process.wait(timeout=90)
        finally:
            if process.poll() is None:
                process.terminate();process.wait(timeout=3)
    report['exit_code']=process.returncode
    report['wall_seconds']=round(time.monotonic()-started,3)
    dumps=set(args.output.glob('dump*.bin'))-previous
    if len(dumps)!=1:raise AssertionError(f'Expected one new hardware dump, got {dumps}')
    dump_path=dumps.pop();dump=dump_path.read_bytes()
    ram=dump[7:7+0xA000];banks=dump[7+0xA000:7+0xA000+64*8192]
    if len(banks)!=64*8192:raise AssertionError('Unexpected dump layout or RAM bank count')
    bank1=banks[8192:16384];bank2=banks[16384:24576]
    word=lambda address:int.from_bytes(ram[address:address+2],'little')
    dword=lambda address:int.from_bytes(ram[address:address+4],'little')
    stack=ram[0x100:0x200]
    lowest=next(i for i,value in enumerate(stack) if value!=0xA5)
    frames=dword(names['x16_frame_count']);cycles=dword(0x784)
    wave_origin,wave_data=prg(args.build/'X16WAVE.BIN')
    checks={
        'clean_exit':process.returncode==0,
        'production_prg_unchanged':sha256(production)==production_hash,
        'production_raw_prg_unchanged':sha256(args.build/'PACMAN.PRG')==raw_hash,
        'native_dump_exit_pc':int.from_bytes(dump[5:7],'little')==0xFFFF,
        'completed_frames':frames==args.frames,
        'running_status':ram[names['x16_status']]==3,
        'bank1_selected':ram[0]==1,
        'code_unchanged':ram[origin:origin+len(code)]==code,
        'constants_unchanged':bank1[core_origin-0xA000:core_origin-0xA000+len(constants)]==constants,
        'bank1_tail_guard':bank1[guard_start-0xA000:]==bytes([0xA5])*(0xC000-guard_start),
        'wave_table_unchanged':bank2[wave_origin-0xA000:wave_origin-0xA000+len(wave_data)]==wave_data,
        'bank2_tail_guard':bank2[0x1000:]==bytes([0x5A])*4096,
        'stack_lower128_guard':lowest>=128,
        'no_audio_underruns':ram[names['x16_audio_underruns']]==0,
        'audio_interrupts_executed':word(names['x16_audio_refills'])>0,
        'clock_132000_cycles_per_frame':abs(cycles-frames*132000)<1000000,
    }
    if args.single:
        checks['single_prg_only_filesystem'] = sorted(p.name for p in filesystem.iterdir())==['PACMAN.PRG']
    report.update(status='passed' if all(checks.values()) else 'failed',checks=checks,
                  frames=frames,cycles=cycles,cycles_per_frame=cycles/frames,
                  game_hz=8_000_000*frames/cycles,
                  pending_game_ticks=ram[names['x16_pending_ticks']],
                  audio_refills=word(names['x16_audio_refills']),
                  audio_underruns=ram[names['x16_audio_underruns']],
                  final_game_mode=bank1[names['X16_GAME_MODE']-0xA000],
                  final_credits=bank1[names['X16_GAME_CREDITS']-0xA000],
                  min_sp_at_irq_entry=ram[names['x16_min_sp']],
                  stack_lowest_changed_address=0x100+lowest,
                  stack_observed_bytes=256-lowest,dump=str(dump_path))
    with wave.open(str(args.output/'runtime.wav'),'rb') as wav:
        report['audio']={'channels':wav.getnchannels(),'sample_rate':wav.getframerate(),
                         'sample_frames':wav.getnframes(),'header_finalized_by_emulator':True}
    (args.output/'runtime.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2),flush=True)
    if not all(checks.values()):raise AssertionError('Runtime checks failed; see runtime.json')


if __name__=='__main__':main()
