#!/usr/bin/env python3
"""Capture the real intermission frame loop; only the level-clear trigger is injected.

Needs a normal C compiler and Pillow. Produces animated GIFs, frame PNGs,
48 kHz WAVs and original-state timing records for all three cinematics.
"""
import argparse
import csv
import json
from pathlib import Path
import subprocess
from PIL import Image
from run import compilers
from verified_reference import ROOT

HARNESS = r'''#define main arcade_host_program_main
#include "HOST_PATH"
#undef main
int main(int argc,char **argv) {
    static const uint8_t levels[3]={1u,4u,8u};
    unsigned scene,frame,shot;
    if(argc!=2)return 2;
    for(scene=0;scene<3;++scene){
        char path[1024];FILE *wave,*trace;unsigned done=0;
        arcade_start_one_player();
        arcade_host_wave_bytes=0u;
        while(arcade_game.game_state!=3u)arcade_host_step(255u,255u,NULL);
        arcade_game.level=levels[scene];arcade_game.difficulty_index=levels[scene];arcade_game.dots_eaten=244u;
        snprintf(path,sizeof path,"%s/scene-%u.wav",argv[1],scene+1);wave=fopen(path,"wb");
        snprintf(path,sizeof path,"%s/scene-%u.csv",argv[1],scene+1);trace=fopen(path,"w");
        if(!wave||!trace||!arcade_host_wave_header(wave))return 3;
        fputs("frame,round,scene1,scene2,scene3,player_column,blinky_column,capture\n",trace);
        shot=0;
        for(frame=0;frame<6000;++frame){
            uint8_t before=arcade_game.game_state;
            if(!arcade_host_step(255u,255u,wave)||arcade_game.runtime_fault)return 4;
            if(before==32u||arcade_game.game_state==32u){
                if(shot%4u==0u){
                    arcade_host_render(arcade_host_rgba);
                    snprintf(path,sizeof path,"%s/scene-%u-%04u.ppm",argv[1],scene+1,shot);
                    if(!arcade_host_capture(path))return 5;
                }
                fprintf(trace,"%u,%u,%u,%u,%u,%u,%u,%u\n",frame,arcade_game.game_state,
                    arcade_game.intermission1_state,arcade_game.intermission2_state,arcade_game.intermission3_state,
                    arcade_game.player_pixel.column,arcade_game.ghost_pixel[0].column,shot);
                ++shot;
            }
            if(arcade_game.game_state==3u&&arcade_game.level==levels[scene]+1u){done=1;break;}
        }
        if(!done||!arcade_host_wave_header(wave)||fclose(wave)||fclose(trace))return 6;
    }
    return 0;
}
'''

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory',type=Path)
    args=parser.parse_args();directory=args.directory.resolve();directory.mkdir(parents=True,exist_ok=True)
    source=directory/'capture.c'
    source.write_text(HARNESS.replace('HOST_PATH',str(ROOT/'ports/arcade/pacman/host.c')))
    executable=directory/'capture'
    subprocess.run([compilers()[0],'-std=c99','-O2','-Wall','-Wextra','-Werror','-pedantic','-I',str(ROOT/'compiler/include'),str(source),'-o',str(executable)],check=True)
    subprocess.run([str(executable),str(directory)],check=True)
    records=[]
    for scene in range(1,4):
        paths=sorted(directory.glob(f'scene-{scene}-*.ppm'))
        frames=[Image.open(path).convert('RGB') for path in paths]
        rows=list(csv.DictReader((directory/f'scene-{scene}.csv').open()))
        # GIF delays are whole 10ms ticks. Round cumulative original time,
        # giving 60/70ms alternation instead of speeding every 66ms sample up.
        delays=[]
        previous_ticks=0
        for index in range(len(frames)):
            end_frame=min((index+1)*4,len(rows))
            ticks=(end_frame*33+10)//20
            delays.append((ticks-previous_ticks)*10)
            previous_ticks=ticks
        frames[0].save(directory/f'scene-{scene}.gif',save_all=True,append_images=frames[1:],duration=delays,loop=0,optimize=False)
        # Inspect states after one extra stage frame, preserving original
        # register-presentation delay. Use interior frames, not state edges.
        wanted={1:[(5,'giant')],2:[(10,'torn'),(12,'look-back')],3:[(1,'costume'),(3,'trailing-cloth')]}[scene]
        for state,label in wanted:
            candidates=[int(row['capture']) for row in rows if int(row[f'scene{scene}'])==state and int(row['capture'])%4==0]
            if not candidates:raise AssertionError((scene,state))
            shot=candidates[len(candidates)//2]
            image=Image.open(directory/f'scene-{scene}-{shot:04d}.ppm')
            image.resize((448,576),Image.Resampling.NEAREST).save(directory/f'scene-{scene}-{label}.png')
        records.append({'scene':scene,'frames_at_dispatch':len(rows),'captured_frames':len(paths),'gif':f'scene-{scene}.gif','wav':f'scene-{scene}.wav'})
    (directory/'captures.json').write_text(json.dumps(records,indent=2)+'\n')
    print(json.dumps(records,indent=2))
if __name__=='__main__':main()
