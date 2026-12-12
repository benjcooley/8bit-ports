/* ROM-free self-test for impossible_mission_c64.c.
 * Runs identically under host C compilers (Clang, GCC) and natively when
 * compiled with cc8b for 6502 and Z80. */
#include "../impossible_mission_c64.c"

uint8_t im_selftest(void)
{
    uint16_t i;
    uint8_t seen_room[IM_ROOM_COUNT];
    uint8_t seen_piece[IM_PIECE_COUNT];
    uint8_t snooze_count = 0u;
    uint8_t lift_count = 0u;
    uint8_t orig[IM_CARD_BYTES];

    im_reset(0x37u);

    /* 1. Bit-reversal table ($C500) invariants. */
    if (im_bitrev[0x00u] != 0x00u || im_bitrev[0xffu] != 0xffu) return 1u;
    if (im_bitrev[0x01u] != 0x80u || im_bitrev[0x80u] != 0x01u) return 2u;
    if (im_bitrev[0xb4u] != 0x2du) return 3u;
    for (i = 0u; i < 256u; ++i) {
        if (im_bitrev[im_bitrev[i]] != (uint8_t)i) return 4u;
    }

    /* 2. Piece offset math ($82AB). */
    if (im_piece_addr(0u) != 0x5c50u) return 5u;
    if (im_piece_addr(1u) != 0x5ce0u) return 6u;
    if (im_piece_addr(5u) != 0x5f20u) return 7u;

    /* 3. Complex generator ($B2B3): all 32 rooms placed exactly once. */
    for (i = 0u; i < IM_ROOM_COUNT; ++i) seen_room[i] = 0u;
    for (i = 0u; i < IM_GRID_BYTES; ++i) {
        uint8_t r = im_room_grid[i];
        if (r != 0xffu) {
            if (r >= IM_ROOM_COUNT || seen_room[r] != 0u) return 8u;
            seen_room[r] = 1u;
        }
    }
    for (i = 0u; i < IM_ROOM_COUNT; ++i) {
        if (seen_room[i] != 1u) return 9u;
    }
    /* After $72A2 scrolls 17 rows, elev_y advances by 17/6 = 2 -> $BA, step = 5. */
    if (im_state.elev_x != 0x6bu || im_state.elev_y != 0xbau) return 10u;
    if (im_state.shaft_step != 5u || im_state.top_cap != 1u) return 11u;
    if (im_sprites[0].x != 0x00a0u || im_sprites[7].x != 0x00acu) return 23u;
    /* Pocket computer top-left border and cleared window checks. */
    if (im_screen[0x0258u] != 0x54u || im_screen[0x0286u] != IM_BLANK_TILE) return 24u;

    /* 4. Furniture distribution ($B263): 36 unique pieces + 9 snooze + 9 lift. */
    for (i = 0u; i < IM_PIECE_COUNT; ++i) seen_piece[i] = 0u;
    for (i = 0u; i < IM_FURN_UNIQUE; ++i) {
        uint8_t v = im_furniture[i];
        if (v < IM_PIECE_COUNT) {
            if (seen_piece[v] != 0u) return 12u;
            seen_piece[v] = 1u;
        } else if (v == IM_ITEM_SNOOZE) {
            ++snooze_count;
        } else if (v == IM_ITEM_LIFT) {
            ++lift_count;
        } else if (v != IM_ITEM_EMPTY) {
            return 13u;
        }
    }
    for (i = 0u; i < IM_PIECE_COUNT; ++i) {
        if (seen_piece[i] != 1u) return 14u;
    }
    if (snooze_count != 9u || lift_count != 9u) return 15u;

    /* 5. Puzzle piece flips ($7934, $7999): double vertical & double horizontal
     * flip must restore all 144 bytes identically. */
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        im_piece_work[i] = im_cards[i];
        orig[i] = im_cards[i];
    }
    im_flip_piece_v(0u);
    im_flip_piece_v(0u);
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        if (im_piece_work[i] != orig[i]) return 16u;
    }
    im_flip_piece_h(0u);
    im_flip_piece_h(0u);
    for (i = 0u; i < IM_CARD_BYTES; ++i) {
        if (im_piece_work[i] != orig[i]) return 17u;
    }

    /* 6. 6-hour BCD game clock ($8398, $83C2) rollover and 06:00 timeout. */
    if (im_state.clock_hour != 0x12u || im_state.timeout != 0u) return 18u;
    im_state.clock_min = 0x59u;
    im_state.clock_sec = 0x59u;
    im_state.clock_frame = 59u;
    im_clock_tick();
    if (im_state.clock_hour != 0x01u || im_state.clock_min != 0x00u ||
        im_state.clock_sec != 0x00u || im_state.hours_elapsed != 1u) {
        return 19u;
    }
    /* Death penalty (+10 min) across 05:55 -> 06:05 sets timeout ($FF). */
    im_state.clock_hour = 0x05u;
    im_state.clock_min = 0x55u;
    im_clock_add_minutes(0x10u);
    if (im_state.clock_hour != 0x06u || im_state.clock_min != 0x05u ||
        im_state.timeout != 0xffu) {
        return 20u;
    }

    /* 7. Logical 60 Hz frame tick ($82F6..$836A). */
    im_state.in_room = 0u;
    im_state.sfx_timer = 1u;
    im_tick();
    if (im_state.sfx_stop_count != 1u || im_state.frame != 1u ||
        im_state.tick_aux != 1u) {
        return 21u;
    }
    im_state.in_room = 1u;
    im_tick();
    if (im_state.room_ai_ticks != 1u || im_state.frame != 2u) {
        return 22u;
    }

    /* 8. Agent 28-pose hitbox ($8C46..$8CC2) and room collision ($94FA). */
    im_sprites[1].x = 0x00acu;
    im_sprites[1].y = 0x6au;
    im_state.agent_pose = 0x0eu;
    im_state.elev_dir = 0x80u;
    if (im_agent_top() != 0x6cu || im_agent_bottom() != 0x87u) return 25u;
    if (im_agent_left() != 0x00b1u || im_agent_right() != 0x00bcu) return 26u;
    /* Orb directly on top of agent kills agent; orb closer to robot disables orb. */
    im_state.in_room = 1u;
    im_state.agent_dying = 0u;
    im_state.room_mode = 0u;
    im_state.jump_state = 0xffu;
    im_state.orb_active = 0x10u;
    im_state.invuln = 0u;
    im_state.timeout = 0u;
    im_state.robot_list_end = 0u; /* 1 robot at sprite 4 */
    im_sprites[0].x = 0x00acu;
    im_sprites[0].y = 0x70u;
    im_sprites[0].flags = IM_SPR_ENABLED;
    im_sprites[4].x = 0x0030u;
    im_sprites[4].y = 0x30u;
    im_sprites[4].flags = IM_SPR_ENABLED;
    im_check_room_collision(0x03u);
    if (im_state.timeout != 0x01u || im_state.orb_active != 0xffu) return 27u;
    /* Move robot 4 right onto orb -> orb-vs-robot, agent survives! */
    im_state.timeout = 0u;
    im_state.jump_state = 0xffu;
    im_state.orb_active = 0x10u;
    im_sprites[0].flags = IM_SPR_ENABLED;
    im_sprites[4].x = 0x00acu;
    im_sprites[4].y = 0x70u;
    im_check_room_collision(0x11u);
    if (im_state.timeout != 0u || (im_sprites[0].flags & IM_SPR_ENABLED) != 0u) return 28u;

    /* 9. Elevator cab controller ($3A15..$3AC5): move down, ramp pitch, decay. */
    im_reset(0x37u);
    im_sprites[1].x = 0x00acu;
    im_state.agent_pose = 0x0eu;
    im_elevator_step(IM_JOY_DOWN, 0x37u);
    if (im_state.elev_pitch_a != 4u || im_state.elev_pitch_b != 3u ||
        im_state.elev_motor_on != 1u) {
        return 29u;
    }

    return 0u;
}

#ifndef __EIGHTBIT__
int main(void)
{
    return im_selftest() == 0u ? 0 : 1;
}
#endif
