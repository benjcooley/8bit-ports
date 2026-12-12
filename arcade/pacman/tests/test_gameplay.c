/* Independent original-byte gameplay lifecycle differential.
 * Added test-only instructions are exhaustively checked before gameplay.
 * The shipped C remains ordinary direct game logic. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t colors[1024];
static uint8_t color_read(uint16_t address);
static void color_write(uint16_t address,uint8_t value);
#define ARCADE_COLOR_READ(address) color_read(address)
#define ARCADE_COLOR_WRITE(address,value) color_write((address),(value))
#include "../pacman_arcade.c"
#include "../../../tests/support/z80_subset.h"
#include "gameplay_reference.h"
#include "gameplay_mapping.h"

static z80_t cpu;
static uint8_t before[65536], actual[65536];
static uint32_t checks, calls, rng=0x91a6c235u;
static uint16_t current_entry;
static uint16_t color_address[8];
static uint8_t color_value[8],color_kind[8],color_count;
static void check(uint8_t ok,const char *message) {
    ++checks;
    if(ok==0u) {fprintf(stderr,"FAIL %s entry=%04x calls=%"PRIu32" checks=%"PRIu32"\n",message,current_entry,calls,checks);exit(1);}
}
static uint8_t random_byte(void) {rng=rng*1664525u+1013904223u;return(uint8_t)(rng>>24);}
static uint8_t color_read(uint16_t a) {
    uint8_t value;
    if(a<0x4400u||a>=0x4800u||color_count>=8u)abort();
    value=colors[a-0x4400u];color_address[color_count]=a;color_value[color_count]=value;color_kind[color_count++]=0u;return value;
}
static void color_write(uint16_t a,uint8_t v) {
    if(a<0x4400u||a>=0x4800u||color_count>=8u)abort();
    color_address[color_count]=a;color_value[color_count]=v;color_kind[color_count++]=1u;colors[a-0x4400u]=v;
}
static uint8_t added_cb(uint8_t op) {
    return(uint8_t)(op==0xf0u||op==0xf8u||op==0xf6u||op==0xfeu||op==0xb6u||op==0xe6u||
        op==0xc7u||op==0xcfu||op==0xd7u||op==0xdfu||op==0xe7u);
}
/* Test-only ISA extension; production contains none of this dispatch. */
static void play_step(z80_t *c) {
    uint8_t op=c->memory[c->pc],next=c->memory[(uint16_t)(c->pc+1u)],v,*reg;
    uint16_t address,index;
    if(op==0xa0u||op==0xa6u||op==0xb1u||op==0x8au) {
        (void)z80_fetch(c);++c->instructions;
        if(op==0xa0u||op==0xa6u) {c->a&=op==0xa0u?c->b:c->memory[z80_hl(c)];z80_flags(c,c->a,Z80_H);}
        else if(op==0xb1u) {c->a|=c->c;z80_flags(c,c->a,0u);}
        else z80_add_a_carry(c,c->d,(uint8_t)(c->f&Z80_C));
        return;
    }
    if(op==0xcbu&&added_cb(next)!=0u) {
        (void)z80_fetch(c);next=z80_fetch(c);++c->instructions;
        reg=z80_reg(c,(uint8_t)(next&7u));v=(uint8_t)(1u<<((next>>3)&7u));
        *reg=next>=0xc0u?(uint8_t)(*reg|v):(uint8_t)(*reg&(uint8_t)~v);return;
    }
    if((op==0xddu||op==0xfdu)&&(next==0xbeu||next==0x35u||next==0x70u)) {
        (void)z80_fetch(c);next=z80_fetch(c);v=z80_fetch(c);++c->instructions;
        index=op==0xddu?c->ix:c->iy;
        address=(uint16_t)(index+(v<128u?v:v-256));
        if(next==0xbeu)z80_sub_a(c,c->memory[address],1u);
        else if(next==0x35u)z80_increment(c,&c->memory[address],1u);
        else c->memory[address]=c->b;
        return;
    }
    z80_step(c);
}
static void isa_tests(void) {
    static z80_t c;
    static const uint8_t bits[]={0xf0u,0xf8u,0xf6u,0xfeu,0xb6u,0xe6u,0xc7u,0xcfu,0xd7u,0xdfu,0xe7u};
    uint16_t a,b,f;uint8_t k,expected,flags,bank;uint16_t sum;
    memset(c.executable+0x7000u,1,4u);c.memory[0x7000u]=0xc9u;z80_call(&c,0x7000u);
    for(a=0u;a<256u;++a)for(b=0u;b<256u;++b) {
        for(k=0u;k<3u;++k) {
            c.pc=0x7000u;c.a=(uint8_t)a;c.b=(uint8_t)b;c.c=(uint8_t)b;c.f=0xffu;z80_set_hl(&c,0x7100u);c.memory[0x7100u]=(uint8_t)b;
            c.memory[0x7000u]=k==0u?0xa0u:k==1u?0xa6u:0xb1u;play_step(&c);
            expected=k==2u?(uint8_t)(a|b):(uint8_t)(a&b);
            flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|(k==2u?0u:16u));
            check((uint8_t)(c.a==expected&&c.f==flags),"new logical instruction");
        }
        for(f=0u;f<2u;++f) {
            c.pc=0x7000u;c.a=(uint8_t)a;c.d=(uint8_t)b;c.f=(uint8_t)f;c.memory[0x7000u]=0x8au;play_step(&c);
            sum=(uint16_t)(a+b+f);expected=(uint8_t)sum;
            flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|(sum>255u?1u:0u)|(((a&15u)+(b&15u)+f)>15u?16u:0u));
            check((uint8_t)(c.a==expected&&c.f==flags),"ADC A,D");
        }
        for(bank=0u;bank<2u;++bank) {
            c.pc=0x7000u;c.ix=0x7180u;c.iy=0x7180u;c.a=(uint8_t)a;c.f=0xffu;
            c.memory[0x7000u]=bank==0u?0xddu:0xfdu;c.memory[0x7001u]=0xbeu;c.memory[0x7002u]=0x80u;c.memory[0x7100u]=(uint8_t)b;
            play_step(&c);expected=(uint8_t)(a-b);
            flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|(a<b?1u:0u)|2u|((a&15u)<(b&15u)?16u:0u));
            check((uint8_t)(c.a==a&&c.f==flags),"indexed CP");
        }
    }
    for(a=0u;a<256u;++a)for(f=0u;f<256u;++f) {
        for(k=0u;k<sizeof bits;++k) {
            c.pc=0x7000u;z80_set_hl(&c,0x7100u);*z80_reg(&c,(uint8_t)(bits[k]&7u))=(uint8_t)a;c.f=(uint8_t)f;
            c.memory[0x7000u]=0xcbu;c.memory[0x7001u]=bits[k];play_step(&c);
            expected=bits[k]>=0xc0u?(uint8_t)(a|(1u<<((bits[k]>>3)&7u))):(uint8_t)(a&~(1u<<((bits[k]>>3)&7u)));
            check((uint8_t)(*z80_reg(&c,(uint8_t)(bits[k]&7u))==expected&&c.f==f),"new SET/RES preserves flags");
        }
        for(bank=0u;bank<2u;++bank) {
            c.pc=0x7000u;c.ix=0x7180u;c.iy=0x7180u;c.f=(uint8_t)f;c.memory[0x7100u]=(uint8_t)a;
            c.memory[0x7000u]=bank==0u?0xddu:0xfdu;c.memory[0x7001u]=0x35u;c.memory[0x7002u]=0x80u;play_step(&c);
            expected=(uint8_t)(a-1u);flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|(f&1u)|2u|((a&15u)==0u?16u:0u));
            check((uint8_t)(c.memory[0x7100u]==expected&&c.f==flags),"indexed DEC");
            c.pc=0x7000u;c.b=(uint8_t)a;c.f=(uint8_t)f;c.memory[0x7001u]=0x70u;play_step(&c);
            check((uint8_t)(c.memory[0x7100u]==a&&c.f==f),"indexed store B");
        }
    }
    printf("ISA extension checks: %"PRIu32"\n",checks);
}
static void seed(void) {
    uint16_t i;
    arcade_game=(arcade_game_t){0};
    for(i=0x4c00u;i<0x4f00u;++i)before[i]=random_byte();
    state_load(before);
    arcade_game.queue.write_index=(uint8_t)(random_byte()&31u);arcade_game.queue.read_index=(uint8_t)(random_byte()&31u);
    for(i=0u;i<4u;++i) {arcade_game.ghost_direction[i]=(uint8_t)(random_byte()&3u);arcade_game.ghost_next_direction[i]=(uint8_t)(random_byte()&3u);}
    memset(colors,0x1au,sizeof colors);
}
static void run(uint16_t entry,uint8_t operation,uint8_t lookahead) {
    uint16_t i;uint8_t valid=1u,ec=0u;uint16_t ea[8];uint8_t ev[8],ek[8];
    current_entry=entry;++calls;
    state_store(before);memcpy(cpu.memory+0x4c00u,before+0x4c00u,0x300u);memcpy(cpu.memory+0x4400u,colors,1024u);
    memcpy(actual,before,sizeof actual);cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entry;cpu.instructions=0u;
    while(cpu.pc!=0xffffu) {
        if(cpu.instructions>10000u) {fprintf(stderr,"budget %04x\n",cpu.pc);abort();}
        if(entry==0x0c0du) {
            uint16_t address=0u;uint8_t kind=0u;
            if(cpu.pc==0x0c23u||cpu.pc==0x0c38u)address=z80_hl(&cpu);
            else if(cpu.pc==0x0c28u||cpu.pc==0x0c3du) {address=z80_hl(&cpu);kind=1u;}
            else if(cpu.pc==0x0c29u||cpu.pc==0x0c2cu||cpu.pc==0x0c2fu||cpu.pc==0x0c3eu) {address=z80_word(&cpu,(uint16_t)(cpu.pc+1u));kind=1u;}
            if(address!=0u) {if(ec>=8u)abort();ea[ec]=address;ev[ec]=kind!=0u?cpu.a:cpu.memory[address];ek[ec++]=kind;}
        }
        play_step(&cpu);
    }
    color_count=0u;
    switch(operation) {
    case 0u:arcade_eaten_handoff();break;
    case 1u:valid=arcade_eyes_blinky(lookahead);break;
    case 2u:valid=arcade_eyes_pinky(lookahead);break;
    case 3u:valid=arcade_eyes_inky(lookahead);break;
    case 4u:valid=arcade_eyes_clyde(lookahead);break;
    case 5u:valid=arcade_eaten_tick();break;
    case 6u:valid=arcade_death_tick();break;
    case 7u:arcade_fruit_spawn();break;
    case 8u:arcade_fruit_expire();break;
    case 9u:arcade_fruit_caption_expire();break;
    case 10u:arcade_animation_tick();break;
    case 11u:arcade_siren_tick();break;
    case 12u:arcade_palette_tick();break;
    case 13u:arcade_eyes_palette_tick();break;
    case 14u:arcade_energizer_blink();break;
    case 15u:arcade_eaten_timeout();break;
    default:abort();
    }
    check(valid,"valid original dispatcher input");state_store(actual);
    for(i=0x4c00u;i<0x4f00u;++i)if(actual[i]!=cpu.memory[i]) {
        fprintf(stderr,"RAM%04x original%02x C%02x\n",i,cpu.memory[i],actual[i]);check(0u,"original gameplay state");
    }
    check((uint8_t)(memcmp(colors,cpu.memory+0x4400u,1024u)==0),"color memory");
    check((uint8_t)(color_count==ec),"color access count");
    for(i=0u;i<ec;++i)check((uint8_t)(color_address[i]==ea[i]&&color_value[i]==ev[i]&&color_kind[i]==ek[i]),"ordered color IO");
    check((uint8_t)(cpu.sp==0x6000u),"original balanced stack");
}
int main(void) {
    uint16_t i,v,w;uint8_t j,k,stage;
    static const uint16_t death_edges[]={0u,1u,118u,119u,120u,178u,179u,180u,193u,194u,195u,208u,209u,210u,223u,224u,225u,238u,239u,240u,253u,254u,255u,268u,269u,270u,283u,284u,285u,298u,299u,300u,313u,314u,315u,343u,344u,345u,438u,439u,440u,65534u,65535u};
    static const uint16_t eye_entries[]={0x1094u,0x109eu,0x10a8u,0x10b4u};
    isa_tests();memcpy(cpu.memory,rom,sizeof rom);
    for(i=0u;i<sizeof code_ranges/sizeof code_ranges[0];++i)memset(cpu.executable+code_ranges[i][0],1u,(size_t)(code_ranges[i][1]-code_ranges[i][0]));
    for(v=0u;v<256u;++v) {
        seed();arcade_game.eaten_pending=(uint8_t)v;run(0x1066u,0u,0u);
        seed();arcade_game.animation_clock=(uint8_t)v;run(0x0e23u,10u,0u);
        seed();arcade_game.fruit_points=(uint8_t)v;run(0x1000u,8u,0u);
        seed();arcade_game.game_mode=(uint8_t)v;run(0x100bu,9u,0u);
        for(j=0u;j<2u;++j) {seed();arcade_game.energizer_blink_clock=(uint8_t)v;arcade_game.game_state=j==0u?3u:2u;memset(colors,v,sizeof colors);run(0x0c0du,14u,0u);}
        for(w=0u;w<256u;++w) {seed();arcade_game.lethal=0u;arcade_game.dots_eaten=(uint8_t)v;arcade_game.sound_frightened=(uint8_t)w;run(0x0e6cu,11u,0u);}
        seed();arcade_game.lethal=(uint8_t)v;run(0x0e6cu,11u,0u);
    }
    for(stage=0u;stage<17u;++stage)for(i=0u;i<sizeof death_edges/sizeof death_edges[0];++i)for(j=0u;j<4u;++j) {
        seed();arcade_game.lethal=stage;arcade_game.death_elapsed=death_edges[i];arcade_game.cabinet=(uint8_t)(j&1u);arcade_game.current_player=(uint8_t)(j>>1);run(0x1291u,6u,0u);
    }
    for(v=0u;v<256u;++v)for(stage=0u;stage<3u;++stage)for(j=1u;j<=4u;++j) {
        seed();arcade_game.selected=j;arcade_game.eaten_phase=stage;arcade_game.combo=(uint8_t)v;
        for(k=0u;k<16u;++k)arcade_game.timers[k].countdown=1u;
        if(v<16u)arcade_game.timers[v].countdown=0u;
        run(0x1235u,5u,0u);
    }
    for(v=0u;v<256u;++v)for(j=0u;j<4u;++j) {
        seed();arcade_game.lethal=0u;arcade_game.fruit_points=0u;arcade_game.dots_eaten=j<2u?70u:170u;
        arcade_game.fruit_spawned[0]=(uint8_t)(j&1u);arcade_game.fruit_spawned[1]=(uint8_t)(j&1u);arcade_game.level=(uint8_t)v;
        for(k=0u;k<16u;++k)arcade_game.timers[k].countdown=1u;
        if(v<16u)arcade_game.timers[v].countdown=0u;
        run(0x0eadu,7u,0u);
    }
    for(i=0u;i<32768u;++i) {
        seed();arcade_game.selected=(uint8_t)((i&7u)==0u);arcade_game.frightened_phase=(uint8_t)((i>>4)&15u);arcade_game.frightened_remaining=(uint16_t)(i&511u);
        for(j=0u;j<4u;++j)arcade_game.ghost_frightened[j]=(uint8_t)((i>>j)&1u);
        run(0x0ac3u,12u,0u);run(0x0bd6u,13u,0u);
    }
    for(j=0u;j<4u;++j)for(stage=0u;stage<(j<2u?3u:4u);++stage)for(v=0u;v<256u;++v) {
        seed();arcade_game.ghost_inactive[j]=stage;arcade_game.ghost_pixel[j].row=(uint8_t)v;arcade_game.ghost_pixel[j].column=(uint8_t)v;
        run(eye_entries[j],(uint8_t)(1u+j),0x1au);
    }
    for(v=0u;v<256u;++v) {
        seed();arcade_game.animation_clock=7u;arcade_game.animation_frame=(uint8_t)v;run(0x0e23u,10u,0u);
        seed();arcade_game.eaten_phase=(uint8_t)v;run(0x1272u,15u,0u);
        for(j=0u;j<4u;++j) {seed();arcade_game.energizer_blink_clock=9u;arcade_game.game_state=j==0u?3u:j==1u?2u:j==2u?0u:255u;memset(colors,v,sizeof colors);run(0x0c0du,14u,0u);}
        for(j=0u;j<3u;++j) {seed();arcade_game.lethal=j==1u?(uint8_t)v:0u;arcade_game.fruit_points=j==2u?(uint8_t)v:0u;arcade_game.dots_eaten=j==0u?(uint8_t)v:70u;arcade_game.fruit_spawned[0]=0u;arcade_game.fruit_spawned[1]=0u;run(0x0eadu,7u,0u);}
        for(j=0u;j<2u;++j) {seed();arcade_game.game_substate=j==0u?0x22u:0u;for(k=0u;k<4u;++k)arcade_game.ghost_inactive[k]=(uint8_t)(v&(1u<<k));run(0x0bd6u,13u,0u);}
    }
    for(v=0u;v<256u;++v)for(i=0u;i<6u;++i)for(j=0u;j<16u;++j) {
        static const uint16_t remaining[]={0u,1u,255u,256u,257u,65535u};
        seed();arcade_game.selected=0u;arcade_game.frightened_phase=0u;arcade_game.frightened_remaining=remaining[i];arcade_game.frightened=(uint8_t)(v&1u);
        for(k=0u;k<4u;++k) {arcade_game.ghost_frightened[k]=(uint8_t)(j&(1u<<k));arcade_game.sprites[k].color=(uint8_t)v;}
        arcade_game.sprites[4].color=(uint8_t)v;run(0x0ac3u,12u,0u);
    }
    /* Continuous eaten-score pause -> timed callback -> eyes handoff ->
     * entry through the door -> return to each actor's exact home tile. */
    for(j=0u;j<4u;++j) {
        seed();arcade_game.selected=(uint8_t)(j+1u);arcade_game.eaten_phase=0u;arcade_game.combo=(uint8_t)(j+1u);
        for(k=0u;k<4u;++k)arcade_game.ghost_inactive[k]=0u;
        arcade_game.ghost_frightened[j]=1u;arcade_game.ghost_state[j]=1u;
        arcade_game.ghost_pixel[j]=arcade_unpack(0x8063u);arcade_game.ghost_step[j]=arcade_steps[ARCADE_DOWN];
        run(0x1235u,5u,0u);run(0x1235u,5u,0u);run(0x1272u,15u,0u);run(0x1235u,5u,0u);run(0x1066u,0u,0u);
        run(eye_entries[j],(uint8_t)(j+1u),0x1au);
        check((uint8_t)(arcade_game.ghost_inactive[j]==2u),"eyes reach door");
        for(i=0u;i<28u;++i)run(eye_entries[j],(uint8_t)(j+1u),0x1au);
        if(j>=2u)for(i=0u;i<16u;++i)run(eye_entries[j],(uint8_t)(j+1u),0x1au);
        check((uint8_t)(arcade_game.ghost_inactive[j]==0u&&arcade_game.ghost_frightened[j]==0u&&arcade_game.ghost_state[j]==0u),"eyes return home");
        check((uint8_t)((arcade_game.sound_frightened&0x40u)==0u),"last eyes clears sound");
    }
    /* Continuous original death: finish occurs only at the original440th
     * substep, then life counts and game state advance once. */
    seed();arcade_game.lethal=1u;arcade_game.death_elapsed=0u;arcade_game.lives=3u;arcade_game.displayed_lives=2u;arcade_game.game_state=3u;
    for(i=0u;i<440u;++i)run(0x1291u,6u,0u);
    check((uint8_t)(arcade_game.lives==2u&&arcade_game.displayed_lives==1u&&arcade_game.game_state==4u),"complete original death sequence");
    /* Independent full-word elapsed domain at representative death stages. */
    for(i=0u;i<65535u;++i) {seed();arcade_game.lethal=(uint8_t)(i%17u);arcade_game.death_elapsed=i;run(0x1291u,6u,0u);}
    printf("PASS: %"PRIu32" checks, %"PRIu32" original calls\n",checks,calls);return 0;
}
