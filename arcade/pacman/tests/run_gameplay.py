#!/usr/bin/env python3
"""Check original active-play lifecycle bytes against the ordinary C core.

Generated ROM bytes and explicit byte/word state maps are test-only temporary
artifacts. No expected result is calculated by translated gameplay code.
"""
from pathlib import Path
import argparse
import hashlib
import shutil
import subprocess
import tempfile
import run as suite
from verified_reference import ROOT, reference_image

HERE=Path(__file__).resolve().parent


def headers(base):
    code=[(8,0x38),(0x42,0x65),(0xac3,0xc42),(0xe23,0xe36),(0xe6c,0xefd),(0x1000,0x1017),(0x1066,0x1376),(0x1bd8,0x1c4b),(0x1caf,0x1d22),(0x1d86,0x1df9),(0x1e5d,0x1f9a),(0x2000,0x2069),(0x2675,0x268b)]
    data=[(0xefd,0xf3c),(0x32ff,0x3307)]
    image=reference_image(code+data)
    with (base/'gameplay_reference.h').open('w') as f:
     f.write('static const uint8_t rom[16384]={\n')
     for i in range(0,len(image),32):f.write(','.join(str(x) for x in image[i:i+32])+',\n')
     f.write('};\nstatic const uint16_t code_ranges[][2]={'+','.join('{%d,%d}'%r for r in code)+'};\n')
    m=[]
    def byte(a,field):m.append((a,field,1))
    def word(a,field):m.append((a,field,2))
    def coord(a,field):byte(a,field+'.row');byte(a+1,field+'.column')
    for i in range(6):byte(0x4c02+2*i,f'sprites[{i}].image');byte(0x4c03+2*i,f'sprites[{i}].color')
    for i in range(32):byte(0x4cc0+2*i,f'queue.slots[{i}].command');byte(0x4cc1+2*i,f'queue.slots[{i}].parameter')
    for i in range(16):
     for j,k in enumerate(['countdown','command','parameter']):byte(0x4c90+3*i+j,f'timers[{i}].{k}')
    for i in range(4):
     for a,f in [(0x4d00,'ghost_pixel'),(0x4d0a,'ghost_tile'),(0x4d14,'ghost_step'),(0x4d1e,'ghost_next_step'),(0x4d31,'ghost_pixel_tile')]:coord(a+2*i,f'{f}[{i}]')
     for a,f in [(0x4d28,'ghost_direction'),(0x4d2c,'ghost_next_direction'),(0x4da0,'ghost_state'),(0x4da7,'ghost_frightened'),(0x4dac,'ghost_inactive'),(0x4db1,'reverse_pending')]:byte(a+i,f'{f}[{i}]')
    for a,f in [(0x4d08,'player_pixel'),(0x4d12,'player_tile'),(0x4d1c,'player_step'),(0x4d26,'player_next_step'),(0x4d39,'player_pixel_tile'),(0x4dd2,'fruit_pixel')]:coord(a,f)
    for a,f in [(0x4da4,'selected'),(0x4da5,'lethal'),(0x4da6,'frightened'),(0x4dab,'eaten_pending'),(0x4dc0,'animation_frame'),(0x4dc4,'animation_clock'),(0x4dc8,'frightened_phase'),(0x4dcf,'energizer_blink_clock'),(0x4dd0,'combo'),(0x4dd1,'eaten_phase'),(0x4dd4,'fruit_points'),(0x4e00,'game_mode'),(0x4e02,'game_substate'),(0x4e04,'game_state'),(0x4e09,'current_player'),(0x4e0c,'fruit_spawned[0]'),(0x4e0d,'fruit_spawned[1]'),(0x4e0e,'dots_eaten'),(0x4e13,'level'),(0x4e14,'lives'),(0x4e15,'displayed_lives'),(0x4e72,'cabinet'),(0x4eac,'sound_frightened'),(0x4ebc,'sound_effects')]:byte(a,f)
    word(0x4dc5,'death_elapsed');word(0x4dcb,'frightened_remaining')
    assert len({a+b for a,_,n in m for b in range(n)})==sum(n for _,_,n in m)
    with (base/'gameplay_mapping.h').open('w') as f:
     f.write('static void state_store(uint8_t *m) {\n')
     for a,k,n in m:
      if n==1:f.write(f'm[0x{a:04x}u]=arcade_game.{k};\n')
      else:f.write(f'm[0x{a:04x}u]=(uint8_t)arcade_game.{k};m[0x{a+1:04x}u]=(uint8_t)(arcade_game.{k}>>8);\n')
     for a,k in [(0x4c80,'write_index'),(0x4c82,'read_index')]:f.write(f'm[0x{a:04x}u]=(uint8_t)(0xc0u+2u*arcade_game.queue.{k});m[0x{a+1:04x}u]=0x4cu;\n')
     f.write('}\nstatic void state_load(const uint8_t *m) {\n')
     for a,k,n in m:
      if n==1:f.write(f'arcade_game.{k}=m[0x{a:04x}u];\n')
      else:f.write(f'arcade_game.{k}=(uint16_t)((uint16_t)m[0x{a:04x}u]|((uint16_t)m[0x{a+1:04x}u]<<8));\n')
     for a,k in [(0x4c80,'write_index'),(0x4c82,'read_index')]:f.write(f'arcade_game.queue.{k}=(uint8_t)((m[0x{a:04x}u]-0xc0u)/2u);\n')
     f.write('}\n')
    print('Verified original bytes',sum(hi-lo for lo,hi in code+data),'mapped state bytes',sum(n for _,_,n in m)+4,flush=True)
    print('Selected image SHA-256:',hashlib.sha256(image).hexdigest(),flush=True)


def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--sanitize',action='store_true')
    parser.add_argument('--output-dir',type=Path,help='retain generated test artifacts')
    args=parser.parse_args()
    temporary=None
    if args.output_dir is None:
        temporary=tempfile.TemporaryDirectory(prefix='pacman-gameplay-')
        base=Path(temporary.name)
    else:
        base=args.output_dir.resolve()
        base.mkdir(parents=True,exist_ok=True)
    headers(base)
    source=HERE.parent/'pacman_arcade.c'
    print('Production source SHA-256:',hashlib.sha256(source.read_bytes()).hexdigest(),flush=True)
    selected=suite.compilers()
    configurations=[(compiler, ['-O2'], 'host-'+str(i)) for i,compiler in enumerate(selected)]
    if args.sanitize:
        clang=shutil.which('clang')
        if clang is None:
            raise RuntimeError('Clang is required for sanitizer validation')
        configurations.append((clang,['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer'],'sanitized'))
    for compiler,extra,name in configurations:
        output=base/name
        subprocess.run([compiler,'-std=c99','-Wall','-Wextra','-Werror','-pedantic',*extra,
            '-I',str(ROOT/'compiler/include'),'-I',str(base),str(HERE/'test_gameplay.c'),'-o',str(output)],check=True)
        print('Compiler:',compiler,name,flush=True)
        subprocess.run([str(output)],check=True)
    if temporary is not None:
        temporary.cleanup()


if __name__=='__main__':
    main()
