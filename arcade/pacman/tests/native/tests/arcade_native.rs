//! The ROM-derived C batch on actual assembled 6502 instructions. Expected
//! records come from the test-only Z80 executing verified program bytes.
//! The generated fixtures and source/link artifacts remain under target/.
#[path = "support/build_profile.rs"]
mod build_profile;
#[path = "../../../../../../compiler/tests/support/mod.rs"]
mod support;

use eightbit_c::c99;
use std::collections::{HashMap, HashSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;
use support::{Cpu, MemoryAccess};

const GAME: &str = include_str!("../../../pacman_arcade.c");
const WRAPPER: &str = r#"
uint8_t arcade_test_input[24];
uint8_t arcade_test_output[7];
uint16_t native_neighbor_address[4],native_neighbor_reads[4];
uint8_t native_neighbor_count;
static uint8_t native_neighbor_read(uint16_t address) {
    uint8_t direction;
    if(native_neighbor_count<4u)native_neighbor_reads[native_neighbor_count]=address;
    ++native_neighbor_count;
    for(direction=0u;direction<4u;++direction)
        if(native_neighbor_address[direction]==address)return arcade_test_input[19u+direction];
    return 0xc0u;
}
void arcade_test_run(void) {
    const uint8_t *input=&arcade_test_input[0];
    uint8_t *output=arcade_test_output;

    arcade_game.ghost_tile[0].row=input[0];
    arcade_game.ghost_tile[0].column=input[1];
    arcade_game.ghost_tile[1].row=input[2];
    arcade_game.ghost_tile[1].column=input[3];
    arcade_game.ghost_tile[2].row=input[4];
    arcade_game.ghost_tile[2].column=input[5];
    arcade_game.ghost_tile[3].row=input[6];
    arcade_game.ghost_tile[3].column=input[7];
    arcade_game.player_pixel_tile.row=input[8];
    arcade_game.player_pixel_tile.column=input[9];
    arcade_game.player_step.row=input[10];
    arcade_game.player_step.column=input[11];
    arcade_game.ghost_next_direction[0]=input[12];
    arcade_game.ghost_next_direction[1]=input[13];
    arcade_game.ghost_next_direction[2]=input[14];
    arcade_game.ghost_next_direction[3]=input[15];
    arcade_game.scatter_phase=input[16];
    arcade_game.elroy1=input[17];
    arcade_game.game_state=input[18];
    arcade_queue_init();
    arcade_queue_push((uint8_t)(input[23]+8u),0xa5u);
    arcade_queue_pop();
    {
        uint8_t direction;
        for(direction=0u;direction<4u;++direction)
            native_neighbor_address[direction]=arcade_tile_address(arcade_add_coord(
                arcade_game.ghost_tile[input[23]],arcade_steps[direction]));
    }
    native_neighbor_count=0u;
    arcade_dispatch_ghost();
    output[0]=arcade_game.steering_target.row;
    output[1]=arcade_game.steering_target.column;
    output[2]=arcade_game.ghost_next_step[input[23]].row;
    output[3]=arcade_game.ghost_next_step[input[23]].column;
    native_write16(&output[4],arcade_game.steering_distance);
    output[6]=arcade_game.ghost_next_direction[input[23]];

}
"#;

const SCHEDULER_WRAPPER: &str = r#"
uint8_t arcade_scheduler_test_input[132];
uint8_t arcade_scheduler_test_output[129];
void arcade_scheduler_test_run(void) {
    const uint8_t *input=&arcade_scheduler_test_input[4];
    uint8_t *output=arcade_scheduler_test_output;
    uint8_t result=0;
    arcade_game.queue.slots[0].command=input[0];
    arcade_game.queue.slots[0].parameter=input[1];
    arcade_game.queue.slots[1].command=input[2];
    arcade_game.queue.slots[1].parameter=input[3];
    arcade_game.queue.slots[2].command=input[4];
    arcade_game.queue.slots[2].parameter=input[5];
    arcade_game.queue.slots[3].command=input[6];
    arcade_game.queue.slots[3].parameter=input[7];
    arcade_game.queue.slots[4].command=input[8];
    arcade_game.queue.slots[4].parameter=input[9];
    arcade_game.queue.slots[5].command=input[10];
    arcade_game.queue.slots[5].parameter=input[11];
    arcade_game.queue.slots[6].command=input[12];
    arcade_game.queue.slots[6].parameter=input[13];
    arcade_game.queue.slots[7].command=input[14];
    arcade_game.queue.slots[7].parameter=input[15];
    arcade_game.queue.slots[8].command=input[16];
    arcade_game.queue.slots[8].parameter=input[17];
    arcade_game.queue.slots[9].command=input[18];
    arcade_game.queue.slots[9].parameter=input[19];
    arcade_game.queue.slots[10].command=input[20];
    arcade_game.queue.slots[10].parameter=input[21];
    arcade_game.queue.slots[11].command=input[22];
    arcade_game.queue.slots[11].parameter=input[23];
    arcade_game.queue.slots[12].command=input[24];
    arcade_game.queue.slots[12].parameter=input[25];
    arcade_game.queue.slots[13].command=input[26];
    arcade_game.queue.slots[13].parameter=input[27];
    arcade_game.queue.slots[14].command=input[28];
    arcade_game.queue.slots[14].parameter=input[29];
    arcade_game.queue.slots[15].command=input[30];
    arcade_game.queue.slots[15].parameter=input[31];
    arcade_game.queue.slots[16].command=input[32];
    arcade_game.queue.slots[16].parameter=input[33];
    arcade_game.queue.slots[17].command=input[34];
    arcade_game.queue.slots[17].parameter=input[35];
    arcade_game.queue.slots[18].command=input[36];
    arcade_game.queue.slots[18].parameter=input[37];
    arcade_game.queue.slots[19].command=input[38];
    arcade_game.queue.slots[19].parameter=input[39];
    arcade_game.queue.slots[20].command=input[40];
    arcade_game.queue.slots[20].parameter=input[41];
    arcade_game.queue.slots[21].command=input[42];
    arcade_game.queue.slots[21].parameter=input[43];
    arcade_game.queue.slots[22].command=input[44];
    arcade_game.queue.slots[22].parameter=input[45];
    arcade_game.queue.slots[23].command=input[46];
    arcade_game.queue.slots[23].parameter=input[47];
    arcade_game.queue.slots[24].command=input[48];
    arcade_game.queue.slots[24].parameter=input[49];
    arcade_game.queue.slots[25].command=input[50];
    arcade_game.queue.slots[25].parameter=input[51];
    arcade_game.queue.slots[26].command=input[52];
    arcade_game.queue.slots[26].parameter=input[53];
    arcade_game.queue.slots[27].command=input[54];
    arcade_game.queue.slots[27].parameter=input[55];
    arcade_game.queue.slots[28].command=input[56];
    arcade_game.queue.slots[28].parameter=input[57];
    arcade_game.queue.slots[29].command=input[58];
    arcade_game.queue.slots[29].parameter=input[59];
    arcade_game.queue.slots[30].command=input[60];
    arcade_game.queue.slots[30].parameter=input[61];
    arcade_game.queue.slots[31].command=input[62];
    arcade_game.queue.slots[31].parameter=input[63];
    arcade_game.queue.write_index=input[64];
    arcade_game.queue.read_index=input[65];
    arcade_game.clock.forward=input[66];
    arcade_game.clock.backward=input[67];
    arcade_game.clock.digits[0]=input[68];
    arcade_game.clock.digits[1]=input[69];
    arcade_game.clock.digits[2]=input[70];
    arcade_game.clock.digits[3]=input[71];
    arcade_game.clock.cadence=input[72];
    arcade_game.clock.random5=input[73];
    arcade_game.clock.random13=input[74];
    arcade_game.timers[0].countdown=input[75];
    arcade_game.timers[0].command=input[76];
    arcade_game.timers[0].parameter=input[77];
    arcade_game.timers[1].countdown=input[78];
    arcade_game.timers[1].command=input[79];
    arcade_game.timers[1].parameter=input[80];
    arcade_game.timers[2].countdown=input[81];
    arcade_game.timers[2].command=input[82];
    arcade_game.timers[2].parameter=input[83];
    arcade_game.timers[3].countdown=input[84];
    arcade_game.timers[3].command=input[85];
    arcade_game.timers[3].parameter=input[86];
    arcade_game.timers[4].countdown=input[87];
    arcade_game.timers[4].command=input[88];
    arcade_game.timers[4].parameter=input[89];
    arcade_game.timers[5].countdown=input[90];
    arcade_game.timers[5].command=input[91];
    arcade_game.timers[5].parameter=input[92];
    arcade_game.timers[6].countdown=input[93];
    arcade_game.timers[6].command=input[94];
    arcade_game.timers[6].parameter=input[95];
    arcade_game.timers[7].countdown=input[96];
    arcade_game.timers[7].command=input[97];
    arcade_game.timers[7].parameter=input[98];
    arcade_game.timers[8].countdown=input[99];
    arcade_game.timers[8].command=input[100];
    arcade_game.timers[8].parameter=input[101];
    arcade_game.timers[9].countdown=input[102];
    arcade_game.timers[9].command=input[103];
    arcade_game.timers[9].parameter=input[104];
    arcade_game.timers[10].countdown=input[105];
    arcade_game.timers[10].command=input[106];
    arcade_game.timers[10].parameter=input[107];
    arcade_game.timers[11].countdown=input[108];
    arcade_game.timers[11].command=input[109];
    arcade_game.timers[11].parameter=input[110];
    arcade_game.timers[12].countdown=input[111];
    arcade_game.timers[12].command=input[112];
    arcade_game.timers[12].parameter=input[113];
    arcade_game.timers[13].countdown=input[114];
    arcade_game.timers[13].command=input[115];
    arcade_game.timers[13].parameter=input[116];
    arcade_game.timers[14].countdown=input[117];
    arcade_game.timers[14].command=input[118];
    arcade_game.timers[14].parameter=input[119];
    arcade_game.timers[15].countdown=input[120];
    arcade_game.timers[15].command=input[121];
    arcade_game.timers[15].parameter=input[122];
    arcade_game.scan.next_slot=input[123];
    arcade_game.scan.cadence=input[124];
    arcade_game.event.kind=input[125];
    arcade_game.event.command=input[126];
    arcade_game.event.parameter=input[127];
    switch(arcade_scheduler_test_input[0]) {
    case 0: arcade_queue_init(); break;
    case 1: arcade_queue_push(arcade_scheduler_test_input[1],arcade_scheduler_test_input[2]); break;
    case 2: result=arcade_queue_pop(); break;
    case 3: arcade_clock_tick(); break;
    case 4: result=arcade_timed_add(arcade_scheduler_test_input[1],arcade_scheduler_test_input[2],arcade_scheduler_test_input[3]); break;
    case 5: arcade_timed_begin(); break;
    case 6: result=arcade_timed_next(); break;
    }
    output[0]=arcade_game.queue.slots[0].command;
    output[1]=arcade_game.queue.slots[0].parameter;
    output[2]=arcade_game.queue.slots[1].command;
    output[3]=arcade_game.queue.slots[1].parameter;
    output[4]=arcade_game.queue.slots[2].command;
    output[5]=arcade_game.queue.slots[2].parameter;
    output[6]=arcade_game.queue.slots[3].command;
    output[7]=arcade_game.queue.slots[3].parameter;
    output[8]=arcade_game.queue.slots[4].command;
    output[9]=arcade_game.queue.slots[4].parameter;
    output[10]=arcade_game.queue.slots[5].command;
    output[11]=arcade_game.queue.slots[5].parameter;
    output[12]=arcade_game.queue.slots[6].command;
    output[13]=arcade_game.queue.slots[6].parameter;
    output[14]=arcade_game.queue.slots[7].command;
    output[15]=arcade_game.queue.slots[7].parameter;
    output[16]=arcade_game.queue.slots[8].command;
    output[17]=arcade_game.queue.slots[8].parameter;
    output[18]=arcade_game.queue.slots[9].command;
    output[19]=arcade_game.queue.slots[9].parameter;
    output[20]=arcade_game.queue.slots[10].command;
    output[21]=arcade_game.queue.slots[10].parameter;
    output[22]=arcade_game.queue.slots[11].command;
    output[23]=arcade_game.queue.slots[11].parameter;
    output[24]=arcade_game.queue.slots[12].command;
    output[25]=arcade_game.queue.slots[12].parameter;
    output[26]=arcade_game.queue.slots[13].command;
    output[27]=arcade_game.queue.slots[13].parameter;
    output[28]=arcade_game.queue.slots[14].command;
    output[29]=arcade_game.queue.slots[14].parameter;
    output[30]=arcade_game.queue.slots[15].command;
    output[31]=arcade_game.queue.slots[15].parameter;
    output[32]=arcade_game.queue.slots[16].command;
    output[33]=arcade_game.queue.slots[16].parameter;
    output[34]=arcade_game.queue.slots[17].command;
    output[35]=arcade_game.queue.slots[17].parameter;
    output[36]=arcade_game.queue.slots[18].command;
    output[37]=arcade_game.queue.slots[18].parameter;
    output[38]=arcade_game.queue.slots[19].command;
    output[39]=arcade_game.queue.slots[19].parameter;
    output[40]=arcade_game.queue.slots[20].command;
    output[41]=arcade_game.queue.slots[20].parameter;
    output[42]=arcade_game.queue.slots[21].command;
    output[43]=arcade_game.queue.slots[21].parameter;
    output[44]=arcade_game.queue.slots[22].command;
    output[45]=arcade_game.queue.slots[22].parameter;
    output[46]=arcade_game.queue.slots[23].command;
    output[47]=arcade_game.queue.slots[23].parameter;
    output[48]=arcade_game.queue.slots[24].command;
    output[49]=arcade_game.queue.slots[24].parameter;
    output[50]=arcade_game.queue.slots[25].command;
    output[51]=arcade_game.queue.slots[25].parameter;
    output[52]=arcade_game.queue.slots[26].command;
    output[53]=arcade_game.queue.slots[26].parameter;
    output[54]=arcade_game.queue.slots[27].command;
    output[55]=arcade_game.queue.slots[27].parameter;
    output[56]=arcade_game.queue.slots[28].command;
    output[57]=arcade_game.queue.slots[28].parameter;
    output[58]=arcade_game.queue.slots[29].command;
    output[59]=arcade_game.queue.slots[29].parameter;
    output[60]=arcade_game.queue.slots[30].command;
    output[61]=arcade_game.queue.slots[30].parameter;
    output[62]=arcade_game.queue.slots[31].command;
    output[63]=arcade_game.queue.slots[31].parameter;
    output[64]=arcade_game.queue.write_index;
    output[65]=arcade_game.queue.read_index;
    output[66]=arcade_game.clock.forward;
    output[67]=arcade_game.clock.backward;
    output[68]=arcade_game.clock.digits[0];
    output[69]=arcade_game.clock.digits[1];
    output[70]=arcade_game.clock.digits[2];
    output[71]=arcade_game.clock.digits[3];
    output[72]=arcade_game.clock.cadence;
    output[73]=arcade_game.clock.random5;
    output[74]=arcade_game.clock.random13;
    output[75]=arcade_game.timers[0].countdown;
    output[76]=arcade_game.timers[0].command;
    output[77]=arcade_game.timers[0].parameter;
    output[78]=arcade_game.timers[1].countdown;
    output[79]=arcade_game.timers[1].command;
    output[80]=arcade_game.timers[1].parameter;
    output[81]=arcade_game.timers[2].countdown;
    output[82]=arcade_game.timers[2].command;
    output[83]=arcade_game.timers[2].parameter;
    output[84]=arcade_game.timers[3].countdown;
    output[85]=arcade_game.timers[3].command;
    output[86]=arcade_game.timers[3].parameter;
    output[87]=arcade_game.timers[4].countdown;
    output[88]=arcade_game.timers[4].command;
    output[89]=arcade_game.timers[4].parameter;
    output[90]=arcade_game.timers[5].countdown;
    output[91]=arcade_game.timers[5].command;
    output[92]=arcade_game.timers[5].parameter;
    output[93]=arcade_game.timers[6].countdown;
    output[94]=arcade_game.timers[6].command;
    output[95]=arcade_game.timers[6].parameter;
    output[96]=arcade_game.timers[7].countdown;
    output[97]=arcade_game.timers[7].command;
    output[98]=arcade_game.timers[7].parameter;
    output[99]=arcade_game.timers[8].countdown;
    output[100]=arcade_game.timers[8].command;
    output[101]=arcade_game.timers[8].parameter;
    output[102]=arcade_game.timers[9].countdown;
    output[103]=arcade_game.timers[9].command;
    output[104]=arcade_game.timers[9].parameter;
    output[105]=arcade_game.timers[10].countdown;
    output[106]=arcade_game.timers[10].command;
    output[107]=arcade_game.timers[10].parameter;
    output[108]=arcade_game.timers[11].countdown;
    output[109]=arcade_game.timers[11].command;
    output[110]=arcade_game.timers[11].parameter;
    output[111]=arcade_game.timers[12].countdown;
    output[112]=arcade_game.timers[12].command;
    output[113]=arcade_game.timers[12].parameter;
    output[114]=arcade_game.timers[13].countdown;
    output[115]=arcade_game.timers[13].command;
    output[116]=arcade_game.timers[13].parameter;
    output[117]=arcade_game.timers[14].countdown;
    output[118]=arcade_game.timers[14].command;
    output[119]=arcade_game.timers[14].parameter;
    output[120]=arcade_game.timers[15].countdown;
    output[121]=arcade_game.timers[15].command;
    output[122]=arcade_game.timers[15].parameter;
    output[123]=arcade_game.scan.next_slot;
    output[124]=arcade_game.scan.cadence;
    output[125]=arcade_game.event.kind;
    output[126]=arcade_game.event.command;
    output[127]=arcade_game.event.parameter;
    output[128]=result;

}
"#;

// The wire format deliberately names each field rather than copying aggregate
// storage. Host padding, target alignment, and the ROM's high-word-first speed
// patterns therefore cannot silently become part of this independent boundary.
const MOVEMENT_WRAPPER: &str = r#"
uint8_t arcade_movement_test_input[114];
uint8_t arcade_movement_test_output[111];
void arcade_movement_test_run(void) {
    const uint8_t *input=&arcade_movement_test_input[4];
    uint8_t *output=arcade_movement_test_output;
    uint8_t i,result=0,id=arcade_movement_test_input[1],op=arcade_movement_test_input[0];
    for(i=0;i<110u;++i) output[i]=input[i];
    if(op==0u || op==3u) {
    arcade_game.game_substate=input[29];
    arcade_game.dots_eaten=input[30];
    arcade_game.ghost_state[ARCADE_CLYDE]=input[31];
    arcade_game.elroy1=input[32];
    arcade_game.elroy2=input[33];
    arcade_game.threshold1=input[34];
    arcade_game.threshold2=input[35];
    arcade_game.player_patterns.elroy1=native_read32(&input[36]);
    arcade_game.player_patterns.elroy2=native_read32(&input[40]);
    }
    if(op!=3u) {
    arcade_game.ghost_pixel[id].row=input[0];
    arcade_game.ghost_pixel[id].column=input[1];
    arcade_game.ghost_tile[id].row=input[2];
    arcade_game.ghost_tile[id].column=input[3];
    arcade_game.ghost_pixel_tile[id].row=input[4];
    arcade_game.ghost_pixel_tile[id].column=input[5];
    arcade_game.ghost_step[id].row=input[6];
    arcade_game.ghost_step[id].column=input[7];
    arcade_game.ghost_next_step[id].row=input[8];
    arcade_game.ghost_next_step[id].column=input[9];
    arcade_game.ghost_direction[id]=input[10];
    arcade_game.ghost_next_direction[id]=input[11];
    arcade_game.ghost_state[id]=input[12];
    arcade_game.ghost_inactive[id]=input[13];
    arcade_game.ghost_frightened[id]=input[14];
    arcade_game.reverse_pending[id]=input[15];
    arcade_game.ghost_tunnel[id]=input[16];
    arcade_game.ghost_patterns[id].normal=native_read32(&input[17]);
    arcade_game.ghost_patterns[id].frightened=native_read32(&input[21]);
    arcade_game.ghost_patterns[id].tunnel=native_read32(&input[25]);
    }
    arcade_game.queue.slots[0].command=input[44];
    arcade_game.queue.slots[0].parameter=input[45];
    arcade_game.queue.slots[1].command=input[46];
    arcade_game.queue.slots[1].parameter=input[47];
    arcade_game.queue.slots[2].command=input[48];
    arcade_game.queue.slots[2].parameter=input[49];
    arcade_game.queue.slots[3].command=input[50];
    arcade_game.queue.slots[3].parameter=input[51];
    arcade_game.queue.slots[4].command=input[52];
    arcade_game.queue.slots[4].parameter=input[53];
    arcade_game.queue.slots[5].command=input[54];
    arcade_game.queue.slots[5].parameter=input[55];
    arcade_game.queue.slots[6].command=input[56];
    arcade_game.queue.slots[6].parameter=input[57];
    arcade_game.queue.slots[7].command=input[58];
    arcade_game.queue.slots[7].parameter=input[59];
    arcade_game.queue.slots[8].command=input[60];
    arcade_game.queue.slots[8].parameter=input[61];
    arcade_game.queue.slots[9].command=input[62];
    arcade_game.queue.slots[9].parameter=input[63];
    arcade_game.queue.slots[10].command=input[64];
    arcade_game.queue.slots[10].parameter=input[65];
    arcade_game.queue.slots[11].command=input[66];
    arcade_game.queue.slots[11].parameter=input[67];
    arcade_game.queue.slots[12].command=input[68];
    arcade_game.queue.slots[12].parameter=input[69];
    arcade_game.queue.slots[13].command=input[70];
    arcade_game.queue.slots[13].parameter=input[71];
    arcade_game.queue.slots[14].command=input[72];
    arcade_game.queue.slots[14].parameter=input[73];
    arcade_game.queue.slots[15].command=input[74];
    arcade_game.queue.slots[15].parameter=input[75];
    arcade_game.queue.slots[16].command=input[76];
    arcade_game.queue.slots[16].parameter=input[77];
    arcade_game.queue.slots[17].command=input[78];
    arcade_game.queue.slots[17].parameter=input[79];
    arcade_game.queue.slots[18].command=input[80];
    arcade_game.queue.slots[18].parameter=input[81];
    arcade_game.queue.slots[19].command=input[82];
    arcade_game.queue.slots[19].parameter=input[83];
    arcade_game.queue.slots[20].command=input[84];
    arcade_game.queue.slots[20].parameter=input[85];
    arcade_game.queue.slots[21].command=input[86];
    arcade_game.queue.slots[21].parameter=input[87];
    arcade_game.queue.slots[22].command=input[88];
    arcade_game.queue.slots[22].parameter=input[89];
    arcade_game.queue.slots[23].command=input[90];
    arcade_game.queue.slots[23].parameter=input[91];
    arcade_game.queue.slots[24].command=input[92];
    arcade_game.queue.slots[24].parameter=input[93];
    arcade_game.queue.slots[25].command=input[94];
    arcade_game.queue.slots[25].parameter=input[95];
    arcade_game.queue.slots[26].command=input[96];
    arcade_game.queue.slots[26].parameter=input[97];
    arcade_game.queue.slots[27].command=input[98];
    arcade_game.queue.slots[27].parameter=input[99];
    arcade_game.queue.slots[28].command=input[100];
    arcade_game.queue.slots[28].parameter=input[101];
    arcade_game.queue.slots[29].command=input[102];
    arcade_game.queue.slots[29].parameter=input[103];
    arcade_game.queue.slots[30].command=input[104];
    arcade_game.queue.slots[30].parameter=input[105];
    arcade_game.queue.slots[31].command=input[106];
    arcade_game.queue.slots[31].parameter=input[107];
    arcade_game.queue.write_index=input[108];
    arcade_game.queue.read_index=input[109];
    switch(op) {
    case 0:
        switch(id) {
        case 0: arcade_move_blinky(arcade_movement_test_input[2],arcade_movement_test_input[3]); break;
        case 1: arcade_move_pinky(arcade_movement_test_input[2],arcade_movement_test_input[3]); break;
        case 2: arcade_move_inky(arcade_movement_test_input[2],arcade_movement_test_input[3]); break;
        case 3: arcade_move_clyde(arcade_movement_test_input[2],arcade_movement_test_input[3]); break;
        } break;
    case 1:
        arcade_game.game_substate=input[29];
        switch(id) {
        case 0: arcade_reverse_blinky(); break;
        case 1: arcade_reverse_pinky(); break;
        case 2: arcade_reverse_inky(); break;
        case 3: arcade_reverse_clyde(); break;
        } break;
    case 2: result=arcade_tunnel_wrap(&arcade_game.ghost_tile[id]); break;
    case 3: arcade_elroy_update(); break;
    }
    if(op!=3u) {
    output[0]=arcade_game.ghost_pixel[id].row;
    output[1]=arcade_game.ghost_pixel[id].column;
    output[2]=arcade_game.ghost_tile[id].row;
    output[3]=arcade_game.ghost_tile[id].column;
    output[4]=arcade_game.ghost_pixel_tile[id].row;
    output[5]=arcade_game.ghost_pixel_tile[id].column;
    output[6]=arcade_game.ghost_step[id].row;
    output[7]=arcade_game.ghost_step[id].column;
    output[8]=arcade_game.ghost_next_step[id].row;
    output[9]=arcade_game.ghost_next_step[id].column;
    output[10]=arcade_game.ghost_direction[id];
    output[11]=arcade_game.ghost_next_direction[id];
    output[12]=arcade_game.ghost_state[id];
    output[13]=arcade_game.ghost_inactive[id];
    output[14]=arcade_game.ghost_frightened[id];
    output[15]=arcade_game.reverse_pending[id];
    output[16]=arcade_game.ghost_tunnel[id];
    native_write32(&output[17],arcade_game.ghost_patterns[id].normal);
    native_write32(&output[21],arcade_game.ghost_patterns[id].frightened);
    native_write32(&output[25],arcade_game.ghost_patterns[id].tunnel);
    }
    if(op==0u || op==3u) {
        output[32]=arcade_game.elroy1; output[33]=arcade_game.elroy2;
        native_write32(&output[36],arcade_game.player_patterns.elroy1);
        native_write32(&output[40],arcade_game.player_patterns.elroy2);
    }
    output[44]=arcade_game.queue.slots[0].command;
    output[45]=arcade_game.queue.slots[0].parameter;
    output[46]=arcade_game.queue.slots[1].command;
    output[47]=arcade_game.queue.slots[1].parameter;
    output[48]=arcade_game.queue.slots[2].command;
    output[49]=arcade_game.queue.slots[2].parameter;
    output[50]=arcade_game.queue.slots[3].command;
    output[51]=arcade_game.queue.slots[3].parameter;
    output[52]=arcade_game.queue.slots[4].command;
    output[53]=arcade_game.queue.slots[4].parameter;
    output[54]=arcade_game.queue.slots[5].command;
    output[55]=arcade_game.queue.slots[5].parameter;
    output[56]=arcade_game.queue.slots[6].command;
    output[57]=arcade_game.queue.slots[6].parameter;
    output[58]=arcade_game.queue.slots[7].command;
    output[59]=arcade_game.queue.slots[7].parameter;
    output[60]=arcade_game.queue.slots[8].command;
    output[61]=arcade_game.queue.slots[8].parameter;
    output[62]=arcade_game.queue.slots[9].command;
    output[63]=arcade_game.queue.slots[9].parameter;
    output[64]=arcade_game.queue.slots[10].command;
    output[65]=arcade_game.queue.slots[10].parameter;
    output[66]=arcade_game.queue.slots[11].command;
    output[67]=arcade_game.queue.slots[11].parameter;
    output[68]=arcade_game.queue.slots[12].command;
    output[69]=arcade_game.queue.slots[12].parameter;
    output[70]=arcade_game.queue.slots[13].command;
    output[71]=arcade_game.queue.slots[13].parameter;
    output[72]=arcade_game.queue.slots[14].command;
    output[73]=arcade_game.queue.slots[14].parameter;
    output[74]=arcade_game.queue.slots[15].command;
    output[75]=arcade_game.queue.slots[15].parameter;
    output[76]=arcade_game.queue.slots[16].command;
    output[77]=arcade_game.queue.slots[16].parameter;
    output[78]=arcade_game.queue.slots[17].command;
    output[79]=arcade_game.queue.slots[17].parameter;
    output[80]=arcade_game.queue.slots[18].command;
    output[81]=arcade_game.queue.slots[18].parameter;
    output[82]=arcade_game.queue.slots[19].command;
    output[83]=arcade_game.queue.slots[19].parameter;
    output[84]=arcade_game.queue.slots[20].command;
    output[85]=arcade_game.queue.slots[20].parameter;
    output[86]=arcade_game.queue.slots[21].command;
    output[87]=arcade_game.queue.slots[21].parameter;
    output[88]=arcade_game.queue.slots[22].command;
    output[89]=arcade_game.queue.slots[22].parameter;
    output[90]=arcade_game.queue.slots[23].command;
    output[91]=arcade_game.queue.slots[23].parameter;
    output[92]=arcade_game.queue.slots[24].command;
    output[93]=arcade_game.queue.slots[24].parameter;
    output[94]=arcade_game.queue.slots[25].command;
    output[95]=arcade_game.queue.slots[25].parameter;
    output[96]=arcade_game.queue.slots[26].command;
    output[97]=arcade_game.queue.slots[26].parameter;
    output[98]=arcade_game.queue.slots[27].command;
    output[99]=arcade_game.queue.slots[27].parameter;
    output[100]=arcade_game.queue.slots[28].command;
    output[101]=arcade_game.queue.slots[28].parameter;
    output[102]=arcade_game.queue.slots[29].command;
    output[103]=arcade_game.queue.slots[29].parameter;
    output[104]=arcade_game.queue.slots[30].command;
    output[105]=arcade_game.queue.slots[30].parameter;
    output[106]=arcade_game.queue.slots[31].command;
    output[107]=arcade_game.queue.slots[31].parameter;
    output[108]=arcade_game.queue.write_index;
    output[109]=arcade_game.queue.read_index;
    output[110]=result;

}
"#;

// Each field is decoded independently from the oracle's canonical byte wire
// format. Player and collision snapshots are intentionally separate: only the
// selected operation maps those fields to the original machine's RAM.
const PLAYER_WRAPPER: &str = r#"
uint8_t arcade_player_test_input[134];
uint8_t arcade_player_test_output[132];
void arcade_player_test_run(void) {
    const uint8_t *input=&arcade_player_test_input[3];
    uint8_t *output=arcade_player_test_output;
    uint8_t i,result=0,op=arcade_player_test_input[0];
    for(i=0;i<131u;++i) output[i]=input[i];
    if(op==0u) {
    arcade_game.player_pixel.row=input[0];
    arcade_game.player_pixel.column=input[1];
    arcade_game.player_tile.row=input[2];
    arcade_game.player_tile.column=input[3];
    arcade_game.player_pixel_tile.row=input[4];
    arcade_game.player_pixel_tile.column=input[5];
    arcade_game.player_step.row=input[6];
    arcade_game.player_step.column=input[7];
    arcade_game.player_next_step.row=input[8];
    arcade_game.player_next_step.column=input[9];
    arcade_game.player_direction=input[10];
    arcade_game.player_next_direction=input[11];
    arcade_game.player_pause=input[12];
    arcade_game.dots_snapshot=input[13];
    arcade_game.suppress_interactions=input[14];
    arcade_game.player_patterns.normal=native_read32(&input[15]);
    arcade_game.player_patterns.frightened=native_read32(&input[19]);
    arcade_game.frightened=input[23];
    arcade_game.dots_eaten=input[24];
    arcade_game.cabinet=input[25];
    arcade_game.current_player=input[26];
    arcade_game.game_mode=input[27];
    arcade_game.game_state=input[28];
    arcade_game.input0=input[29];
    arcade_game.input1=input[30];
    arcade_game.queue.slots[0].command=input[31];
    arcade_game.queue.slots[0].parameter=input[32];
    arcade_game.queue.slots[1].command=input[33];
    arcade_game.queue.slots[1].parameter=input[34];
    arcade_game.queue.slots[2].command=input[35];
    arcade_game.queue.slots[2].parameter=input[36];
    arcade_game.queue.slots[3].command=input[37];
    arcade_game.queue.slots[3].parameter=input[38];
    arcade_game.queue.slots[4].command=input[39];
    arcade_game.queue.slots[4].parameter=input[40];
    arcade_game.queue.slots[5].command=input[41];
    arcade_game.queue.slots[5].parameter=input[42];
    arcade_game.queue.slots[6].command=input[43];
    arcade_game.queue.slots[6].parameter=input[44];
    arcade_game.queue.slots[7].command=input[45];
    arcade_game.queue.slots[7].parameter=input[46];
    arcade_game.queue.slots[8].command=input[47];
    arcade_game.queue.slots[8].parameter=input[48];
    arcade_game.queue.slots[9].command=input[49];
    arcade_game.queue.slots[9].parameter=input[50];
    arcade_game.queue.slots[10].command=input[51];
    arcade_game.queue.slots[10].parameter=input[52];
    arcade_game.queue.slots[11].command=input[53];
    arcade_game.queue.slots[11].parameter=input[54];
    arcade_game.queue.slots[12].command=input[55];
    arcade_game.queue.slots[12].parameter=input[56];
    arcade_game.queue.slots[13].command=input[57];
    arcade_game.queue.slots[13].parameter=input[58];
    arcade_game.queue.slots[14].command=input[59];
    arcade_game.queue.slots[14].parameter=input[60];
    arcade_game.queue.slots[15].command=input[61];
    arcade_game.queue.slots[15].parameter=input[62];
    arcade_game.queue.slots[16].command=input[63];
    arcade_game.queue.slots[16].parameter=input[64];
    arcade_game.queue.slots[17].command=input[65];
    arcade_game.queue.slots[17].parameter=input[66];
    arcade_game.queue.slots[18].command=input[67];
    arcade_game.queue.slots[18].parameter=input[68];
    arcade_game.queue.slots[19].command=input[69];
    arcade_game.queue.slots[19].parameter=input[70];
    arcade_game.queue.slots[20].command=input[71];
    arcade_game.queue.slots[20].parameter=input[72];
    arcade_game.queue.slots[21].command=input[73];
    arcade_game.queue.slots[21].parameter=input[74];
    arcade_game.queue.slots[22].command=input[75];
    arcade_game.queue.slots[22].parameter=input[76];
    arcade_game.queue.slots[23].command=input[77];
    arcade_game.queue.slots[23].parameter=input[78];
    arcade_game.queue.slots[24].command=input[79];
    arcade_game.queue.slots[24].parameter=input[80];
    arcade_game.queue.slots[25].command=input[81];
    arcade_game.queue.slots[25].parameter=input[82];
    arcade_game.queue.slots[26].command=input[83];
    arcade_game.queue.slots[26].parameter=input[84];
    arcade_game.queue.slots[27].command=input[85];
    arcade_game.queue.slots[27].parameter=input[86];
    arcade_game.queue.slots[28].command=input[87];
    arcade_game.queue.slots[28].parameter=input[88];
    arcade_game.queue.slots[29].command=input[89];
    arcade_game.queue.slots[29].parameter=input[90];
    arcade_game.queue.slots[30].command=input[91];
    arcade_game.queue.slots[30].parameter=input[92];
    arcade_game.queue.slots[31].command=input[93];
    arcade_game.queue.slots[31].parameter=input[94];
    arcade_game.queue.write_index=input[95];
    arcade_game.queue.read_index=input[96];
        result=arcade_player_move(arcade_player_test_input[1],arcade_player_test_input[2]);
    output[0]=arcade_game.player_pixel.row;
    output[1]=arcade_game.player_pixel.column;
    output[2]=arcade_game.player_tile.row;
    output[3]=arcade_game.player_tile.column;
    output[4]=arcade_game.player_pixel_tile.row;
    output[5]=arcade_game.player_pixel_tile.column;
    output[6]=arcade_game.player_step.row;
    output[7]=arcade_game.player_step.column;
    output[8]=arcade_game.player_next_step.row;
    output[9]=arcade_game.player_next_step.column;
    output[10]=arcade_game.player_direction;
    output[11]=arcade_game.player_next_direction;
    output[12]=arcade_game.player_pause;
    output[13]=arcade_game.dots_snapshot;
    output[14]=arcade_game.suppress_interactions;
    native_write32(&output[15],arcade_game.player_patterns.normal);
    native_write32(&output[19],arcade_game.player_patterns.frightened);
    output[23]=arcade_game.frightened;
    output[24]=arcade_game.dots_eaten;
    output[25]=arcade_game.cabinet;
    output[26]=arcade_game.current_player;
    output[27]=arcade_game.game_mode;
    output[28]=arcade_game.game_state;
    output[29]=arcade_game.input0;
    output[30]=arcade_game.input1;
    output[31]=arcade_game.queue.slots[0].command;
    output[32]=arcade_game.queue.slots[0].parameter;
    output[33]=arcade_game.queue.slots[1].command;
    output[34]=arcade_game.queue.slots[1].parameter;
    output[35]=arcade_game.queue.slots[2].command;
    output[36]=arcade_game.queue.slots[2].parameter;
    output[37]=arcade_game.queue.slots[3].command;
    output[38]=arcade_game.queue.slots[3].parameter;
    output[39]=arcade_game.queue.slots[4].command;
    output[40]=arcade_game.queue.slots[4].parameter;
    output[41]=arcade_game.queue.slots[5].command;
    output[42]=arcade_game.queue.slots[5].parameter;
    output[43]=arcade_game.queue.slots[6].command;
    output[44]=arcade_game.queue.slots[6].parameter;
    output[45]=arcade_game.queue.slots[7].command;
    output[46]=arcade_game.queue.slots[7].parameter;
    output[47]=arcade_game.queue.slots[8].command;
    output[48]=arcade_game.queue.slots[8].parameter;
    output[49]=arcade_game.queue.slots[9].command;
    output[50]=arcade_game.queue.slots[9].parameter;
    output[51]=arcade_game.queue.slots[10].command;
    output[52]=arcade_game.queue.slots[10].parameter;
    output[53]=arcade_game.queue.slots[11].command;
    output[54]=arcade_game.queue.slots[11].parameter;
    output[55]=arcade_game.queue.slots[12].command;
    output[56]=arcade_game.queue.slots[12].parameter;
    output[57]=arcade_game.queue.slots[13].command;
    output[58]=arcade_game.queue.slots[13].parameter;
    output[59]=arcade_game.queue.slots[14].command;
    output[60]=arcade_game.queue.slots[14].parameter;
    output[61]=arcade_game.queue.slots[15].command;
    output[62]=arcade_game.queue.slots[15].parameter;
    output[63]=arcade_game.queue.slots[16].command;
    output[64]=arcade_game.queue.slots[16].parameter;
    output[65]=arcade_game.queue.slots[17].command;
    output[66]=arcade_game.queue.slots[17].parameter;
    output[67]=arcade_game.queue.slots[18].command;
    output[68]=arcade_game.queue.slots[18].parameter;
    output[69]=arcade_game.queue.slots[19].command;
    output[70]=arcade_game.queue.slots[19].parameter;
    output[71]=arcade_game.queue.slots[20].command;
    output[72]=arcade_game.queue.slots[20].parameter;
    output[73]=arcade_game.queue.slots[21].command;
    output[74]=arcade_game.queue.slots[21].parameter;
    output[75]=arcade_game.queue.slots[22].command;
    output[76]=arcade_game.queue.slots[22].parameter;
    output[77]=arcade_game.queue.slots[23].command;
    output[78]=arcade_game.queue.slots[23].parameter;
    output[79]=arcade_game.queue.slots[24].command;
    output[80]=arcade_game.queue.slots[24].parameter;
    output[81]=arcade_game.queue.slots[25].command;
    output[82]=arcade_game.queue.slots[25].parameter;
    output[83]=arcade_game.queue.slots[26].command;
    output[84]=arcade_game.queue.slots[26].parameter;
    output[85]=arcade_game.queue.slots[27].command;
    output[86]=arcade_game.queue.slots[27].parameter;
    output[87]=arcade_game.queue.slots[28].command;
    output[88]=arcade_game.queue.slots[28].parameter;
    output[89]=arcade_game.queue.slots[29].command;
    output[90]=arcade_game.queue.slots[29].parameter;
    output[91]=arcade_game.queue.slots[30].command;
    output[92]=arcade_game.queue.slots[30].parameter;
    output[93]=arcade_game.queue.slots[31].command;
    output[94]=arcade_game.queue.slots[31].parameter;
    output[95]=arcade_game.queue.write_index;
    output[96]=arcade_game.queue.read_index;
    } else {
    arcade_game.ghost_pixel_tile[0].row=input[97];
    arcade_game.ghost_pixel_tile[0].column=input[98];
    arcade_game.ghost_pixel_tile[1].row=input[99];
    arcade_game.ghost_pixel_tile[1].column=input[100];
    arcade_game.ghost_pixel_tile[2].row=input[101];
    arcade_game.ghost_pixel_tile[2].column=input[102];
    arcade_game.ghost_pixel_tile[3].row=input[103];
    arcade_game.ghost_pixel_tile[3].column=input[104];
    arcade_game.ghost_pixel[0].row=input[105];
    arcade_game.ghost_pixel[0].column=input[106];
    arcade_game.ghost_pixel[1].row=input[107];
    arcade_game.ghost_pixel[1].column=input[108];
    arcade_game.ghost_pixel[2].row=input[109];
    arcade_game.ghost_pixel[2].column=input[110];
    arcade_game.ghost_pixel[3].row=input[111];
    arcade_game.ghost_pixel[3].column=input[112];
    arcade_game.ghost_inactive[0]=input[113];
    arcade_game.ghost_inactive[1]=input[114];
    arcade_game.ghost_inactive[2]=input[115];
    arcade_game.ghost_inactive[3]=input[116];
    arcade_game.ghost_frightened[0]=input[117];
    arcade_game.ghost_frightened[1]=input[118];
    arcade_game.ghost_frightened[2]=input[119];
    arcade_game.ghost_frightened[3]=input[120];
    arcade_game.player_pixel.row=input[121];
    arcade_game.player_pixel.column=input[122];
    arcade_game.player_pixel_tile.row=input[123];
    arcade_game.player_pixel_tile.column=input[124];
    arcade_game.frightened=input[125];
    arcade_game.selected=input[126];
    arcade_game.lethal=input[127];
    arcade_game.combo=input[128];
    arcade_game.sound_effects=input[129];
        if(op==1u) result=arcade_collide_tiles();
        else if(op==2u) result=arcade_collide_pixels();
        else arcade_collision_finish();
    output[97]=arcade_game.ghost_pixel_tile[0].row;
    output[98]=arcade_game.ghost_pixel_tile[0].column;
    output[99]=arcade_game.ghost_pixel_tile[1].row;
    output[100]=arcade_game.ghost_pixel_tile[1].column;
    output[101]=arcade_game.ghost_pixel_tile[2].row;
    output[102]=arcade_game.ghost_pixel_tile[2].column;
    output[103]=arcade_game.ghost_pixel_tile[3].row;
    output[104]=arcade_game.ghost_pixel_tile[3].column;
    output[105]=arcade_game.ghost_pixel[0].row;
    output[106]=arcade_game.ghost_pixel[0].column;
    output[107]=arcade_game.ghost_pixel[1].row;
    output[108]=arcade_game.ghost_pixel[1].column;
    output[109]=arcade_game.ghost_pixel[2].row;
    output[110]=arcade_game.ghost_pixel[2].column;
    output[111]=arcade_game.ghost_pixel[3].row;
    output[112]=arcade_game.ghost_pixel[3].column;
    output[113]=arcade_game.ghost_inactive[0];
    output[114]=arcade_game.ghost_inactive[1];
    output[115]=arcade_game.ghost_inactive[2];
    output[116]=arcade_game.ghost_inactive[3];
    output[117]=arcade_game.ghost_frightened[0];
    output[118]=arcade_game.ghost_frightened[1];
    output[119]=arcade_game.ghost_frightened[2];
    output[120]=arcade_game.ghost_frightened[3];
    output[121]=arcade_game.player_pixel.row;
    output[122]=arcade_game.player_pixel.column;
    output[123]=arcade_game.player_pixel_tile.row;
    output[124]=arcade_game.player_pixel_tile.column;
    output[125]=arcade_game.frightened;
    output[126]=arcade_game.selected;
    output[127]=arcade_game.lethal;
    output[128]=arcade_game.combo;
    output[129]=arcade_game.sound_effects;
        if(result!=0u) output[130]=(uint8_t)(arcade_game.combo+1u);
    }
    output[131]=result;

}
"#;

// Interaction state, queue, timers, and sampled tile are serialized field by
// field; the expected bytes are supplied only by the original-Z80 fixture.
const INTERACTION_WRAPPER: &str = r#"
uint8_t arcade_interaction_test_input[159];
uint8_t arcade_interaction_test_output[158];
void arcade_interaction_test_run(void) {
    const uint8_t *input=&arcade_interaction_test_input[1];
    uint8_t *output=arcade_interaction_test_output;
    uint8_t tile;
    arcade_game.player_pixel.row=input[0];
    arcade_game.player_pixel.column=input[1];
    arcade_game.player_pixel_tile.row=input[2];
    arcade_game.player_pixel_tile.column=input[3];
    arcade_game.fruit_pixel.row=input[4];
    arcade_game.fruit_pixel.column=input[5];
    arcade_game.fruit_points=input[6];
    arcade_game.player_pause=input[7];
    arcade_game.dots_eaten=input[8];
    arcade_game.release_mode=input[9];
    arcade_game.global_dots=input[10];
    arcade_game.ghost_state[1]=input[11];
    arcade_game.ghost_state[2]=input[12];
    arcade_game.ghost_state[3]=input[13];
    arcade_game.release_dots[0]=input[14];
    arcade_game.release_dots[1]=input[15];
    arcade_game.release_dots[2]=input[16];
    arcade_game.frightened_duration=native_read16(&input[17]);
    arcade_game.frightened_remaining=native_read16(&input[19]);
    arcade_game.frightened=input[21];
    arcade_game.ghost_frightened[0]=input[22];
    arcade_game.ghost_frightened[1]=input[23];
    arcade_game.ghost_frightened[2]=input[24];
    arcade_game.ghost_frightened[3]=input[25];
    arcade_game.reverse_pending[0]=input[26];
    arcade_game.reverse_pending[1]=input[27];
    arcade_game.reverse_pending[2]=input[28];
    arcade_game.reverse_pending[3]=input[29];
    arcade_game.reverse_pending[4]=input[30];
    arcade_game.frightened_phase=input[31];
    arcade_game.combo=input[32];
    arcade_game.sprites[0].image=input[33];
    arcade_game.sprites[1].image=input[34];
    arcade_game.sprites[2].image=input[35];
    arcade_game.sprites[3].image=input[36];
    arcade_game.sprites[0].color=input[37];
    arcade_game.sprites[1].color=input[38];
    arcade_game.sprites[2].color=input[39];
    arcade_game.sprites[3].color=input[40];
    arcade_game.sound_effects=input[41];
    arcade_game.sound_frightened=input[42];
    arcade_game.queue.slots[0].command=input[43];
    arcade_game.queue.slots[0].parameter=input[44];
    arcade_game.queue.slots[1].command=input[45];
    arcade_game.queue.slots[1].parameter=input[46];
    arcade_game.queue.slots[2].command=input[47];
    arcade_game.queue.slots[2].parameter=input[48];
    arcade_game.queue.slots[3].command=input[49];
    arcade_game.queue.slots[3].parameter=input[50];
    arcade_game.queue.slots[4].command=input[51];
    arcade_game.queue.slots[4].parameter=input[52];
    arcade_game.queue.slots[5].command=input[53];
    arcade_game.queue.slots[5].parameter=input[54];
    arcade_game.queue.slots[6].command=input[55];
    arcade_game.queue.slots[6].parameter=input[56];
    arcade_game.queue.slots[7].command=input[57];
    arcade_game.queue.slots[7].parameter=input[58];
    arcade_game.queue.slots[8].command=input[59];
    arcade_game.queue.slots[8].parameter=input[60];
    arcade_game.queue.slots[9].command=input[61];
    arcade_game.queue.slots[9].parameter=input[62];
    arcade_game.queue.slots[10].command=input[63];
    arcade_game.queue.slots[10].parameter=input[64];
    arcade_game.queue.slots[11].command=input[65];
    arcade_game.queue.slots[11].parameter=input[66];
    arcade_game.queue.slots[12].command=input[67];
    arcade_game.queue.slots[12].parameter=input[68];
    arcade_game.queue.slots[13].command=input[69];
    arcade_game.queue.slots[13].parameter=input[70];
    arcade_game.queue.slots[14].command=input[71];
    arcade_game.queue.slots[14].parameter=input[72];
    arcade_game.queue.slots[15].command=input[73];
    arcade_game.queue.slots[15].parameter=input[74];
    arcade_game.queue.slots[16].command=input[75];
    arcade_game.queue.slots[16].parameter=input[76];
    arcade_game.queue.slots[17].command=input[77];
    arcade_game.queue.slots[17].parameter=input[78];
    arcade_game.queue.slots[18].command=input[79];
    arcade_game.queue.slots[18].parameter=input[80];
    arcade_game.queue.slots[19].command=input[81];
    arcade_game.queue.slots[19].parameter=input[82];
    arcade_game.queue.slots[20].command=input[83];
    arcade_game.queue.slots[20].parameter=input[84];
    arcade_game.queue.slots[21].command=input[85];
    arcade_game.queue.slots[21].parameter=input[86];
    arcade_game.queue.slots[22].command=input[87];
    arcade_game.queue.slots[22].parameter=input[88];
    arcade_game.queue.slots[23].command=input[89];
    arcade_game.queue.slots[23].parameter=input[90];
    arcade_game.queue.slots[24].command=input[91];
    arcade_game.queue.slots[24].parameter=input[92];
    arcade_game.queue.slots[25].command=input[93];
    arcade_game.queue.slots[25].parameter=input[94];
    arcade_game.queue.slots[26].command=input[95];
    arcade_game.queue.slots[26].parameter=input[96];
    arcade_game.queue.slots[27].command=input[97];
    arcade_game.queue.slots[27].parameter=input[98];
    arcade_game.queue.slots[28].command=input[99];
    arcade_game.queue.slots[28].parameter=input[100];
    arcade_game.queue.slots[29].command=input[101];
    arcade_game.queue.slots[29].parameter=input[102];
    arcade_game.queue.slots[30].command=input[103];
    arcade_game.queue.slots[30].parameter=input[104];
    arcade_game.queue.slots[31].command=input[105];
    arcade_game.queue.slots[31].parameter=input[106];
    arcade_game.queue.write_index=input[107];
    arcade_game.queue.read_index=input[108];
    arcade_game.timers[0].countdown=input[109];
    arcade_game.timers[0].command=input[110];
    arcade_game.timers[0].parameter=input[111];
    arcade_game.timers[1].countdown=input[112];
    arcade_game.timers[1].command=input[113];
    arcade_game.timers[1].parameter=input[114];
    arcade_game.timers[2].countdown=input[115];
    arcade_game.timers[2].command=input[116];
    arcade_game.timers[2].parameter=input[117];
    arcade_game.timers[3].countdown=input[118];
    arcade_game.timers[3].command=input[119];
    arcade_game.timers[3].parameter=input[120];
    arcade_game.timers[4].countdown=input[121];
    arcade_game.timers[4].command=input[122];
    arcade_game.timers[4].parameter=input[123];
    arcade_game.timers[5].countdown=input[124];
    arcade_game.timers[5].command=input[125];
    arcade_game.timers[5].parameter=input[126];
    arcade_game.timers[6].countdown=input[127];
    arcade_game.timers[6].command=input[128];
    arcade_game.timers[6].parameter=input[129];
    arcade_game.timers[7].countdown=input[130];
    arcade_game.timers[7].command=input[131];
    arcade_game.timers[7].parameter=input[132];
    arcade_game.timers[8].countdown=input[133];
    arcade_game.timers[8].command=input[134];
    arcade_game.timers[8].parameter=input[135];
    arcade_game.timers[9].countdown=input[136];
    arcade_game.timers[9].command=input[137];
    arcade_game.timers[9].parameter=input[138];
    arcade_game.timers[10].countdown=input[139];
    arcade_game.timers[10].command=input[140];
    arcade_game.timers[10].parameter=input[141];
    arcade_game.timers[11].countdown=input[142];
    arcade_game.timers[11].command=input[143];
    arcade_game.timers[11].parameter=input[144];
    arcade_game.timers[12].countdown=input[145];
    arcade_game.timers[12].command=input[146];
    arcade_game.timers[12].parameter=input[147];
    arcade_game.timers[13].countdown=input[148];
    arcade_game.timers[13].command=input[149];
    arcade_game.timers[13].parameter=input[150];
    arcade_game.timers[14].countdown=input[151];
    arcade_game.timers[14].command=input[152];
    arcade_game.timers[14].parameter=input[153];
    arcade_game.timers[15].countdown=input[154];
    arcade_game.timers[15].command=input[155];
    arcade_game.timers[15].parameter=input[156];
    tile=input[157];
    switch(arcade_interaction_test_input[0]) {
    case 0: arcade_player_interact(&tile); break;
    case 1: arcade_release_dot(); break;
    case 2: arcade_energize(); break;
    case 3: arcade_fruit_clear(); break;
    }
    output[0]=arcade_game.player_pixel.row;
    output[1]=arcade_game.player_pixel.column;
    output[2]=arcade_game.player_pixel_tile.row;
    output[3]=arcade_game.player_pixel_tile.column;
    output[4]=arcade_game.fruit_pixel.row;
    output[5]=arcade_game.fruit_pixel.column;
    output[6]=arcade_game.fruit_points;
    output[7]=arcade_game.player_pause;
    output[8]=arcade_game.dots_eaten;
    output[9]=arcade_game.release_mode;
    output[10]=arcade_game.global_dots;
    output[11]=arcade_game.ghost_state[1];
    output[12]=arcade_game.ghost_state[2];
    output[13]=arcade_game.ghost_state[3];
    output[14]=arcade_game.release_dots[0];
    output[15]=arcade_game.release_dots[1];
    output[16]=arcade_game.release_dots[2];
    native_write16(&output[17],arcade_game.frightened_duration);
    native_write16(&output[19],arcade_game.frightened_remaining);
    output[21]=arcade_game.frightened;
    output[22]=arcade_game.ghost_frightened[0];
    output[23]=arcade_game.ghost_frightened[1];
    output[24]=arcade_game.ghost_frightened[2];
    output[25]=arcade_game.ghost_frightened[3];
    output[26]=arcade_game.reverse_pending[0];
    output[27]=arcade_game.reverse_pending[1];
    output[28]=arcade_game.reverse_pending[2];
    output[29]=arcade_game.reverse_pending[3];
    output[30]=arcade_game.reverse_pending[4];
    output[31]=arcade_game.frightened_phase;
    output[32]=arcade_game.combo;
    output[33]=arcade_game.sprites[0].image;
    output[34]=arcade_game.sprites[1].image;
    output[35]=arcade_game.sprites[2].image;
    output[36]=arcade_game.sprites[3].image;
    output[37]=arcade_game.sprites[0].color;
    output[38]=arcade_game.sprites[1].color;
    output[39]=arcade_game.sprites[2].color;
    output[40]=arcade_game.sprites[3].color;
    output[41]=arcade_game.sound_effects;
    output[42]=arcade_game.sound_frightened;
    output[43]=arcade_game.queue.slots[0].command;
    output[44]=arcade_game.queue.slots[0].parameter;
    output[45]=arcade_game.queue.slots[1].command;
    output[46]=arcade_game.queue.slots[1].parameter;
    output[47]=arcade_game.queue.slots[2].command;
    output[48]=arcade_game.queue.slots[2].parameter;
    output[49]=arcade_game.queue.slots[3].command;
    output[50]=arcade_game.queue.slots[3].parameter;
    output[51]=arcade_game.queue.slots[4].command;
    output[52]=arcade_game.queue.slots[4].parameter;
    output[53]=arcade_game.queue.slots[5].command;
    output[54]=arcade_game.queue.slots[5].parameter;
    output[55]=arcade_game.queue.slots[6].command;
    output[56]=arcade_game.queue.slots[6].parameter;
    output[57]=arcade_game.queue.slots[7].command;
    output[58]=arcade_game.queue.slots[7].parameter;
    output[59]=arcade_game.queue.slots[8].command;
    output[60]=arcade_game.queue.slots[8].parameter;
    output[61]=arcade_game.queue.slots[9].command;
    output[62]=arcade_game.queue.slots[9].parameter;
    output[63]=arcade_game.queue.slots[10].command;
    output[64]=arcade_game.queue.slots[10].parameter;
    output[65]=arcade_game.queue.slots[11].command;
    output[66]=arcade_game.queue.slots[11].parameter;
    output[67]=arcade_game.queue.slots[12].command;
    output[68]=arcade_game.queue.slots[12].parameter;
    output[69]=arcade_game.queue.slots[13].command;
    output[70]=arcade_game.queue.slots[13].parameter;
    output[71]=arcade_game.queue.slots[14].command;
    output[72]=arcade_game.queue.slots[14].parameter;
    output[73]=arcade_game.queue.slots[15].command;
    output[74]=arcade_game.queue.slots[15].parameter;
    output[75]=arcade_game.queue.slots[16].command;
    output[76]=arcade_game.queue.slots[16].parameter;
    output[77]=arcade_game.queue.slots[17].command;
    output[78]=arcade_game.queue.slots[17].parameter;
    output[79]=arcade_game.queue.slots[18].command;
    output[80]=arcade_game.queue.slots[18].parameter;
    output[81]=arcade_game.queue.slots[19].command;
    output[82]=arcade_game.queue.slots[19].parameter;
    output[83]=arcade_game.queue.slots[20].command;
    output[84]=arcade_game.queue.slots[20].parameter;
    output[85]=arcade_game.queue.slots[21].command;
    output[86]=arcade_game.queue.slots[21].parameter;
    output[87]=arcade_game.queue.slots[22].command;
    output[88]=arcade_game.queue.slots[22].parameter;
    output[89]=arcade_game.queue.slots[23].command;
    output[90]=arcade_game.queue.slots[23].parameter;
    output[91]=arcade_game.queue.slots[24].command;
    output[92]=arcade_game.queue.slots[24].parameter;
    output[93]=arcade_game.queue.slots[25].command;
    output[94]=arcade_game.queue.slots[25].parameter;
    output[95]=arcade_game.queue.slots[26].command;
    output[96]=arcade_game.queue.slots[26].parameter;
    output[97]=arcade_game.queue.slots[27].command;
    output[98]=arcade_game.queue.slots[27].parameter;
    output[99]=arcade_game.queue.slots[28].command;
    output[100]=arcade_game.queue.slots[28].parameter;
    output[101]=arcade_game.queue.slots[29].command;
    output[102]=arcade_game.queue.slots[29].parameter;
    output[103]=arcade_game.queue.slots[30].command;
    output[104]=arcade_game.queue.slots[30].parameter;
    output[105]=arcade_game.queue.slots[31].command;
    output[106]=arcade_game.queue.slots[31].parameter;
    output[107]=arcade_game.queue.write_index;
    output[108]=arcade_game.queue.read_index;
    output[109]=arcade_game.timers[0].countdown;
    output[110]=arcade_game.timers[0].command;
    output[111]=arcade_game.timers[0].parameter;
    output[112]=arcade_game.timers[1].countdown;
    output[113]=arcade_game.timers[1].command;
    output[114]=arcade_game.timers[1].parameter;
    output[115]=arcade_game.timers[2].countdown;
    output[116]=arcade_game.timers[2].command;
    output[117]=arcade_game.timers[2].parameter;
    output[118]=arcade_game.timers[3].countdown;
    output[119]=arcade_game.timers[3].command;
    output[120]=arcade_game.timers[3].parameter;
    output[121]=arcade_game.timers[4].countdown;
    output[122]=arcade_game.timers[4].command;
    output[123]=arcade_game.timers[4].parameter;
    output[124]=arcade_game.timers[5].countdown;
    output[125]=arcade_game.timers[5].command;
    output[126]=arcade_game.timers[5].parameter;
    output[127]=arcade_game.timers[6].countdown;
    output[128]=arcade_game.timers[6].command;
    output[129]=arcade_game.timers[6].parameter;
    output[130]=arcade_game.timers[7].countdown;
    output[131]=arcade_game.timers[7].command;
    output[132]=arcade_game.timers[7].parameter;
    output[133]=arcade_game.timers[8].countdown;
    output[134]=arcade_game.timers[8].command;
    output[135]=arcade_game.timers[8].parameter;
    output[136]=arcade_game.timers[9].countdown;
    output[137]=arcade_game.timers[9].command;
    output[138]=arcade_game.timers[9].parameter;
    output[139]=arcade_game.timers[10].countdown;
    output[140]=arcade_game.timers[10].command;
    output[141]=arcade_game.timers[10].parameter;
    output[142]=arcade_game.timers[11].countdown;
    output[143]=arcade_game.timers[11].command;
    output[144]=arcade_game.timers[11].parameter;
    output[145]=arcade_game.timers[12].countdown;
    output[146]=arcade_game.timers[12].command;
    output[147]=arcade_game.timers[12].parameter;
    output[148]=arcade_game.timers[13].countdown;
    output[149]=arcade_game.timers[13].command;
    output[150]=arcade_game.timers[13].parameter;
    output[151]=arcade_game.timers[14].countdown;
    output[152]=arcade_game.timers[14].command;
    output[153]=arcade_game.timers[14].parameter;
    output[154]=arcade_game.timers[15].countdown;
    output[155]=arcade_game.timers[15].command;
    output[156]=arcade_game.timers[15].parameter;
    output[157]=tile;

}
"#;

// Tile writes are ordered adapter events, not a framebuffer. Explicit
// address-low/address-high/value triples exclude host struct padding and keep
// the original instruction order visible to both host and native comparisons.
const SCORING_WRAPPER: &str = r#"
uint8_t arcade_scoring_test_input[121];
uint8_t arcade_scoring_test_output[117];
void arcade_scoring_test_run(void) {
    const uint8_t *input=&arcade_scoring_test_input[7];
    uint8_t *output=arcade_scoring_test_output;
    uint8_t op=arcade_scoring_test_input[0],status=0;
    uint16_t lookup=0;
    arcade_game.scores[0].digits[0]=input[0];
    arcade_game.scores[0].digits[1]=input[1];
    arcade_game.scores[0].digits[2]=input[2];
    arcade_game.scores[1].digits[0]=input[3];
    arcade_game.scores[1].digits[1]=input[4];
    arcade_game.scores[1].digits[2]=input[5];
    arcade_game.scores[0].extra_life=input[6];
    arcade_game.scores[1].extra_life=input[7];
    arcade_game.high_score[0]=input[8];
    arcade_game.high_score[1]=input[9];
    arcade_game.high_score[2]=input[10];
    arcade_game.current_player=input[11];
    arcade_game.game_mode=input[12];
    arcade_game.bonus_threshold=input[13];
    arcade_game.lives=input[14];
    arcade_game.displayed_lives=input[15];
    arcade_game.sound_extra_life=input[16];
    native_video_count=input[17];
    native_video_address[0]=native_read16(&input[18]);
    native_video_value[0]=input[20];
    native_video_address[1]=native_read16(&input[21]);
    native_video_value[1]=input[23];
    native_video_address[2]=native_read16(&input[24]);
    native_video_value[2]=input[26];
    native_video_address[3]=native_read16(&input[27]);
    native_video_value[3]=input[29];
    native_video_address[4]=native_read16(&input[30]);
    native_video_value[4]=input[32];
    native_video_address[5]=native_read16(&input[33]);
    native_video_value[5]=input[35];
    native_video_address[6]=native_read16(&input[36]);
    native_video_value[6]=input[38];
    native_video_address[7]=native_read16(&input[39]);
    native_video_value[7]=input[41];
    native_video_address[8]=native_read16(&input[42]);
    native_video_value[8]=input[44];
    native_video_address[9]=native_read16(&input[45]);
    native_video_value[9]=input[47];
    native_video_address[10]=native_read16(&input[48]);
    native_video_value[10]=input[50];
    native_video_address[11]=native_read16(&input[51]);
    native_video_value[11]=input[53];
    native_video_address[12]=native_read16(&input[54]);
    native_video_value[12]=input[56];
    native_video_address[13]=native_read16(&input[57]);
    native_video_value[13]=input[59];
    native_video_address[14]=native_read16(&input[60]);
    native_video_value[14]=input[62];
    native_video_address[15]=native_read16(&input[63]);
    native_video_value[15]=input[65];
    native_video_address[16]=native_read16(&input[66]);
    native_video_value[16]=input[68];
    native_video_address[17]=native_read16(&input[69]);
    native_video_value[17]=input[71];
    native_video_address[18]=native_read16(&input[72]);
    native_video_value[18]=input[74];
    native_video_address[19]=native_read16(&input[75]);
    native_video_value[19]=input[77];
    native_video_address[20]=native_read16(&input[78]);
    native_video_value[20]=input[80];
    native_video_address[21]=native_read16(&input[81]);
    native_video_value[21]=input[83];
    native_video_address[22]=native_read16(&input[84]);
    native_video_value[22]=input[86];
    native_video_address[23]=native_read16(&input[87]);
    native_video_value[23]=input[89];
    native_video_address[24]=native_read16(&input[90]);
    native_video_value[24]=input[92];
    native_video_address[25]=native_read16(&input[93]);
    native_video_value[25]=input[95];
    native_video_address[26]=native_read16(&input[96]);
    native_video_value[26]=input[98];
    native_video_address[27]=native_read16(&input[99]);
    native_video_value[27]=input[101];
    native_video_address[28]=native_read16(&input[102]);
    native_video_value[28]=input[104];
    native_video_address[29]=native_read16(&input[105]);
    native_video_value[29]=input[107];
    native_video_address[30]=native_read16(&input[108]);
    native_video_value[30]=input[110];
    native_video_address[31]=native_read16(&input[111]);
    native_video_value[31]=input[113];
    if(op!=4u) native_video_count=0u;
    switch(op) {
    case 0: status=arcade_score(arcade_scoring_test_input[1]); break;
    case 1: arcade_score_award(native_read16(&arcade_scoring_test_input[2])); break;
    case 2: arcade_draw_score(0u,native_read16(&arcade_scoring_test_input[4])); break;
    case 3: arcade_draw_lives(arcade_scoring_test_input[6]); break;
    case 4: lookup=arcade_score_lookup_address(arcade_scoring_test_input[1]); break;
    }
    output[0]=arcade_game.scores[0].digits[0];
    output[1]=arcade_game.scores[0].digits[1];
    output[2]=arcade_game.scores[0].digits[2];
    output[3]=arcade_game.scores[1].digits[0];
    output[4]=arcade_game.scores[1].digits[1];
    output[5]=arcade_game.scores[1].digits[2];
    output[6]=arcade_game.scores[0].extra_life;
    output[7]=arcade_game.scores[1].extra_life;
    output[8]=arcade_game.high_score[0];
    output[9]=arcade_game.high_score[1];
    output[10]=arcade_game.high_score[2];
    output[11]=arcade_game.current_player;
    output[12]=arcade_game.game_mode;
    output[13]=arcade_game.bonus_threshold;
    output[14]=arcade_game.lives;
    output[15]=arcade_game.displayed_lives;
    output[16]=arcade_game.sound_extra_life;
    output[17]=native_video_count;
    native_write16(&output[18],native_video_address[0]);
    output[20]=native_video_value[0];
    native_write16(&output[21],native_video_address[1]);
    output[23]=native_video_value[1];
    native_write16(&output[24],native_video_address[2]);
    output[26]=native_video_value[2];
    native_write16(&output[27],native_video_address[3]);
    output[29]=native_video_value[3];
    native_write16(&output[30],native_video_address[4]);
    output[32]=native_video_value[4];
    native_write16(&output[33],native_video_address[5]);
    output[35]=native_video_value[5];
    native_write16(&output[36],native_video_address[6]);
    output[38]=native_video_value[6];
    native_write16(&output[39],native_video_address[7]);
    output[41]=native_video_value[7];
    native_write16(&output[42],native_video_address[8]);
    output[44]=native_video_value[8];
    native_write16(&output[45],native_video_address[9]);
    output[47]=native_video_value[9];
    native_write16(&output[48],native_video_address[10]);
    output[50]=native_video_value[10];
    native_write16(&output[51],native_video_address[11]);
    output[53]=native_video_value[11];
    native_write16(&output[54],native_video_address[12]);
    output[56]=native_video_value[12];
    native_write16(&output[57],native_video_address[13]);
    output[59]=native_video_value[13];
    native_write16(&output[60],native_video_address[14]);
    output[62]=native_video_value[14];
    native_write16(&output[63],native_video_address[15]);
    output[65]=native_video_value[15];
    native_write16(&output[66],native_video_address[16]);
    output[68]=native_video_value[16];
    native_write16(&output[69],native_video_address[17]);
    output[71]=native_video_value[17];
    native_write16(&output[72],native_video_address[18]);
    output[74]=native_video_value[18];
    native_write16(&output[75],native_video_address[19]);
    output[77]=native_video_value[19];
    native_write16(&output[78],native_video_address[20]);
    output[80]=native_video_value[20];
    native_write16(&output[81],native_video_address[21]);
    output[83]=native_video_value[21];
    native_write16(&output[84],native_video_address[22]);
    output[86]=native_video_value[22];
    native_write16(&output[87],native_video_address[23]);
    output[89]=native_video_value[23];
    native_write16(&output[90],native_video_address[24]);
    output[92]=native_video_value[24];
    native_write16(&output[93],native_video_address[25]);
    output[95]=native_video_value[25];
    native_write16(&output[96],native_video_address[26]);
    output[98]=native_video_value[26];
    native_write16(&output[99],native_video_address[27]);
    output[101]=native_video_value[27];
    native_write16(&output[102],native_video_address[28]);
    output[104]=native_video_value[28];
    native_write16(&output[105],native_video_address[29]);
    output[107]=native_video_value[29];
    native_write16(&output[108],native_video_address[30]);
    output[110]=native_video_value[30];
    native_write16(&output[111],native_video_address[31]);
    output[113]=native_video_value[31];
    output[114]=status;
    native_write16(&output[115],lookup);

}
"#;

// This independent serializer uses the same existing motion fields consumed
// by movement, followed by the lifecycle fields. No C struct padding or ROM
// address layout enters the wire format. The original-Z80 oracle supplies
// the phase threshold AFTER its elapsed-word increment, including aliases.
const LIFECYCLE_WRAPPER: &str = r#"
uint8_t arcade_lifecycle_test_input[147];
uint8_t arcade_lifecycle_test_output[145];
void arcade_lifecycle_test_run(void) {
    const uint8_t *input=&arcade_lifecycle_test_input[4];
    uint8_t *output=arcade_lifecycle_test_output;
    uint16_t address=0,sample=native_read16(&arcade_lifecycle_test_input[2]);
    arcade_game.ghost_pixel[0].row=input[0];
    arcade_game.ghost_pixel[0].column=input[1];
    arcade_game.ghost_tile[0].row=input[2];
    arcade_game.ghost_tile[0].column=input[3];
    arcade_game.ghost_pixel_tile[0].row=input[4];
    arcade_game.ghost_pixel_tile[0].column=input[5];
    arcade_game.ghost_step[0].row=input[6];
    arcade_game.ghost_step[0].column=input[7];
    arcade_game.ghost_next_step[0].row=input[8];
    arcade_game.ghost_next_step[0].column=input[9];
    arcade_game.ghost_direction[0]=input[10];
    arcade_game.ghost_next_direction[0]=input[11];
    arcade_game.ghost_state[0]=input[12];
    arcade_game.ghost_inactive[0]=input[13];
    arcade_game.ghost_frightened[0]=input[14];
    arcade_game.reverse_pending[0]=input[15];
    arcade_game.ghost_tunnel[0]=input[16];
    arcade_game.ghost_patterns[0].normal=native_read32(&input[17]);
    arcade_game.ghost_patterns[0].frightened=native_read32(&input[21]);
    arcade_game.ghost_patterns[0].tunnel=native_read32(&input[25]);
    arcade_game.ghost_pixel[1].row=input[29];
    arcade_game.ghost_pixel[1].column=input[30];
    arcade_game.ghost_tile[1].row=input[31];
    arcade_game.ghost_tile[1].column=input[32];
    arcade_game.ghost_pixel_tile[1].row=input[33];
    arcade_game.ghost_pixel_tile[1].column=input[34];
    arcade_game.ghost_step[1].row=input[35];
    arcade_game.ghost_step[1].column=input[36];
    arcade_game.ghost_next_step[1].row=input[37];
    arcade_game.ghost_next_step[1].column=input[38];
    arcade_game.ghost_direction[1]=input[39];
    arcade_game.ghost_next_direction[1]=input[40];
    arcade_game.ghost_state[1]=input[41];
    arcade_game.ghost_inactive[1]=input[42];
    arcade_game.ghost_frightened[1]=input[43];
    arcade_game.reverse_pending[1]=input[44];
    arcade_game.ghost_tunnel[1]=input[45];
    arcade_game.ghost_patterns[1].normal=native_read32(&input[46]);
    arcade_game.ghost_patterns[1].frightened=native_read32(&input[50]);
    arcade_game.ghost_patterns[1].tunnel=native_read32(&input[54]);
    arcade_game.ghost_pixel[2].row=input[58];
    arcade_game.ghost_pixel[2].column=input[59];
    arcade_game.ghost_tile[2].row=input[60];
    arcade_game.ghost_tile[2].column=input[61];
    arcade_game.ghost_pixel_tile[2].row=input[62];
    arcade_game.ghost_pixel_tile[2].column=input[63];
    arcade_game.ghost_step[2].row=input[64];
    arcade_game.ghost_step[2].column=input[65];
    arcade_game.ghost_next_step[2].row=input[66];
    arcade_game.ghost_next_step[2].column=input[67];
    arcade_game.ghost_direction[2]=input[68];
    arcade_game.ghost_next_direction[2]=input[69];
    arcade_game.ghost_state[2]=input[70];
    arcade_game.ghost_inactive[2]=input[71];
    arcade_game.ghost_frightened[2]=input[72];
    arcade_game.reverse_pending[2]=input[73];
    arcade_game.ghost_tunnel[2]=input[74];
    arcade_game.ghost_patterns[2].normal=native_read32(&input[75]);
    arcade_game.ghost_patterns[2].frightened=native_read32(&input[79]);
    arcade_game.ghost_patterns[2].tunnel=native_read32(&input[83]);
    arcade_game.ghost_pixel[3].row=input[87];
    arcade_game.ghost_pixel[3].column=input[88];
    arcade_game.ghost_tile[3].row=input[89];
    arcade_game.ghost_tile[3].column=input[90];
    arcade_game.ghost_pixel_tile[3].row=input[91];
    arcade_game.ghost_pixel_tile[3].column=input[92];
    arcade_game.ghost_step[3].row=input[93];
    arcade_game.ghost_step[3].column=input[94];
    arcade_game.ghost_next_step[3].row=input[95];
    arcade_game.ghost_next_step[3].column=input[96];
    arcade_game.ghost_direction[3]=input[97];
    arcade_game.ghost_next_direction[3]=input[98];
    arcade_game.ghost_state[3]=input[99];
    arcade_game.ghost_inactive[3]=input[100];
    arcade_game.ghost_frightened[3]=input[101];
    arcade_game.reverse_pending[3]=input[102];
    arcade_game.ghost_tunnel[3]=input[103];
    arcade_game.ghost_patterns[3].normal=native_read32(&input[104]);
    arcade_game.ghost_patterns[3].frightened=native_read32(&input[108]);
    arcade_game.ghost_patterns[3].tunnel=native_read32(&input[112]);
    arcade_game.selected=input[116];
    arcade_game.house_pattern=input[117];
    arcade_game.game_substate=input[118];
    arcade_game.dots_eaten=input[119];
    arcade_game.dots_snapshot=input[120];
    arcade_game.release_mode=input[121];
    arcade_game.global_dots=input[122];
    arcade_game.release_dots[0]=input[123];
    arcade_game.release_dots[1]=input[124];
    arcade_game.release_dots[2]=input[125];
    arcade_game.release_limits[0]=input[126];
    arcade_game.release_limits[1]=input[127];
    arcade_game.release_limits[2]=input[128];
    arcade_game.starvation_elapsed=native_read16(&input[129]);
    arcade_game.starvation_limit=native_read16(&input[131]);
    arcade_game.frightened=input[133];
    arcade_game.frightened_remaining=native_read16(&input[134]);
    arcade_game.frightened_phase=input[136];
    arcade_game.combo=input[137];
    arcade_game.sprites[4].color=input[138];
    arcade_game.sound_frightened=input[139];
    arcade_game.scatter_phase=input[140];
    arcade_game.scatter_elapsed=native_read16(&input[141]);
    switch(arcade_lifecycle_test_input[0]) {
    case 0:
        if(arcade_lifecycle_test_input[1]==1u) arcade_release_pinky();
        else if(arcade_lifecycle_test_input[1]==2u) arcade_release_inky();
        else arcade_release_clyde();
        break;
    case 1: arcade_starvation_tick(); break;
    case 2: arcade_house_step(); break;
    case 3: arcade_frightened_tick(); break;
    case 4: address=arcade_phase_begin(); break;
    case 5: arcade_phase_finish(sample); break;
    case 6: address=arcade_phase_begin(); if(address!=0u) arcade_phase_finish(sample); break;
    }
    output[0]=arcade_game.ghost_pixel[0].row;
    output[1]=arcade_game.ghost_pixel[0].column;
    output[2]=arcade_game.ghost_tile[0].row;
    output[3]=arcade_game.ghost_tile[0].column;
    output[4]=arcade_game.ghost_pixel_tile[0].row;
    output[5]=arcade_game.ghost_pixel_tile[0].column;
    output[6]=arcade_game.ghost_step[0].row;
    output[7]=arcade_game.ghost_step[0].column;
    output[8]=arcade_game.ghost_next_step[0].row;
    output[9]=arcade_game.ghost_next_step[0].column;
    output[10]=arcade_game.ghost_direction[0];
    output[11]=arcade_game.ghost_next_direction[0];
    output[12]=arcade_game.ghost_state[0];
    output[13]=arcade_game.ghost_inactive[0];
    output[14]=arcade_game.ghost_frightened[0];
    output[15]=arcade_game.reverse_pending[0];
    output[16]=arcade_game.ghost_tunnel[0];
    native_write32(&output[17],arcade_game.ghost_patterns[0].normal);
    native_write32(&output[21],arcade_game.ghost_patterns[0].frightened);
    native_write32(&output[25],arcade_game.ghost_patterns[0].tunnel);
    output[29]=arcade_game.ghost_pixel[1].row;
    output[30]=arcade_game.ghost_pixel[1].column;
    output[31]=arcade_game.ghost_tile[1].row;
    output[32]=arcade_game.ghost_tile[1].column;
    output[33]=arcade_game.ghost_pixel_tile[1].row;
    output[34]=arcade_game.ghost_pixel_tile[1].column;
    output[35]=arcade_game.ghost_step[1].row;
    output[36]=arcade_game.ghost_step[1].column;
    output[37]=arcade_game.ghost_next_step[1].row;
    output[38]=arcade_game.ghost_next_step[1].column;
    output[39]=arcade_game.ghost_direction[1];
    output[40]=arcade_game.ghost_next_direction[1];
    output[41]=arcade_game.ghost_state[1];
    output[42]=arcade_game.ghost_inactive[1];
    output[43]=arcade_game.ghost_frightened[1];
    output[44]=arcade_game.reverse_pending[1];
    output[45]=arcade_game.ghost_tunnel[1];
    native_write32(&output[46],arcade_game.ghost_patterns[1].normal);
    native_write32(&output[50],arcade_game.ghost_patterns[1].frightened);
    native_write32(&output[54],arcade_game.ghost_patterns[1].tunnel);
    output[58]=arcade_game.ghost_pixel[2].row;
    output[59]=arcade_game.ghost_pixel[2].column;
    output[60]=arcade_game.ghost_tile[2].row;
    output[61]=arcade_game.ghost_tile[2].column;
    output[62]=arcade_game.ghost_pixel_tile[2].row;
    output[63]=arcade_game.ghost_pixel_tile[2].column;
    output[64]=arcade_game.ghost_step[2].row;
    output[65]=arcade_game.ghost_step[2].column;
    output[66]=arcade_game.ghost_next_step[2].row;
    output[67]=arcade_game.ghost_next_step[2].column;
    output[68]=arcade_game.ghost_direction[2];
    output[69]=arcade_game.ghost_next_direction[2];
    output[70]=arcade_game.ghost_state[2];
    output[71]=arcade_game.ghost_inactive[2];
    output[72]=arcade_game.ghost_frightened[2];
    output[73]=arcade_game.reverse_pending[2];
    output[74]=arcade_game.ghost_tunnel[2];
    native_write32(&output[75],arcade_game.ghost_patterns[2].normal);
    native_write32(&output[79],arcade_game.ghost_patterns[2].frightened);
    native_write32(&output[83],arcade_game.ghost_patterns[2].tunnel);
    output[87]=arcade_game.ghost_pixel[3].row;
    output[88]=arcade_game.ghost_pixel[3].column;
    output[89]=arcade_game.ghost_tile[3].row;
    output[90]=arcade_game.ghost_tile[3].column;
    output[91]=arcade_game.ghost_pixel_tile[3].row;
    output[92]=arcade_game.ghost_pixel_tile[3].column;
    output[93]=arcade_game.ghost_step[3].row;
    output[94]=arcade_game.ghost_step[3].column;
    output[95]=arcade_game.ghost_next_step[3].row;
    output[96]=arcade_game.ghost_next_step[3].column;
    output[97]=arcade_game.ghost_direction[3];
    output[98]=arcade_game.ghost_next_direction[3];
    output[99]=arcade_game.ghost_state[3];
    output[100]=arcade_game.ghost_inactive[3];
    output[101]=arcade_game.ghost_frightened[3];
    output[102]=arcade_game.reverse_pending[3];
    output[103]=arcade_game.ghost_tunnel[3];
    native_write32(&output[104],arcade_game.ghost_patterns[3].normal);
    native_write32(&output[108],arcade_game.ghost_patterns[3].frightened);
    native_write32(&output[112],arcade_game.ghost_patterns[3].tunnel);
    output[116]=arcade_game.selected;
    output[117]=arcade_game.house_pattern;
    output[118]=arcade_game.game_substate;
    output[119]=arcade_game.dots_eaten;
    output[120]=arcade_game.dots_snapshot;
    output[121]=arcade_game.release_mode;
    output[122]=arcade_game.global_dots;
    output[123]=arcade_game.release_dots[0];
    output[124]=arcade_game.release_dots[1];
    output[125]=arcade_game.release_dots[2];
    output[126]=arcade_game.release_limits[0];
    output[127]=arcade_game.release_limits[1];
    output[128]=arcade_game.release_limits[2];
    native_write16(&output[129],arcade_game.starvation_elapsed);
    native_write16(&output[131],arcade_game.starvation_limit);
    output[133]=arcade_game.frightened;
    native_write16(&output[134],arcade_game.frightened_remaining);
    output[136]=arcade_game.frightened_phase;
    output[137]=arcade_game.combo;
    output[138]=arcade_game.sprites[4].color;
    output[139]=arcade_game.sound_frightened;
    output[140]=arcade_game.scatter_phase;
    native_write16(&output[141],arcade_game.scatter_elapsed);
    native_write16(&output[143],address);

}
"#;

// Independent explicit startup serializer: 211 state bytes, never host padding.
const STARTUP_WRAPPER: &str = r#"
uint8_t arcade_startup_test_input[214];
uint8_t arcade_startup_test_output[214];
void arcade_startup_test_run(void) {
    const uint8_t *input=&arcade_startup_test_input[3];
    uint8_t *output=arcade_startup_test_output;
    uint8_t status=0;
    uint16_t address=0;
    arcade_game.ghost_pixel[0].row=input[0];
    arcade_game.ghost_pixel[0].column=input[1];
    arcade_game.ghost_tile[0].row=input[2];
    arcade_game.ghost_tile[0].column=input[3];
    arcade_game.ghost_pixel_tile[0].row=input[4];
    arcade_game.ghost_pixel_tile[0].column=input[5];
    arcade_game.ghost_step[0].row=input[6];
    arcade_game.ghost_step[0].column=input[7];
    arcade_game.ghost_next_step[0].row=input[8];
    arcade_game.ghost_next_step[0].column=input[9];
    arcade_game.ghost_direction[0]=input[10];
    arcade_game.ghost_next_direction[0]=input[11];
    arcade_game.ghost_state[0]=input[12];
    arcade_game.ghost_inactive[0]=input[13];
    arcade_game.ghost_frightened[0]=input[14];
    arcade_game.reverse_pending[0]=input[15];
    arcade_game.ghost_tunnel[0]=input[16];
    arcade_game.ghost_patterns[0].normal=native_read32(&input[17]);
    arcade_game.ghost_patterns[0].frightened=native_read32(&input[21]);
    arcade_game.ghost_patterns[0].tunnel=native_read32(&input[25]);
    arcade_game.ghost_pixel[1].row=input[29];
    arcade_game.ghost_pixel[1].column=input[30];
    arcade_game.ghost_tile[1].row=input[31];
    arcade_game.ghost_tile[1].column=input[32];
    arcade_game.ghost_pixel_tile[1].row=input[33];
    arcade_game.ghost_pixel_tile[1].column=input[34];
    arcade_game.ghost_step[1].row=input[35];
    arcade_game.ghost_step[1].column=input[36];
    arcade_game.ghost_next_step[1].row=input[37];
    arcade_game.ghost_next_step[1].column=input[38];
    arcade_game.ghost_direction[1]=input[39];
    arcade_game.ghost_next_direction[1]=input[40];
    arcade_game.ghost_state[1]=input[41];
    arcade_game.ghost_inactive[1]=input[42];
    arcade_game.ghost_frightened[1]=input[43];
    arcade_game.reverse_pending[1]=input[44];
    arcade_game.ghost_tunnel[1]=input[45];
    arcade_game.ghost_patterns[1].normal=native_read32(&input[46]);
    arcade_game.ghost_patterns[1].frightened=native_read32(&input[50]);
    arcade_game.ghost_patterns[1].tunnel=native_read32(&input[54]);
    arcade_game.ghost_pixel[2].row=input[58];
    arcade_game.ghost_pixel[2].column=input[59];
    arcade_game.ghost_tile[2].row=input[60];
    arcade_game.ghost_tile[2].column=input[61];
    arcade_game.ghost_pixel_tile[2].row=input[62];
    arcade_game.ghost_pixel_tile[2].column=input[63];
    arcade_game.ghost_step[2].row=input[64];
    arcade_game.ghost_step[2].column=input[65];
    arcade_game.ghost_next_step[2].row=input[66];
    arcade_game.ghost_next_step[2].column=input[67];
    arcade_game.ghost_direction[2]=input[68];
    arcade_game.ghost_next_direction[2]=input[69];
    arcade_game.ghost_state[2]=input[70];
    arcade_game.ghost_inactive[2]=input[71];
    arcade_game.ghost_frightened[2]=input[72];
    arcade_game.reverse_pending[2]=input[73];
    arcade_game.ghost_tunnel[2]=input[74];
    arcade_game.ghost_patterns[2].normal=native_read32(&input[75]);
    arcade_game.ghost_patterns[2].frightened=native_read32(&input[79]);
    arcade_game.ghost_patterns[2].tunnel=native_read32(&input[83]);
    arcade_game.ghost_pixel[3].row=input[87];
    arcade_game.ghost_pixel[3].column=input[88];
    arcade_game.ghost_tile[3].row=input[89];
    arcade_game.ghost_tile[3].column=input[90];
    arcade_game.ghost_pixel_tile[3].row=input[91];
    arcade_game.ghost_pixel_tile[3].column=input[92];
    arcade_game.ghost_step[3].row=input[93];
    arcade_game.ghost_step[3].column=input[94];
    arcade_game.ghost_next_step[3].row=input[95];
    arcade_game.ghost_next_step[3].column=input[96];
    arcade_game.ghost_direction[3]=input[97];
    arcade_game.ghost_next_direction[3]=input[98];
    arcade_game.ghost_state[3]=input[99];
    arcade_game.ghost_inactive[3]=input[100];
    arcade_game.ghost_frightened[3]=input[101];
    arcade_game.reverse_pending[3]=input[102];
    arcade_game.ghost_tunnel[3]=input[103];
    arcade_game.ghost_patterns[3].normal=native_read32(&input[104]);
    arcade_game.ghost_patterns[3].frightened=native_read32(&input[108]);
    arcade_game.ghost_patterns[3].tunnel=native_read32(&input[112]);
    arcade_game.player_pixel.row=input[116];
    arcade_game.player_pixel.column=input[117];
    arcade_game.player_tile.row=input[118];
    arcade_game.player_tile.column=input[119];
    arcade_game.player_pixel_tile.row=input[120];
    arcade_game.player_pixel_tile.column=input[121];
    arcade_game.player_step.row=input[122];
    arcade_game.player_step.column=input[123];
    arcade_game.player_next_step.row=input[124];
    arcade_game.player_next_step.column=input[125];
    arcade_game.player_direction=input[126];
    arcade_game.player_next_direction=input[127];
    arcade_game.player_pause=input[128];
    arcade_game.dots_snapshot=input[129];
    arcade_game.suppress_interactions=input[130];
    arcade_game.player_patterns.normal=native_read32(&input[131]);
    arcade_game.player_patterns.frightened=native_read32(&input[135]);
    arcade_game.game_substate=input[139];
    arcade_game.dots_eaten=input[140];
    arcade_game.ghost_state[ARCADE_CLYDE]=input[141];
    arcade_game.elroy1=input[142];
    arcade_game.elroy2=input[143];
    arcade_game.threshold1=input[144];
    arcade_game.threshold2=input[145];
    arcade_game.player_patterns.elroy1=native_read32(&input[146]);
    arcade_game.player_patterns.elroy2=native_read32(&input[150]);
    arcade_game.selected=input[154];
    arcade_game.house_pattern=input[155];
    arcade_game.game_substate=input[156];
    arcade_game.dots_eaten=input[157];
    arcade_game.dots_snapshot=input[158];
    arcade_game.release_mode=input[159];
    arcade_game.global_dots=input[160];
    arcade_game.release_dots[0]=input[161];
    arcade_game.release_dots[1]=input[162];
    arcade_game.release_dots[2]=input[163];
    arcade_game.release_limits[0]=input[164];
    arcade_game.release_limits[1]=input[165];
    arcade_game.release_limits[2]=input[166];
    arcade_game.starvation_elapsed=native_read16(&input[167]);
    arcade_game.starvation_limit=native_read16(&input[169]);
    arcade_game.frightened=input[171];
    arcade_game.frightened_remaining=native_read16(&input[172]);
    arcade_game.frightened_phase=input[174];
    arcade_game.combo=input[175];
    arcade_game.sprites[4].color=input[176];
    arcade_game.sound_frightened=input[177];
    arcade_game.scatter_phase=input[178];
    arcade_game.scatter_elapsed=native_read16(&input[179]);
    arcade_game.sprites[0].image=input[181];
    arcade_game.sprites[1].image=input[182];
    arcade_game.sprites[2].image=input[183];
    arcade_game.sprites[3].image=input[184];
    arcade_game.sprites[4].image=input[185];
    arcade_game.sprites[5].image=input[186];
    arcade_game.sprites[0].color=input[187];
    arcade_game.sprites[1].color=input[188];
    arcade_game.sprites[2].color=input[189];
    arcade_game.sprites[3].color=input[190];
    arcade_game.sprites[5].color=input[191];
    arcade_game.fruit_pixel.row=input[192];
    arcade_game.fruit_pixel.column=input[193];
    arcade_game.difficulty_parameter=input[194];
    arcade_game.frightened_duration=native_read16(&input[195]);
    arcade_game.phase_thresholds.values[0]=native_read16(&input[197]);
    arcade_game.phase_thresholds.values[1]=native_read16(&input[199]);
    arcade_game.phase_thresholds.values[2]=native_read16(&input[201]);
    arcade_game.phase_thresholds.values[3]=native_read16(&input[203]);
    arcade_game.phase_thresholds.values[4]=native_read16(&input[205]);
    arcade_game.phase_thresholds.values[5]=native_read16(&input[207]);
    arcade_game.phase_thresholds.values[6]=native_read16(&input[209]);
    switch(arcade_startup_test_input[0]) {
    case 0: arcade_actor_init(arcade_startup_test_input[1]); break;
    case 1: arcade_house_seed(arcade_startup_test_input[1]); break;
    case 2: address=arcade_difficulty_address(arcade_startup_test_input[1],arcade_startup_test_input[2]); break;
    case 3:
        address=arcade_difficulty_address(arcade_startup_test_input[1],arcade_startup_test_input[2]);
        status=arcade_difficulty_setup(arcade_startup_test_input[1],arcade_startup_test_input[2]); break;
    }
    output[0]=arcade_game.ghost_pixel[0].row;
    output[1]=arcade_game.ghost_pixel[0].column;
    output[2]=arcade_game.ghost_tile[0].row;
    output[3]=arcade_game.ghost_tile[0].column;
    output[4]=arcade_game.ghost_pixel_tile[0].row;
    output[5]=arcade_game.ghost_pixel_tile[0].column;
    output[6]=arcade_game.ghost_step[0].row;
    output[7]=arcade_game.ghost_step[0].column;
    output[8]=arcade_game.ghost_next_step[0].row;
    output[9]=arcade_game.ghost_next_step[0].column;
    output[10]=arcade_game.ghost_direction[0];
    output[11]=arcade_game.ghost_next_direction[0];
    output[12]=arcade_game.ghost_state[0];
    output[13]=arcade_game.ghost_inactive[0];
    output[14]=arcade_game.ghost_frightened[0];
    output[15]=arcade_game.reverse_pending[0];
    output[16]=arcade_game.ghost_tunnel[0];
    native_write32(&output[17],arcade_game.ghost_patterns[0].normal);
    native_write32(&output[21],arcade_game.ghost_patterns[0].frightened);
    native_write32(&output[25],arcade_game.ghost_patterns[0].tunnel);
    output[29]=arcade_game.ghost_pixel[1].row;
    output[30]=arcade_game.ghost_pixel[1].column;
    output[31]=arcade_game.ghost_tile[1].row;
    output[32]=arcade_game.ghost_tile[1].column;
    output[33]=arcade_game.ghost_pixel_tile[1].row;
    output[34]=arcade_game.ghost_pixel_tile[1].column;
    output[35]=arcade_game.ghost_step[1].row;
    output[36]=arcade_game.ghost_step[1].column;
    output[37]=arcade_game.ghost_next_step[1].row;
    output[38]=arcade_game.ghost_next_step[1].column;
    output[39]=arcade_game.ghost_direction[1];
    output[40]=arcade_game.ghost_next_direction[1];
    output[41]=arcade_game.ghost_state[1];
    output[42]=arcade_game.ghost_inactive[1];
    output[43]=arcade_game.ghost_frightened[1];
    output[44]=arcade_game.reverse_pending[1];
    output[45]=arcade_game.ghost_tunnel[1];
    native_write32(&output[46],arcade_game.ghost_patterns[1].normal);
    native_write32(&output[50],arcade_game.ghost_patterns[1].frightened);
    native_write32(&output[54],arcade_game.ghost_patterns[1].tunnel);
    output[58]=arcade_game.ghost_pixel[2].row;
    output[59]=arcade_game.ghost_pixel[2].column;
    output[60]=arcade_game.ghost_tile[2].row;
    output[61]=arcade_game.ghost_tile[2].column;
    output[62]=arcade_game.ghost_pixel_tile[2].row;
    output[63]=arcade_game.ghost_pixel_tile[2].column;
    output[64]=arcade_game.ghost_step[2].row;
    output[65]=arcade_game.ghost_step[2].column;
    output[66]=arcade_game.ghost_next_step[2].row;
    output[67]=arcade_game.ghost_next_step[2].column;
    output[68]=arcade_game.ghost_direction[2];
    output[69]=arcade_game.ghost_next_direction[2];
    output[70]=arcade_game.ghost_state[2];
    output[71]=arcade_game.ghost_inactive[2];
    output[72]=arcade_game.ghost_frightened[2];
    output[73]=arcade_game.reverse_pending[2];
    output[74]=arcade_game.ghost_tunnel[2];
    native_write32(&output[75],arcade_game.ghost_patterns[2].normal);
    native_write32(&output[79],arcade_game.ghost_patterns[2].frightened);
    native_write32(&output[83],arcade_game.ghost_patterns[2].tunnel);
    output[87]=arcade_game.ghost_pixel[3].row;
    output[88]=arcade_game.ghost_pixel[3].column;
    output[89]=arcade_game.ghost_tile[3].row;
    output[90]=arcade_game.ghost_tile[3].column;
    output[91]=arcade_game.ghost_pixel_tile[3].row;
    output[92]=arcade_game.ghost_pixel_tile[3].column;
    output[93]=arcade_game.ghost_step[3].row;
    output[94]=arcade_game.ghost_step[3].column;
    output[95]=arcade_game.ghost_next_step[3].row;
    output[96]=arcade_game.ghost_next_step[3].column;
    output[97]=arcade_game.ghost_direction[3];
    output[98]=arcade_game.ghost_next_direction[3];
    output[99]=arcade_game.ghost_state[3];
    output[100]=arcade_game.ghost_inactive[3];
    output[101]=arcade_game.ghost_frightened[3];
    output[102]=arcade_game.reverse_pending[3];
    output[103]=arcade_game.ghost_tunnel[3];
    native_write32(&output[104],arcade_game.ghost_patterns[3].normal);
    native_write32(&output[108],arcade_game.ghost_patterns[3].frightened);
    native_write32(&output[112],arcade_game.ghost_patterns[3].tunnel);
    output[116]=arcade_game.player_pixel.row;
    output[117]=arcade_game.player_pixel.column;
    output[118]=arcade_game.player_tile.row;
    output[119]=arcade_game.player_tile.column;
    output[120]=arcade_game.player_pixel_tile.row;
    output[121]=arcade_game.player_pixel_tile.column;
    output[122]=arcade_game.player_step.row;
    output[123]=arcade_game.player_step.column;
    output[124]=arcade_game.player_next_step.row;
    output[125]=arcade_game.player_next_step.column;
    output[126]=arcade_game.player_direction;
    output[127]=arcade_game.player_next_direction;
    output[128]=arcade_game.player_pause;
    output[129]=arcade_game.dots_snapshot;
    output[130]=arcade_game.suppress_interactions;
    native_write32(&output[131],arcade_game.player_patterns.normal);
    native_write32(&output[135],arcade_game.player_patterns.frightened);
    output[139]=arcade_game.game_substate;
    output[140]=arcade_game.dots_eaten;
    output[141]=arcade_game.ghost_state[ARCADE_CLYDE];
    output[142]=arcade_game.elroy1;
    output[143]=arcade_game.elroy2;
    output[144]=arcade_game.threshold1;
    output[145]=arcade_game.threshold2;
    native_write32(&output[146],arcade_game.player_patterns.elroy1);
    native_write32(&output[150],arcade_game.player_patterns.elroy2);
    output[154]=arcade_game.selected;
    output[155]=arcade_game.house_pattern;
    output[156]=arcade_game.game_substate;
    output[157]=arcade_game.dots_eaten;
    output[158]=arcade_game.dots_snapshot;
    output[159]=arcade_game.release_mode;
    output[160]=arcade_game.global_dots;
    output[161]=arcade_game.release_dots[0];
    output[162]=arcade_game.release_dots[1];
    output[163]=arcade_game.release_dots[2];
    output[164]=arcade_game.release_limits[0];
    output[165]=arcade_game.release_limits[1];
    output[166]=arcade_game.release_limits[2];
    native_write16(&output[167],arcade_game.starvation_elapsed);
    native_write16(&output[169],arcade_game.starvation_limit);
    output[171]=arcade_game.frightened;
    native_write16(&output[172],arcade_game.frightened_remaining);
    output[174]=arcade_game.frightened_phase;
    output[175]=arcade_game.combo;
    output[176]=arcade_game.sprites[4].color;
    output[177]=arcade_game.sound_frightened;
    output[178]=arcade_game.scatter_phase;
    native_write16(&output[179],arcade_game.scatter_elapsed);
    output[181]=arcade_game.sprites[0].image;
    output[182]=arcade_game.sprites[1].image;
    output[183]=arcade_game.sprites[2].image;
    output[184]=arcade_game.sprites[3].image;
    output[185]=arcade_game.sprites[4].image;
    output[186]=arcade_game.sprites[5].image;
    output[187]=arcade_game.sprites[0].color;
    output[188]=arcade_game.sprites[1].color;
    output[189]=arcade_game.sprites[2].color;
    output[190]=arcade_game.sprites[3].color;
    output[191]=arcade_game.sprites[5].color;
    output[192]=arcade_game.fruit_pixel.row;
    output[193]=arcade_game.fruit_pixel.column;
    output[194]=arcade_game.difficulty_parameter;
    native_write16(&output[195],arcade_game.frightened_duration);
    native_write16(&output[197],arcade_game.phase_thresholds.values[0]);
    native_write16(&output[199],arcade_game.phase_thresholds.values[1]);
    native_write16(&output[201],arcade_game.phase_thresholds.values[2]);
    native_write16(&output[203],arcade_game.phase_thresholds.values[3]);
    native_write16(&output[205],arcade_game.phase_thresholds.values[4]);
    native_write16(&output[207],arcade_game.phase_thresholds.values[5]);
    native_write16(&output[209],arcade_game.phase_thresholds.values[6]);
    output[211]=status;
    native_write16(&output[212],address);

}
"#;

// Independent adapter: the fixture serializes saved state and actual tile
// memory, not the host C bridge's structs. Both hooks address this one window.
const MAZE_PRELUDE: &str = r#"
#include <stdint.h>
uint8_t native_maze_tiles[1024];
uint16_t native_maze_accesses;
static uint8_t native_maze_read(uint16_t address) {
    native_maze_accesses=(uint16_t)(native_maze_accesses+1u);
    return native_maze_tiles[(uint16_t)(address-0x4000u)];
}
static void native_maze_write(uint16_t address,uint8_t value) {
    native_maze_accesses=(uint16_t)(native_maze_accesses+1u);
    native_maze_tiles[(uint16_t)(address-0x4000u)]=value;
}
#define ARCADE_VIDEO_READ(address) native_maze_read((address))
#define ARCADE_VIDEO_WRITE(address,value) native_maze_write((address),(value))
"#;
const MAZE_WRAPPER: &str = r#"
uint8_t arcade_maze_test_input[1059];
uint8_t arcade_maze_test_output[1060];
void arcade_maze_test_run(void) {
    uint16_t i;
    for(i=0u;i<30u;++i)arcade_game.pellet_bits[i]=arcade_maze_test_input[1u+i];
    for(i=0u;i<4u;++i)arcade_game.energizer_tiles[i]=arcade_maze_test_input[31u+i];
    for(i=0u;i<1024u;++i)native_maze_tiles[i]=arcade_maze_test_input[35u+i];
    native_maze_accesses=0u;
    if(arcade_maze_test_input[0]==0u)arcade_maze_draw();
    else if(arcade_maze_test_input[0]==1u)arcade_pellets_draw();
    else if(arcade_maze_test_input[0]==2u)arcade_pellets_save();
    else arcade_pellets_init();
    for(i=0u;i<30u;++i)arcade_maze_test_output[i]=arcade_game.pellet_bits[i];
    for(i=0u;i<4u;++i)arcade_maze_test_output[30u+i]=arcade_game.energizer_tiles[i];
    for(i=0u;i<1024u;++i)arcade_maze_test_output[34u+i]=native_maze_tiles[i];
    arcade_maze_test_output[1058]=(uint8_t)native_maze_accesses;
    arcade_maze_test_output[1059]=(uint8_t)(native_maze_accesses>>8);
}
"#;

const PRELUDE: &str = r#"
#include <stdint.h>
static void native_video_write(uint16_t address,uint8_t value);
#define ARCADE_VIDEO_WRITE(address,value) native_video_write((address),(value))
"#;

const NATIVE_SUPPORT: &str = r#"
uint8_t native_video_count;
uint16_t native_video_address[32];
uint8_t native_video_value[32];
static void native_video_write(uint16_t address,uint8_t value) {
    uint8_t index=native_video_count;
    native_video_count=(uint8_t)(index+1u);
    if(index<32u) { native_video_address[index]=address; native_video_value[index]=value; }
}
uint16_t native_read16(const uint8_t *bytes) {
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1]<<8));
}
uint32_t native_read32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1]<<8) |
           ((uint32_t)bytes[2]<<16) | ((uint32_t)bytes[3]<<24);
}
void native_write16(uint8_t *bytes,uint16_t value) {
    bytes[0]=(uint8_t)value; bytes[1]=(uint8_t)(value>>8);
}
void native_write32(uint8_t *bytes,uint32_t value) {
    bytes[0]=(uint8_t)value; bytes[1]=(uint8_t)(value>>8);
    bytes[2]=(uint8_t)(value>>16); bytes[3]=(uint8_t)(value>>24);
}
"#;

