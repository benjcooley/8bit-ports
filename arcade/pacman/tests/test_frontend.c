/* Frontend differential tests reuse the independently tested video oracle.
 * No original instructions or test oracle are part of the shipped game. */
#define main arcade_runtime_test_main
#include "test_runtime.c"
#undef main
static uint32_t frontend_cases, frontend_isa;
static void front_require(uint8_t ok, const char *label) {
    if (!ok) { fprintf(stderr,"frontend %s case%lu pc%04x\n",label,(unsigned long)frontend_cases,cpu.pc);exit(1); }
}
static void front_step(void) {
    uint8_t op=cpu.memory[cpu.pc], next=cpu.memory[(uint16_t)(cpu.pc+1u)], old;
    if(op==0x17u||op==0x1fu) {
        (void)z80_fetch(&cpu);old=cpu.a;
        cpu.a=op==0x17u?(uint8_t)((old<<1)|(cpu.f&1u)):(uint8_t)((old>>1)|((cpu.f&1u)<<7));
        cpu.f=(uint8_t)((cpu.f&(Z80_S|Z80_Z))|(op==0x17u?old>>7:old&1u));
    } else if(op==0xceu) { (void)z80_fetch(&cpu);old=z80_fetch(&cpu);z80_add_a_carry(&cpu,old,(uint8_t)(cpu.f&1u));
    } else if(op==0x2fu) { (void)z80_fetch(&cpu);cpu.a=(uint8_t)~cpu.a;cpu.f|=Z80_H|Z80_N;
    } else if(op==0xa9u||op==0xb0u) { (void)z80_fetch(&cpu);cpu.a=op==0xa9u?(uint8_t)(cpu.a^cpu.c):(uint8_t)(cpu.a|cpu.b);z80_flags(&cpu,cpu.a,0u);
    } else if(op==0xcbu && next==0x00u) { (void)z80_fetch(&cpu);(void)z80_fetch(&cpu);old=cpu.b;cpu.b=(uint8_t)((old<<1)|(old>>7));z80_flags(&cpu,cpu.b,(uint8_t)(old>>7));
    } else if(op==0xcbu && (next==0x6fu||next==0x77u)) { (void)z80_fetch(&cpu);(void)z80_fetch(&cpu);cpu.f=(uint8_t)((cpu.f&1u)|Z80_H|((cpu.a&(1u<<((next>>3)&7u)))?0u:Z80_Z));
    } else {runtime_step(&cpu);return;}
    ++cpu.instructions;
}
static void front_isa_tests(void) {
    uint16_t value,flags,right;
    uint8_t op;
    memset(cpu.executable+0x8000u,1,3);
    for(op=0u;op<7u;++op)for(value=0u;value<256u;++value)for(flags=0u;flags<256u;++flags) {
        uint8_t result=0, expected=0;
        cpu.pc=0x8000u;cpu.a=(uint8_t)value;cpu.b=(uint8_t)value;cpu.c=(uint8_t)flags;cpu.f=(uint8_t)flags;
        cpu.memory[0x8000u]=op==0?0x17:op==1?0x1f:op==2?0x2f:op==3?0xa9:op==4?0xb0:0xcb;
        cpu.memory[0x8001u]=op==5?0:0x6f;
        front_step();
        if(op<2) {result=op==0?(uint8_t)(value*2u+(flags&1u)):(uint8_t)(value/2u+(flags&1u)*128u);expected=(uint8_t)((flags&0xc0u)|(op==0?value/128u:value%2u));}
        if(op==2) {result=(uint8_t)(255u-value);expected=(uint8_t)(flags|0x12u);}
        if(op==3||op==4) {result=op==3?(uint8_t)(value^flags):(uint8_t)value;expected=(uint8_t)((result&128u)|(result==0?64u:0u));}
        if(op==5) {result=(uint8_t)(value*2u+value/128u);expected=(uint8_t)((result&128u)|(result==0?64u:0u)|(value/128u));}
        if(op==6) {result=(uint8_t)value;expected=(uint8_t)((flags&1u)|16u|((value&32u)?0u:64u));}
        front_require((uint8_t)((op==5?cpu.b:cpu.a)==result&&cpu.f==expected),"new ISA result/flags");++frontend_isa;
    }
    for(value=0u;value<256u;++value)for(right=0u;right<256u;++right)for(flags=0u;flags<2u;++flags) {
        uint16_t sum=(uint16_t)(value+right+flags);uint8_t result=(uint8_t)sum;
        uint8_t expected=(uint8_t)((result&128u)|(result==0?64u:0u)|(sum>255u?1u:0u)|((value%16u+right%16u+flags)>15u?16u:0u));
        cpu.pc=0x8000u;cpu.a=(uint8_t)value;cpu.f=(uint8_t)flags;cpu.memory[0x8000u]=0xce;cpu.memory[0x8001u]=(uint8_t)right;front_step();
        front_require((uint8_t)(cpu.a==result&&cpu.f==expected),"ADC n ISA");++frontend_isa;
    }
}
/* Scalar fields whose original addresses participate in these entries. */
#define FRONT_FIELDS(X) \
 X(coin_history[0],0x4e66) X(coin_history[1],0x4e67) X(coin_history[2],0x4e68) \
 X(pending_coins,0x4e69) X(coin_phase,0x4e6a) X(coins_per_credit,0x4e6b) \
 X(partial_coins,0x4e6c) X(credits_per_coin,0x4e6d) X(credits,0x4e6e) \
 X(configured_lives,0x4e6f) X(two_players,0x4e70) X(bonus_threshold,0x4e71) \
 X(cabinet,0x4e72) X(alternate_names,0x4e75) X(sound_extra_life,0x4e9c) \
 X(coin_lamp_mode,0x4dd6) X(score_blink_clock,0x4dce) X(game_mode,0x4e00) \
 X(start_state,0x4e03) X(game_substate,0x4e02) X(game_state,0x4e04) \
 X(level,0x4e13) X(lives,0x4e14) X(displayed_lives,0x4e15) \
 X(audio.song_commands[0],0x4ecc) X(audio.song_commands[1],0x4edc) \
 X(coin_lockout,0x5006) X(coin_counter,0x5007) X(start_lamps[0],0x5004) X(start_lamps[1],0x5005) \
 X(scores[0].digits[0],0x4e80) X(scores[0].digits[1],0x4e81) X(scores[0].digits[2],0x4e82) X(scores[0].extra_life,0x4e83) \
 X(scores[1].digits[0],0x4e84) X(scores[1].digits[1],0x4e85) X(scores[1].digits[2],0x4e86) X(scores[1].extra_life,0x4e87) \
 X(high_score[0],0x4e88) X(high_score[1],0x4e89) X(high_score[2],0x4e8a)
