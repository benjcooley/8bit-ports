/* Test-only original-instruction intermission oracle. Player/Blinky movement
 * and animation are explicit boundaries with controlled mutations. Every scene
 * body, energize/reversal body, timer insertion and video write executes fully. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t video_read(uint16_t address);
static void io_write(uint16_t address,uint8_t value);
static void player_boundary(void);
static void blinky_boundary(void);
static void animation_boundary(void);
#define ARCADE_VIDEO_READ(address) video_read(address)
#define ARCADE_VIDEO_WRITE(address,value) io_write((address),(value))
#define ARCADE_COLOR_READ(address) ((uint8_t)((void)(address),0u))
#define ARCADE_COLOR_WRITE(address,value) io_write((address),(value))
#include "intermissions_snapshot.c"
#include "../../../tests/support/z80_subset.h"
#include "intermissions_reference.h"
#include "intermissions_mapping.h"
static z80_t cpu;
static uint8_t before[65536],actual[65536];
static uint16_t reads[4],expected_reads[4],writes[64],expected_writes[64];
static uint8_t values[64],expected_values[64],read_count,expected_read_count,write_count,expected_write_count;
static uint16_t boundaries[8],expected_boundaries[8];
static uint8_t boundary_count,expected_boundary_count, move_delta;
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
static void player_boundary(void){boundary(0x1806u);arcade_game.player_pixel_tile.column=(uint8_t)(arcade_game.player_pixel_tile.column+move_delta);}
static void blinky_boundary(void){boundary(0x1b36u);arcade_game.ghost_pixel[0].column=(uint8_t)(arcade_game.ghost_pixel[0].column+move_delta);arcade_game.ghost_pixel_tile[0].column=(uint8_t)(arcade_game.ghost_pixel_tile[0].column+move_delta);}
static void animation_boundary(void){boundary(0x0e23u);arcade_game.animation_clock=(uint8_t)(arcade_game.animation_clock+17u);}
/* One needed ISA extension: indexed store A, preserving all flags. */
static void intermissions_step(z80_t *c){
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
 memset(c.executable+0x7000u,1,4u);c.memory[0x7003u]=0xc9u;z80_call(&c,0x7003u);c.memory[0x7001u]=0x77u;
 for(bank=0u;bank<2u;++bank)for(v=0u;v<256u;++v)for(d=0u;d<256u;++d){
  uint16_t base=(v&1u)!=0u?0xffc0u:0x40u;
  uint16_t expected=(uint16_t)(base+(int16_t)(d<128u?(int16_t)d:(int16_t)d-256));
  c.pc=0x7000u;c.ix=base;c.iy=base;c.a=(uint8_t)v;c.f=(uint8_t)(v^d);
  c.memory[0x7000u]=bank==0u?0xddu:0xfdu;c.memory[0x7002u]=(uint8_t)d;c.memory[expected]=(uint8_t)~v;
  intermissions_step(&c);
  check((uint8_t)(c.memory[expected]==v&&c.f==(uint8_t)(v^d)&&c.pc==0x7003u&&c.ix==base&&c.iy==base),"indexed store A/address wrap/flags");
 }
 printf("intermissions ISA: 131072 indexed-store checks\n");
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
static void oracle(uint16_t start){
 entry=start;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=start;cpu.instructions=0u;
 while(cpu.pc!=0xffffu){
  uint16_t pc=cpu.pc,address=0u;uint8_t store=0u,op=cpu.memory[pc];
  if(cpu.instructions>5000u)abort();
  if(pc==0x1806u||pc==0x1b36u||pc==0xe23u){
   if(expected_boundary_count>=8u){abort();}
   expected_boundaries[expected_boundary_count++]=pc;
   if(pc==0x1806u)cpu.memory[0x4d3au]=(uint8_t)(cpu.memory[0x4d3au]+move_delta);
   if(pc==0x1b36u){cpu.memory[0x4d01u]=(uint8_t)(cpu.memory[0x4d01u]+move_delta);cpu.memory[0x4d32u]=(uint8_t)(cpu.memory[0x4d32u]+move_delta);}
   if(pc==0xe23u)cpu.memory[0x4dc4u]=(uint8_t)(cpu.memory[0x4dc4u]+17u);
   cpu.pc=z80_pop(&cpu);continue;
  }
  if(op==0x32u){address=z80_word(&cpu,(uint16_t)(pc+1u));store=(uint8_t)(address>=0x4000u&&address<0x4800u);}
  if((op==0xddu||op==0xfdu)&&(cpu.memory[pc+1u]==0x36u||cpu.memory[pc+1u]==0x77u)){
   uint8_t d=cpu.memory[pc+2u];address=(uint16_t)((op==0xddu?cpu.ix:cpu.iy)+(d<128u?d:d-256));store=(uint8_t)(address>=0x4000u&&address<0x4800u);
  }
  intermissions_step(&cpu);
  if(store!=0u){if(expected_write_count>=64u)abort();expected_writes[expected_write_count]=address;expected_values[expected_write_count++]=cpu.memory[address];}
 }
 ++calls;check((uint8_t)(cpu.sp==0x6000u),"balanced stack");
}
static void compare(const arcade_game_t *original){
 arcade_game_t observed=arcade_game,expected=*original;uint8_t i;uint16_t address;
 state_store(actual);
 for(address=0x4000u;address<0x4f00u;++address)if(actual[address]!=cpu.memory[address]){fprintf(stderr,"memory %04x actual=%02x expected=%02x\n",address,actual[address],cpu.memory[address]);check(0u,"mapped RAM/video including canaries");}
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
static void scene_case(uint8_t scene,uint8_t phase,uint8_t value,uint8_t delta){
 static const uint16_t entries[3]={0x2108u,0x219eu,0x2297u};
 arcade_game_t original;seed();move_delta=delta;
 arcade_game.intermission1_state=phase;arcade_game.intermission2_state=phase;arcade_game.intermission3_state=phase;
 arcade_game.player_pixel_tile.column=value;arcade_game.ghost_pixel_tile[0].column=value;arcade_game.ghost_pixel[0].column=value;
 arcade_game.player_pause=value;arcade_game.game_state=value;original=arcade_game;
 prepare();oracle(entries[scene]);
 if(scene==0u)arcade_intermission1_tick();else if(scene==1u)arcade_intermission2_tick();else arcade_intermission3_tick();
 compare(&original);
}
static void dispatch_case(uint8_t level,uint8_t phase,uint8_t value){
 arcade_game_t original;seed();move_delta=1u;arcade_game.level=level;
 arcade_game.intermission1_state=(uint8_t)(phase%7u);arcade_game.intermission2_state=phase;arcade_game.intermission3_state=(uint8_t)(phase%6u);
 arcade_game.player_pixel_tile.column=value;arcade_game.ghost_pixel_tile[0].column=value;arcade_game.ghost_pixel[0].column=value;
 arcade_game.game_state=value;original=arcade_game;prepare();oracle(0xa2cu);arcade_intermission_tick();compare(&original);
}
static void begin_case(uint16_t duration){
 arcade_game_t original;seed();arcade_game.frightened_duration=duration;arcade_game.player_pause=(uint8_t)duration;
 original=arcade_game;prepare();oracle(0x1a70u);arcade_energize_begin();compare(&original);
}
static void setup_case(uint8_t write,uint8_t slot){
 arcade_game_t original;uint8_t i;seed();arcade_game.game_state=30u;arcade_game.queue.write_index=write;
 for(i=0u;i<16u;++i)arcade_game.timers[i].countdown=i==slot?0u:0x81u;
 original=arcade_game;prepare();oracle(0xa0eu);arcade_round_tick();compare(&original);
}
static void callback_case(uint8_t command,uint8_t state,uint8_t slot){
 arcade_game_t original;uint8_t i;seed();
 arcade_game.intermission1_state=state;arcade_game.intermission2_state=state;arcade_game.intermission3_state=state;
 arcade_game.clock.cadence=2u;
 for(i=0u;i<16u;++i)arcade_game.timers[i].countdown=0u;
 arcade_game.timers[slot].countdown=0x41u;arcade_game.timers[slot].command=command;arcade_game.timers[slot].parameter=state;
 original=arcade_game;prepare();oracle(0x221u);arcade_dispatch_timed();
 /* Explicit adapter bookkeeping has no original-RAM counterpart. */
 original.scan.next_slot=16u;original.scan.cadence=2u;original.event.kind=ARCADE_TIMED_TASK;original.event.command=command;original.event.parameter=state;
 compare(&original);
}
int main(void){
 uint16_t a;uint32_t duration;uint8_t scene,phase,delta,write,slot,command;size_t i;
 static const uint8_t phases[3]={7u,14u,6u};
 static const uint8_t deltas[3]={0u,1u,255u};
 isa_tests();memcpy(cpu.memory,rom,sizeof rom);
 for(i=0u;i<sizeof code_ranges/sizeof code_ranges[0];++i)memset(cpu.executable+code_ranges[i][0],1,(size_t)(code_ranges[i][1]-code_ranges[i][0]));
 for(scene=0u;scene<3u;++scene)for(phase=0u;phase<phases[scene];++phase)for(a=0u;a<256u;++a)for(delta=0u;delta<3u;++delta)
  scene_case(scene,phase,(uint8_t)a,deltas[delta]);
 for(a=0u;a<256u;++a)for(phase=0u;phase<14u;++phase)dispatch_case((uint8_t)a,phase,(uint8_t)(a+phase));
 for(duration=0u;duration<65536u;++duration)begin_case((uint16_t)duration);
 for(write=0u;write<32u;++write)for(slot=0u;slot<16u;++slot)setup_case(write,slot);
 for(command=7u;command<10u;++command)for(a=0u;a<256u;++a)for(slot=0u;slot<16u;++slot)callback_case(command,(uint8_t)a,slot);
 printf("intermissions: %lu comparisons; %lu principal original calls; 20736 scene/boundary/movement-effect cases, 3584 level dispatches, 65536 direct energize durations, 512 setup queue/timer positions, 12288 timer callback/state/slot cases; exact ordered video/color writes and script movement/animation calls; canonical state canaries\n",(unsigned long)checks,(unsigned long)calls);
 return 0;
}