const SEQUENCE_WRAPPER: &str = r#"
uint8_t arcade_sequence_test_input[204];
uint8_t arcade_sequence_test_output[196];
void arcade_sequence_test_run(void) {
    const uint8_t *input=&arcade_sequence_test_input[8];
    uint8_t *output=arcade_sequence_test_output;

    arcade_game.ghost_pixel[0].row=input[0];
    arcade_game.ghost_pixel[0].column=input[1];
    arcade_game.ghost_tile[0].row=input[2];
    arcade_game.ghost_tile[0].column=input[3];
    arcade_game.ghost_pixel_tile[0].row=input[4];
    arcade_game.ghost_pixel_tile[0].column=input[5];
    arcade_game.ghost_step[0].row=input[6];
    arcade_game.ghost_step[0].column=input[7];
    arcade_game.ghost_next_step[0].row=input[8];
    arcade_game.ghost_next_step[0].column=input[9];
    arcade_game.ghost_direction[0]=input[10];
    arcade_game.ghost_next_direction[0]=input[11];
    arcade_game.ghost_state[0]=input[12];
    arcade_game.ghost_inactive[0]=input[13];
    arcade_game.ghost_frightened[0]=input[14];
    arcade_game.reverse_pending[0]=input[15];
    arcade_game.ghost_tunnel[0]=input[16];
    arcade_game.ghost_patterns[0].normal=native_read32(&input[17]);
    arcade_game.ghost_patterns[0].frightened=native_read32(&input[21]);
    arcade_game.ghost_patterns[0].tunnel=native_read32(&input[25]);
    arcade_game.ghost_pixel[1].row=input[29];
    arcade_game.ghost_pixel[1].column=input[30];
    arcade_game.ghost_tile[1].row=input[31];
    arcade_game.ghost_tile[1].column=input[32];
    arcade_game.ghost_pixel_tile[1].row=input[33];
    arcade_game.ghost_pixel_tile[1].column=input[34];
    arcade_game.ghost_step[1].row=input[35];
    arcade_game.ghost_step[1].column=input[36];
    arcade_game.ghost_next_step[1].row=input[37];
    arcade_game.ghost_next_step[1].column=input[38];
    arcade_game.ghost_direction[1]=input[39];
    arcade_game.ghost_next_direction[1]=input[40];
    arcade_game.ghost_state[1]=input[41];
    arcade_game.ghost_inactive[1]=input[42];
    arcade_game.ghost_frightened[1]=input[43];
    arcade_game.reverse_pending[1]=input[44];
    arcade_game.ghost_tunnel[1]=input[45];
    arcade_game.ghost_patterns[1].normal=native_read32(&input[46]);
    arcade_game.ghost_patterns[1].frightened=native_read32(&input[50]);
    arcade_game.ghost_patterns[1].tunnel=native_read32(&input[54]);
    arcade_game.ghost_pixel[2].row=input[58];
    arcade_game.ghost_pixel[2].column=input[59];
    arcade_game.ghost_tile[2].row=input[60];
    arcade_game.ghost_tile[2].column=input[61];
    arcade_game.ghost_pixel_tile[2].row=input[62];
    arcade_game.ghost_pixel_tile[2].column=input[63];
    arcade_game.ghost_step[2].row=input[64];
    arcade_game.ghost_step[2].column=input[65];
    arcade_game.ghost_next_step[2].row=input[66];
    arcade_game.ghost_next_step[2].column=input[67];
    arcade_game.ghost_direction[2]=input[68];
    arcade_game.ghost_next_direction[2]=input[69];
    arcade_game.ghost_state[2]=input[70];
    arcade_game.ghost_inactive[2]=input[71];
    arcade_game.ghost_frightened[2]=input[72];
    arcade_game.reverse_pending[2]=input[73];
    arcade_game.ghost_tunnel[2]=input[74];
    arcade_game.ghost_patterns[2].normal=native_read32(&input[75]);
    arcade_game.ghost_patterns[2].frightened=native_read32(&input[79]);
    arcade_game.ghost_patterns[2].tunnel=native_read32(&input[83]);
    arcade_game.ghost_pixel[3].row=input[87];
    arcade_game.ghost_pixel[3].column=input[88];
    arcade_game.ghost_tile[3].row=input[89];
    arcade_game.ghost_tile[3].column=input[90];
    arcade_game.ghost_pixel_tile[3].row=input[91];
    arcade_game.ghost_pixel_tile[3].column=input[92];
    arcade_game.ghost_step[3].row=input[93];
    arcade_game.ghost_step[3].column=input[94];
    arcade_game.ghost_next_step[3].row=input[95];
    arcade_game.ghost_next_step[3].column=input[96];
    arcade_game.ghost_direction[3]=input[97];
    arcade_game.ghost_next_direction[3]=input[98];
    arcade_game.ghost_state[3]=input[99];
    arcade_game.ghost_inactive[3]=input[100];
    arcade_game.ghost_frightened[3]=input[101];
    arcade_game.reverse_pending[3]=input[102];
    arcade_game.ghost_tunnel[3]=input[103];
    arcade_game.ghost_patterns[3].normal=native_read32(&input[104]);
    arcade_game.ghost_patterns[3].frightened=native_read32(&input[108]);
    arcade_game.ghost_patterns[3].tunnel=native_read32(&input[112]);
    arcade_game.game_substate=input[116];
    arcade_game.dots_eaten=input[117];
    arcade_game.elroy1=input[118];
    arcade_game.elroy2=input[119];
    arcade_game.threshold1=input[120];
    arcade_game.threshold2=input[121];
    arcade_game.player_patterns.elroy1=native_read32(&input[122]);
    arcade_game.player_patterns.elroy2=native_read32(&input[126]);
    arcade_game.queue.slots[0].command=input[130];
    arcade_game.queue.slots[0].parameter=input[131];
    arcade_game.queue.slots[1].command=input[132];
    arcade_game.queue.slots[1].parameter=input[133];
    arcade_game.queue.slots[2].command=input[134];
    arcade_game.queue.slots[2].parameter=input[135];
    arcade_game.queue.slots[3].command=input[136];
    arcade_game.queue.slots[3].parameter=input[137];
    arcade_game.queue.slots[4].command=input[138];
    arcade_game.queue.slots[4].parameter=input[139];
    arcade_game.queue.slots[5].command=input[140];
    arcade_game.queue.slots[5].parameter=input[141];
    arcade_game.queue.slots[6].command=input[142];
    arcade_game.queue.slots[6].parameter=input[143];
    arcade_game.queue.slots[7].command=input[144];
    arcade_game.queue.slots[7].parameter=input[145];
    arcade_game.queue.slots[8].command=input[146];
    arcade_game.queue.slots[8].parameter=input[147];
    arcade_game.queue.slots[9].command=input[148];
    arcade_game.queue.slots[9].parameter=input[149];
    arcade_game.queue.slots[10].command=input[150];
    arcade_game.queue.slots[10].parameter=input[151];
    arcade_game.queue.slots[11].command=input[152];
    arcade_game.queue.slots[11].parameter=input[153];
    arcade_game.queue.slots[12].command=input[154];
    arcade_game.queue.slots[12].parameter=input[155];
    arcade_game.queue.slots[13].command=input[156];
    arcade_game.queue.slots[13].parameter=input[157];
    arcade_game.queue.slots[14].command=input[158];
    arcade_game.queue.slots[14].parameter=input[159];
    arcade_game.queue.slots[15].command=input[160];
    arcade_game.queue.slots[15].parameter=input[161];
    arcade_game.queue.slots[16].command=input[162];
    arcade_game.queue.slots[16].parameter=input[163];
    arcade_game.queue.slots[17].command=input[164];
    arcade_game.queue.slots[17].parameter=input[165];
    arcade_game.queue.slots[18].command=input[166];
    arcade_game.queue.slots[18].parameter=input[167];
    arcade_game.queue.slots[19].command=input[168];
    arcade_game.queue.slots[19].parameter=input[169];
    arcade_game.queue.slots[20].command=input[170];
    arcade_game.queue.slots[20].parameter=input[171];
    arcade_game.queue.slots[21].command=input[172];
    arcade_game.queue.slots[21].parameter=input[173];
    arcade_game.queue.slots[22].command=input[174];
    arcade_game.queue.slots[22].parameter=input[175];
    arcade_game.queue.slots[23].command=input[176];
    arcade_game.queue.slots[23].parameter=input[177];
    arcade_game.queue.slots[24].command=input[178];
    arcade_game.queue.slots[24].parameter=input[179];
    arcade_game.queue.slots[25].command=input[180];
    arcade_game.queue.slots[25].parameter=input[181];
    arcade_game.queue.slots[26].command=input[182];
    arcade_game.queue.slots[26].parameter=input[183];
    arcade_game.queue.slots[27].command=input[184];
    arcade_game.queue.slots[27].parameter=input[185];
    arcade_game.queue.slots[28].command=input[186];
    arcade_game.queue.slots[28].parameter=input[187];
    arcade_game.queue.slots[29].command=input[188];
    arcade_game.queue.slots[29].parameter=input[189];
    arcade_game.queue.slots[30].command=input[190];
    arcade_game.queue.slots[30].parameter=input[191];
    arcade_game.queue.slots[31].command=input[192];
    arcade_game.queue.slots[31].parameter=input[193];
    arcade_game.queue.write_index=input[194];
    arcade_game.queue.read_index=input[195];
    arcade_move_blinky(arcade_sequence_test_input[0],arcade_sequence_test_input[1]);
    arcade_move_pinky(arcade_sequence_test_input[2],arcade_sequence_test_input[3]);
    arcade_move_inky(arcade_sequence_test_input[4],arcade_sequence_test_input[5]);
    arcade_move_clyde(arcade_sequence_test_input[6],arcade_sequence_test_input[7]);
    output[0]=arcade_game.ghost_pixel[0].row;
    output[1]=arcade_game.ghost_pixel[0].column;
    output[2]=arcade_game.ghost_tile[0].row;
    output[3]=arcade_game.ghost_tile[0].column;
    output[4]=arcade_game.ghost_pixel_tile[0].row;
    output[5]=arcade_game.ghost_pixel_tile[0].column;
    output[6]=arcade_game.ghost_step[0].row;
    output[7]=arcade_game.ghost_step[0].column;
    output[8]=arcade_game.ghost_next_step[0].row;
    output[9]=arcade_game.ghost_next_step[0].column;
    output[10]=arcade_game.ghost_direction[0];
    output[11]=arcade_game.ghost_next_direction[0];
    output[12]=arcade_game.ghost_state[0];
    output[13]=arcade_game.ghost_inactive[0];
    output[14]=arcade_game.ghost_frightened[0];
    output[15]=arcade_game.reverse_pending[0];
    output[16]=arcade_game.ghost_tunnel[0];
    native_write32(&output[17],arcade_game.ghost_patterns[0].normal);
    native_write32(&output[21],arcade_game.ghost_patterns[0].frightened);
    native_write32(&output[25],arcade_game.ghost_patterns[0].tunnel);
    output[29]=arcade_game.ghost_pixel[1].row;
    output[30]=arcade_game.ghost_pixel[1].column;
    output[31]=arcade_game.ghost_tile[1].row;
    output[32]=arcade_game.ghost_tile[1].column;
    output[33]=arcade_game.ghost_pixel_tile[1].row;
    output[34]=arcade_game.ghost_pixel_tile[1].column;
    output[35]=arcade_game.ghost_step[1].row;
    output[36]=arcade_game.ghost_step[1].column;
    output[37]=arcade_game.ghost_next_step[1].row;
    output[38]=arcade_game.ghost_next_step[1].column;
    output[39]=arcade_game.ghost_direction[1];
    output[40]=arcade_game.ghost_next_direction[1];
    output[41]=arcade_game.ghost_state[1];
    output[42]=arcade_game.ghost_inactive[1];
    output[43]=arcade_game.ghost_frightened[1];
    output[44]=arcade_game.reverse_pending[1];
    output[45]=arcade_game.ghost_tunnel[1];
    native_write32(&output[46],arcade_game.ghost_patterns[1].normal);
    native_write32(&output[50],arcade_game.ghost_patterns[1].frightened);
    native_write32(&output[54],arcade_game.ghost_patterns[1].tunnel);
    output[58]=arcade_game.ghost_pixel[2].row;
    output[59]=arcade_game.ghost_pixel[2].column;
    output[60]=arcade_game.ghost_tile[2].row;
    output[61]=arcade_game.ghost_tile[2].column;
    output[62]=arcade_game.ghost_pixel_tile[2].row;
    output[63]=arcade_game.ghost_pixel_tile[2].column;
    output[64]=arcade_game.ghost_step[2].row;
    output[65]=arcade_game.ghost_step[2].column;
    output[66]=arcade_game.ghost_next_step[2].row;
    output[67]=arcade_game.ghost_next_step[2].column;
    output[68]=arcade_game.ghost_direction[2];
    output[69]=arcade_game.ghost_next_direction[2];
    output[70]=arcade_game.ghost_state[2];
    output[71]=arcade_game.ghost_inactive[2];
    output[72]=arcade_game.ghost_frightened[2];
    output[73]=arcade_game.reverse_pending[2];
    output[74]=arcade_game.ghost_tunnel[2];
    native_write32(&output[75],arcade_game.ghost_patterns[2].normal);
    native_write32(&output[79],arcade_game.ghost_patterns[2].frightened);
    native_write32(&output[83],arcade_game.ghost_patterns[2].tunnel);
    output[87]=arcade_game.ghost_pixel[3].row;
    output[88]=arcade_game.ghost_pixel[3].column;
    output[89]=arcade_game.ghost_tile[3].row;
    output[90]=arcade_game.ghost_tile[3].column;
    output[91]=arcade_game.ghost_pixel_tile[3].row;
    output[92]=arcade_game.ghost_pixel_tile[3].column;
    output[93]=arcade_game.ghost_step[3].row;
    output[94]=arcade_game.ghost_step[3].column;
    output[95]=arcade_game.ghost_next_step[3].row;
    output[96]=arcade_game.ghost_next_step[3].column;
    output[97]=arcade_game.ghost_direction[3];
    output[98]=arcade_game.ghost_next_direction[3];
    output[99]=arcade_game.ghost_state[3];
    output[100]=arcade_game.ghost_inactive[3];
    output[101]=arcade_game.ghost_frightened[3];
    output[102]=arcade_game.reverse_pending[3];
    output[103]=arcade_game.ghost_tunnel[3];
    native_write32(&output[104],arcade_game.ghost_patterns[3].normal);
    native_write32(&output[108],arcade_game.ghost_patterns[3].frightened);
    native_write32(&output[112],arcade_game.ghost_patterns[3].tunnel);
    output[116]=arcade_game.game_substate;
    output[117]=arcade_game.dots_eaten;
    output[118]=arcade_game.elroy1;
    output[119]=arcade_game.elroy2;
    output[120]=arcade_game.threshold1;
    output[121]=arcade_game.threshold2;
    native_write32(&output[122],arcade_game.player_patterns.elroy1);
    native_write32(&output[126],arcade_game.player_patterns.elroy2);
    output[130]=arcade_game.queue.slots[0].command;
    output[131]=arcade_game.queue.slots[0].parameter;
    output[132]=arcade_game.queue.slots[1].command;
    output[133]=arcade_game.queue.slots[1].parameter;
    output[134]=arcade_game.queue.slots[2].command;
    output[135]=arcade_game.queue.slots[2].parameter;
    output[136]=arcade_game.queue.slots[3].command;
    output[137]=arcade_game.queue.slots[3].parameter;
    output[138]=arcade_game.queue.slots[4].command;
    output[139]=arcade_game.queue.slots[4].parameter;
    output[140]=arcade_game.queue.slots[5].command;
    output[141]=arcade_game.queue.slots[5].parameter;
    output[142]=arcade_game.queue.slots[6].command;
    output[143]=arcade_game.queue.slots[6].parameter;
    output[144]=arcade_game.queue.slots[7].command;
    output[145]=arcade_game.queue.slots[7].parameter;
    output[146]=arcade_game.queue.slots[8].command;
    output[147]=arcade_game.queue.slots[8].parameter;
    output[148]=arcade_game.queue.slots[9].command;
    output[149]=arcade_game.queue.slots[9].parameter;
    output[150]=arcade_game.queue.slots[10].command;
    output[151]=arcade_game.queue.slots[10].parameter;
    output[152]=arcade_game.queue.slots[11].command;
    output[153]=arcade_game.queue.slots[11].parameter;
    output[154]=arcade_game.queue.slots[12].command;
    output[155]=arcade_game.queue.slots[12].parameter;
    output[156]=arcade_game.queue.slots[13].command;
    output[157]=arcade_game.queue.slots[13].parameter;
    output[158]=arcade_game.queue.slots[14].command;
    output[159]=arcade_game.queue.slots[14].parameter;
    output[160]=arcade_game.queue.slots[15].command;
    output[161]=arcade_game.queue.slots[15].parameter;
    output[162]=arcade_game.queue.slots[16].command;
    output[163]=arcade_game.queue.slots[16].parameter;
    output[164]=arcade_game.queue.slots[17].command;
    output[165]=arcade_game.queue.slots[17].parameter;
    output[166]=arcade_game.queue.slots[18].command;
    output[167]=arcade_game.queue.slots[18].parameter;
    output[168]=arcade_game.queue.slots[19].command;
    output[169]=arcade_game.queue.slots[19].parameter;
    output[170]=arcade_game.queue.slots[20].command;
    output[171]=arcade_game.queue.slots[20].parameter;
    output[172]=arcade_game.queue.slots[21].command;
    output[173]=arcade_game.queue.slots[21].parameter;
    output[174]=arcade_game.queue.slots[22].command;
    output[175]=arcade_game.queue.slots[22].parameter;
    output[176]=arcade_game.queue.slots[23].command;
    output[177]=arcade_game.queue.slots[23].parameter;
    output[178]=arcade_game.queue.slots[24].command;
    output[179]=arcade_game.queue.slots[24].parameter;
    output[180]=arcade_game.queue.slots[25].command;
    output[181]=arcade_game.queue.slots[25].parameter;
    output[182]=arcade_game.queue.slots[26].command;
    output[183]=arcade_game.queue.slots[26].parameter;
    output[184]=arcade_game.queue.slots[27].command;
    output[185]=arcade_game.queue.slots[27].parameter;
    output[186]=arcade_game.queue.slots[28].command;
    output[187]=arcade_game.queue.slots[28].parameter;
    output[188]=arcade_game.queue.slots[29].command;
    output[189]=arcade_game.queue.slots[29].parameter;
    output[190]=arcade_game.queue.slots[30].command;
    output[191]=arcade_game.queue.slots[30].parameter;
    output[192]=arcade_game.queue.slots[31].command;
    output[193]=arcade_game.queue.slots[31].parameter;
    output[194]=arcade_game.queue.write_index;
    output[195]=arcade_game.queue.read_index;

}
"#;