static void front_map(void) {
    uint8_t i;
#define STORE(field,address) cpu.memory[address]=arcade_game.field;
    FRONT_FIELDS(STORE)
#undef STORE
    cpu.memory[0x5000]=arcade_game.input0;cpu.memory[0x5040]=arcade_game.input1;cpu.memory[0x5080]=arcade_game.dip_switches;
    z80_store_word(&cpu,0x4e73,(uint16_t)(0x68u+arcade_game.difficulty_start));
    z80_store_word(&cpu,0x4c80,(uint16_t)(0x4cc0u+2u*arcade_game.queue.write_index));
    z80_store_word(&cpu,0x4c82,(uint16_t)(0x4cc0u+2u*arcade_game.queue.read_index));
    for(i=0;i<32;++i){cpu.memory[0x4cc0u+2u*i]=arcade_game.queue.slots[i].command;cpu.memory[0x4cc1u+2u*i]=arcade_game.queue.slots[i].parameter;}
    for(i=0;i<16;++i){cpu.memory[0x4c90u+3u*i]=arcade_game.timers[i].countdown;cpu.memory[0x4c91u+3u*i]=arcade_game.timers[i].command;cpu.memory[0x4c92u+3u*i]=arcade_game.timers[i].parameter;}
}
static void front_call(uint16_t entry) {
    front_map();cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entry;cpu.instructions=0;
    while(cpu.pc!=0xffffu) {
        uint16_t mirrored=0;
        front_require((uint8_t)(cpu.instructions<100000u),"routine budget");
        if(cpu.pc==0x2c89u||cpu.pc==0x2cb1u||cpu.pc==0x2c9bu||cpu.pc==0x2ca4u)if(cpu.ix>=0xc000u&&cpu.ix<0xc800u)mirrored=cpu.ix;
        front_step();if(mirrored)cpu.memory[mirrored&0x7fffu]=cpu.memory[mirrored];
    }
    ++frontend_cases;
}
static void front_compare(void) {
    uint16_t i;
#define CHECK(field,address) front_require((uint8_t)(cpu.memory[address]==arcade_game.field),#field);
    FRONT_FIELDS(CHECK)
#undef CHECK
    front_require((uint8_t)(z80_word(&cpu,0x4e73)==0x68u+arcade_game.difficulty_start),"difficulty selector");
    front_require((uint8_t)(z80_word(&cpu,0x4c80)==0x4cc0u+2u*arcade_game.queue.write_index),"queue write cursor");
    for(i=0;i<32;++i){front_require((uint8_t)(cpu.memory[0x4cc0u+2u*i]==arcade_game.queue.slots[i].command),"queue command");front_require((uint8_t)(cpu.memory[0x4cc1u+2u*i]==arcade_game.queue.slots[i].parameter),"queue parameter");}
    for(i=0;i<16;++i){front_require((uint8_t)(cpu.memory[0x4c90u+3u*i]==arcade_game.timers[i].countdown),"timer countdown");front_require((uint8_t)(cpu.memory[0x4c91u+3u*i]==arcade_game.timers[i].command),"timer command");front_require((uint8_t)(cpu.memory[0x4c92u+3u*i]==arcade_game.timers[i].parameter),"timer parameter");}
    front_require((uint8_t)(memcmp(cpu.memory+0x4000,arcade_video_tiles,1024)==0),"tile memory");
    front_require((uint8_t)(memcmp(cpu.memory+0x4400,arcade_video_colors,1024)==0),"color memory");
}
static void front_begin(uint8_t salt) {begin(salt);arcade_queue_init();arcade_game.input0=arcade_game.input1=0xffu;}
int main(void) {
    uint16_t i,j,k;
    (void)z80_call;
    instruction_tests();front_isa_tests();
    memcpy(cpu.memory,reference,sizeof reference);memset(cpu.executable,0,sizeof cpu.executable);memset(cpu.executable,1,0x3000);
    for(i=0;i<256;++i)for(j=0;j<2;++j){front_begin((uint8_t)i);arcade_game.dip_switches=(uint8_t)i;arcade_game.input1=j?255:127;arcade_game.credits=0x12;front_call(0x26d0);arcade_read_dips();front_compare();}
    for(i=0;i<256;++i)for(j=0;j<4;++j)for(k=0;k<4;++k){front_begin((uint8_t)i);arcade_game.credits=(uint8_t)i;arcade_game.coins_per_credit=(uint8_t)j;arcade_game.credits_per_coin=j==3?1:(uint8_t)j;arcade_game.partial_coins=(uint8_t)k;front_call(0x02df);arcade_credit_add();front_compare();}
    for(i=0;i<256;++i)for(j=0;j<16;++j){front_begin((uint8_t)i);arcade_game.input0=(uint8_t)i;arcade_game.credits=(i&1)?0:0x99;arcade_game.coins_per_credit=1;arcade_game.credits_per_coin=1;arcade_game.coin_history[0]=arcade_game.coin_history[1]=arcade_game.coin_history[2]=(uint8_t)j;front_call(0x0267);arcade_coin_inputs_tick();front_compare();}
    for(i=0;i<256;++i)for(j=0;j<3;++j){front_begin((uint8_t)i);arcade_game.coin_phase=(uint8_t)i;arcade_game.pending_coins=(uint8_t)j;arcade_game.coins_per_credit=1;arcade_game.credits_per_coin=1;arcade_game.credits=0x98;front_call(0x02ad);arcade_coin_counter_tick();front_compare();}
    for(i=0;i<256;++i){front_begin((uint8_t)i);arcade_game.credits=(uint8_t)i;front_call(0x2ba1);arcade_credits_display();front_compare();front_begin((uint8_t)i);arcade_game.bonus_threshold=(uint8_t)i;front_call(0x26b2);arcade_bonus_display();front_compare();}
    for(i=0;i<2;++i){
        front_begin((uint8_t)i);arcade_game.two_players=(uint8_t)i;
        memset(arcade_game.scores,0x99,sizeof arcade_game.scores);
        arcade_game.high_score[0]=0x70;arcade_game.high_score[1]=0x12;arcade_game.high_score[2]=0x34;
        front_call(0x2ae0);arcade_scores_init();front_compare();
    }
    for(i=0;i<5;++i)for(j=0;j<101;++j)for(k=0;k<4;++k){
        front_begin((uint8_t)j);arcade_game.game_mode=2;arcade_game.start_state=(uint8_t)i;arcade_game.credits=j==100?255:(uint8_t)((j/10)*16+j%10);arcade_game.coins_per_credit=j==100?0:1;arcade_game.configured_lives=3;arcade_game.bonus_threshold=(j&1)?0x10:0xff;arcade_game.input1=(uint8_t)(0x9fu|(k<<5));arcade_game.displayed_lives=3;
        front_call(0x05e5);arcade_start_tick();front_compare();
    }
    printf("Frontend: %lu original calls, %lu independent new ISA checks\n",(unsigned long)frontend_cases,(unsigned long)frontend_isa);
    return 0;
}
