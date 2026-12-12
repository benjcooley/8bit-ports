/* Test-only original Z80 instruction comparisons for sound control. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../pacman_arcade.c"
#include "../../../tests/support/z80_subset.h"
#include "sound_reference.h"
#include "sound_mapping.h"
static z80_t cpu;
static uint8_t before[65536], after[65536];
static uint32_t checks, calls, rng=0x8fc25a13u;
static uint16_t current_entry;
static void check(uint8_t ok, const char *what)
{
    ++checks;
    if (!ok) {fprintf(stderr,"FAIL %s entry%04x calls%lu checks%lu\n",what,current_entry,(unsigned long)calls,(unsigned long)checks);exit(1);}
}
static uint8_t random_byte(void) {rng=rng*1664525u+1013904223u;return(uint8_t)(rng>>24);}
/* Test-only ISA additions; no interpreter is included in the game. */
static void sound_step(z80_t *c)
{
    uint8_t op=c->memory[c->pc],next=c->memory[(uint16_t)(c->pc+1u)],v,bit;
    uint16_t address;
    if(op==0x2fu) { (void)z80_fetch(c);++c->instructions;c->a=(uint8_t)~c->a;c->f=(uint8_t)((c->f&(Z80_S|Z80_Z|Z80_C))|Z80_H|Z80_N);return; }
    if(op==0x1eu) { (void)z80_fetch(c);c->e=z80_fetch(c);++c->instructions;return; }
    if(op>=0xa0u&&op<=0xa7u) {
        (void)z80_fetch(c);++c->instructions;c->a&=*z80_reg(c,(uint8_t)(op&7u));z80_flags(c,c->a,Z80_H);return;
    }
    if(op==0xedu&&next==0x44u) {
        (void)z80_fetch(c);(void)z80_fetch(c);++c->instructions;v=c->a;c->a=0u;z80_sub_a(c,v,0u);return;
    }
    if((op==0xddu||op==0xfdu)&&((next>=0x70u&&next<=0x77u&&next!=0x76u)||next==0x35u||next==0xa6u||next==0xcbu)) {
        (void)z80_fetch(c);next=z80_fetch(c);v=z80_fetch(c);++c->instructions;
        address=(uint16_t)((op==0xddu?c->ix:c->iy)+(v<128u?v:v-256));
        if(next==0x35u)z80_increment(c,&c->memory[address],1u);
        else if(next==0xa6u) {c->a&=c->memory[address];z80_flags(c,c->a,Z80_H);}
        else if(next!=0xcbu)c->memory[address]=*z80_reg(c,(uint8_t)(next&7u));
        else {
            next=z80_fetch(c);bit=(uint8_t)(1u<<((next>>3)&7u));v=c->memory[address];
            if(next==0x46u||next==0x7eu)c->f=(uint8_t)((c->f&Z80_C)|Z80_H|((v&bit)==0u?Z80_Z:0u)|((bit==0x80u)?(v&Z80_S):0u));
            else if(next==0xc6u)c->memory[address]=(uint8_t)(v|bit);
            else if(next==0x86u)c->memory[address]=(uint8_t)(v&(uint8_t)~bit);
            else z80_bad(c,(uint16_t)(c->pc-4u),next);
        }
        return;
    }
    z80_step(c);
}
static void original(uint16_t entry)
{
    current_entry=entry;++calls;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entry;cpu.instructions=0u;
    while(cpu.pc!=0xffffu) {if(cpu.instructions>12000u){fprintf(stderr,"budget pc%04x\n",cpu.pc);abort();}sound_step(&cpu);}
    check((uint8_t)(cpu.sp==0x6000u),"original stack");
}
static void isa_tests(void)
{
    static z80_t c;
    uint16_t a,b,f;uint8_t bank,k,expected,flags;
    static const uint8_t bits[]={0x46u,0x7eu,0xc6u,0x86u};
    memset(c.executable+0x7000u,1,4u);c.memory[0x7000u]=0xc9u;z80_call(&c,0x7000u);
    for(a=0u;a<256u;++a)for(b=0u;b<256u;++b) {
        for(k=0u;k<2u;++k) {
            c.pc=0x7000u;c.a=(uint8_t)a;c.c=(uint8_t)b;c.e=(uint8_t)b;c.f=0xffu;c.memory[0x7000u]=k==0u?0xa1u:0xa3u;sound_step(&c);
            expected=(uint8_t)(a&b);flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|16u);
            check((uint8_t)(c.a==expected&&c.f==flags),"AND C/E");
        }
        for(bank=0u;bank<2u;++bank) {
            c.pc=0x7000u;c.a=(uint8_t)a;c.f=0xffu;c.ix=c.iy=0x7180u;c.memory[0x7100u]=(uint8_t)b;
            c.memory[0x7000u]=bank==0u?0xddu:0xfdu;c.memory[0x7001u]=0xa6u;c.memory[0x7002u]=0x80u;sound_step(&c);
            expected=(uint8_t)(a&b);flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|16u);
            check((uint8_t)(c.a==expected&&c.f==flags),"indexed AND");
        }
    }
    for(a=0u;a<256u;++a)for(f=0u;f<256u;++f) {
        c.pc=0x7000u;c.f=(uint8_t)f;c.memory[0x7000u]=0x1eu;c.memory[0x7001u]=(uint8_t)a;sound_step(&c);
        check((uint8_t)(c.e==a&&c.f==f),"LD E,n preserves flags");
        c.pc=0x7000u;c.a=(uint8_t)a;c.f=(uint8_t)f;c.memory[0x7000u]=0x2fu;sound_step(&c);
        check((uint8_t)(c.a==(uint8_t)(255u-a)&&c.f==((f&193u)|18u)),"CPL tracked flags");
        c.pc=0x7000u;c.a=(uint8_t)a;c.f=(uint8_t)f;c.memory[0x7000u]=0xedu;c.memory[0x7001u]=0x44u;sound_step(&c);
        expected=(uint8_t)(0u-a);flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|(a!=0u?1u:0u)|2u|((a&15u)!=0u?16u:0u));
        check((uint8_t)(c.a==expected&&c.f==flags),"NEG");
        for(bank=0u;bank<2u;++bank) {
            c.ix=c.iy=0x7180u;c.memory[0x7000u]=bank==0u?0xddu:0xfdu;c.memory[0x7002u]=0x80u;
            for(k=0u;k<8u;++k)if(k!=6u) {
                c.pc=0x7000u;c.f=(uint8_t)f;*z80_reg(&c,k)=(uint8_t)a;c.memory[0x7001u]=(uint8_t)(0x70u+k);sound_step(&c);
                check((uint8_t)(c.memory[0x7100u]==a&&c.f==f),"indexed store/flags");
            }
            c.pc=0x7000u;c.f=(uint8_t)f;c.memory[0x7100u]=(uint8_t)a;c.memory[0x7001u]=0x35u;sound_step(&c);
            expected=(uint8_t)(a-1u);flags=(uint8_t)((expected&128u)|(expected==0u?64u:0u)|(f&1u)|2u|((a&15u)==0u?16u:0u));
            check((uint8_t)(c.memory[0x7100u]==expected&&c.f==flags),"indexed DEC");
            for(k=0u;k<4u;++k) {
                uint8_t bit=k==1u?0x80u:1u;
                c.pc=0x7000u;c.f=(uint8_t)f;c.memory[0x7100u]=(uint8_t)a;c.memory[0x7001u]=0xcbu;c.memory[0x7003u]=bits[k];sound_step(&c);
                if(k<2u) {
                    flags=(uint8_t)((f&1u)|16u|((a&bit)==0u?64u:0u)|(k==1u?(a&128u):0u));
                    check((uint8_t)(c.memory[0x7100u]==a&&c.f==flags),"indexed BIT");
                } else {
                    expected=k==2u?(uint8_t)(a|1u):(uint8_t)(a&254u);
                    check((uint8_t)(c.memory[0x7100u]==expected&&c.f==f),"indexed SET/RES");
                }
            }
        }
    }
    printf("sound ISA checks: %lu\n",(unsigned long)checks);
}
static void seed_state(void)
{
    uint16_t a;uint8_t i;
    memset(&arcade_game,0,sizeof arcade_game);
    for(a=0x4e8cu;a<0x4efcu;++a)before[a]=random_byte();
    sound_load(before);
    for(i=0u;i<3u;++i) {
        arcade_game.audio.song_commands[i]=0u;
        arcade_game.audio.effects[i].envelope&=15u;
        arcade_game.audio.songs[i].envelope&=15u;
    }
    arcade_game.sound_extra_life=arcade_game.sound_frightened=arcade_game.sound_effects=0u;
}
static void run_tick(void)
{
    uint16_t a;
    sound_store(before);memcpy(cpu.memory+0x4c00u,before+0x4c00u,0x400u);memcpy(after,before,sizeof before);
    original(0x2d0cu);original(0x2cc1u);
    arcade_sound_tick();sound_store(after);
    check((uint8_t)(arcade_game.runtime_fault==0u),"valid sound data domain");
    for(a=0x4e8cu;a<0x4efcu;++a)if(after[a]!=cpu.memory[a]) {
        fprintf(stderr,"sound byte%04x original%02x C%02x\n",a,cpu.memory[a],after[a]);check(0u,"all sound state/output bytes");
    }
    ++checks;
}
static void effect_tests(void)
{
    uint16_t command;uint8_t voice,mode,fresh,count;
    for(voice=0u;voice<3u;++voice)for(command=0u;command<256u;++command)
        for(mode=0u;mode<16u;++mode)for(fresh=0u;fresh<2u;++fresh)for(count=0u;count<3u;++count) {
            seed_state();arcade_game.audio.effects[voice].active=fresh?0u:0xffu;
            arcade_game.audio.effects[voice].envelope=mode;arcade_game.audio.effects[voice].countdown=count;
            arcade_game.clock.forward=(uint8_t)command;
            if(voice==0u)arcade_game.sound_extra_life=(uint8_t)command;
            else if(voice==1u)arcade_game.sound_frightened=(uint8_t)command;
            else arcade_game.sound_effects=(uint8_t)command;
            run_tick();
        }
}
static void song_tests(void)
{
    uint16_t shift;uint8_t voice,mode,note;
    for(voice=0u;voice<2u;++voice)for(shift=0u;shift<256u;++shift)
        for(mode=0u;mode<16u;++mode)for(note=0u;note<2u;++note) {
            seed_state();arcade_game.audio.song_commands[voice]=1u;
            arcade_game.audio.songs[voice].active=1u;arcade_game.audio.songs[voice].countdown=2u;
            arcade_game.audio.songs[voice].shift=(uint8_t)shift;
            arcade_game.audio.songs[voice].envelope=mode;
            arcade_game.audio.songs[voice].note=(uint8_t)(note<<4);
            arcade_game.clock.forward=(uint8_t)shift;run_tick();
        }
}
static void timeline_tests(void)
{
    uint16_t tick;uint8_t program;
    for(program=1u;program<4u;++program) {
        memset(&arcade_game,0,sizeof arcade_game);
        arcade_game.audio.song_commands[0]=program;arcade_game.audio.song_commands[1]=program;
        for(tick=0u;tick<6000u;++tick) {
            arcade_game.clock.forward=(uint8_t)tick;
            if(tick%47u==0u)arcade_game.sound_effects^=3u;
            if(tick%211u==0u)arcade_game.sound_frightened^=0x41u;
            if(tick%313u==0u)arcade_game.sound_extra_life|=1u;
            run_tick();
        }
    }
}
static void stage_tests(void)
{
    uint16_t n;uint8_t i;
    for(n=0u;n<1024u;++n) {
        seed_state();for(i=0u;i<3u;++i)arcade_game.audio.song_commands[i]=(uint8_t)(n>>(2u*i));
        sound_store(before);memcpy(cpu.memory+0x4c00u,before+0x4c00u,0x400u);memcpy(after,before,sizeof before);
        cpu.pc=0x9du;cpu.instructions=0u;while(cpu.pc!=0xd5u)sound_step(&cpu);
        ++calls;arcade_sound_stage();sound_store(after);
        for(i=0u;i<3u;++i)check((uint8_t)(after[0x5045u+5u*i]==cpu.memory[0x5045u+5u*i]),"waveform selection/staging");
        check((uint8_t)(memcmp(after+0x5050u,cpu.memory+0x5050u,16u)==0),"previous tick register staging");
    }
}
int main(void)
{
    size_t i;
    memcpy(cpu.memory,sound_rom,sizeof sound_rom);
    for(i=0u;i<sizeof sound_code_ranges/sizeof sound_code_ranges[0];++i)
        memset(cpu.executable+sound_code_ranges[i][0],1,(size_t)(sound_code_ranges[i][1]-sound_code_ranges[i][0]));
    isa_tests();effect_tests();song_tests();timeline_tests();stage_tests();
    printf("sound: %lu checks, %lu original calls\n",(unsigned long)checks,(unsigned long)calls);return 0;
}