fn execute(command: &mut Command) -> Vec<u8> {
    let result = command
        .output()
        .unwrap_or_else(|error| panic!("{command:?}: {error}"));
    assert!(
        result.status.success(),
        "{command:?}: {}\n{}",
        String::from_utf8_lossy(&result.stdout),
        String::from_utf8_lossy(&result.stderr)
    );
    result.stdout
}

fn verify_host_wrapper(
    source: &str,
    records: &[u8],
    directory: &Path,
    name: &str,
    boundary: &str,
    input_bytes: usize,
    output_bytes: usize,
) {
    let source_path = directory.join(format!("{name}-host.c"));
    fs::write(
        &source_path,
        format!(
            r#"{source}
#include <stdio.h>
#include <string.h>
int main(void) {{
    uint8_t snapshot[{input_bytes}];
    while (fread({boundary}_input, 1, {input_bytes}, stdin) == {input_bytes}) {{
        memcpy(snapshot, {boundary}_input, {input_bytes});
        {boundary}_run();
        if (memcmp(snapshot, {boundary}_input, {input_bytes}) != 0) return 3;
        if (fwrite({boundary}_output, 1, {output_bytes}, stdout) != {output_bytes}) return 2;
    }}
    return ferror(stdin) != 0;
}}
"#
        ),
    )
    .unwrap();
    let record_bytes = input_bytes + output_bytes;
    let input: Vec<_> = records
        .chunks_exact(record_bytes)
        .flat_map(|record| record[..input_bytes].iter().copied())
        .collect();
    let expected: Vec<_> = records
        .chunks_exact(record_bytes)
        .flat_map(|record| record[input_bytes..].iter().copied())
        .collect();
    let input_path = directory.join(format!("{name}-host-input.bin"));
    fs::write(&input_path, input).unwrap();
    let mut compilers = vec!["clang"];
    for candidate in ["gcc", "gcc-16", "gcc-15", "gcc-14", "gcc-13"] {
        if let Ok(version) = Command::new(candidate).arg("--version").output() {
            if version.status.success()
                && !String::from_utf8_lossy(&version.stdout)
                    .to_lowercase()
                    .contains("clang")
            {
                compilers.push(candidate);
                break;
            }
        }
    }
    let mut report = String::new();
    for compiler in compilers {
        let version = execute(Command::new(compiler).arg("--version"));
        report.push_str(&String::from_utf8_lossy(&version));
        let binary = directory.join(format!("{name}-host-{compiler}"));
        execute(
            Command::new(compiler)
                .args([
                    "-std=c99",
                    "-O2",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-pedantic",
                ])
                .arg("-I")
                .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join("../../../../../compiler/include"))
                .arg(&source_path)
                .arg("-o")
                .arg(&binary),
        );
        let actual = execute(Command::new(binary).stdin(fs::File::open(&input_path).unwrap()));
        assert_eq!(
            actual.len(),
            expected.len(),
            "{compiler} wrapper output size"
        );
        for (index, (actual, expected)) in actual
            .chunks_exact(output_bytes)
            .zip(expected.chunks_exact(output_bytes))
            .enumerate()
        {
            assert_eq!(actual, expected, "{compiler} {name} wrapper record {index}");
        }
        report.push_str(&format!(
            "{compiler}: {} {name} wrapper records and unchanged input snapshots matched original Z80\n",
            records.len() / record_bytes
        ));
    }
    fs::write(directory.join(format!("{name}-host.log")), report).unwrap();
}

