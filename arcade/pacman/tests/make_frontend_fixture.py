#!/usr/bin/env python3
"""Natural frontend replay; two host compilers supply canonical native snapshots.

No gameplay state is injected. Raw active-low ports select a cocktail cabinet,
run attract for 20,000 frames, buy a one-player game, then a two-player game,
and buy another game after both naturally return to attract. This is a compiler
integration fixture; instruction-level original-game tests establish semantics.
"""
import argparse
import hashlib
import json
import subprocess
from pathlib import Path
from make_playable_fixture import probe, compilers, HERE, ROOT

DRIVER = r'''#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "frontend.c"
static unsigned record, frame, snapshots, changes, deaths[2], swaps, demo_frames, demo_returns;
static unsigned phase, phase_frame;
static uint8_t prior_port0=0xffu,prior_port1=0x7fu;
static FILE *events,*transitions,*captures;
static void require(int condition,const char *why){if(!condition){fprintf(stderr,"frame %u phase %u: %s\n",frame,phase,why);exit(1);}}
static void capture(const char *name){fprintf(captures,"%s,%u\n",name,frame);}
static void step(uint8_t action,uint8_t input0,uint8_t input1){
    arcade_game_t before=arcade_game;
    uint8_t header[8]={action,input0,input1,0,before.game_mode,before.game_substate,before.game_state,before.current_player};
    unsigned changed;
    if(action==1u){
        if(frame==0u||input0!=prior_port0||input1!=prior_port1)fprintf(events,"%u %02x %02x\n",frame,input0,input1);
        prior_port0=input0;prior_port1=input1;
    }
    frontend_action(action,input0,input1);
    require(!arcade_game.runtime_fault,"runtime fault");
    require(!arcade_game.game_over,"frontend must naturally return to attract");
    if(action==1u){
        ++frame;++phase_frame;
        if(before.game_mode==1u&&before.game_substate==35u)++demo_frames;
        if(before.game_mode==1u&&before.game_substate==35u&&arcade_game.game_substate==0u)++demo_returns;
        if(before.game_mode==3u&&arcade_game.game_mode==3u&&before.current_player==arcade_game.current_player&&before.lives==arcade_game.lives+1u)++deaths[before.current_player];
        if(before.game_mode==3u&&arcade_game.game_mode==3u&&before.current_player!=arcade_game.current_player){
            ++swaps;
            require(arcade_game.lives==before.saved_player.lives&&arcade_game.saved_player.lives==before.lives,"lives swap");
            require(arcade_game.dots_eaten==before.saved_player.dots_eaten&&arcade_game.saved_player.dots_eaten==before.dots_eaten,"independent dot counts swap");
            require(!memcmp(arcade_game.pellet_bits,before.saved_player.pellet_bits,30)&&!memcmp(arcade_game.saved_player.pellet_bits,before.pellet_bits,30),"independent saved pellets swap");
            require(!memcmp(arcade_game.scores,before.scores,sizeof before.scores),"scores keep fixed player slots");
        }
    }
    changed=before.game_mode!=arcade_game.game_mode||before.game_substate!=arcade_game.game_substate||before.game_state!=arcade_game.game_state||before.current_player!=arcade_game.current_player||before.lives!=arcade_game.lives||before.credits!=arcade_game.credits;
    header[3]=(uint8_t)(changed||record%32u==0u||action==0u);
    if(changed){
        ++changes;
        fprintf(transitions,"%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%02x%02x%02x,%02x%02x%02x\n",frame,phase,arcade_game.game_mode,arcade_game.game_substate,arcade_game.game_state,arcade_game.current_player,arcade_game.lives,arcade_game.saved_player.lives,arcade_game.dots_eaten,arcade_game.saved_player.dots_eaten,arcade_game.credits,arcade_game.flip_screen,arcade_game.scores[0].digits[2],arcade_game.scores[0].digits[1],arcade_game.scores[0].digits[0],arcade_game.scores[1].digits[2],arcade_game.scores[1].digits[1],arcade_game.scores[1].digits[0]);
    }
    require(fwrite(header,1,sizeof header,stdout)==sizeof header,"header write");
    if(header[3]){playable_probe();require(fwrite(playable_output,1,sizeof playable_output,stdout)==sizeof playable_output,"snapshot write");++snapshots;}
    ++record;
}
static void frames(unsigned count,uint8_t a,uint8_t b){while(count--)step(1u,a,b);}
static void coin(void){frames(3,0xdfu,0x7fu);frames(20,0xffu,0x7fu);}
static void paid_game(unsigned players){
    unsigned i,seen_active=0,captured_ready=0,captured_p2=0;
    uint8_t high[3];
    memcpy(high,arcade_game.high_score,3);
    deaths[0]=deaths[1]=swaps=0;
    for(i=0;i<players;++i)coin();
    require(arcade_game.game_mode==2u&&arcade_game.credits==players,"coin/start screen");
    capture(players==1?"push-start-1":"push-start-2");
    frames(1,0xffu,players==1?0x5fu:0x3fu);
    require(arcade_game.credits==0u,"paid start credit subtraction");
    require(!memcmp(high,arcade_game.high_score,3),"high score survives paid start");
    for(i=0;i<18000u;++i){
        /* Both raw joystick ports are exercised during the opening of each
         * turn, then released so collisions and deaths happen naturally. */
        uint8_t a=0xffu,b=0x7fu;
        if(arcade_game.game_mode==3u&&arcade_game.game_state==3u){
            seen_active=1;
            if(arcade_game.current_player==0u&&arcade_game.dots_eaten<5u)a=0xfdu;
            if(arcade_game.current_player==1u&&arcade_game.dots_eaten<12u)b=0x7eu;
        }
        step(1u,a,b);
        if(!captured_ready&&arcade_game.game_mode==2u&&arcade_game.start_state==3u){capture(players==1?"ready-1":"ready-2");captured_ready=1;}
        if(!captured_p2&&arcade_game.game_mode==3u&&arcade_game.current_player==1u&&arcade_game.game_state==3u&&arcade_game.dots_eaten>=3u){capture("active-player-2");captured_p2=1;}
        if(seen_active&&arcade_game.game_mode==1u)break;
    }
    require(i<18000u,"natural game-over bound");
    require(deaths[0]==3u&&deaths[1]==(players==2?3u:0u),"three natural deaths per paid player");
    if(players==2u){require(swaps==5u,"six alternating turns");require(captured_p2,"active player 2 capture");require(arcade_game.scores[0].digits[0]!=arcade_game.scores[1].digits[0]||arcade_game.scores[0].digits[1]!=arcade_game.scores[1].digits[1],"independent player scores");}
    fprintf(stderr,"paid %u-player: %u frames, deaths %u/%u, swaps %u\n",players,i+1u,deaths[0],deaths[1],swaps);
    capture(players==1?"return-attract-1":"return-attract-2");
}
int main(void){
    uint8_t high[3];
    events=fopen("events.txt","w");transitions=fopen("transitions.csv","w");captures=fopen("captures.csv","w");
    require(events&&transitions&&captures,"open trace files");
    fputs("# Absolute frame; raw active-low port0 port1. Cocktail cabinet bit7 is low.\n",events);
    fputs("frame,phase,mode,substate,state,player,lives,saved_lives,dots,saved_dots,credits,flip,score1,score2\n",transitions);
    fputs("name,frames\n",captures);
    require(fwrite("PMFRNT1\0",1,8,stdout)==8,"magic write");putchar(sizeof playable_output&255u);putchar(sizeof playable_output>>8);
    step(0,0xffu,0x7fu);
    frames(1000,0xffu,0x7fu);capture("character-intro");
    frames(19000,0xffu,0x7fu);
    require(arcade_game.cabinet==1u,"cabinet DIP input");
    require(demo_frames&&demo_returns,"complete natural attract/demo cycle");
    fprintf(stderr,"natural attract: 20000 frames, %u demo frames, %u returns\n",demo_frames,demo_returns);
    phase=1;phase_frame=0;paid_game(1);
    frames(60,0xffu,0x7fu);phase=2;phase_frame=0;paid_game(2);
    frames(60,0xffu,0x7fu);phase=3;phase_frame=0;
    memcpy(high,arcade_game.high_score,3);require(high[0]||high[1]||high[2],"nonzero retained high score");
    coin();frames(1,0xffu,0x5fu);frames(400,0xffu,0x7fu);
    require(arcade_game.game_mode==3u&&!memcmp(high,arcade_game.high_score,3),"subsequent paid game retains high score");capture("paid-restart");
    fprintf(stderr,"frontend fixture: %u frames, %u records, %u snapshots, %u transitions\n",frame,record,snapshots,changes);
    require(!ferror(stdout)&&!fclose(events)&&!fclose(transitions)&&!fclose(captures),"flush trace files");return 0;
}
'''


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory',type=Path)
    args=parser.parse_args();directory=args.directory.resolve();directory.mkdir(parents=True,exist_ok=True)
    game=(HERE.parent/'pacman_arcade.c').read_text()
    extra,size=probe(game);extra=extra[:extra.index('void playable_action')]
    extra+='''void frontend_action(uint8_t action,uint8_t input0,uint8_t input1) {
    if(action==0u) arcade_boot();
    else arcade_frame(input0,input1);
}
'''
    source=directory/'frontend.c';source.write_text(game+'\n'+extra)
    driver=directory/'driver.c';driver.write_text(DRIVER)
    streams=[];traces=[]
    for index,cc in enumerate(compilers()):
        executable=directory/f'host-{index}';output=directory/f'host-{index}.bin'
        subprocess.run([cc,'-std=c99','-O2','-Wall','-Wextra','-Werror','-pedantic','-I',str(ROOT/'compiler/include'),str(driver),'-o',str(executable)],check=True)
        with output.open('wb') as stream:subprocess.run([str(executable)],cwd=directory,stdout=stream,check=True)
        streams.append(output.read_bytes());traces.append(tuple((directory/name).read_bytes() for name in ('events.txt','transitions.csv','captures.csv')))
    assert len(streams)>=2,'Clang and GNU GCC are required'
    assert all(x==streams[0] for x in streams),'host compiler replay mismatch'
    assert all(x==traces[0] for x in traces),'host compiler transition mismatch'
    (directory/'expected.bin').write_bytes(streams[0])
    metadata={'snapshot_bytes':size,'fixture_bytes':len(streams[0]),'game_sha256':hashlib.sha256(game.encode()).hexdigest(),'fixture_sha256':hashlib.sha256(streams[0]).hexdigest()}
    (directory/'fixture.json').write_text(json.dumps(metadata,indent=2)+'\n')
    print(f'Clang/GCC frontend fixture: {len(streams[0])} bytes, {size}-byte canonical snapshots',flush=True)
if __name__=='__main__':main()
