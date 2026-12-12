/* Original-instruction sprite tests. Expected images/positions come from the
 * independently identified first two program banks, not rendering formulas. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#ifndef ARCADE_PRESENTATION_CORE
#define ARCADE_PRESENTATION_CORE "../pacman_arcade.c"
#endif
#include ARCADE_PRESENTATION_CORE
#include "../../../tests/support/z80_subset.h"
#include "presentation_bytes.h"
static z80_t cpu;
static uint32_t cases, isa_checks, random_state = 0x34964f2au;
static uint8_t random_byte(void) { random_state ^= random_state << 13; random_state ^= random_state >> 17; random_state ^= random_state << 5; return (uint8_t)random_state; }
static void require(int result, const char *name) { if (!result) { fprintf(stderr,"presentation %s case%"PRIu32" pc%04x\n",name,cases,cpu.pc); exit(1); } }

/* Narrow new instructions, kept separate until the shared oracle merge.
 * Zilog UM0080: logical ops reset N/C (AND sets H); BIT preserves C, sets H,
 * clears N; LD and SET leave flags unchanged. Only documented C/Z for BIT
 * are observed by this game. S uses the existing oracle's unobserved zero. */
static void presentation_step(void)
{
    uint8_t opcode = cpu.memory[cpu.pc];
    uint8_t next = cpu.memory[(uint16_t)(cpu.pc + 1u)];
    if (opcode == 0x1eu) {
        z80_fetch(&cpu); cpu.e=z80_fetch(&cpu);
    } else if (opcode == 0x2fu) {
        z80_fetch(&cpu); cpu.a=(uint8_t)~cpu.a; cpu.f|=(Z80_H|Z80_N);
    } else if (opcode == 0xa0u || opcode == 0xa9u || opcode == 0xb1u || opcode == 0xb0u) {
        z80_fetch(&cpu);
        cpu.a = opcode == 0xa0u ? (uint8_t)(cpu.a & cpu.b) :
            opcode == 0xa9u ? (uint8_t)(cpu.a ^ cpu.c) : (uint8_t)(cpu.a | (opcode == 0xb0u ? cpu.b : cpu.c));
        z80_flags(&cpu,cpu.a,opcode == 0xa0u ? Z80_H : 0u);
    } else if ((opcode == 0xddu || opcode == 0xfdu) && next >= 0x70u && next <= 0x77u && next != 0x76u) {
        uint16_t base = opcode == 0xddu ? cpu.ix : cpu.iy;
        uint8_t displacement;
        z80_fetch(&cpu); z80_fetch(&cpu); displacement=z80_fetch(&cpu);
        cpu.memory[(uint16_t)(base + (displacement < 128u ? displacement : displacement - 256))] = *z80_reg(&cpu,(uint8_t)(next & 7u));
    } else if (opcode == 0xedu && next == 0x43u) {
        uint16_t address;
        z80_fetch(&cpu); z80_fetch(&cpu); address=z80_fetch_word(&cpu);
        z80_store_word(&cpu,address,z80_bc(&cpu));
    } else if (opcode == 0xcbu && (next == 0x72u || next == 0x7au || next == 0x67u)) {
        uint8_t mask=(uint8_t)(1u << ((next >> 3) & 7u));
        z80_fetch(&cpu);z80_fetch(&cpu);
        cpu.f=(uint8_t)((cpu.f&Z80_C)|Z80_H|(((next==0x67u?cpu.a:cpu.d)&mask)==0u?Z80_Z:0u));
    } else if (opcode == 0xcbu && (next == 0xf3u || next == 0xfbu)) {
        z80_fetch(&cpu);z80_fetch(&cpu);cpu.e|=(uint8_t)(1u << ((next>>3)&7u));
    } else if (opcode == 0xc4u) {
        uint16_t destination;
        z80_fetch(&cpu);destination=z80_fetch_word(&cpu);
        if ((cpu.f&Z80_Z)==0u) { z80_push(&cpu,cpu.pc);cpu.pc=destination; }
    } else { z80_step(&cpu); return; }
    ++cpu.instructions;
}
static void instruction(uint8_t a,uint8_t b,uint8_t c,uint8_t d) { cpu.memory[0x8000]=a;cpu.memory[0x8001]=b;cpu.memory[0x8002]=c;cpu.memory[0x8003]=d;cpu.pc=0x8000;memset(cpu.executable+0x8000,1,4); }
static void isa_tests(void)
{
    unsigned value,flags,other,which,displacement;
    for(value=0;value<256;++value)for(flags=0;flags<256;++flags){
        instruction(0x1e,(uint8_t)value,0,0);cpu.f=(uint8_t)flags;presentation_step();
        require(cpu.e==value&&cpu.f==flags&&cpu.pc==0x8002,"LD E,n flags");++isa_checks;
        instruction(0x2f,0,0,0);cpu.a=(uint8_t)value;cpu.f=(uint8_t)flags;presentation_step();
        require(cpu.a==(uint8_t)(255u-value)&&cpu.f==(uint8_t)(flags|0x12),"CPL flags");++isa_checks;
    }
    for(which=0;which<4;++which)for(value=0;value<256;++value)for(other=0;other<256;++other)for(flags=0;flags<2;++flags){
        uint8_t result=(uint8_t)(which==0?(value&other):which==1?(value^other):(value|other));
        uint8_t expected=(uint8_t)((result==0?0x40:0)|(result&0x80)|(which==0?0x10:0));
        instruction(which==0?0xa0:which==1?0xa9:which==2?0xb1:0xb0,0,0,0);cpu.a=(uint8_t)value;cpu.b=(uint8_t)((which==0||which==3)?other:255-other);cpu.c=(uint8_t)((which==0||which==3)?255-other:other);cpu.f=flags?0xff:0;
        presentation_step();require(cpu.a==result&&(cpu.f&0xd3)==expected,"logical ISA");++isa_checks;
    }
    for(which=0;which<4;++which)for(value=0;value<256;++value)for(flags=0;flags<256;++flags){
        uint8_t op=which==0?0x72:which==1?0x7a:which==2?0xf3:0xfb;
        uint8_t mask=(which&1)?128:64;
        instruction(0xcb,op,0,0);cpu.d=(uint8_t)value;cpu.e=(uint8_t)value;cpu.f=(uint8_t)flags;presentation_step();
        require(which<2?(cpu.d==value&&(cpu.f&0x53)==((flags&1)|0x10|((value&mask)?0:0x40))):(cpu.e==(uint8_t)(value|mask)&&cpu.f==flags),"BIT/SET ISA");++isa_checks;
    }
    for(which=0;which<2;++which)for(value=0;value<8;++value)if(value!=6)for(displacement=0;displacement<256;++displacement)for(flags=0;flags<256;++flags){
        uint16_t base=flags&1?0:65535,address=(uint16_t)(base+(displacement<128?displacement:displacement-256));
        uint8_t *source;
        instruction(which?0xfd:0xdd,(uint8_t)(0x70+value),(uint8_t)displacement,0);cpu.ix=base;cpu.iy=base;cpu.f=(uint8_t)flags;
        source=z80_reg(&cpu,(uint8_t)value);*source=(uint8_t)(flags^0xa5);presentation_step();
        require(cpu.memory[address]==(uint8_t)(flags^0xa5)&&cpu.f==flags&&cpu.pc==0x8003,"indexed LD signed/wrap/flags");++isa_checks;
    }
    for(value=0;value<256;++value)for(flags=0;flags<256;++flags){
        instruction(0xcb,0x67,0,0);cpu.a=(uint8_t)value;cpu.f=(uint8_t)flags;presentation_step();
        require(cpu.a==value&&(cpu.f&0x53)==((flags&1)|0x10|((value&16)?0:0x40)),"BIT4 A flags");++isa_checks;
    }
    for(value=0;value<4;++value)for(flags=0;flags<256;++flags){
        uint16_t sp=value==0?0:value==1?1:value==2?65535:0x7000;
        instruction(0xc4,0,0x90,0);cpu.sp=sp;cpu.f=(uint8_t)flags;presentation_step();
        require(cpu.f==flags&&cpu.pc==((flags&0x40)?0x8003:0x9000)&&cpu.sp==(uint16_t)(sp-((flags&0x40)?0:2)),"CALL NZ condition/stack/flags");
        if((flags&0x40)==0) require(z80_word(&cpu,cpu.sp)==0x8003,"CALL NZ return bytes");
        ++isa_checks;
    }
    for(value=0;value<65536;++value){
        uint16_t address=(uint16_t)(value^0x5a5a);uint8_t flags=(uint8_t)value;
        instruction(0xed,0x43,(uint8_t)address,(uint8_t)(address>>8));z80_set_bc(&cpu,(uint16_t)value);cpu.f=flags;presentation_step();
        require(z80_word(&cpu,address)==value&&z80_bc(&cpu)==value&&cpu.f==flags&&cpu.pc==0x8004,"LD(nn),BC order/wrap/flags");++isa_checks;
    }
}
static void run(uint16_t entry,uint16_t end) { unsigned steps=0;cpu.pc=entry;while(cpu.pc!=end){require(++steps<3000,"oracle budget");presentation_step();} }
static void call_original(uint16_t entry) { cpu.sp=0x6000;z80_push(&cpu,0xffff);run(entry,0xffff); }
static void map_coord(uint16_t address,arcade_coord_t value) { cpu.memory[address]=value.row;cpu.memory[address+1u]=value.column; }
static void compare_case(void)
{
    arcade_game_t before,expected;
    unsigned i;
    ++cases; memset(cpu.memory+0x4c00,0xa5,0x300);
    cpu.memory[0x4e06]=arcade_game.intermission1_state;
    cpu.memory[0x4e07]=arcade_game.intermission2_state;
    cpu.memory[0x4e08]=arcade_game.intermission3_state;
    for(i=0;i<6;++i){cpu.memory[0x4c02+2*i]=arcade_game.sprites[i].image;cpu.memory[0x4c03+2*i]=arcade_game.sprites[i].color;map_coord((uint16_t)(0x4c12+2*i),arcade_game.sprite_pixel[i]);}
    for(i=0;i<4;++i){map_coord((uint16_t)(0x4d00+2*i),arcade_game.ghost_pixel[i]);cpu.memory[0x4d2c+i]=arcade_game.ghost_next_direction[i];cpu.memory[0x4dac+i]=arcade_game.ghost_inactive[i];cpu.memory[0x4da7+i]=arcade_game.ghost_frightened[i];}
    map_coord(0x4d08,arcade_game.player_pixel);map_coord(0x4dd2,arcade_game.fruit_pixel);
    map_coord(0x4d39,arcade_game.player_pixel_tile);
    cpu.memory[0x4e72]=arcade_game.cabinet;cpu.memory[0x4e09]=arcade_game.current_player;cpu.memory[0x4da5]=arcade_game.lethal;cpu.memory[0x4da4]=arcade_game.selected;cpu.memory[0x4d30]=arcade_game.player_direction;cpu.memory[0x4dc0]=arcade_game.animation_frame;cpu.memory[0x4dd1]=arcade_game.eaten_phase;cpu.memory[0x4da6]=arcade_game.frightened;
    before=arcade_game;call_original(0x039d);call_original(0x1490);call_original(0x141f);expected=before;
    for(i=0;i<4;++i){expected.ghost_pixel[i].row=cpu.memory[0x4d00+2*i];expected.ghost_pixel[i].column=cpu.memory[0x4d01+2*i];}
    expected.fruit_pixel.row=cpu.memory[0x4dd2];expected.fruit_pixel.column=cpu.memory[0x4dd3];
    for(i=0;i<6;++i){expected.sprites[i].image=cpu.memory[0x4c02+2*i];expected.sprites[i].color=cpu.memory[0x4c03+2*i];expected.sprite_pixel[i].row=cpu.memory[0x4c12+2*i];expected.sprite_pixel[i].column=cpu.memory[0x4c13+2*i];}
    arcade_intermission_sprite_positions();arcade_sprite_update();require(memcmp(&expected,&arcade_game,sizeof expected)==0,"update and unrelated state");
    /* A selected-zero animation case cannot be an eaten-score pause. */
    if(arcade_game.eaten_phase==1u&&arcade_game.selected==0u){arcade_game.eaten_phase=0u;cpu.memory[0x4dd1]=0u;}
    before=arcade_game;run(0x00d5,0x018c);arcade_sprite_stage();require(memcmp(&before,&arcade_game,sizeof before)==0,"stage leaves game state");
    for(i=0;i<6;++i){require(arcade_sprite_output[i].image==cpu.memory[0x4ff2+2*i]&&arcade_sprite_output[i].color==cpu.memory[0x4ff3+2*i],"staged image/color");require(arcade_sprite_output_pixel[i].row==cpu.memory[0x5062+2*i]&&arcade_sprite_output_pixel[i].column==cpu.memory[0x5063+2*i],"staged coordinates");}
}
int main(void)
{
    unsigned i,j,direction,flip,gate,scene;
    (void)z80_call; ARCADE_COLOR_WRITE(0x4400u,0u); (void)ARCADE_COLOR_READ(0x4400u);
    isa_tests();memcpy(cpu.memory,presentation_rom,0x2000);memset(cpu.executable,1,0x2000);
    for(i=0;i<10000;++i){uint8_t *bytes=(uint8_t*)&arcade_game;for(j=0;j<sizeof arcade_game;++j)bytes[j]=random_byte();arcade_game.player_direction&=3u;arcade_game.selected%=5u;arcade_game.intermission1_state=arcade_game.intermission2_state=arcade_game.intermission3_state=0;compare_case();}
    for(i=0;i<256;++i)for(direction=0;direction<4;++direction)for(flip=0;flip<2;++flip)for(gate=0;gate<3;++gate){
        memset(&arcade_game,0,sizeof arcade_game);arcade_game.player_direction=(uint8_t)direction;arcade_game.player_pixel.row=(uint8_t)i;arcade_game.player_pixel.column=(uint8_t)i;arcade_game.animation_frame=(uint8_t)i;arcade_game.cabinet=(uint8_t)flip;arcade_game.current_player=1u;arcade_game.lethal=gate==1;arcade_game.selected=gate==2?1:0;arcade_game.eaten_phase=1u;arcade_game.frightened=(uint8_t)i;
        for(j=0;j<6;++j){arcade_game.sprites[j].image=(uint8_t)i;arcade_game.sprites[j].color=(uint8_t)(255-i);if(j<4){arcade_game.ghost_pixel[j]=arcade_game.player_pixel;arcade_game.ghost_next_direction[j]=(uint8_t)i;arcade_game.ghost_frightened[j]=(uint8_t)((i>>j)&1);arcade_game.ghost_inactive[j]=(uint8_t)((i>>(j+4))&1);}}
        compare_case();
    }
    for(i=0;i<256;++i)for(j=1;j<=4;++j){arcade_game.eaten_phase=(uint8_t)i;arcade_game.selected=(uint8_t)j;arcade_game.frightened=(uint8_t)i;compare_case();}
    require(cases==17168u,"ordinary sprite coverage retained");
    /* Every cinematic state byte, column byte and cabinet orientation. Vary
     * lethal/selected gates too: cinematic overrides follow both branches. */
    for(scene=0;scene<3;++scene)for(i=0;i<256;++i)for(j=0;j<256;++j)for(flip=0;flip<2;++flip){
        memset(&arcade_game,0,sizeof arcade_game);
        if(scene==0)arcade_game.intermission1_state=(uint8_t)i;
        else if(scene==1)arcade_game.intermission2_state=(uint8_t)i;
        else arcade_game.intermission3_state=(uint8_t)i;
        arcade_game.player_pixel.row=(uint8_t)(255-j);arcade_game.player_pixel.column=(uint8_t)j;
        arcade_game.player_pixel_tile.column=(uint8_t)j;arcade_game.ghost_pixel[0].column=(uint8_t)j;
        arcade_game.animation_frame=(uint8_t)(j^0xa5u);arcade_game.player_direction=(uint8_t)(j&3u);
        arcade_game.cabinet=(uint8_t)flip;arcade_game.current_player=1u;
        arcade_game.selected=j%3u==1u?1u:0u;arcade_game.lethal=j%3u==2u?1u:0u;
        for(gate=0;gate<6;++gate){arcade_game.sprites[gate].image=(uint8_t)(i+gate);arcade_game.sprites[gate].color=(uint8_t)(j+gate);}
        compare_case();
    }
    /* Independent row/column byte wrapping for the large-player quartet. */
    for(i=0;i<65536u;++i){
        memset(&arcade_game,0,sizeof arcade_game);arcade_game.intermission1_state=5u;
        arcade_game.player_pixel.row=(uint8_t)i;arcade_game.player_pixel.column=(uint8_t)(i>>8);
        arcade_game.cabinet=(uint8_t)(i&1u);arcade_game.current_player=1u;compare_case();
    }
    /* Although normal scenes are exclusive, retain exact original ordering
     * when multiple state bytes are nonzero, including raw palette/flag data. */
    for(i=0;i<10000;++i){uint8_t *bytes=(uint8_t*)&arcade_game;for(j=0;j<sizeof arcade_game;++j)bytes[j]=random_byte();arcade_game.player_direction&=3u;arcade_game.selected%=5u;compare_case();}
    for(i=0;i<256;++i){
        arcade_game_t expected;
        uint8_t tiles[1024];
        memset(&arcade_game,0,sizeof arcade_game);arcade_game.game_mode=3;arcade_game.score_blink_clock=(uint8_t)i;
        memset(cpu.memory+0x4000,0xa5,0x1000);cpu.memory[0x4dce]=(uint8_t)i;cpu.memory[0x4e00]=3;cpu.memory[0x4e09]=0;cpu.memory[0x4e70]=0;
        cpu.memory[0x4dd6]=arcade_game.coin_lamp_mode;cpu.memory[0x4e6e]=arcade_game.credits;
        cpu.memory[0x5004]=arcade_game.start_lamps[0];cpu.memory[0x5005]=arcade_game.start_lamps[1];
        memset(arcade_video_tiles,0xa5,1024);expected=arcade_game;
        call_original(0x02fd);expected.score_blink_clock=cpu.memory[0x4dce];memcpy(tiles,cpu.memory+0x4000,1024);
        expected.start_lamps[0]=cpu.memory[0x5004];expected.start_lamps[1]=cpu.memory[0x5005];
        arcade_player_label_tick();require(memcmp(tiles,arcade_video_tiles,1024)==0&&memcmp(&expected,&arcade_game,sizeof expected)==0,"direct one-player label including byte wrap");
    }
    printf("PASS: 256 original player-label clock states; 17168 ordinary and 468752 cinematic sprite cases; ");
    printf("%"PRIu32" independent presentation ISA checks, %"PRIu32" original update/stage cases\n",isa_checks,cases);
    return 0;
}