fn field(manifest: &str, name: &str) -> usize {
    manifest
        .lines()
        .find_map(|line| {
            line.trim()
                .strip_prefix(&format!("\"{name}\": "))
                .map(|value| value.trim_end_matches(',').parse().unwrap())
        })
        .unwrap()
}

fn symbols(binary: &Path) -> HashMap<String, u16> {
    fs::read_to_string(binary.with_extension("lbl"))
        .unwrap()
        .lines()
        .filter_map(|line| {
            let fields: Vec<_> = line.split_whitespace().collect();
            (fields.len() == 3 && fields[0] == "al").then(|| {
                (
                    fields[2].trim_start_matches('.').to_owned(),
                    u16::from_str_radix(fields[1], 16).unwrap(),
                )
            })
        })
        .collect()
}

fn maze_access_records(path: &Path, expected_records: usize) -> Vec<Vec<MemoryAccess>> {
    let bytes = fs::read(path).unwrap();
    assert_eq!(&bytes[..8], b"PMMAIO1\0");
    let mut offset = 8;
    let mut records = Vec::new();
    while offset < bytes.len() {
        assert!(offset + 2 <= bytes.len());
        let count = usize::from(u16::from_le_bytes([bytes[offset], bytes[offset + 1]]));
        offset += 2;
        assert!(count <= 596 && offset + count * 4 <= bytes.len());
        let mut record = Vec::with_capacity(count);
        for event in bytes[offset..offset + count * 4].chunks_exact(4) {
            let address = u16::from_le_bytes([event[1], event[2]]);
            let value = event[3];
            assert!((0x4000..0x4400).contains(&address));
            record.push(match event[0] {
                1 => MemoryAccess::Write { address, value },
                2 => MemoryAccess::Read { address, value },
                kind => panic!("unknown original maze access kind {kind}"),
            });
        }
        records.push(record);
        offset += count * 4;
    }
    assert_eq!(records.len(), expected_records);
    records
}

