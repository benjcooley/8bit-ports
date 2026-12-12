#!/usr/bin/env python3
"""Verify original two-player round logic and run a coherent six-life game."""
import argparse
import hashlib
from pathlib import Path
import shutil
import subprocess
import tempfile
from run import compilers
from verified_reference import ROOT, reference_image
HERE=Path(__file__).resolve().parent


def headers(output):
    CODE=[(8,0x38),(0x42,0x65),(0x2fd,0x39d),(0x879,0x8cd),(0x90d,0x9d2),(0xaa6,0xac3),(0x2487,0x24d7),(0x2a35,0x2a5a),(0x2ba1,0x2cc1)]
    DATA=[(0x35b5,0x36a5),(0x36a5,0x3b30)]
    image=reference_image(CODE+DATA)
    (output/'two_player_reference.h').write_text('static const uint8_t reference[16384]={\n'+',\n'.join(','.join(str(v) for v in image[i:i+16])for i in range(0,16384,16))+'\n};\nstatic const uint16_t ranges[][2]={'+','.join('{%d,%d}'%r for r in CODE)+'};\n')
    m=[]
    def byte(a,k):m.append((a,k))
    for a,k in [(0x4e00,'game_mode'),(0x4e02,'game_substate'),(0x4e03,'start_state'),(0x4e04,'game_state'),(0x4e09,'current_player'),(0x4e70,'two_players'),(0x4e72,'cabinet'),(0x4dce,'score_blink_clock'),(0x5003,'flip_screen'),(0x4e6e,'credits'),(0x4dd6,'coin_lamp_mode'),(0x5004,'start_lamps[0]'),(0x5005,'start_lamps[1]')]:byte(a,k)
    for base,prefix in [(0x4e0a,''),(0x4e38,'saved_player.')]:
     for a,k in [(2,'fruit_spawned[0]'),(3,'fruit_spawned[1]'),(4,'dots_eaten'),(5,'release_dots[0]'),(6,'release_dots[1]'),(7,'release_dots[2]'),(8,'release_mode'),(9,'level'),(10,'lives'),(11,'displayed_lives')]:byte(base+a,prefix+k)
     for i in range(30):byte(base+12+i,prefix+f'pellet_bits[{i}]')
     for i in range(4):byte(base+42+i,prefix+f'energizer_tiles[{i}]')
    for i in range(32):byte(0x4cc0+i*2,f'queue.slots[{i}].command');byte(0x4cc1+i*2,f'queue.slots[{i}].parameter')
    for i in range(16):
     for j,k in enumerate(['countdown','command','parameter']):byte(0x4c90+i*3+j,f'timers[{i}].{k}')
    f=['static void save(uint8_t *m){']
    for a,k in m:f.append(f'm[0x{a:04x}]=arcade_game.{k};')
    for a,k in [(0x4e0a,'difficulty_index'),(0x4e38,'saved_player.difficulty_index'),(0x4e73,'difficulty_start')]:f.append(f'z80_store_bytes(m,0x{a:04x},(uint16_t)(0x68u+arcade_game.{k}));')
    for a,k in [(0x4c80,'write_index'),(0x4c82,'read_index')]:f.append(f'z80_store_bytes(m,0x{a:04x},(uint16_t)(0x4cc0u+2u*arcade_game.queue.{k}));')
    f.append('}\nstatic void load(const uint8_t *m){')
    for a,k in m:f.append(f'arcade_game.{k}=m[0x{a:04x}];')
    for a,k in [(0x4e0a,'difficulty_index'),(0x4e38,'saved_player.difficulty_index'),(0x4e73,'difficulty_start')]:f.append(f'arcade_game.{k}=(uint8_t)(m[0x{a:04x}]-0x68u);')
    for a,k in [(0x4c80,'write_index'),(0x4c82,'read_index')]:f.append(f'arcade_game.queue.{k}=(uint8_t)((m[0x{a:04x}]-0xc0u)/2u);')
    f.append('}\n')
    (output/'two_player_mapping.h').write_text('\n'.join(f))

    print('Selected reference SHA-256:',hashlib.sha256(image).hexdigest(),flush=True)


def run(output,sanitize):
    headers(output)
    game=HERE.parent/'pacman_arcade.c'
    print('Production source SHA-256:',hashlib.sha256(game.read_bytes()).hexdigest(),flush=True)
    configs=[(cc,['-O2'],'host-'+str(i)) for i,cc in enumerate(compilers())]
    if sanitize:
        clang=shutil.which('clang')
        if clang is None:raise RuntimeError('Clang is required for sanitizer validation')
        configs.append((clang,['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer'],'sanitized'))
    for cc,extra,name in configs:
        executable=output/name
        subprocess.run([cc,'-std=c99','-Wall','-Wextra','-Werror','-pedantic',*extra,'-I',str(ROOT/'compiler/include'),'-I',str(output),str(HERE/'test_two_player.c'),'-o',str(executable)],check=True)
        print('Compiler:',cc,name,flush=True)
        subprocess.run([str(executable)],check=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize',action='store_true')
    parser.add_argument('--output-dir',type=Path)
    args=parser.parse_args()
    if args.output_dir is None:
        with tempfile.TemporaryDirectory(prefix='pacman-two-player-') as temp:
            run(Path(temp),args.sanitize)
    else:
        output=args.output_dir.resolve();output.mkdir(parents=True,exist_ok=True)
        run(output,args.sanitize)


if __name__=='__main__':main()
