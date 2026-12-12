#!/usr/bin/env python3
"""Continuous level-clear/intermission replay for host and native compilers.

Each case enters the real direct-start READY sequence, then changes only the
completed level, its normal difficulty selector, and dots_eaten=244. Every
subsequent frame follows arcade_frame through the original round-state table.
Clang/GCC snapshots are a compiler differential oracle; separate original-Z80
routine tests establish the translated cinematic semantics.
"""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path

from make_playable_fixture import HERE, ROOT, compilers, probe
from verified_reference import verified_program_bytes

DRIVER = r'''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "intermission.c"
#include "schedule.h"
static unsigned records,frames,snapshots,case_level,case_frame,changes;
static FILE *transitions,*summary;
static void require(int ok,const char *why){if(!ok){fprintf(stderr,"level %u frame %u: %s\n",case_level,case_frame,why);exit(1);}}
static void step(uint8_t action,uint8_t parameter){
    uint8_t header[8]={action,parameter,1u,arcade_game.game_state,
        arcade_game.intermission1_state,arcade_game.intermission2_state,
        arcade_game.intermission3_state,arcade_game.level};
    intermission_action(action,parameter);
    require(!arcade_game.runtime_fault,"runtime fault");
    require(!arcade_game.game_over,"unexpected game over");
    if(action==1u){++frames;++case_frame;}
    if(header[3]!=arcade_game.game_state||header[4]!=arcade_game.intermission1_state||header[5]!=arcade_game.intermission2_state||header[6]!=arcade_game.intermission3_state||header[7]!=arcade_game.level){
        ++changes;
        fprintf(transitions,"%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",case_level,case_frame,arcade_game.game_state,arcade_game.level,arcade_game.intermission1_state,arcade_game.intermission2_state,arcade_game.intermission3_state,arcade_game.player_pixel.row,arcade_game.player_pixel.column,arcade_game.ghost_pixel[0].row,arcade_game.ghost_pixel[0].column,arcade_game.difficulty_index);
    }
    require(fwrite(header,1,sizeof header,stdout)==sizeof header,"record header");
    playable_probe();
    require(fwrite(playable_output,1,sizeof playable_output,stdout)==sizeof playable_output,"canonical snapshot");
    ++records;++snapshots;
}
static void one_level(uint8_t level){
    unsigned i,cinematic_frames=0,scene_seen=0;
    uint8_t lives,scores[sizeof arcade_game.scores],high[3];
    uint8_t seen[3][256]={{0}};
    uint8_t expected=original_scene[level<20u?level:20u];
    case_level=level;case_frame=0;
    step(0u,0u);
    for(i=0;i<400u&&arcade_game.game_state!=3u;++i)step(1u,0u);
    require(arcade_game.game_state==3u,"direct READY never reached active play");
    lives=arcade_game.lives;memcpy(scores,arcade_game.scores,sizeof scores);memcpy(high,arcade_game.high_score,3);
    step(2u,level);
    require(arcade_game.dots_eaten==244u&&arcade_game.level==level,"level-clear injection");
    for(i=0;i<6000u;++i){
        uint8_t before=arcade_game.game_state;
        step(1u,0u);
        /* Timed callbacks run before the dispatcher: state31 can enter and
         * leave state32 in this very frame when no cinematic is selected. */
        if(before==32u||(before==31u&&arcade_game.game_state!=31u)){
            ++cinematic_frames;
            seen[0][arcade_game.intermission1_state]=1u;
            seen[1][arcade_game.intermission2_state]=1u;
            seen[2][arcade_game.intermission3_state]=1u;
        }
        if(arcade_game.intermission1_state)scene_seen|=1u;
        if(arcade_game.intermission2_state)scene_seen|=2u;
        if(arcade_game.intermission3_state)scene_seen|=4u;
        require(arcade_game.lives==lives,"intermission consumed a life");
        require(!memcmp(scores,arcade_game.scores,sizeof scores),"intermission changed scores");
        require(!memcmp(high,arcade_game.high_score,3),"intermission changed high score");
        if(arcade_game.game_state==3u&&arcade_game.level==(uint8_t)(level+1u))break;
    }
    require(i<6000u,"intermission/next-level READY did not finish");
    require(scene_seen==(expected?1u<<(expected-1u):0u),"scene does not match original level table");
    require(expected?cinematic_frames>1u:cinematic_frames==1u,"cinematic dispatch cadence");
    require(!arcade_game.intermission1_state&&!arcade_game.intermission2_state&&!arcade_game.intermission3_state,"scene state not reset");
    require(!arcade_game.dots_eaten,"next maze dots not reset");
    require(arcade_game.difficulty_index==(level<20u?(uint8_t)(level+1u):20u),"next difficulty selector");
    require(!arcade_game.audio.song_commands[0]&&!arcade_game.audio.song_commands[1],"intermission song not stopped");
    fprintf(summary,"%u,%u,%u,%u,%u",level,expected,case_frame,cinematic_frames,arcade_game.level);
    for(i=0;i<3u;++i){unsigned j;fputc(',',summary);for(j=1;j<256u;++j)if(seen[i][j])fprintf(summary,"%u;",j);}
    fputc('\n',summary);
    fprintf(stderr,"completed level %u: scene %u, %u frames at dispatch, next level %u\n",level+1u,expected,cinematic_frames,arcade_game.level+1u);
}
int main(void){
    unsigned level;
    transitions=fopen("transitions.csv","w");summary=fopen("cases.csv","w");require(transitions&&summary,"trace files");
    fputs("completed_level_zero_based,frame,round,level,scene1,scene2,scene3,player_row,player_column,blinky_row,blinky_column,difficulty\n",transitions);
    fputs("completed_level_zero_based,scene,frames,cinematic_frames,next_level_zero_based,scene1_states,scene2_states,scene3_states\n",summary);
    require(fwrite("PMINTR1\0",1,8,stdout)==8,"magic");putchar(sizeof playable_output&255u);putchar(sizeof playable_output>>8);
    /* All 21 original table entries plus one above the clamp. This includes
     * every repeat at 8/12/16 and proves that later levels do not repeat. */
    for(level=0;level<=21u;++level)one_level((uint8_t)level);
    require(!ferror(stdout)&&!fclose(transitions)&&!fclose(summary),"flush");
    fprintf(stderr,"intermission fixture: %u frames, %u records, %u complete snapshots, %u transitions\n",frames,records,snapshots,changes);
    return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    directory = args.directory.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    original = verified_program_bytes()
    table = original[0x0a45:0x0a6f]
    targets = [int.from_bytes(table[i:i+2], 'little') for i in range(0, len(table), 2)]
    entries = {0x0a6f: 0, 0x2108: 1, 0x219e: 2, 0x2297: 3}
    schedule = [entries[target] for target in targets]
    assert schedule == [0,1,0,0,2,0,0,0,3,0,0,0,3,0,0,0,3,0,0,0,0]
    (directory/'schedule.h').write_text('static const uint8_t original_scene[21] = {'+','.join(map(str,schedule))+'};\n')
    game = (HERE.parent/'pacman_arcade.c').read_text()
    extra, size = probe(game)
    extra = extra[:extra.index('void playable_action')]
    extra += '''void intermission_action(uint8_t action,uint8_t level) {
    if(action==0u) arcade_start_one_player();
    else if(action==1u) arcade_frame(0xffu,0xffu);
    else if(action==2u) {
        arcade_game.level=level;
        arcade_game.difficulty_index=level<20u?level:20u;
        arcade_game.dots_eaten=244u;
    }
}
'''
    (directory/'intermission.c').write_text(game+'\n'+extra)
    (directory/'driver.c').write_text(DRIVER)
    streams, traces = [], []
    configurations = [(cc, []) for cc in compilers()]
    if args.sanitize:
        configurations.append((configurations[0][0], ['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']))
    for index, (cc, flags) in enumerate(configurations):
        executable, output = directory/f'host-{index}', directory/f'host-{index}.bin'
        subprocess.run([cc,'-std=c99','-O2','-Wall','-Wextra','-Werror','-pedantic',*flags,'-I',str(ROOT/'compiler/include'),str(directory/'driver.c'),'-o',str(executable)],check=True)
        with output.open('wb') as stream:
            result = subprocess.run([str(executable)],cwd=directory,stdout=stream,stderr=subprocess.PIPE,check=False)
        (directory/f'host-{index}.log').write_bytes(result.stderr)
        if result.returncode:
            raise RuntimeError(result.stderr.decode())
        print(result.stderr.decode(), end='', flush=True)
        streams.append(output.read_bytes())
        traces.append(tuple((directory/name).read_bytes() for name in ('transitions.csv','cases.csv')))
    assert len(streams)>=2,'Clang and GNU GCC are required'
    assert all(stream==streams[0] for stream in streams),'host compiler replay mismatch'
    assert all(trace==traces[0] for trace in traces),'host compiler transition mismatch'
    (directory/'expected.bin').write_bytes(streams[0])
    metadata = {
        'snapshot_bytes':size,'fixture_bytes':len(streams[0]),
        'records':(len(streams[0])-10)//(8+size),
        'game_sha256':hashlib.sha256(game.encode()).hexdigest(),
        'fixture_sha256':hashlib.sha256(streams[0]).hexdigest(),
        'original_dispatch_range':'0A45..0A6E',
        'original_dispatch_sha256':hashlib.sha256(table).hexdigest(),
        'original_dispatch_targets':targets,'scene_schedule':schedule,
        'injected_fields':['level','difficulty_index','dots_eaten=244'],
        'snapshot_policy':'Every action/frame; explicit canonical field bytes, sprite output, all tile/color bytes',
        'oracle_scope':'Clang/GCC compiler differential; original-instruction routine tests establish game semantics',
    }
    (directory/'fixture.json').write_text(json.dumps(metadata,indent=2)+'\n')
    print(f'Clang/GCC intermission fixture: {len(streams[0])} bytes, {size}-byte complete snapshots',flush=True)

if __name__ == '__main__':
    main()