fn check_maze_accesses(
    cpu: &Cpu,
    base: u16,
    record: &[u8],
    expected: &[MemoryAccess],
    index: usize,
) {
    let end = usize::from(base) + 1024;
    assert!(end <= 65536);
    let actual: Vec<_> = cpu
        .memory_accesses()
        .iter()
        .filter_map(|event| {
            let (address, value, write) = match *event {
                MemoryAccess::Read { address, value } => (address, value, false),
                MemoryAccess::Write { address, value } => (address, value, true),
            };
            if address < base || usize::from(address) >= end {
                return None;
            }
            let address = 0x4000 + (address - base);
            Some(if write {
                MemoryAccess::Write { address, value }
            } else {
                MemoryAccess::Read { address, value }
            })
        })
        .collect();
    assert_eq!(
        actual.len(),
        2048 + expected.len(),
        "maze record {index}: tile accesses include exactly the two serializer loops"
    );
    for i in 0..1024 {
        assert_eq!(
            actual[i],
            MemoryAccess::Write {
                address: 0x4000 + i as u16,
                value: record[35 + i]
            },
            "maze record {index}: ordered input staging byte {i}"
        );
        assert_eq!(
            actual[1024 + expected.len() + i],
            MemoryAccess::Read {
                address: 0x4000 + i as u16,
                value: record[1093 + i]
            },
            "maze record {index}: ordered snapshot byte {i}"
        );
    }
    assert_eq!(
        &actual[1024..1024 + expected.len()],
        expected,
        "maze record {index}: native read/write kinds, addresses, values and order"
    );
    assert_eq!(
        expected.len(),
        usize::from(u16::from_le_bytes([record[2117], record[2118]]))
    );
}

