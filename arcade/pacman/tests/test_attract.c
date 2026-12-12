/* Test-only original-instruction attract oracle. Movement/animation/color
 * callees at script boundaries are separately tested translations; here their
 * exact dispatch order is checked, then all five reversal bodies run fully. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t video_read(uint16_t address);
static void io_write(uint16_t address,uint8_t value);
static void movement_boundary(void);
static void animation_boundary(void);
static void blink_boundary(void);
static void palette_boundary(void);
#define ARCADE_VIDEO_READ(address) video_read(address)
#define ARCADE_VIDEO_WRITE(address,value) io_write((address),(value))
#define ARCADE_COLOR_READ(address) ((uint8_t)((void)(address),0u))
#define ARCADE_COLOR_WRITE(address,value) io_write((address),(value))
#include "attract_snapshot.c"
#include "../../../tests/support/z80_subset.h"
#include "attract_reference.h"
#include "attract_mapping.h"
static z80_t cpu;
static uint8_t before[65536],actual[65536];
static uint16_t reads[4],expected_reads[4],writes[64],expected_writes[64];
static uint8_t values[64],expected_values[64],read_count,expected_read_count,write_count,expected_write_count;
static uint16_t boundaries[8],expected_boundaries[8];
static uint8_t boundary_count,expected_boundary_count;
static uint32_t calls,checks,case_id,rng=0x19283a4du;
static uint16_t entry;
static void check(uint8_t ok,const char *message) {
 ++checks;
 if(ok==0u){fprintf(stderr,"FAIL %s entry=%04x case=%lu call=%lu check=%lu\n",message,entry,(unsigned long)case_id,(unsigned long)calls,(unsigned long)checks);exit(1);}
}
static uint8_t random_byte(void){rng=rng*1664525u+1013904223u;return(uint8_t)(rng>>24);}
static uint8_t video_read(uint16_t address){if(read_count>=4u)abort();reads[read_count++]=address;return before[address];}
static void io_write(uint16_t address,uint8_t value){if(write_count>=64u)abort();writes[write_count]=address;values[write_count++]=value;actual[address]=value;}
static void boundary(uint16_t address){if(boundary_count>=8u)abort();boundaries[boundary_count++]=address;}
static void movement_boundary(void){boundary(0x1017u);}
static void animation_boundary(void){boundary(0x0e23u);}
static void blink_boundary(void){boundary(0x0c0du);}
static void palette_boundary(void){boundary(0x0bd6u);}
/* One needed ISA extension: indexed store A, preserving all flags. */
static void attract_step(z80_t *c){
 uint8_t op=c->memory[c->pc];
 if((op==0xddu||op==0xfdu)&&c->memory[(uint16_t)(c->pc+1u)]==0x77u){
  uint8_t displacement;uint16_t index;
  (void)z80_fetch(c);(void)z80_fetch(c);displacement=z80_fetch(c);++c->instructions;
  index=op==0xddu?c->ix:c->iy;
  c->memory[(uint16_t)(index+(displacement<128u?displacement:displacement-256))]=c->a;
 }else z80_step(c);
}
static void isa_tests(void){
 static z80_t c;uint16_t v,d;uint8_t bank;
 memset(c.executable+0x7000u,1,4u);c.memory[0x7001u]=0x77u;
 for(bank=0u;bank<2u;++bank)for(v=0u;v<256u;++v)for(d=0u;d<256u;++d){
  uint16_t base=(v&1u)!=0u?0xffc0u:0x40u;
  uint16_t expected=(uint16_t)(base+(int16_t)(d<128u?(int16_t)d:(int16_t)d-256));
  c.pc=0x7000u;c.ix=base;c.iy=base;c.a=(uint8_t)v;c.f=(uint8_t)(v^d);
  c.memory[0x7000u]=bank==0u?0xddu:0xfdu;c.memory[0x7002u]=(uint8_t)d;c.memory[expected]=(uint8_t)~v;
  attract_step(&c);
  check((uint8_t)(c.memory[expected]==v&&c.f==(uint8_t)(v^d)&&c.pc==0x7003u&&c.ix==base&&c.iy==base),"indexed store A/address wrap/flags");
 }
 printf("attract ISA: 131072 indexed-store checks\n");
}
static void seed(void){
 uint16_t i;uint8_t j;
 ++case_id;memset(&arcade_game,0xa5,sizeof arcade_game);
 for(i=0x4000u;i<0x4800u;++i)before[i]=(uint8_t)(i+case_id);
 for(i=0x4c00u;i<0x4f00u;++i)before[i]=random_byte();
 state_load(before);
 arcade_game.queue.write_index=(uint8_t)(case_id&31u);arcade_game.queue.read_index=(uint8_t)((case_id>>5)&31u);
 for(j=0u;j<16u;++j)arcade_game.timers[j].countdown=j==(case_id&15u)?0u:(uint8_t)(j+1u);
 for(j=0u;j<4u;++j){arcade_game.ghost_direction[j]=(uint8_t)((case_id+j)&3u);arcade_game.ghost_next_direction[j]=(uint8_t)((case_id+j+1u)&3u);}
 arcade_game.player_direction=(uint8_t)(case_id&3u);arcade_game.player_next_direction=(uint8_t)((case_id>>2)&3u);
 arcade_game.difficulty_start=(case_id&1u)!=0u?21u:0u;
}
static void prepare(void){
 state_store(before);memcpy(actual+0x4000u,before+0x4000u,0xf00u);memcpy(cpu.memory+0x4000u,before+0x4000u,0xf00u);
 read_count=0u;expected_read_count=0u;write_count=0u;expected_write_count=0u;boundary_count=0u;expected_boundary_count=0u;
}
static uint8_t icon_store(uint16_t pc){return(uint8_t)(pc==0x5bfu||pc==0x5c2u||pc==0x5c5u||pc==0x5cbu||pc==0x5ceu||pc==0x5d1u||pc==0x5d7u||pc==0x5d9u||pc==0x5dbu||pc==0x5dfu||pc==0x5e1u||pc==0x5e3u||pc==0x504u);}
static void oracle(uint16_t start){
 entry=start;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=start;cpu.instructions=0u;
 while(cpu.pc!=0xffffu){
  uint16_t pc=cpu.pc,address=0u;uint8_t store=0u;
  if(cpu.instructions>5000u)abort();
  if(pc==0x1017u||pc==0xe23u||pc==0xc0du||pc==0xbd6u||pc==0x6beu){
   if(expected_boundary_count>=8u){abort();}
   expected_boundaries[expected_boundary_count++]=pc;cpu.pc=z80_pop(&cpu);continue;
  }
  if(pc==0x2998u){if(expected_read_count>=4u)abort();expected_reads[expected_read_count++]=z80_hl(&cpu);}
  if(icon_store(pc)!=0u){store=1u;address=z80_hl(&cpu);}
  if(pc==0x511u||pc==0x514u){store=1u;address=(uint16_t)(cpu.ix+(pc==0x511u?0x11u:0x13u));}
  attract_step(&cpu);
  if(store!=0u){if(expected_write_count>=64u)abort();expected_writes[expected_write_count]=address;expected_values[expected_write_count++]=cpu.memory[address];}
 }
 ++calls;check((uint8_t)(cpu.sp==0x6000u),"balanced stack");
}
static void compare(const arcade_game_t *original){
 arcade_game_t observed=arcade_game,expected=*original;uint8_t i;uint16_t address;
 state_store(actual);
 /* Chooser private scratch has no canonical counterpart: reverse, origin,
  * candidate coordinate and loop index. All canonical and other RAM is checked. */
 for(address=0x4000u;address<0x4f00u;++address)if(!(entry==0x28e3u&&(address==0x4d3du||address==0x4d3eu||address==0x4d3fu||address==0x4d42u||address==0x4d43u||address==0x4dc7u))&&actual[address]!=cpu.memory[address]){fprintf(stderr,"memory %04x actual=%02x expected=%02x\n",address,actual[address],cpu.memory[address]);check(0u,"mapped RAM/video including canaries");}
 check(1u,"mapped RAM/video including canaries");
 arcade_game=expected;state_load(cpu.memory);expected=arcade_game;arcade_game=observed;
 check((uint8_t)(memcmp(&expected,&observed,sizeof expected)==0),"all canonical fields including untouched bytes");
 check((uint8_t)(read_count==expected_read_count),"read count");
 for(i=0u;i<read_count;++i)check((uint8_t)(reads[i]==expected_reads[i]),"read order");
 check((uint8_t)(write_count==expected_write_count),"write count");
 for(i=0u;i<write_count;++i)check((uint8_t)(writes[i]==expected_writes[i]&&values[i]==expected_values[i]),"write order/value");
 check((uint8_t)(boundary_count==expected_boundary_count),"script boundary count");
 for(i=0u;i<boundary_count;++i)check((uint8_t)(boundaries[i]==expected_boundaries[i]),"script boundary order");
}
static void attract_case(uint8_t phase,uint8_t argument,uint8_t second){
 arcade_game_t original;seed();arcade_game.game_substate=phase;arcade_game.alternate_names=argument;
 arcade_game.player_pixel_tile.column=argument;arcade_game.ghost_pixel_tile[0].column=argument;
 arcade_game.combo=argument;arcade_game.eaten_phase=second;original=arcade_game;
 prepare();oracle(0x413u);if(arcade_attract_tick()!=0u)boundary(0x6beu);compare(&original);
}
static void icon_case(uint16_t position,uint8_t color){
 arcade_game_t original;seed();original=arcade_game;prepare();z80_set_hl(&cpu,position);cpu.a=color;oracle(0x5bfu);arcade_attract_ghost_icon(position,color);compare(&original);
}
static void reversal_case(uint8_t pending,uint8_t direction){
 arcade_game_t original;seed();arcade_game.reverse_pending[4]=pending;arcade_game.player_direction=direction;original=arcade_game;
 prepare();oracle(0x5a5u);arcade_reverse_player();compare(&original);
}
static void target_case(uint16_t position,uint16_t pinky,uint16_t player,uint8_t direction,uint8_t walls,uint8_t frightened){
 arcade_game_t original;uint8_t i;seed();
 arcade_game.player_tile.row=(uint8_t)position;arcade_game.player_tile.column=(uint8_t)(position>>8);
 arcade_game.ghost_tile[1].row=(uint8_t)pinky;arcade_game.ghost_tile[1].column=(uint8_t)(pinky>>8);
 arcade_game.player_pixel_tile.row=(uint8_t)player;arcade_game.player_pixel_tile.column=(uint8_t)(player>>8);
 arcade_game.player_next_direction=direction;arcade_game.ghost_frightened[0]=frightened;original=arcade_game;
 prepare();
 for(i=0u;i<4u;++i){
  cpu.ix=(uint16_t)(0x32ffu+2u*i);cpu.iy=0x4d12u;z80_call(&cpu,0x2000u);z80_call(&cpu,0x202du);
  before[z80_hl(&cpu)]=(walls&(uint8_t)(1u<<i))!=0u?(uint8_t)(0xc0u|(case_id&0x3fu)):(uint8_t)(case_id%0xc0u);
  actual[z80_hl(&cpu)]=before[z80_hl(&cpu)];cpu.memory[z80_hl(&cpu)]=before[z80_hl(&cpu)];
 }
 oracle(0x28e3u);arcade_target_player_auto();compare(&original);
}
int main(void){
 uint16_t a,b;uint32_t p;uint8_t phase,direction,walls;size_t i;
 isa_tests();memcpy(cpu.memory,rom,sizeof rom);
 for(i=0u;i<sizeof code_ranges/sizeof code_ranges[0];++i)memset(cpu.executable+code_ranges[i][0],1,(size_t)(code_ranges[i][1]-code_ranges[i][0]));
 for(phase=0u;phase<36u;++phase)for(a=0u;a<256u;++a)attract_case(phase,(uint8_t)a,(uint8_t)(a^0x53u));
 for(a=0u;a<256u;++a)for(b=0u;b<256u;++b)attract_case(34u,(uint8_t)a,(uint8_t)b);
 for(a=0u;a<256u;++a)for(direction=0u;direction<4u;++direction){icon_case((uint16_t)(0x4304u+3u*direction),(uint8_t)a);reversal_case((uint8_t)a,direction);}
 for(p=0u;p<65536u;++p)target_case((uint16_t)p,(uint16_t)(p*911u),(uint16_t)(p*397u),(uint8_t)(p&3u),(uint8_t)((p>>2)&15u),(uint8_t)(p>>8));
 for(a=0u;a<1024u;++a)for(direction=0u;direction<4u;++direction)for(walls=0u;walls<16u;++walls)for(b=0u;b<2u;++b)
  target_case((uint16_t)(0x2020u+a),(uint16_t)(a*997u),(uint16_t)(a*537u),direction,walls,(uint8_t)b);
 printf("attract: %lu comparisons; %lu principal original calls; 9216 state/name cases, 65536 combo/phase pairs, 1024 icons, 1024 player reversals, 196608 automatic selections; all 65536 coordinate words; ordered tile reads and tile/color writes; full canonical canaries; explicit script helper call boundaries\n",(unsigned long)checks,(unsigned long)calls);
 return 0;
}
