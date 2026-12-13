#!/usr/bin/env python3
"""Canonical whole-game replay, independently compiled by Clang and GCC.

Every field is serialized by value, so host padding/word order is irrelevant.
The generated probe is test-only; no CPU interpreter is linked into the game.
"""
import argparse
import re
import subprocess
from pathlib import Path
from run import compilers
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[3]

def probe(source):
    # Select the same default output fields as the replay build. Hardware
    # adapters can omit mirrors, so raw conditional declarations are ambiguous.
    clean = subprocess.run(
        ["clang", "-std=c99", "-E", "-P", "-I", ROOT / "compiler/include", "-x", "c", "-"],
        input=source, text=True, stdout=subprocess.PIPE, check=True,
    ).stdout
    structs = {name: body for body, name in re.findall(
        r'typedef\s+struct\s*\{([^{}]*)\}\s*(\w+)\s*;', clean)}
    expressions=[]
    def expand(kind,expression):
        if kind in ('uint8_t','uint16_t','uint32_t'):
            for shift in range(0,{'uint8_t':8,'uint16_t':16,'uint32_t':32}[kind],8):
                expressions.append('(uint8_t)('+expression+(f' >> {shift}' if shift else '')+')')
            return
        for declaration in structs[kind].split(';'):
            declaration=declaration.strip()
            if not declaration:continue
            match=re.fullmatch(r'(\w+)\s+(.+)',declaration,flags=re.S)
            if not match:raise ValueError(declaration)
            child,names=match.groups()
            for name in names.split(','):
                item=re.fullmatch(r'\s*(\w+)\s*(?:\[(\d+)\])?\s*',name)
                if not item:raise ValueError(name)
                member,count=item.groups()
                if count:
                    for index in range(int(count)):expand(child,f'{expression}.{member}[{index}]')
                else:expand(child,f'{expression}.{member}')
    expand('arcade_game_t','arcade_game')
    for i in range(6):
        expand('arcade_sprite_t',f'arcade_sprite_output[{i}]')
        expand('arcade_coord_t',f'arcade_sprite_output_pixel[{i}]')
    # Audio may be added later; game-owned fields above are always serialized.
    size=len(expressions)+2048
    result=f'\nuint8_t playable_output[{size}];\nvoid playable_probe(void) {{\n    uint16_t i;\n'
    result+=''.join(f'    playable_output[{i}]={value};\n' for i,value in enumerate(expressions))
    result+=f'    for(i=0u;i<1024u;++i) {{playable_output[{len(expressions)}u+i]=arcade_video_tiles[i];playable_output[{len(expressions)+1024}u+i]=arcade_video_colors[i];}}\n}}\n'
    result+='''void playable_action(uint8_t action,uint8_t input) {
    switch(action) {
    case 0u: arcade_start_one_player(); break;
    case 1u: arcade_frame(input,0xffu); break;
    case 2u: arcade_game.player_pause=6u;arcade_energize();break;
    case 3u:
        arcade_game.selected=0u;arcade_game.lethal=0u;
        arcade_game.ghost_inactive[0]=0u;arcade_game.ghost_frightened[0]=1u;
        arcade_game.ghost_pixel[0]=arcade_game.player_pixel;
        arcade_game.ghost_pixel_tile[0]=arcade_game.player_pixel_tile;
        break;
    case 4u:
        arcade_game.dots_eaten=70u;arcade_game.fruit_points=0u;
        arcade_game.fruit_spawned[0]=0u;arcade_game.fruit_spawned[1]=0u;
        break;
    case 5u: arcade_game.dots_eaten=244u;break;
    }
}
'''
    return result,size

def main():
    parser=argparse.ArgumentParser();parser.add_argument('directory',type=Path);args=parser.parse_args()
    d=args.directory.resolve();d.mkdir(parents=True,exist_ok=True)
    game=(HERE.parent/'pacman_arcade.c').read_text();extra,size=probe(game)
    source=d/'playable.c';source.write_text(game+'\n'+extra)
    driver=d/'driver.c'
    driver.write_text('''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "playable.c"
static unsigned record;
static void step(uint8_t action,uint8_t input,uint8_t snapshot) {
    uint8_t header[4]={action,input,snapshot,arcade_game.game_over?255u:arcade_game.game_state};
    playable_action(action,input);
    if(arcade_game.runtime_fault) {fprintf(stderr,"runtime fault %u at %u\\n",arcade_game.runtime_fault,record);exit(1);}
    if(fwrite(header,1,4,stdout)!=4)exit(1);
    if(snapshot){playable_probe();if(fwrite(playable_output,1,sizeof playable_output,stdout)!=sizeof playable_output)exit(1);}
    ++record;
}
static void frames(unsigned count,uint8_t input){unsigned i;for(i=0;i<count;++i)step(1,input,(uint8_t)(i%8u==0u||i+1u==count));}
static void restart(void){step(0,255,1);frames(122,255);}
int main(void){
    uint8_t high[3];
    if(fwrite("PMPLAY2\\0",1,8,stdout)!=8)return 1;
    putchar((unsigned)sizeof playable_output&255u);putchar((unsigned)sizeof playable_output>>8);
    step(0,255,1);frames(4000,255);
    if(!arcade_game.game_over||arcade_game.lives!=0u||arcade_game.dots_eaten!=7u)return 2;
    high[0]=arcade_game.high_score[0];high[1]=arcade_game.high_score[1];high[2]=arcade_game.high_score[2];
    restart();
    if(arcade_game.high_score[0]!=high[0]||arcade_game.high_score[1]!=high[1]||arcade_game.high_score[2]!=high[2])return 3;
    step(2,255,1);frames(30,255);step(3,255,1);frames(240,255);
    restart();step(4,255,1);frames(120,255);
    if(!arcade_game.fruit_spawned[0])return 4;
    restart();step(5,255,1);frames(700,255);
    if(arcade_game.level!=1u)return 5;
    restart();frames(180,254);frames(180,253);frames(180,247);frames(180,251);
    return ferror(stdout)?1:0;
}
''')
    streams=[]
    for i,cc in enumerate(compilers()):
        executable=d/f'host-{i}';output=d/f'host-{i}.bin'
        subprocess.run([cc,'-std=c99','-O2','-Wall','-Wextra','-Werror','-pedantic','-I',str(ROOT/'compiler/include'),str(driver),'-o',str(executable)],check=True)
        with output.open('wb') as stream:subprocess.run([str(executable)],stdout=stream,check=True)
        streams.append(output.read_bytes())
    assert len(streams)>=2,'Clang and GNU GCC are required'
    assert all(x==streams[0] for x in streams),'host compiler replay mismatch'
    (d/'expected.bin').write_bytes(streams[0])
    print(f'Clang/GCC whole-game fixture: {len(streams[0])} bytes, {size}-byte canonical snapshots')
if __name__=='__main__':main()