// The original chooser visits right/down/left/up and excludes reversal
// before reading tile memory. Derive those addresses independently of the C
// wrapper, including byte-coordinate wrapping and the five-bit column mask.
fn check_steering_accesses(cpu: &Cpu, symbols: &HashMap<String, u16>, record: &[u8]) {
    let ghost = usize::from(record[23]);
    let reverse = record[12 + ghost] ^ 2;
    let steps = [(0u8, 255u8), (1, 0), (0, 1), (255, 0)];
    let expected: Vec<_> = steps
        .iter()
        .enumerate()
        .filter(|(direction, _)| *direction != usize::from(reverse))
        .map(|(_, (row, column))| {
            let row = record[ghost * 2].wrapping_add(*row).wrapping_sub(0x20);
            let column = record[ghost * 2 + 1]
                .wrapping_add(*column)
                .wrapping_sub(0x20);
            0x4040 + u16::from(row) + (u16::from(column & 0x1f) << 5)
        })
        .collect();
    assert_eq!(cpu.memory[usize::from(symbols["native_neighbor_count"])], 3);
    let base = usize::from(symbols["native_neighbor_reads"]);
    let actual: Vec<_> = cpu.memory[base..base + 6]
        .chunks_exact(2)
        .map(|bytes| u16::from_le_bytes([bytes[0], bytes[1]]))
        .collect();
    assert_eq!(actual, expected, "native steering ordered tile reads");
}

