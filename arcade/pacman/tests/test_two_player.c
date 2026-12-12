/* Original-byte differential for player initialization/swap, round changes,
 * labels/lamps, and pellet erasure. The test-only Z80 interpreter supplies all
 * expected mutations. Pointer fields are serialized as original addresses;
 * production uses a bounded index into the same 37-byte selector data.
 * Every case compares named fields, unrelated canonical state, tiles/colors
 * and untouched original RAM. The final scenario runs six natural lives.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../pacman_arcade.c"
#include "../../../tests/support/z80_subset.h"
#include "two_player_reference.h"
static z80_t cpu;
static uint8_t before[65536],actual[65536];
static uint32_t checks,calls,isa_checks,rng=0x6a20b3c1u;
static uint16_t entry;
static uint8_t random_byte(void){rng=rng*1664525u+1013904223u;return(uint8_t)(rng>>24);}
static void require(uint8_t ok,const char *text){++checks;if(!ok){fprintf(stderr,"FAIL %s entry%04x call%lu check%lu\n",text,entry,(unsigned long)calls,(unsigned long)checks);exit(1);}}
static void z80_store_bytes(uint8_t *m,uint16_t a,uint16_t v){m[a]=(uint8_t)v;m[a+1u]=(uint8_t)(v>>8);}
#include "two_player_mapping.h"
static void player_step(z80_t *c){
 uint8_t op=c->memory[c->pc],next=c->memory[(uint16_t)(c->pc+1u)],v;uint16_t address,index;
 if(op==0xa0u||op==0xb0u||op==0x2fu){(void)z80_fetch(c);++c->instructions;if(op==0xa0u){c->a&=c->b;z80_flags(c,c->a,Z80_H);}else if(op==0xb0u){c->a|=c->b;z80_flags(c,c->a,0u);}else{c->a=(uint8_t)~c->a;c->f|=Z80_H|Z80_N;}return;}
 if(op==0xc4u){(void)z80_fetch(c);address=z80_fetch_word(c);++c->instructions;if((c->f&Z80_Z)==0u){z80_push(c,c->pc);c->pc=address;}return;}
 if(op==0xcbu&&(next==0x67u||next==0x7eu)){(void)z80_fetch(c);(void)z80_fetch(c);++c->instructions;v=next==0x67u?(uint8_t)(c->a&16u):(uint8_t)(c->memory[z80_hl(c)]&128u);c->f=(uint8_t)((c->f&Z80_C)|Z80_H|(v==0u?Z80_Z:next==0x7eu?Z80_S:0u));return;}
 if((op==0xddu||op==0xfdu)&&(next==0x72u||next==0x73u||next==0x77u)){(void)z80_fetch(c);(void)z80_fetch(c);v=z80_fetch(c);++c->instructions;index=op==0xddu?c->ix:c->iy;address=(uint16_t)(index+(v<128u?v:v-256));c->memory[address]=next==0x72u?c->d:next==0x73u?c->e:c->a;return;}
 z80_step(c);
}
static void isa_tests(void){
 static z80_t c;unsigned a,b,f,bank,k;static const uint8_t stores[]={0x72,0x73,0x77};
 memset(c.executable+0x7000,1,4);c.memory[0x7000]=0xc9;z80_call(&c,0x7000);
 for(a=0;a<256;++a)for(b=0;b<256;++b)for(k=0;k<2;++k){uint8_t value,flags;c.pc=0x7000;c.a=(uint8_t)a;c.b=(uint8_t)b;c.f=0xff;c.memory[0x7000]=k?0xb0:0xa0;player_step(&c);value=k?(uint8_t)(a|b):(uint8_t)(a&b);flags=(uint8_t)((value&128u)|(value==0u?64u:0u)|(k?0u:16u));require((uint8_t)(c.a==value&&c.b==b&&c.f==flags),"logical ISA");++isa_checks;}
 for(a=0;a<256;++a)for(f=0;f<256;++f){c.pc=0x7000;c.a=(uint8_t)a;c.f=(uint8_t)f;c.memory[0x7000]=0x2f;player_step(&c);require((uint8_t)(c.a==(uint8_t)~a&&c.f==(uint8_t)(f|18u)),"CPL ISA");++isa_checks;
  for(k=0;k<2;++k){c.pc=0x7000;c.a=(uint8_t)a;c.f=(uint8_t)f;z80_set_hl(&c,0x7100);c.memory[0x7100]=(uint8_t)a;c.memory[0x7000]=0xcb;c.memory[0x7001]=k?0x7e:0x67;player_step(&c);require((uint8_t)(c.f==((f&1u)|16u|((a&(k?128u:16u))==0u?64u:k?128u:0u))&&c.a==a),"BIT ISA");++isa_checks;}
 }
 for(f=0;f<256;++f)for(a=0;a<4;++a){static const uint16_t stack[]={0,1,0x8000,0xffff};c.pc=0x7000;c.f=(uint8_t)f;c.sp=stack[a];c.memory[0x7000]=0xc4;c.memory[0x7001]=0x56;c.memory[0x7002]=0x34;player_step(&c);require((uint8_t)(c.pc==((f&64u)?0x7003:0x3456)&&c.sp==(uint16_t)(stack[a]-((f&64u)?0u:2u))&&c.f==f),"CALL NZ ISA");if(!(f&64u))require((uint8_t)(z80_word(&c,c.sp)==0x7003),"CALL NZ return");++isa_checks;}
 for(bank=0;bank<2;++bank)for(k=0;k<3;++k)for(a=0;a<256;++a)for(b=0;b<256;++b){uint16_t target=(uint16_t)(0xff80+(b<128?(int)b:(int)b-256));c.pc=0x7000;c.ix=0xff80;c.iy=0xff80;c.a=(uint8_t)a;c.d=(uint8_t)a;c.e=(uint8_t)a;c.f=(uint8_t)(a^b);c.memory[0x7000]=bank?0xfd:0xdd;c.memory[0x7001]=stores[k];c.memory[0x7002]=(uint8_t)b;player_step(&c);require((uint8_t)(c.memory[target]==a&&c.f==(uint8_t)(a^b)&&c.pc==0x7003&&c.ix==0xff80&&c.iy==0xff80),"indexed store ISA");++isa_checks;}
 printf("ISA %lu independent cases\n",(unsigned long)isa_checks);
}
static void begin(void){uint16_t a;uint8_t *bytes=(uint8_t *)&arcade_game;for(a=0u;a<sizeof arcade_game;++a)bytes[a]=random_byte();for(a=0x4000;a<0x5100;++a)cpu.memory[a]=random_byte();
 cpu.memory[0x4e0a]=(uint8_t)(0x68u+random_byte()%37u);cpu.memory[0x4e0b]=0;cpu.memory[0x4e38]=(uint8_t)(0x68u+random_byte()%37u);cpu.memory[0x4e39]=0;cpu.memory[0x4e73]=(uint8_t)(0x68u+(random_byte()&1u?21u:0u));cpu.memory[0x4e74]=0;
 cpu.memory[0x4c80]=(uint8_t)(0xc0u+(random_byte()&31u)*2u);cpu.memory[0x4c81]=0x4c;cpu.memory[0x4c82]=(uint8_t)(0xc0u+(random_byte()&31u)*2u);cpu.memory[0x4c83]=0x4c;
 load(cpu.memory);memcpy(arcade_video_tiles,cpu.memory+0x4000,1024);memcpy(arcade_video_colors,cpu.memory+0x4400,1024);
}
static void compare(uint8_t op){static arcade_game_t start,expected;uint16_t a;unsigned budget=0;static const uint16_t entries[]={0x879,0xaa6,0x899,0x90d,0x940,0x972,0x988,0x2fd,0x2a35};
 entry=entries[op];memcpy(&start,&arcade_game,sizeof start);save(cpu.memory);memcpy(before,cpu.memory,sizeof before);cpu.sp=0x6000;z80_push(&cpu,0xffff);cpu.pc=entry;
 while(cpu.pc!=0xffff){uint16_t mirror=0;if(++budget>30000){require(0,"budget");}if(cpu.pc==0x2c89||cpu.pc==0x2c9b||cpu.pc==0x2ca4)if(cpu.ix>=0xc000&&cpu.ix<0xc800)mirror=cpu.ix;player_step(&cpu);if(mirror)cpu.memory[mirror&0x7fff]=cpu.memory[mirror];}
 load(cpu.memory);memcpy(&expected,&arcade_game,sizeof expected);memcpy(&arcade_game,&start,sizeof start);
 switch(op){case 0:arcade_players_init();break;case 1:arcade_players_swap();break;case 2:arcade_round_first_ready();break;case 3:arcade_round_after_death();break;case 4:arcade_round_next_player();break;case 5:arcade_round_return_to_attract();break;case 6:arcade_round_restore();break;case 7:arcade_player_label_tick();break;case 8:arcade_pellets_erase();break;default:abort();}
 require((uint8_t)(memcmp(&expected,&arcade_game,sizeof expected)==0),"all canonical fields including unrelated state");
 memcpy(actual,before,sizeof actual);save(actual);memcpy(actual+0x4000,arcade_video_tiles,1024);memcpy(actual+0x4400,arcade_video_colors,1024);++calls;
 for(a=0x4000;a<0x5100;++a)if(actual[a]!=cpu.memory[a]){fprintf(stderr,"byte%04x expected%02x actual%02x\n",a,cpu.memory[a],actual[a]);require(0,"mapped state/video/canary");}
 require(1,"mapped state/video/canary");
}
static void integration(void){
 unsigned frame,swaps=0;uint8_t losses[2]={0,0};
 memset(arcade_game.high_score,0,sizeof arcade_game.high_score);arcade_start_one_player();arcade_game.direct_start=0u;arcade_game.two_players=1u;
 for(frame=0;frame<10000u;++frame){
  uint8_t player=arcade_game.current_player,state=arcade_game.game_state,lives=arcade_game.lives;
  arcade_frame(0xffu,0xffu);
  require((uint8_t)(arcade_game.runtime_fault==0u),"two-player frame without runtime fault");
  if(state==3u&&arcade_game.game_state==4u){
   ++losses[player];require((uint8_t)(arcade_game.lives+1u==lives&&arcade_game.dots_eaten==7u),"each player loses one life with its own seven eaten dots");
  }
  if(arcade_game.current_player!=player&&arcade_game.game_state==9u){
   ++swaps;require((uint8_t)(arcade_game.current_player==(player^1u)&&arcade_game.saved_player.dots_eaten==7u),"alternate turn saves the departing maze");
   if(swaps==1u)require((uint8_t)(arcade_game.dots_eaten==0u&&arcade_game.lives==3u&&arcade_game.scores[1].digits[0]==0u),"second player's first turn has its untouched maze and lives");
   else require((uint8_t)(arcade_game.dots_eaten==7u),"returning player restores its own eaten dots");
  }
  if(arcade_game.game_mode==1u)break;
 }
 require((uint8_t)(frame<10000u&&swaps==5u&&losses[0]==3u&&losses[1]==3u),"six lives alternate five times before returning to attract");
 require((uint8_t)(arcade_game.current_player==0u&&arcade_game.two_players==0u&&arcade_game.game_state==0u&&arcade_game.game_substate==0u&&arcade_game.flip_screen==0u),"original attract return resets selection and flip");
 require((uint8_t)(arcade_game.scores[0].digits[0]==0x70u&&arcade_game.scores[1].digits[0]==0x70u&&arcade_game.high_score[0]==0x70u),"independent player scores and shared high score survive");
 printf("Two-player integration: %u frames, %u swaps, %u/%u deaths\n",frame+1u,swaps,losses[0],losses[1]);
}
int main(void){unsigned i,j,k,mode;isa_tests();memcpy(cpu.memory,reference,sizeof reference);for(i=0;i<sizeof ranges/sizeof ranges[0];++i)memset(cpu.executable+ranges[i][0],1,ranges[i][1]-ranges[i][0]);
 for(i=0;i<2048;++i){begin();compare(0);begin();compare(1);}
 for(i=0;i<256;++i)for(j=0;j<8;++j){begin();arcade_game.lives=(uint8_t)i;arcade_game.displayed_lives=(uint8_t)j;compare(0);begin();arcade_game.current_player=(uint8_t)i;arcade_game.two_players=(uint8_t)j;compare(5);}
 for(i=0;i<256;++i)for(j=0;j<16;++j){begin();arcade_game.game_mode=(uint8_t)i;arcade_game.current_player=(uint8_t)(j&1u);arcade_game.cabinet=(uint8_t)((j>>1)&1u);if(j&4u)memset(arcade_game.timers,0,sizeof arcade_game.timers);compare(2);begin();arcade_game.game_mode=(uint8_t)i;if(j&4u)memset(arcade_game.timers,0,sizeof arcade_game.timers);compare(6);}
 for(i=0;i<256;++i)for(j=0;j<16;++j){begin();arcade_game.lives=(j&1u)?(uint8_t)i:0u;arcade_game.saved_player.lives=(j&2u)?(uint8_t)i:0u;arcade_game.two_players=(j&4u)?(uint8_t)i:0u;arcade_game.current_player=(uint8_t)i;if(j&8u)memset(arcade_game.timers,0,sizeof arcade_game.timers);compare(3);begin();arcade_game.lives=(j&1u)?(uint8_t)i:0u;arcade_game.saved_player.lives=(j&2u)?(uint8_t)i:0u;arcade_game.two_players=(j&4u)?(uint8_t)i:0u;arcade_game.credits=(uint8_t)i;if(j&8u)memset(arcade_game.timers,0,sizeof arcade_game.timers);compare(4);}
 for(i=0;i<256;++i)for(j=0;j<16;++j)for(mode=0;mode<4;++mode){begin();arcade_game.score_blink_clock=(uint8_t)i;arcade_game.current_player=(j&1u)?0u:(uint8_t)(1u+i);arcade_game.two_players=(j&2u)?0u:(uint8_t)(1u+i);arcade_game.start_state=(j&4u)?(uint8_t)(i&1u):(uint8_t)(2u+(i%254u));arcade_game.coin_lamp_mode=(uint8_t)(j&8u?i:~i);arcade_game.credits=(uint8_t)i;arcade_game.game_mode=(uint8_t)mode;compare(7);}
 for(i=0;i<256;++i){begin();memset(arcade_video_tiles,(int)i,sizeof arcade_video_tiles);memcpy(cpu.memory+0x4000,arcade_video_tiles,1024);compare(8);}
 for(k=0;k<2048;++k){begin();compare(8);}
 integration();
 printf("PASS %lu checks, %lu original calls\n",(unsigned long)checks,(unsigned long)calls);return 0;}