fn run_native(
    source: &str,
    records: &[u8],
    directory: &Path,
    optimized: bool,
    boundary: &str,
    input_bytes: usize,
    output_bytes: usize,
) -> String {
    fs::create_dir_all(directory).unwrap();
    let entry_name = format!("{boundary}_run");
    let mut program =
        c99::compile(source, &[], std::slice::from_ref(&entry_name), optimized).unwrap();
    if !optimized {
        // Scope the raw image to this boundary's direct-call closure. The C
        // subset has no indirect calls. Retained instructions are untouched:
        // this removes unrelated routines, not operations inside tested code.
        // Without this, deliberately unoptimized fixture code plus every
        // unrelated game entry can exceed the flat 16-bit address space.
        let mut reachable = HashSet::from([entry_name.clone()]);
        loop {
            let previous = reachable.len();
            for function in &program.functions {
                if reachable.contains(&function.name) {
                    for instruction in &function.instructions {
                        if let c99::ir::Inst::Call { function, .. } = instruction {
                            reachable.insert(function.clone());
                        }
                    }
                }
            }
            if reachable.len() == previous {
                break;
            }
        }
        program
            .functions
            .retain(|function| reachable.contains(&function.name));
    }
    let (outline, profile) = build_profile::select(source, "6502", &program, optimized);
    let assembly = c99::backend::emit_flat_with_profile(
        &program,
        c99::backend::EmitOptions {
            outline,
            ..Default::default()
        },
        &profile,
    )
    .unwrap();
    let variant = if optimized {
        "optimized"
    } else {
        "unoptimized"
    };
    let binary = directory.join(format!("{variant}.bin"));
    c99::link::build(&assembly, &binary, &program.roots)
        .unwrap_or_else(|error| panic!("{error}; artifacts {}", directory.display()));
    let manifest = fs::read_to_string(binary.with_extension("json")).unwrap();
    let origin = field(&manifest, "rom_origin");
    let symbols = symbols(&binary);
    let mut cpu = Cpu::new(&fs::read(&binary).unwrap(), origin as u16);
    cpu.allow_user_memory(0x200, origin - 0x200).unwrap();
    cpu.memory[0x200..origin].fill(0);
    cpu.clear_zero_page_bss(&symbols);
    let data = fs::read(directory.join(format!("{variant}.data.bin"))).unwrap();
    cpu.memory[0x200..0x200 + data.len()].copy_from_slice(&data);
    let input = usize::from(symbols[&format!("{boundary}_input")]);
    let output = usize::from(symbols[&format!("{boundary}_output")]);
    let entry = symbols[&entry_name];
    let mut cycles = 0u64;
    let mut maximum = 0;
    let mut minimum = u64::MAX;
    let record_bytes = input_bytes + output_bytes;
    let maze_accesses = (boundary == "arcade_maze_test").then(|| {
        maze_access_records(
            &directory
                .parent()
                .unwrap()
                .join("original-maze-records.bin.access.bin"),
            records.len() / record_bytes,
        )
    });
    cpu.trace_user_memory(maze_accesses.is_some());
    for (index, record) in records.chunks_exact(record_bytes).enumerate() {
        cpu.memory[input..input + input_bytes].copy_from_slice(&record[..input_bytes]);
        cpu.memory[output..output + output_bytes].fill(0xa5);
        // The maze serializer alone copies 2 KiB; keep its explicit bounded
        // budget separate from the scalar/default guard and all other families.
        let result = if maze_accesses.is_some() {
            cpu.call_with_limit(entry, &[], 500_000)
        } else {
            cpu.call(entry, &[])
        };
        result.unwrap_or_else(|error| {
            panic!(
                "{variant} record {index}, input {:02x?}: {error}; artifacts {}",
                &record[..input_bytes],
                directory.display()
            )
        });
        assert_eq!(
            &cpu.memory[output..output + output_bytes],
            &record[input_bytes..],
            "{variant} record {index}, input {:02x?}; artifacts {}",
            &record[..input_bytes],
            directory.display()
        );
        // An aggregate or pointer write must not corrupt the input snapshot.
        assert_eq!(
            &cpu.memory[input..input + input_bytes],
            &record[..input_bytes]
        );
        if let Some(expected) = &maze_accesses {
            check_maze_accesses(
                &cpu,
                symbols["native_maze_tiles"],
                record,
                &expected[index],
                index,
            );
        }
        if boundary == "arcade_test" {
            check_steering_accesses(&cpu, &symbols, record);
        }
        let elapsed = cpu.last_cycles();
        cycles += elapsed;
        maximum = maximum.max(elapsed);
        minimum = minimum.min(elapsed);
    }
    format!(
        "{boundary},{variant},{},{},{},{},{},{},{}\n",
        records.len() / record_bytes,
        field(&manifest, "code_bytes"),
        field(&manifest, "rodata_bytes"),
        minimum,
        cycles / (records.len() / record_bytes) as u64,
        maximum,
        cycles
    )
}

#[test]
fn arcade_routines_match_original_z80_on_native_6502() {
    let compiler = PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../../../compiler");
    let root = compiler.parent().unwrap();
    let directory = compiler
        .join("target")
        .join(format!("arcade-native-{}", std::process::id()));
    fs::create_dir_all(&directory).unwrap();
    let fixture = directory.join("original-z80-records.bin");
    let scheduler_fixture = directory.join("original-scheduler-records.bin");
    let movement_fixture = directory.join("original-movement-records.bin");
    let player_fixture = directory.join("original-player-records.bin");
    let interaction_fixture = directory.join("original-interaction-records.bin");
    let scoring_fixture = directory.join("original-scoring-records.bin");
    let lifecycle_fixture = directory.join("original-lifecycle-records.bin");
    let startup_fixture = directory.join("original-startup-records.bin");
    let sequence_fixture = directory.join("original-sequence-records.bin");
    let maze_fixture = directory.join("original-maze-records.bin");
    let log = execute(
        Command::new("python3")
            .arg("-B")
            .arg(root.join("ports/arcade/pacman/tests/run.py"))
            .arg("--fixture")
            .arg(&fixture)
            .arg("--scheduler-fixture")
            .arg(&scheduler_fixture)
            .arg("--movement-fixture")
            .arg(&movement_fixture)
            .arg("--player-fixture")
            .arg(&player_fixture)
            .arg("--interaction-fixture")
            .arg(&interaction_fixture)
            .arg("--scoring-fixture")
            .arg(&scoring_fixture)
            .arg("--lifecycle-fixture")
            .arg(&lifecycle_fixture)
            .arg("--startup-fixture")
            .arg(&startup_fixture)
            .arg("--sequence-fixture")
            .arg(&sequence_fixture)
            .arg("--maze-fixture")
            .arg(&maze_fixture),
    );
    fs::write(directory.join("oracle.log"), &log).unwrap();
    let fixture = fs::read(fixture).unwrap();
    assert_eq!(&fixture[..8], b"PMZ80V1\0");
    let records = &fixture[8..];
    assert_eq!(records.len() % 31, 0);
    assert_eq!(records.len() / 31, 13329);
    let mut ghost_counts = [0; 4];
    for record in records.chunks_exact(31) {
        ghost_counts[usize::from(record[23])] += 1;
    }
    assert_eq!(ghost_counts, [3328, 3328, 3328, 3345]);

    let scheduler_fixture = fs::read(scheduler_fixture).unwrap();
    assert_eq!(&scheduler_fixture[..8], b"PMSCHV1\0");
    let scheduler_records = &scheduler_fixture[8..];
    assert_eq!(scheduler_records.len() % 261, 0);
    assert_eq!(scheduler_records.len() / 261, 4194);
    let mut operation_counts = [0; 7];
    for record in scheduler_records.chunks_exact(261) {
        operation_counts[usize::from(record[0])] += 1;
    }
    assert_eq!(operation_counts, [2, 592, 552, 1233, 273, 1, 1541]);

    let movement_fixture = fs::read(movement_fixture).unwrap();
    assert_eq!(&movement_fixture[..8], b"PMMOVV1\0");
    let movement_records = &movement_fixture[8..];
    assert_eq!(movement_records.len() % 225, 0);
    let mut movement_counts = [0; 4];
    for record in movement_records.chunks_exact(225) {
        movement_counts[usize::from(record[0])] += 1;
        assert!(record[1] < 4, "movement fixture ghost ID must be 0..3");
        assert!(record[112] < 32 && record[113] < 32, "queue indices");
    }
    assert_eq!(movement_counts, [629, 192, 1024, 528]);
    assert_eq!(movement_records.len() / 225, 2373);

    let player_fixture = fs::read(player_fixture).unwrap();
    assert_eq!(&player_fixture[..8], b"PMPLYV1\0");
    let player_records = &player_fixture[8..];
    assert_eq!(player_records.len() % 266, 0);
    let mut player_counts = [0; 4];
    for record in player_records.chunks_exact(266) {
        player_counts[usize::from(record[0])] += 1;
        assert!(record[98] < 32 && record[99] < 32, "player queue indices");
        assert!(record[265] <= 1, "player continuation result");
    }
    assert_eq!(player_counts, [1092, 96, 672, 256]);
    assert_eq!(player_records.len() / 266, 2116);

    let interaction_fixture = fs::read(interaction_fixture).unwrap();
    assert_eq!(&interaction_fixture[..8], b"PMINTV1\0");
    let interaction_records = &interaction_fixture[8..];
    assert_eq!(interaction_records.len() % 317, 0);
    let mut interaction_counts = [0; 4];
    for record in interaction_records.chunks_exact(317) {
        interaction_counts[usize::from(record[0])] += 1;
        assert!(
            record[108] < 32 && record[109] < 32,
            "interaction queue indices"
        );
    }
    assert_eq!(interaction_counts, [3177, 48, 529, 256]);
    assert_eq!(interaction_records.len() / 317, 4010);

    let scoring_fixture = fs::read(scoring_fixture).unwrap();
    assert_eq!(&scoring_fixture[..8], b"PMSCRV1\0");
    let scoring_records = &scoring_fixture[8..];
    assert_eq!(scoring_records.len() % 238, 0);
    let mut scoring_counts = [0; 5];
    for record in scoring_records.chunks_exact(238) {
        scoring_counts[usize::from(record[0])] += 1;
        if record[0] != 4 {
            assert!(record[138] <= 32, "scoring tile-write bound");
        }
        assert!(record[235] <= 1, "scoring continuation status");
    }
    assert_eq!(scoring_counts, [768, 1871, 257, 256, 256]);
    assert_eq!(scoring_records.len() / 238, 3408);
    let lifecycle_fixture = fs::read(lifecycle_fixture).unwrap();
    assert_eq!(&lifecycle_fixture[..8], b"PMLIFV1\0");
    let lifecycle_records = &lifecycle_fixture[8..];
    assert_eq!(lifecycle_records.len() % 292, 0);
    let mut lifecycle_counts = [0; 7];
    for record in lifecycle_records.chunks_exact(292) {
        let operation = usize::from(record[0]);
        assert!(operation < 7, "lifecycle operation ID");
        lifecycle_counts[operation] += 1;
        if operation == 0 {
            assert!((1..=3).contains(&record[1]), "release ghost ID");
        }
        for ghost in 0..4 {
            assert!(record[4 + ghost * 29 + 10] < 4, "current direction");
            assert!(record[4 + ghost * 29 + 11] < 4, "pending direction");
        }
        let address = u16::from_le_bytes([record[290], record[291]]);
        if matches!(operation, 4 | 6) {
            assert!(
                address == 0 || ((0x4d86..=0x4e84).contains(&address) && address & 1 == 0),
                "wrapped phase threshold address"
            );
        } else {
            assert_eq!(address, 0, "only phase begin returns a sample address");
        }
    }
    assert_eq!(lifecycle_counts, [1626, 68, 1343, 352, 545, 3105, 1057]);
    assert_eq!(lifecycle_records.len() / 292, 8096);
    let startup_fixture = fs::read(startup_fixture).unwrap();
    assert_eq!(&startup_fixture[..8], b"PMSTAV1\0");
    let startup_records = &startup_fixture[8..];
    assert_eq!(startup_records.len() % 428, 0);
    let mut startup_counts = [0; 4];
    for record in startup_records.chunks_exact(428) {
        let operation = usize::from(record[0]);
        assert!(operation < 4, "startup operation ID");
        startup_counts[operation] += 1;
        let input = &record[3..214];
        assert_eq!(input[139], input[156], "shared game substate");
        assert_eq!(input[140], input[157], "shared dots eaten");
        assert_eq!(input[141], input[99], "shared Clyde state");
        assert_eq!(input[129], input[158], "shared movement snapshot");
        let address = u16::from_le_bytes([record[426], record[427]]);
        if operation < 2 {
            assert_eq!(address, 0);
            assert_eq!(record[425], 0);
        } else {
            assert!((0x0796..=0x0894).contains(&address) && address & 1 == 0);
            assert!(record[425] <= 1, "startup continuation");
        }
    }
    assert_eq!(startup_counts, [310, 1075, 799, 820]);
    assert_eq!(startup_records.len() / 428, 3004);
    let sequence_fixture = fs::read(sequence_fixture).unwrap();
    assert_eq!(&sequence_fixture[..8], b"PMSEQV1\0");
    let sequence_records = &sequence_fixture[8..];
    assert_eq!(sequence_records.len(), 512 * 400);
    for record in sequence_records.chunks_exact(400) {
        for actor in 0..4 {
            assert!(record[8 + actor * 29 + 10] < 4 && record[8 + actor * 29 + 11] < 4);
        }
        assert!(record[202] < 32 && record[203] < 32);
    }
    let maze_fixture = fs::read(maze_fixture).unwrap();
    assert_eq!(&maze_fixture[..8], b"PMMAZV1\0");
    let maze_records = &maze_fixture[8..];
    assert_eq!(maze_records.len(), 590 * 2119);
    let mut maze_counts = [0usize; 4];
    for record in maze_records.chunks_exact(2119) {
        assert!(record[0] < 4);
        maze_counts[record[0] as usize] += 1;
        let access_count = u16::from_le_bytes([record[2117], record[2118]]);
        assert!(access_count <= 596);
        if record[0] == 0 {
            assert_eq!(access_count, 596);
        }
        if record[0] == 2 {
            assert_eq!(access_count, 244);
        }
        if record[0] == 3 {
            assert_eq!(access_count, 0);
        }
    }
    assert_eq!(maze_counts, [41, 266, 258, 25]);
    let ghost_source = format!(
        "{PRELUDE}\nstatic uint8_t native_neighbor_read(uint16_t address);\n\
         #define ARCADE_VIDEO_READ(address) native_neighbor_read((address))\n\
         {GAME}\n{NATIVE_SUPPORT}\n{WRAPPER}"
    );
    fs::write(directory.join("ghost-source.c"), &ghost_source).unwrap();
    verify_host_wrapper(
        &ghost_source,
        records,
        &directory,
        "ghost",
        "arcade_test",
        24,
        7,
    );
    let scheduler_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{SCHEDULER_WRAPPER}");
    fs::write(directory.join("scheduler-source.c"), &scheduler_source).unwrap();
    verify_host_wrapper(
        &scheduler_source,
        scheduler_records,
        &directory,
        "scheduler",
        "arcade_scheduler_test",
        132,
        129,
    );
    let movement_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{MOVEMENT_WRAPPER}");
    fs::write(directory.join("movement-source.c"), &movement_source).unwrap();
    verify_host_wrapper(
        &movement_source,
        movement_records,
        &directory,
        "movement",
        "arcade_movement_test",
        114,
        111,
    );
    let player_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{PLAYER_WRAPPER}");
    fs::write(directory.join("player-source.c"), &player_source).unwrap();
    verify_host_wrapper(
        &player_source,
        player_records,
        &directory,
        "player",
        "arcade_player_test",
        134,
        132,
    );
    let interaction_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{INTERACTION_WRAPPER}");
    fs::write(directory.join("interaction-source.c"), &interaction_source).unwrap();
    verify_host_wrapper(
        &interaction_source,
        interaction_records,
        &directory,
        "interaction",
        "arcade_interaction_test",
        159,
        158,
    );
    let scoring_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{SCORING_WRAPPER}");
    fs::write(directory.join("scoring-source.c"), &scoring_source).unwrap();
    verify_host_wrapper(
        &scoring_source,
        scoring_records,
        &directory,
        "scoring",
        "arcade_scoring_test",
        121,
        117,
    );
    let lifecycle_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{LIFECYCLE_WRAPPER}");
    fs::write(directory.join("lifecycle-source.c"), &lifecycle_source).unwrap();
    verify_host_wrapper(
        &lifecycle_source,
        lifecycle_records,
        &directory,
        "lifecycle",
        "arcade_lifecycle_test",
        147,
        145,
    );
    let startup_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{STARTUP_WRAPPER}");
    fs::write(directory.join("startup-source.c"), &startup_source).unwrap();
    verify_host_wrapper(
        &startup_source,
        startup_records,
        &directory,
        "startup",
        "arcade_startup_test",
        214,
        214,
    );
    let sequence_source = format!("{PRELUDE}\n{GAME}\n{NATIVE_SUPPORT}\n{SEQUENCE_WRAPPER}");
    fs::write(directory.join("sequence-source.c"), &sequence_source).unwrap();
    verify_host_wrapper(
        &sequence_source,
        sequence_records,
        &directory,
        "sequence",
        "arcade_sequence_test",
        204,
        196,
    );
    let maze_source = format!("{MAZE_PRELUDE}\n{GAME}\n{MAZE_WRAPPER}");
    fs::write(directory.join("maze-source.c"), &maze_source).unwrap();
    verify_host_wrapper(
        &maze_source,
        maze_records,
        &directory,
        "maze",
        "arcade_maze_test",
        1059,
        1060,
    );
    // Use Python's standard SHA-256 implementation; the compiler has no hash
    // dependency. Keep source/reference identities alongside native artifacts.
    let hashes = execute(
        Command::new("python3")
            .current_dir(root.join("ports/arcade/pacman/tests"))
            .args([
                "-B",
                "-c",
                r#"
import hashlib, sys
from pathlib import Path
from verified_reference import verified_program_bytes

print(hashlib.sha256(verified_program_bytes()).hexdigest(), "Pac-Man verified 16 KiB CPU program")
for path in sys.argv[1:]:
    print(hashlib.sha256(Path(path).read_bytes()).hexdigest(), path)
"#,
            ])
            .arg(directory.join("maze-source.c"))
            .arg(directory.join("ghost-source.c"))
            .arg(directory.join("lifecycle-source.c"))
            .arg(directory.join("startup-source.c"))
            .arg(directory.join("sequence-source.c"))
            .arg(directory.join("scoring-source.c"))
            .arg(directory.join("interaction-source.c"))
            .arg(directory.join("player-source.c"))
            .arg(directory.join("movement-source.c"))
            .arg(directory.join("scheduler-source.c"))
            .arg(root.join("ports/arcade/pacman/pacman_arcade.c"))
            .arg(root.join("compiler/include/cc8b.h"))
            .arg(directory.join("original-z80-records.bin"))
            .arg(directory.join("original-scheduler-records.bin"))
            .arg(directory.join("original-movement-records.bin"))
            .arg(directory.join("original-player-records.bin"))
            .arg(directory.join("original-interaction-records.bin"))
            .arg(directory.join("original-scoring-records.bin"))
            .arg(directory.join("original-lifecycle-records.bin"))
            .arg(directory.join("original-startup-records.bin"))
            .arg(directory.join("original-sequence-records.bin"))
            .arg(directory.join("original-maze-records.bin"))
            .arg(directory.join("original-maze-records.bin.access.bin")),
    );
    fs::write(directory.join("sha256.txt"), hashes).unwrap();
    let mut report = String::from(
        "boundary,variant,records,code_bytes,rodata_bytes,min_cycles,mean_cycles,max_cycles,total_cycles\n",
    );
    for optimized in [false, true] {
        report.push_str(&run_native(
            &ghost_source,
            records,
            &directory.join("ghost"),
            optimized,
            "arcade_test",
            24,
            7,
        ));
        report.push_str(&run_native(
            &scheduler_source,
            scheduler_records,
            &directory.join("scheduler"),
            optimized,
            "arcade_scheduler_test",
            132,
            129,
        ));
        report.push_str(&run_native(
            &movement_source,
            movement_records,
            &directory.join("movement"),
            optimized,
            "arcade_movement_test",
            114,
            111,
        ));
        report.push_str(&run_native(
            &player_source,
            player_records,
            &directory.join("player"),
            optimized,
            "arcade_player_test",
            134,
            132,
        ));
        report.push_str(&run_native(
            &interaction_source,
            interaction_records,
            &directory.join("interaction"),
            optimized,
            "arcade_interaction_test",
            159,
            158,
        ));
        report.push_str(&run_native(
            &scoring_source,
            scoring_records,
            &directory.join("scoring"),
            optimized,
            "arcade_scoring_test",
            121,
            117,
        ));
        report.push_str(&run_native(
            &lifecycle_source,
            lifecycle_records,
            &directory.join("lifecycle"),
            optimized,
            "arcade_lifecycle_test",
            147,
            145,
        ));
        report.push_str(&run_native(
            &startup_source,
            startup_records,
            &directory.join("startup"),
            optimized,
            "arcade_startup_test",
            214,
            214,
        ));
        report.push_str(&run_native(
            &sequence_source,
            sequence_records,
            &directory.join("sequence"),
            optimized,
            "arcade_sequence_test",
            204,
            196,
        ));
        report.push_str(&run_native(
            &maze_source,
            maze_records,
            &directory.join("maze"),
            optimized,
            "arcade_maze_test",
            1059,
            1060,
        ));
    }
    fs::write(directory.join("costs.csv"), &report).unwrap();
    eprintln!(
        "{}Movement operation counts: {movement_counts:?}\nPlayer operation counts: {player_counts:?}\nInteraction operation counts: {interaction_counts:?}\nScoring operation counts: {scoring_counts:?}\nLifecycle operation counts: {lifecycle_counts:?}\nStartup operation counts: {startup_counts:?}\nNative arcade verification:\n{report}Artifacts: {}",
        String::from_utf8_lossy(&log),
        directory.display()
    );
}

#[test]
fn native_speed_records_keep_original_copy_groups_and_all_rom_values() {
    let expressions = [
        "sizeof(arcade_player_patterns_t)",
        "sizeof(arcade_ghost_patterns_t)",
        "sizeof(arcade_phase_thresholds_t)",
        "sizeof(arcade_speed_profile_t)",
        "offsetof(arcade_speed_profile_t, ghost)",
        "offsetof(arcade_speed_profile_t, phase)",
        "offsetof(arcade_game_t, ghost_patterns)-offsetof(arcade_game_t, player_patterns)",
        "offsetof(arcade_game_t, phase_thresholds)-offsetof(arcade_game_t, ghost_patterns)",
    ];
    let mut source = GAME.to_owned();
    let mut roots = vec!["arcade_difficulty_setup".into()];
    for (i, expression) in expressions.iter().enumerate() {
        let name = format!("native_pattern_layout_{i}");
        source += &format!("\nuint16_t {name}(void) {{ return {expression}; }}\n");
        roots.push(name);
    }
    let original = execute(
        Command::new("python3")
            .current_dir(Path::new(env!("CARGO_MANIFEST_DIR")).join(".."))
            .args(["-B", "-c", "import sys; from verified_reference import verified_program_bytes; sys.stdout.buffer.write(verified_program_bytes()[0x330f:0x3435])"]),
    );
    assert_eq!(original.len(), 7 * 42);
    let mut expected = Vec::new();
    for record in original.chunks_exact(42) {
        // ROM masks store the high word first. Native uint32_t uses ordinary
        // little-endian bytes; the seven original phase words need no swap.
        for mask in record[..28].chunks_exact(4) {
            expected.extend_from_slice(&[mask[2], mask[3], mask[0], mask[1]]);
        }
        expected.extend_from_slice(&record[28..]);
    }
    for optimized in [false, true] {
        let program = c99::compile(&source, &[], &roots, optimized).unwrap();
        let object = |name: &str| program.objects.iter().find(|o| o.name == name).unwrap();
        if optimized {
            let layout: Vec<_> = roots[1..]
                .iter()
                .map(|name| {
                    let function = program.functions.iter().find(|f| &f.name == name).unwrap();
                    let constants: HashMap<_, _> = function
                        .instructions
                        .iter()
                        .filter_map(|inst| {
                            if let c99::ir::Inst::Const { dst, value } = inst {
                                Some((*dst, *value))
                            } else {
                                None
                            }
                        })
                        .collect();
                    function
                        .instructions
                        .iter()
                        .find_map(|inst| {
                            if let c99::ir::Inst::Return(Some(value)) = inst {
                                constants.get(value).copied()
                            } else {
                                None
                            }
                        })
                        .expect("target layout must fold to a constant")
                })
                .collect();
            assert_eq!(layout, [16, 12, 14, 42, 16, 28, 16, 48]);
        }
        let profiles = object("arcade_speed_profiles");
        assert!(profiles.read_only);
        assert!(profiles.relocations.is_empty());
        assert_eq!(profiles.data, expected, "optimized={optimized}");
    }
}
