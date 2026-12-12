/* Host differential tests: translated C versus original instruction bytes. */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void test_video_write(uint16_t address, uint8_t value);
static uint8_t test_video_read(uint16_t address);
#define ARCADE_VIDEO_READ(address) test_video_read((address))
#define ARCADE_VIDEO_WRITE(address,value) test_video_write((address),(value))
#include "../pacman_arcade.c"
#include "state_bridge.h"
#include "../../../tests/support/z80_subset.h"
#include "reference_bytes.h" /* Generated in a temporary build directory. */

static z80_t cpu;
static uint32_t checks;
static uint32_t oracle_calls;
static uint32_t random_state = 0x805a1ce1u;
static FILE *fixture;
static uint8_t emit_record;
static uint32_t fixture_records;
static FILE *scheduler_fixture;
static uint32_t scheduler_records;
static FILE *movement_fixture;
static uint32_t movement_records;

static void check(uint8_t condition, const char *what, uint32_t a, uint32_t b)
{
    ++checks;
    if (condition == 0u) {
        fprintf(stderr, "%s: case %" PRIu32 ", %" PRIu32 " (check %" PRIu32 ")\n",
                what, a, b, checks);
        exit(1);
    }
}

static uint32_t random_word(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static uint16_t coord_word(arcade_coord_t value)
{
    return (uint16_t)((uint16_t)value.row | ((uint16_t)value.column << 8));
}

static arcade_coord_t coord(uint16_t value)
{
    arcade_coord_t result = { (uint8_t)value, (uint8_t)(value >> 8) };
    return result;
}

static void call(uint16_t entry)
{
    ++oracle_calls;
    z80_call(&cpu, entry);
}

/* Record the original tile reads rather than predicting them in the test.
 * Reverse directions must never reach the LD A,(HL) at $2998. */
static void call_steering(uint16_t entry)
{
    uint16_t reads[4];
    uint8_t count=0u;
    cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entry;cpu.instructions=0u;
    while(cpu.pc!=0xffffu) {
        if(cpu.instructions>10000u)abort();
        if(cpu.pc==0x2998u) {
            if(count>=4u)abort();
            reads[count++]=z80_hl(&cpu);
        }
        z80_step(&cpu);
    }
    ++oracle_calls;
    check((uint8_t)(cpu.sp==0x6000u),"steering original stack",entry,0u);
    check((uint8_t)(count==3u && bridge_neighbor_read_count==count),
          "three nonreverse tile reads",entry,bridge_neighbor_read_count);
    check((uint8_t)(memcmp(reads,bridge_neighbor_reads,count*sizeof reads[0])==0),
          "original ordered steering tile reads",entry,0u);
}

static void oracle_self_checks(void)
{
    /* Carry behavior matters to square, distance comparison, and the address
     * converter. Check each of those instruction mechanisms independently.
     */
    static const uint8_t carry[] = {
        0x3e, 0xff, 0xc6, 0x01, /* LD A,255; ADD A,1 -> zero/carry */
        0x0e, 0x01, 0x0d,       /* LD C,1; DEC C preserves carry */
        0x21, 0xff, 0xff,       /* LD HL,$FFFF */
        0x11, 0x01, 0x00, 0x19, /* LD DE,1; ADD HL,DE keeps Z */
        0xc9
    };
    static const uint8_t subtract[] = {
        0x21, 0x00, 0x00, 0x11, 0x00, 0x00,
        0x3e, 0x00, 0xd6, 0x01, /* borrow */
        0xed, 0x52, 0xc9        /* SBC HL,DE includes borrow */
    };
    static const uint8_t shifts[] = {
        0x26, 0x80, 0xcb, 0x24, /* SLA H -> zero/carry */
        0x06, 0x00, 0xcb, 0x10, /* RL B -> 1, carryclear */
        0x3e, 0x01, 0xcb, 0x3f, /* SRL A -> zero/carry */
        0xcb, 0x47, 0xc9        /* BIT 0,A preserves carry */
    };
    memset(cpu.executable + 0x7000u, 1, 64u);
    memcpy(cpu.memory + 0x7000u, carry, sizeof carry);
    call(0x7000u);
    check((uint8_t)(cpu.a == 0u && z80_hl(&cpu) == 0u &&
                   (cpu.f & (Z80_S | Z80_C | Z80_Z)) == (Z80_C | Z80_Z)),
          "oracle carry", 0u, 0u);
    memcpy(cpu.memory + 0x7000u, subtract, sizeof subtract);
    call(0x7000u);
    check((uint8_t)(z80_hl(&cpu) == 0xffffu && (cpu.f & (Z80_C | Z80_Z)) == Z80_C),
          "oracle borrow", 0u, 0u);
    memcpy(cpu.memory + 0x7000u, shifts, sizeof shifts);
    call(0x7000u);
    check((uint8_t)(cpu.b == 1u && cpu.a == 0u &&
                   (cpu.f & (Z80_S | Z80_C | Z80_Z)) == (Z80_C | Z80_Z)),
          "oracle shifts", 0u, 0u);
}

static void coordinate_and_distance_tests(void)
{
    uint32_t value;
    for (value = 0u; value < 256u; ++value) {
        cpu.a = (uint8_t)value;
        call(0x2a12u);
        check((uint8_t)(arcade_square((uint8_t)value) == z80_hl(&cpu)),
              "square", value, 0u);
    }
    for (value = 0u; value < 65536u; ++value) {
        arcade_coord_t a = coord((uint16_t)value);
        arcade_coord_t b = { a.column, a.row };
        arcade_coord_t result;
        uint16_t distance;
        z80_set_hl(&cpu, (uint16_t)value);
        call(0x2018u);
        result = arcade_pixel_to_tile(a);
        check((uint8_t)(coord_word(result) == z80_hl(&cpu)),
              "pixel coordinate", value, 0u);

        z80_set_hl(&cpu, (uint16_t)value);
        cpu.a = 0xa5u; cpu.f = Z80_C | Z80_Z;
        z80_set_bc(&cpu, 0x1234u);
        call(0x202du);
        check((uint8_t)(arcade_tile_address(a) == z80_hl(&cpu)),
              "tile address", value, 0u);
        check((uint8_t)(cpu.a == 0xa5u && cpu.f == (Z80_C | Z80_Z) &&
                       z80_bc(&cpu) == 0x1234u), "address preserves AF/BC", value, 0u);

        cpu.ix = 0x4d80u; cpu.iy = 0x4d82u;
        z80_store_word(&cpu, cpu.ix, coord_word(a));
        z80_store_word(&cpu, cpu.iy, coord_word(b));
        call(0x2000u);
        result = arcade_add_coord(a, b);
        check((uint8_t)(coord_word(result) == z80_hl(&cpu)),
              "independent byte addition", value, 0u);

        call(0x29eau);
        distance = arcade_distance_squared(a, b);
        check((uint8_t)(distance == z80_hl(&cpu)), "unsigned distance", value, 0u);
        b.row = 0u; b.column = 0u;
        z80_store_word(&cpu, cpu.iy, 0u);
        call(0x29eau);
        check((uint8_t)(arcade_distance_squared(a, b) == z80_hl(&cpu)),
              "all differences and final word wrap", value, 0u);
    }
    for (value = 0u; value < 65536u; ++value) {
        arcade_coord_t a = coord((uint16_t)random_word());
        arcade_coord_t b = coord((uint16_t)random_word());
        cpu.ix = 0x4d80u; cpu.iy = 0x4d82u;
        z80_store_word(&cpu, cpu.ix, coord_word(a));
        z80_store_word(&cpu, cpu.iy, coord_word(b));
        call(0x29eau);
        check((uint8_t)(arcade_distance_squared(a, b) == z80_hl(&cpu)),
              "arbitrary translated positions", value, coord_word(a));
    }
}

static void load_state(const arcade_target_state_t *state)
{
    uint8_t ghost;
    for (ghost = 0u; ghost < 4u; ++ghost) {
        z80_store_word(&cpu, (uint16_t)(0x4d0au + ghost * 2u),
                       coord_word(state->ghost_tile[ghost]));
        cpu.memory[0x4d2cu + ghost] = state->direction[ghost];
    }
    z80_store_word(&cpu, 0x4d39u, coord_word(state->player_tile));
    z80_store_word(&cpu, 0x4d1cu, coord_word(state->player_step));
    cpu.memory[0x4dc1u] = state->mode;
    cpu.memory[0x4db6u] = state->blinky_force_chase;
    cpu.memory[0x4e04u] = state->game_state;
}

static void projected_target_tests(void)
{
    arcade_target_state_t state;
    uint32_t value;
    uint8_t direction;
    memset(&state, 0, sizeof state);
    state.mode = 1u;
    for (direction = 0u; direction < 4u; ++direction) {
        state.player_step = coord(z80_word(&cpu, (uint16_t)(0x32ffu + direction * 2u)));
        for (value = 0u; value < 65536u; ++value) {
            arcade_coord_t target;
            state.player_tile = coord((uint16_t)value);
            state.ghost_tile[ARCADE_BLINKY] = coord((uint16_t)(value ^ 0xa55au));
            load_state(&state);
            ++oracle_calls;
            z80_run_until(&cpu, 0x278eu, 0x2799u);
            target = bridge_ghost_target(&state, ARCADE_PINKY);
            check((uint8_t)(coord_word(target) == z80_de(&cpu)),
                  "Pinky packed carry", value, direction);
            ++oracle_calls;
            z80_run_until(&cpu, 0x27cbu, 0x27e1u);
            target = bridge_ghost_target(&state, ARCADE_INKY);
            check((uint8_t)(coord_word(target) == z80_de(&cpu)),
                  "Inky packed carry and byte reflection", value, direction);
        }
    }
    state.player_tile = coord(0x3028u);
    state.player_step = coord(0x00ffu);
    check((uint8_t)(coord_word(bridge_ghost_target(&state, ARCADE_PINKY)) == 0x3424u),
          "up targeting retains four-column quirk", 0u, 0u);
}

/* Independent address and neighbor calculation here is intentionally obtained
 * by executing $2000 and $202D, rather than reusing the translated helpers.
 */
static void install_neighbors(arcade_coord_t position, const uint8_t tiles[4])
{
    uint8_t direction;
    uint16_t addresses[4];
    z80_store_word(&cpu, 0x4d80u, coord_word(position));
    for (direction = 0u; direction < 4u; ++direction) {
        cpu.ix = (uint16_t)(0x32ffu + direction * 2u);
        cpu.iy = 0x4d80u;
        call(0x2000u);
        call(0x202du);
        addresses[direction] = z80_hl(&cpu);
    }
    for (direction = 0u; direction < 4u; ++direction) {
        uint8_t other;
        /* These four tile addresses should be distinct for every byte origin. */
        for (other = 0u; other < direction; ++other) {
            check((uint8_t)(addresses[direction] != addresses[other]),
                  "distinct neighbor storage", coord_word(position), direction);
        }
        cpu.memory[addresses[direction]] = tiles[direction];
        bridge_neighbor_addresses[direction] = addresses[direction];
        bridge_neighbor_values[direction] = tiles[direction];
    }
    bridge_neighbors_active=1u;bridge_neighbor_read_count=0u;
}

static void check_steering(arcade_coord_t position, arcade_coord_t target,
                           uint8_t direction, const uint8_t tiles[4])
{
    arcade_steering_t result;
    install_neighbors(position, tiles);
    z80_set_hl(&cpu, coord_word(position));
    z80_set_de(&cpu, coord_word(target));
    cpu.a = direction;
    result = arcade_choose_direction(position, target, direction);
    bridge_neighbors_active=0u;
    call_steering(0x2966u);
    check((uint8_t)(result.direction == cpu.a), "steering direction",
          coord_word(position), coord_word(target));
    check((uint8_t)(coord_word(result.step) == z80_hl(&cpu)), "steering step",
          direction, coord_word(target));
    check((uint8_t)(result.distance_squared == z80_word(&cpu, 0x4d44u)),
          "steering distance", direction, coord_word(target));
    check((uint8_t)(coord_word(result.target) == z80_word(&cpu, 0x4d40u)),
          "steering target", direction, coord_word(target));
    check((uint8_t)(cpu.memory[0x4dc7u] == 4u), "four direction candidates", 0u, 0u);
}

static void steering_tests(void)
{
    static const uint16_t positions[] = {
        0x0000u, 0xffffu, 0x00ffu, 0xff00u, 0x2020u, 0x3b3fu,
        0x3028u, 0x1f1fu, 0x80ffu, 0xff80u, 0x7f80u, 0x4040u
    };
    uint32_t sample;
    uint8_t mask, direction;
    uint8_t tiles[4];
    for (sample = 0u; sample < sizeof positions / sizeof positions[0]; ++sample) {
        for (mask = 0u; mask < 16u; ++mask) {
            for (direction = 0u; direction < 4u; ++direction) {
                uint8_t candidate;
                uint8_t target;
                for (candidate = 0u; candidate < 4u; ++candidate) {
                    tiles[candidate] = (mask & (1u << candidate)) != 0u ? 0xffu : 0x1bu;
                }
                for (target = 0u; target < sizeof positions / sizeof positions[0]; ++target) {
                    check_steering(coord(positions[sample]), coord(positions[target]),
                                   direction, tiles);
                }
            }
        }
    }
    for (sample = 0u; sample < 256u; ++sample) {
        uint8_t changed;
        for (changed = 0u; changed < 4u; ++changed) {
            for (direction = 0u; direction < 4u; ++direction) {
                memset(tiles, 0xc0, sizeof tiles);
                tiles[changed] = (uint8_t)sample;
                check_steering(coord(0x3028u), coord(0x3028u), direction, tiles);
            }
        }
    }
    memset(tiles, 0, sizeof tiles);
    bridge_neighbors_install(coord(0x3028u),tiles);
    check((uint8_t)(arcade_choose_direction(coord(0x3028u), coord(0x3028u),
                                           ARCADE_UP).direction == ARCADE_UP),
          "equal-distance priority selects up", 0u, 0u);
    bridge_neighbors_install(coord(0x3028u),tiles);
    check((uint8_t)(arcade_choose_direction(coord(0x3028u), coord(0x3028u),
                                           ARCADE_DOWN).direction == ARCADE_LEFT),
          "reverse exclusion before equal-distance priority", 0u, 0u);
    memset(tiles, 0xc0, sizeof tiles);
    for (direction = 0u; direction < 4u; ++direction) {
        arcade_steering_t result;
        bridge_neighbors_install(coord(0x3028u),tiles);
        result = arcade_choose_direction(coord(0x3028u),coord(0xffffu),direction);
        check((uint8_t)(result.direction == direction && result.distance_squared == 0xffffu),
              "all blocked preserves original direction", direction, 0u);
    }
    bridge_neighbors_active=0u;
}

static void check_command(const arcade_target_state_t *state, uint8_t ghost,
                          const uint8_t tiles[4])
{
    static const uint16_t entries[4] = { 0x2730u, 0x276cu, 0x27a9u, 0x27f1u };
    arcade_steering_t result;
    arcade_task_event_t event = { ARCADE_QUEUED_TASK, (uint8_t)(ghost + 8u), 0xa5u };
    install_neighbors(state->ghost_tile[ghost], tiles);
    load_state(state);
    check(bridge_dispatch_ghost(state, &event, tiles, &result),
          "queued ghost dispatch boundary", ghost, 0u);
    call_steering(entries[ghost]);
    check((uint8_t)(result.direction == cpu.memory[0x4d2cu + ghost]),
          "full command direction", ghost, state->game_state);
    check((uint8_t)(coord_word(result.step) ==
                   z80_word(&cpu, (uint16_t)(0x4d1eu + ghost * 2u))),
          "full command vector", ghost, state->mode);
    check((uint8_t)(coord_word(result.target) == z80_word(&cpu, 0x4d40u)),
          "full command target", ghost, coord_word(state->player_tile));
    check((uint8_t)(result.distance_squared == z80_word(&cpu, 0x4d44u)),
          "full command best distance", ghost, state->blinky_force_chase);
    if (fixture != NULL && emit_record != 0u) {
        uint8_t record[31];
        uint8_t i;
        /* Canonical input: nineteen scalar state bytes, four tile bytes,
         * ghost ID. Expected output is seven ORIGINAL Z80 result bytes;
         * no translated result or host struct representation is serialized.
         */
        for (i = 0u; i < 4u; ++i) {
            record[i * 2u] = state->ghost_tile[i].row;
            record[i * 2u + 1u] = state->ghost_tile[i].column;
            record[12u + i] = state->direction[i];
            record[19u + i] = tiles[i];
        }
        record[8] = state->player_tile.row;
        record[9] = state->player_tile.column;
        record[10] = state->player_step.row;
        record[11] = state->player_step.column;
        record[16] = state->mode;
        record[17] = state->blinky_force_chase;
        record[18] = state->game_state;
        record[23] = ghost;
        record[24] = cpu.memory[0x4d40u];
        record[25] = cpu.memory[0x4d41u];
        record[26] = cpu.memory[0x4d1eu + ghost * 2u];
        record[27] = cpu.memory[0x4d1fu + ghost * 2u];
        record[28] = cpu.memory[0x4d44u];
        record[29] = cpu.memory[0x4d45u];
        record[30] = cpu.memory[0x4d2cu + ghost];
        check((uint8_t)(fwrite(record, 1, sizeof record, fixture) == sizeof record),
              "write native fixture", fixture_records, 0u);
        ++fixture_records;
    }

}

static void command_tests(void)
{
    arcade_target_state_t state;
    uint8_t tiles[4];
    uint32_t sample;
    uint8_t ghost;
    memset(&state, 0, sizeof state);
    for (sample = 0u; sample < 16384u; ++sample) {
        emit_record = (uint8_t)((sample & 15u) == 0u);
        state.player_tile = coord((uint16_t)random_word());
        state.player_step = coord(z80_word(&cpu, (uint16_t)(0x32ffu + (sample & 3u) * 2u)));
        state.mode = (uint8_t)(sample >> 2);
        state.game_state = sample % 3u == 0u ? 3u : (uint8_t)sample;
        state.blinky_force_chase = sample % 5u == 0u ? (uint8_t)sample : 0u;
        for (ghost = 0u; ghost < 4u; ++ghost) {
            state.ghost_tile[ghost] = coord((uint16_t)random_word());
            state.direction[ghost] = (uint8_t)(random_word() & 3u);
            tiles[ghost] = (uint8_t)random_word();
        }
        for (ghost = 0u; ghost < 4u; ++ghost) check_command(&state, ghost, tiles);
    }
    /* Clyde's distance threshold is strict below 64, not below-or-equal. */
    state.mode = 1u; state.game_state = 3u;
    emit_record = 1u;
    state.player_tile = coord(0x3020u);
    memset(tiles, 0, sizeof tiles);
    for (sample = 0u; sample < 17u; ++sample) {
        arcade_coord_t target;
        state.ghost_tile[ARCADE_CLYDE] = coord((uint16_t)(0x3020u + sample));
        target = bridge_ghost_target(&state, ARCADE_CLYDE);
        check((uint8_t)(coord_word(target) == (sample < 8u ? 0x3b40u : 0x3020u)),
              "Clyde distance boundary", sample, 0u);
        check_command(&state, ARCADE_CLYDE, tiles);
    }
    /* Full-command boundary corpus is also the bounded native fixture: every
     * ghost, wall mask, and direction, including ties and out-of-maze bytes.
     */
    {
        static const uint16_t positions[] = {
            0x0000u, 0xffffu, 0x00ffu, 0xff00u, 0x3028u, 0x3b3fu
        };
        uint8_t origin, target, mask, direction;
        state.mode = 1u; state.game_state = 3u;
        for (origin = 0u; origin < 6u; ++origin) {
            for (target = 0u; target < 6u; ++target) {
                state.player_tile = coord(positions[target]);
                for (mask = 0u; mask < 16u; ++mask) {
                    for (direction = 0u; direction < 4u; ++direction) {
                        state.player_step = coord(z80_word(&cpu,
                            (uint16_t)(0x32ffu + direction * 2u)));
                        for (ghost = 0u; ghost < 4u; ++ghost) {
                            state.ghost_tile[ghost] = coord(positions[origin]);
                            state.direction[ghost] = direction;
                            tiles[ghost] = (mask & (1u << ghost)) != 0u ? 0xc0u : 0x1bu;
                        }
                        for (ghost = 0u; ghost < 4u; ++ghost) check_command(&state, ghost, tiles);
                    }
                }
            }
        }
    }
    /* Timed IDs use a different table. Unknown events leave the output alone. */
    for (sample = 0u; sample < 1280u; ++sample) {
        arcade_task_event_t event;
        arcade_steering_t result;
        event.kind = (uint8_t)(sample >> 8);
        if (event.kind == 4u) event.kind = 255u;
        event.command = (uint8_t)sample; event.parameter = 0xa5u;
        if (event.kind == ARCADE_QUEUED_TASK && event.command >= 8u && event.command <= 11u)
            continue;
        result.target = coord(0x1234u); result.step = coord(0x5678u);
        result.direction = 0x99u; result.distance_squared = 0xabcdu;
        check((uint8_t)(bridge_dispatch_ghost(&state, &event, tiles, &result) == 0u),
              "untranslated event remains unhandled", sample, 0u);
        check((uint8_t)(coord_word(result.target) == 0x1234u &&
                       coord_word(result.step) == 0x5678u && result.direction == 0x99u &&
                       result.distance_squared == 0xabcdu), "unhandled output preserved", sample, 0u);
    }
}

typedef struct {
    arcade_task_queue_t queue;
    arcade_clock_t clock;
    arcade_timed_task_t timers[16];
    arcade_timed_scan_t scan;
    arcade_task_event_t event;
} scheduler_test_t;

/* Canonical scheduler state: ring64/write/read, clock9, timers48, scan2,
 * event3 =128 bytes. No host aggregate bytes are copied into a fixture.
 */
static void scheduler_bytes(const scheduler_test_t *state, uint8_t out[128])
{
    uint8_t i;
    for (i = 0u; i < 32u; ++i) {
        out[i * 2u] = state->queue.slots[i].command;
        out[i * 2u + 1u] = state->queue.slots[i].parameter;
    }
    out[64] = state->queue.write_index; out[65] = state->queue.read_index;
    out[66] = state->clock.forward; out[67] = state->clock.backward;
    for (i = 0u; i < 4u; ++i) out[68u + i] = state->clock.digits[i];
    out[72] = state->clock.cadence;
    out[73] = state->clock.random5; out[74] = state->clock.random13;
    for (i = 0u; i < 16u; ++i) {
        out[75u + i * 3u] = state->timers[i].countdown;
        out[76u + i * 3u] = state->timers[i].command;
        out[77u + i * 3u] = state->timers[i].parameter;
    }
    out[123] = state->scan.next_slot; out[124] = state->scan.cadence;
    out[125] = state->event.kind; out[126] = state->event.command;
    out[127] = state->event.parameter;
}

static void scheduler_load_original(const uint8_t input[128])
{
    memcpy(cpu.memory + 0x4cc0u, input, 64u);
    z80_store_word(&cpu, 0x4c80u, (uint16_t)(0x4cc0u + input[64] * 2u));
    z80_store_word(&cpu, 0x4c82u, (uint16_t)(0x4cc0u + input[65] * 2u));
    memcpy(cpu.memory + 0x4c84u, input + 66u, 9u);
    memcpy(cpu.memory + 0x4c90u, input + 75u, 48u);
}

static uint8_t scheduler_original(uint8_t operation, const uint8_t args[3],
                                  uint8_t output[128])
{
    uint8_t result = 0u;
    ++oracle_calls;
    cpu.sp = 0x6000u;
    if (operation == 0u) {
        z80_run_until(&cpu, 0x2379u, 0x2387u);
    } else if (operation == 1u) {
        z80_set_bc(&cpu, (uint16_t)(((uint16_t)args[0] << 8) | args[1]));
        z80_call(&cpu, 0x0042u);
    } else if (operation == 2u) {
        cpu.pc = 0x238du;
        z80_step(&cpu); z80_step(&cpu); z80_step(&cpu); z80_step(&cpu);
        if (cpu.pc != 0x238du) {
            uint16_t target;
            z80_run_until(&cpu, cpu.pc, 0x23a7u);
            output[125] = ARCADE_QUEUED_TASK;
            output[126] = cpu.a; output[127] = cpu.b; result = 1u;
            /* Execute the actual RST dispatch for every verified table ID.
             * Stop at handler entry; later batches own the handler effects.
             */
            if (cpu.a < 32u) {
                target = z80_word(&cpu, (uint16_t)(0x23a8u + cpu.a * 2u));
                z80_run_until(&cpu, 0x23a7u, target);
                check((uint8_t)(z80_word(&cpu, cpu.sp) == 0x238du),
                      "queue handler return continuation", operation, target);
            }
        }
    } else if (operation == 3u) {
        z80_call(&cpu, 0x01dcu);
    } else if (operation == 4u) {
        memcpy(cpu.memory + 0x7200u, args, 3u);
        z80_push(&cpu, 0x7200u);
        cpu.pc = 0x0030u; cpu.instructions = 0u;
        while (cpu.pc != 0x7200u && cpu.pc != 0x7203u) {
            if (cpu.instructions > 1000u) abort();
            z80_step(&cpu);
        }
        result = (uint8_t)(cpu.pc == 0x7203u);
        check((uint8_t)(cpu.sp == 0x6000u), "timed insertion stack", operation, result);
    } else if (operation == 5u) {
        z80_run_until(&cpu, 0x0221u, 0x022au);
        output[123] = 0u; output[124] = cpu.c;
    } else if (operation == 6u && output[123] < 16u) {
        uint8_t cursor = output[123];
        z80_set_hl(&cpu, (uint16_t)(0x4c90u + cursor * 3u));
        cpu.b = (uint8_t)(16u - cursor); cpu.c = output[124];
        z80_push(&cpu, 0xffffu);
        cpu.pc = 0x022au; cpu.instructions = 0u;
        while (cpu.pc != 0xffffu && cpu.pc != 0x0246u) {
            if (cpu.instructions > 2000u) abort();
            z80_step(&cpu);
        }
        if (cpu.pc == 0x0246u) {
            uint16_t slot = z80_word(&cpu, (uint16_t)(cpu.sp + 2u));
            uint16_t target;
            output[123] = (uint8_t)((slot - 0x4c90u) / 3u + 1u);
            output[125] = ARCADE_TIMED_TASK;
            output[126] = cpu.a; output[127] = cpu.b; result = 1u;
            check((uint8_t)(cpu.a < 10u), "valid timed callback fixture", cpu.a, cursor);
            target = z80_word(&cpu, (uint16_t)(0x0247u + cpu.a * 2u));
            z80_run_until(&cpu, 0x0246u, target);
            check((uint8_t)(z80_word(&cpu, cpu.sp) == 0x025bu),
                  "timed handler return continuation", cursor, target);
        } else output[123] = 16u;
    }
    memcpy(output, cpu.memory + 0x4cc0u, 64u);
    output[64] = (uint8_t)((z80_word(&cpu, 0x4c80u) - 0x4cc0u) / 2u);
    output[65] = (uint8_t)((z80_word(&cpu, 0x4c82u) - 0x4cc0u) / 2u);
    memcpy(output + 66u, cpu.memory + 0x4c84u, 9u);
    memcpy(output + 75u, cpu.memory + 0x4c90u, 48u);
    return result;
}

static uint8_t scheduler_case(scheduler_test_t *state, uint8_t operation,
                              uint8_t a, uint8_t b, uint8_t c, uint8_t record)
{
    uint8_t input[128], expected[129], actual[129], result = 0u;
    uint8_t args[3] = { a, b, c };
    scheduler_bytes(state, input);
    scheduler_load_original(input);
    memcpy(expected, input, sizeof input);
    expected[128] = scheduler_original(operation, args, expected);
    switch (operation) {
    case 0: bridge_queue_init(&state->queue); break;
    case 1: bridge_queue_push(&state->queue, a, b); break;
    case 2: result = bridge_queue_pop(&state->queue, &state->event); break;
    case 3: bridge_clock_tick(&state->clock); break;
    case 4: result = bridge_timed_add(state->timers, a, b, c); break;
    case 5: bridge_timed_begin(&state->scan, &state->clock); break;
    case 6: result = bridge_timed_next(state->timers, &state->scan, &state->event); break;
    default: abort();
    }
    scheduler_bytes(state, actual); actual[128] = result;
    if (memcmp(actual, expected, sizeof actual) != 0) {
        uint16_t i;
        for (i = 0u; i < sizeof actual; ++i) {
            if (actual[i] != expected[i]) fprintf(stderr,
                "scheduler op%u byte%u actual%02x expected%02x args%02x/%02x/%02x\n",
                operation, i, actual[i], expected[i], a, b, c);
        }
        exit(1);
    }
    ++checks;
    if (scheduler_fixture != NULL && record != 0u) {
        uint8_t bytes[261];
        bytes[0] = operation; memcpy(bytes + 1u, args, 3u);
        memcpy(bytes + 4u, input, 128u); memcpy(bytes + 132u, expected, 129u);
        if (fwrite(bytes, 1, sizeof bytes, scheduler_fixture) != sizeof bytes) exit(1);
        ++scheduler_records;
    }
    return result;
}

static void scheduler_tests(void)
{
    scheduler_test_t state;
    uint32_t value;
    uint8_t index, i;
    memset(&state, 0, sizeof state);
    for (i = 0u; i < 32u; ++i) {
        state.queue.slots[i].command = i;
        state.queue.slots[i].parameter = (uint8_t)(i ^ 0xa5u);
    }
    state.event.kind = 0xaau; state.event.command = 0x55u; state.event.parameter = 0x99u;
    scheduler_case(&state, 0u, 0u, 0u, 0u, 1u);
    for (index = 0u; index < 32u; ++index) {
        for (value = 0u; value < 256u; ++value) {
            state.queue.write_index = index;
            scheduler_case(&state, 1u, (uint8_t)value, (uint8_t)(value ^ index), 0u,
                           (uint8_t)(value % 17u == 0u));
            state.queue.read_index = index;
            scheduler_case(&state, 2u, 0u, 0u, 0u, (uint8_t)(value % 17u == 0u));
        }
    }
    /* Producer laps consumer: no capacity guard or read==write empty test. */
    scheduler_case(&state, 0u, 0u, 0u, 0u, 1u);
    for (value = 0u; value < 80u; ++value)
        scheduler_case(&state, 1u, (uint8_t)(value & 31u), (uint8_t)value, 0u, 1u);
    for (value = 0u; value < 40u; ++value)
        scheduler_case(&state, 2u, 0u, 0u, 0u, 1u);

    for (value = 0u; value < 65536u; ++value) {
        state.clock.forward = (uint8_t)value;
        state.clock.backward = (uint8_t)(value >> 8);
        state.clock.random5 = (uint8_t)value;
        state.clock.random13 = (uint8_t)(value >> 8);
        state.clock.digits[0] = (uint8_t)value;
        state.clock.digits[1] = (uint8_t)(value >> 8);
        state.clock.digits[2] = (uint8_t)(value ^ 0x59u);
        state.clock.digits[3] = (uint8_t)((value >> 8) ^ 0x99u);
        scheduler_case(&state, 3u, 0u, 0u, 0u, (uint8_t)(value % 521u == 0u));
    }
    for (index = 0u; index < 4u; ++index) {
        for (value = 0u; value < 256u; ++value) {
            state.clock.digits[0] = 0x95u; state.clock.digits[1] = 0x59u;
            state.clock.digits[2] = 0x59u; state.clock.digits[3] = 0x99u;
            state.clock.digits[index] = (uint8_t)value;
            scheduler_case(&state, 3u, 0u, 0u, 0u, 1u);
        }
    }
    memset(&state.clock, 0, sizeof state.clock);
    for (value = 0u; value < 70000u; ++value) {
        scheduler_case(&state, 3u, 0u, 0u, 0u,
                       (uint8_t)(value < 64u || value % 3600u == 3599u));
    }

    for (index = 0u; index <= 16u; ++index) {
        for (value = 0u; value < 256u; ++value) {
            for (i = 0u; i < 16u; ++i) {
                state.timers[i].countdown = i < index ? 0x41u : 0u;
                state.timers[i].command = (uint8_t)(i % 10u);
                state.timers[i].parameter = (uint8_t)(i ^ 0x5au);
            }
            scheduler_case(&state, 4u, (uint8_t)value, (uint8_t)(value % 10u),
                           (uint8_t)(value ^ 0xa5u), (uint8_t)(value % 17u == 0u));
        }
    }
    for (value = 0u; value < 65536u; ++value) {
        uint8_t cadence = (uint8_t)(value >> 8);
        memset(state.timers, 0, sizeof state.timers);
        index = (uint8_t)((value + cadence) & 15u);
        state.timers[index].countdown = (uint8_t)value;
        state.timers[index].command = (uint8_t)(index % 10u);
        state.timers[index].parameter = (uint8_t)(value ^ cadence);
        state.scan.next_slot = 0u; state.scan.cadence = cadence;
        scheduler_case(&state, 6u, 0u, 0u, 0u,
                       (uint8_t)(cadence < 5u || cadence == 255u));
    }
    /* A callback inserts into both an already visited slot and a later slot.
     * Only the latter fires in the current pass. Cadence changes are deferred.
     */
    memset(state.timers, 0, sizeof state.timers);
    state.clock.cadence = 1u;
    state.timers[2].countdown = 1u; state.timers[2].command = 7u;
    state.timers[7].countdown = 1u; state.timers[7].command = 8u;
    scheduler_case(&state, 5u, 0u, 0u, 0u, 1u);
    check(scheduler_case(&state, 6u, 0u, 0u, 0u, 1u), "first timed event", 0u, 0u);
    check((uint8_t)(state.event.command == 7u && state.scan.next_slot == 3u),
          "timed scan pause", 0u, 0u);
    scheduler_case(&state, 4u, 1u, 9u, 0xaau, 1u); /* inserts earlier slot zero */
    state.timers[4].countdown = 1u; state.timers[4].command = 6u;
    state.clock.cadence = 255u;
    check(scheduler_case(&state, 6u, 0u, 0u, 0u, 1u), "later callback insertion", 0u, 0u);
    check((uint8_t)(state.event.command == 6u && state.scan.cadence == 1u),
          "captured cadence survives callback", 0u, 0u);
    check(scheduler_case(&state, 6u, 0u, 0u, 0u, 1u), "original later timed event", 0u, 0u);
    check((uint8_t)(state.event.command == 8u), "timed events retain slot order", 0u, 0u);
    check((uint8_t)(scheduler_case(&state, 6u, 0u, 0u, 0u, 1u) == 0u),
          "timed scan completion", 0u, 0u);
    check((uint8_t)(state.timers[0].countdown == 1u), "earlier slot not revisited", 0u, 0u);
    scheduler_case(&state, 6u, 0u, 0u, 0u, 1u); /* completed scan is stable */

    /* One uninterrupted original scan executes the actual POP HL/POP BC at
     * $025B after callbacks which clobber both registers. Reconstruction of
     * the scan's public cursor is not used for this test.
     */
    {
        static const uint8_t callback[] = {
            0x01, 0xa5, 0xe3, /* LD BC,$E3A5 */
            0x21, 0x6b, 0xf3, /* LD HL,$F36B */
            0xc9              /* RET to the original $025B continuation */
        };
        uint8_t bytes[128];
        uint8_t events = 0u;
        memset(state.timers, 0, sizeof state.timers);
        state.clock.cadence = 1u;
        state.timers[2].countdown = 1u; state.timers[2].command = 7u;
        state.timers[7].countdown = 1u; state.timers[7].command = 8u;
        bridge_timed_begin(&state.scan, &state.clock);
        scheduler_bytes(&state, bytes); scheduler_load_original(bytes);
        memcpy(cpu.memory + 0x7300u, callback, sizeof callback);
        memset(cpu.executable + 0x7300u, 1, sizeof callback);
        cpu.sp = 0x6000u; z80_push(&cpu, 0xffffu); cpu.pc = 0x0221u;
        ++oracle_calls;
        for (;;) {
            uint16_t target;
            cpu.instructions = 0u;
            while (cpu.pc != 0x0246u && cpu.pc != 0xffffu) {
                if (cpu.instructions > 2000u) abort();
                z80_step(&cpu);
            }
            if (cpu.pc == 0xffffu) break;
            check(bridge_timed_next(state.timers, &state.scan, &state.event),
                  "uninterrupted scan event", events, 0u);
            check((uint8_t)(state.event.command == cpu.a && state.event.parameter == cpu.b),
                  "uninterrupted event identity", events, 0u);
            target = z80_word(&cpu, (uint16_t)(0x0247u + cpu.a * 2u));
            z80_run_until(&cpu, 0x0246u, target);
            if (events == 0u) {
                state.timers[0].countdown = 1u; state.timers[0].command = 9u;
                state.timers[4].countdown = 1u; state.timers[4].command = 6u;
                cpu.memory[0x4c90u] = 1u; cpu.memory[0x4c91u] = 9u;
                cpu.memory[0x4c9cu] = 1u; cpu.memory[0x4c9du] = 6u;
                state.clock.cadence = 255u; cpu.memory[0x4c8au] = 255u;
            }
            z80_run_until(&cpu, 0x7300u, 0x025bu);
            ++events;
        }
        check((uint8_t)(events == 3u && cpu.sp == 0x6000u),
              "callback restoration and balanced stack", events, cpu.sp);
        check((uint8_t)(bridge_timed_next(state.timers, &state.scan, &state.event) == 0u),
              "uninterrupted scan finishes", 0u, 0u);
        scheduler_bytes(&state, bytes);
        check((uint8_t)(memcmp(bytes + 75u, cpu.memory + 0x4c90u, 48u) == 0),
              "callback timer mutations survive original continuation", 0u, 0u);
    }
}

typedef struct {
    arcade_ghost_motion_t ghost;
    arcade_motion_rules_t rules;
    arcade_task_queue_t queue;
} movement_test_t;

static void put_dword(uint8_t *out, uint32_t value)
{
    uint8_t i;
    for (i = 0u; i < 4u; ++i) out[i] = (uint8_t)(value >> (i * 8u));
}

static void movement_bytes(const movement_test_t *state, uint8_t out[110])
{
    const arcade_ghost_motion_t *g = &state->ghost;
    const arcade_motion_rules_t *r = &state->rules;
    uint8_t i;
    out[0]=g->pixel.row; out[1]=g->pixel.column;
    out[2]=g->tile.row; out[3]=g->tile.column;
    out[4]=g->pixel_tile.row; out[5]=g->pixel_tile.column;
    out[6]=g->step.row; out[7]=g->step.column;
    out[8]=g->next_step.row; out[9]=g->next_step.column;
    out[10]=g->direction; out[11]=g->next_direction;
    out[12]=g->state; out[13]=g->inactive; out[14]=g->frightened;
    out[15]=g->reverse_pending; out[16]=g->tunnel;
    put_dword(out+17u,g->normal_pattern);
    put_dword(out+21u,g->frightened_pattern);
    put_dword(out+25u,g->tunnel_pattern);
    out[29]=r->game_substate; out[30]=r->dots_eaten; out[31]=r->clyde_state;
    out[32]=r->elroy1; out[33]=r->elroy2;
    out[34]=r->threshold1; out[35]=r->threshold2;
    put_dword(out+36u,r->elroy1_pattern); put_dword(out+40u,r->elroy2_pattern);
    for (i=0u; i<32u; ++i) {
        out[44u+i*2u]=state->queue.slots[i].command;
        out[45u+i*2u]=state->queue.slots[i].parameter;
    }
    out[108]=state->queue.write_index; out[109]=state->queue.read_index;
}

static void store_pattern(uint16_t address, uint32_t value)
{
    z80_store_word(&cpu,address,(uint16_t)(value >> 16));
    z80_store_word(&cpu,(uint16_t)(address+2u),(uint16_t)value);
}

static uint32_t load_pattern(uint16_t address)
{
    return ((uint32_t)z80_word(&cpu,address) << 16) |
           z80_word(&cpu,(uint16_t)(address+2u));
}

static void movement_load_original(const movement_test_t *state, uint8_t ghost)
{
    const arcade_ghost_motion_t *g=&state->ghost;
    const arcade_motion_rules_t *r=&state->rules;
    uint8_t i;
    uint16_t pair=(uint16_t)(ghost*2u);
    uint16_t pattern=(uint16_t)(0x4d56u+ghost*12u);
    z80_store_word(&cpu,(uint16_t)(0x4d00u+pair),coord_word(g->pixel));
    z80_store_word(&cpu,(uint16_t)(0x4d0au+pair),coord_word(g->tile));
    z80_store_word(&cpu,(uint16_t)(0x4d31u+pair),coord_word(g->pixel_tile));
    z80_store_word(&cpu,(uint16_t)(0x4d14u+pair),coord_word(g->step));
    z80_store_word(&cpu,(uint16_t)(0x4d1eu+pair),coord_word(g->next_step));
    cpu.memory[0x4d28u+ghost]=g->direction;
    cpu.memory[0x4d2cu+ghost]=g->next_direction;
    cpu.memory[0x4da0u+ghost]=g->state;
    cpu.memory[0x4dacu+ghost]=g->inactive;
    cpu.memory[0x4da7u+ghost]=g->frightened;
    cpu.memory[0x4db1u+ghost]=g->reverse_pending;
    cpu.memory[0x4d99u+ghost]=g->tunnel;
    store_pattern(pattern,g->normal_pattern);
    store_pattern((uint16_t)(pattern+4u),g->frightened_pattern);
    store_pattern((uint16_t)(pattern+8u),g->tunnel_pattern);
    cpu.memory[0x4e02u]=r->game_substate;
    cpu.memory[0x4e0eu]=r->dots_eaten;
    cpu.memory[0x4da3u]=r->clyde_state;
    cpu.memory[0x4db6u]=r->elroy1; cpu.memory[0x4db7u]=r->elroy2;
    cpu.memory[0x4dbbu]=r->threshold1; cpu.memory[0x4dbcu]=r->threshold2;
    store_pattern(0x4d52u,r->elroy1_pattern); store_pattern(0x4d4eu,r->elroy2_pattern);
    for (i=0u;i<32u;++i) {
        cpu.memory[0x4cc0u+i*2u]=state->queue.slots[i].command;
        cpu.memory[0x4cc1u+i*2u]=state->queue.slots[i].parameter;
    }
    z80_store_word(&cpu,0x4c80u,(uint16_t)(0x4cc0u+state->queue.write_index*2u));
    z80_store_word(&cpu,0x4c82u,(uint16_t)(0x4cc0u+state->queue.read_index*2u));
}

static void movement_original_bytes(uint8_t ghost, uint8_t out[110])
{
    static const uint16_t coords[5]={0x4d00u,0x4d0au,0x4d31u,0x4d14u,0x4d1eu};
    static const uint16_t flags[7]={0x4d28u,0x4d2cu,0x4da0u,0x4dacu,0x4da7u,0x4db1u,0x4d99u};
    static const uint16_t rules[7]={0x4e02u,0x4e0eu,0x4da3u,0x4db6u,0x4db7u,0x4dbbu,0x4dbcu};
    uint8_t i;
    for (i=0u;i<5u;++i) {
        out[i*2u]=cpu.memory[coords[i]+ghost*2u];
        out[i*2u+1u]=cpu.memory[coords[i]+ghost*2u+1u];
    }
    for (i=0u;i<7u;++i) out[10u+i]=cpu.memory[flags[i]+ghost];
    for (i=0u;i<3u;++i)
        put_dword(out+17u+i*4u,load_pattern((uint16_t)(0x4d56u+ghost*12u+i*4u)));
    for (i=0u;i<7u;++i) out[29u+i]=cpu.memory[rules[i]];
    put_dword(out+36u,load_pattern(0x4d52u)); put_dword(out+40u,load_pattern(0x4d4eu));
    memcpy(out+44u,cpu.memory+0x4cc0u,64u);
    out[108]=(uint8_t)((z80_word(&cpu,0x4c80u)-0x4cc0u)/2u);
    out[109]=(uint8_t)((z80_word(&cpu,0x4c82u)-0x4cc0u)/2u);
}

static void movement_case(movement_test_t *state, uint8_t operation, uint8_t ghost,
                          uint8_t pixel_color, uint8_t lookahead_color, uint8_t record)
{
    static const uint16_t move_entries[4]={0x1b36u,0x1c4bu,0x1d22u,0x1df9u};
    static const uint16_t reverse_entries[4]={0x1efeu,0x1f25u,0x1f4cu,0x1f73u};
    uint8_t input[110], expected[111], actual[111];
    uint8_t result=0u;
    /* Both API fields name the same original byte when the selected ghost is
     * Clyde. Preserve that identity instead of constructing impossible RAM.
     */
    if (ghost==ARCADE_CLYDE) state->rules.clyde_state=state->ghost.state;
    movement_load_original(state,ghost);
    if (operation==0u) {
        uint16_t pixel_address, lookahead_address;
        z80_set_hl(&cpu,coord_word(state->ghost.pixel_tile)); call(0x2052u);
        pixel_address=z80_hl(&cpu);
        z80_set_hl(&cpu,coord_word(state->ghost.tile)); call(0x2052u);
        lookahead_address=z80_hl(&cpu);
        cpu.memory[pixel_address]=pixel_color;
        cpu.memory[lookahead_address]=lookahead_color;
        /* An aliased pair of color addresses is one byte in the original. */
        pixel_color=cpu.memory[pixel_address]; lookahead_color=cpu.memory[lookahead_address];
    }
    movement_bytes(state,input);
    if (operation==0u) call(move_entries[ghost]);
    else if (operation==1u) call(reverse_entries[ghost]);
    else if (operation==2u) { cpu.a=(uint8_t)(ghost+1u); call(0x1ed0u); result=(uint8_t)(cpu.f&Z80_C); }
    else if (operation==3u) call(0x20d7u);
    else abort();
    movement_original_bytes(ghost,expected); expected[110]=result;
    result=0u;
    if (operation==0u) bridge_ghost_move(&state->ghost,ghost,&state->rules,&state->queue,
                                       pixel_color,lookahead_color);
    else if (operation==1u) bridge_reverse_ghost(&state->ghost,state->rules.game_substate,ghost);
    else if (operation==2u) result=arcade_tunnel_wrap(&state->ghost.tile);
    else bridge_elroy_update(&state->rules);
    movement_bytes(state,actual); actual[110]=result;
    if (memcmp(actual,expected,sizeof actual)!=0) {
        uint8_t i;
        for (i=0u;i<sizeof actual;++i) if (actual[i]!=expected[i])
            fprintf(stderr,"movement op%u ghost%u byte%u actual%02x expected%02x\n",
                    operation,ghost,i,actual[i],expected[i]);
        exit(1);
    }
    ++checks;
    if (movement_fixture!=NULL && record!=0u) {
        uint8_t bytes[225];
        bytes[0]=operation; bytes[1]=ghost; bytes[2]=pixel_color; bytes[3]=lookahead_color;
        memcpy(bytes+4u,input,110u); memcpy(bytes+114u,expected,111u);
        if (fwrite(bytes,1,sizeof bytes,movement_fixture)!=sizeof bytes) exit(1);
        ++movement_records;
    }
}

static void movement_seed(movement_test_t *state)
{
    uint8_t i;
    memset(state,0,sizeof *state);
    state->ghost.pixel=coord(0x8181u); state->ghost.tile=coord(0x3028u);
    state->ghost.pixel_tile=coord(0x3029u);
    state->ghost.step=coord(0xff00u); state->ghost.next_step=coord(0x0001u);
    state->ghost.direction=0u; state->ghost.next_direction=1u;
    state->ghost.state=1u; state->ghost.tunnel=0xa5u;
    state->ghost.normal_pattern=0xa55a1234u;
    state->ghost.frightened_pattern=0x87654321u;
    state->ghost.tunnel_pattern=0xfedcba98u;
    state->rules.elroy1_pattern=0xabcdef12u;
    state->rules.elroy2_pattern=0x98765432u;
    state->rules.dots_eaten=200u; state->rules.threshold1=20u; state->rules.threshold2=10u;
    for (i=0u;i<32u;++i) {
        state->queue.slots[i].command=(uint8_t)(i^0x80u);
        state->queue.slots[i].parameter=(uint8_t)(i^0xa5u);
    }
}

static void movement_tests(void)
{
    static const uint16_t upper_words[5]={0u,1u,0x7fffu,0x8000u,0xffffu};
    movement_test_t state;
    uint32_t value;
    uint8_t ghost, direction, phase;
    for (ghost=0u;ghost<4u;++ghost) {
        for (value=0u;value<256u;++value) {
            movement_seed(&state); state.ghost.tile=coord((uint16_t)((value<<8)|0xffu));
            movement_case(&state,2u,ghost,0u,0u,1u);
        }
        for (direction=0u;direction<4u;++direction) {
            for (value=0u;value<65536u;++value) {
                uint8_t flag=(uint8_t)value, substate=(uint8_t)(value>>8);
                movement_seed(&state); state.ghost.direction=direction;
                state.ghost.reverse_pending=flag; state.rules.game_substate=substate;
                movement_case(&state,1u,ghost,0u,0u,
                    (uint8_t)((flag==0u||flag==1u||flag==255u) &&
                              (substate==0u||substate==0x21u||substate==0x22u||substate==255u)));
            }
        }
    }
    for (phase=0u;phase<2u;++phase) {
        for (value=0u;value<65536u;++value) {
            movement_seed(&state);
            state.rules.dots_eaten=(uint8_t)value; state.rules.clyde_state=1u;
            state.rules.elroy1=phase;
            state.rules.threshold1=(uint8_t)(value>>8);
            state.rules.threshold2=phase!=0u ? (uint8_t)(value>>8) : (uint8_t)~(value>>8);
            movement_case(&state,3u,0u,0u,0u,(uint8_t)(value%257u==0u || value%8191u==0u));
        }
    }
    for (phase=0u;phase<5u;++phase) {
        for (value=0u;value<65536u;++value) {
            uint32_t pattern=((uint32_t)upper_words[phase]<<16)|value;
            uint8_t selection=(uint8_t)((value>>10)%5u);
            uint8_t color=selection==2u ? 0x1bu : 0u;
            movement_seed(&state);
            ghost=selection>=3u ? 0u : (uint8_t)(value&3u);
            state.ghost.frightened=(uint8_t)(selection==1u);
            state.rules.elroy1=(uint8_t)(selection==3u); state.rules.elroy2=(uint8_t)(selection==4u);
            state.ghost.normal_pattern=pattern; state.ghost.frightened_pattern=pattern;
            state.ghost.tunnel_pattern=pattern;
            state.rules.elroy1_pattern=pattern; state.rules.elroy2_pattern=pattern;
            movement_case(&state,0u,ghost,color,0x1au,(uint8_t)(value%4093u==0u));
        }
    }
    for (value=0u;value<65536u;++value) {
        uint8_t color=(value%3u)==0u ? 0x1bu : (uint8_t)random_word();
        uint8_t lookahead=(value%3u)==1u ? 0x1au : (uint8_t)random_word();
        movement_seed(&state); ghost=(uint8_t)(value&3u);
        state.ghost.pixel=coord((uint16_t)random_word());
        state.ghost.tile=coord((uint16_t)random_word());
        state.ghost.pixel_tile=value%17u==0u ? state.ghost.tile : coord((uint16_t)random_word());
        state.ghost.direction=(uint8_t)(random_word()&3u);
        state.ghost.next_direction=(uint8_t)(random_word()&3u);
        state.ghost.step=value%11u==0u ? coord((uint16_t)random_word()) :
            coord(z80_word(&cpu,(uint16_t)(0x32ffu+state.ghost.direction*2u)));
        state.ghost.next_step=coord(z80_word(&cpu,(uint16_t)(0x32ffu+state.ghost.next_direction*2u)));
        state.ghost.state=value%7u==0u ? (uint8_t)random_word() : 1u;
        state.ghost.inactive=value%11u==0u ? (uint8_t)random_word() : 0u;
        state.ghost.frightened=value%3u==0u ? (uint8_t)random_word() : 0u;
        state.ghost.reverse_pending=value%2u==0u ? (uint8_t)random_word() : 0u;
        state.ghost.normal_pattern=random_word(); state.ghost.frightened_pattern=random_word();
        state.ghost.tunnel_pattern=random_word();
        state.rules.elroy1_pattern=random_word(); state.rules.elroy2_pattern=random_word();
        state.rules.game_substate=value%3u==0u ? 0x22u : (uint8_t)random_word();
        state.rules.dots_eaten=(uint8_t)random_word(); state.rules.clyde_state=(uint8_t)random_word();
        state.rules.elroy1=value%2u==0u ? (uint8_t)random_word() : 0u;
        state.rules.elroy2=value%5u==0u ? (uint8_t)random_word() : 0u;
        state.rules.threshold1=(uint8_t)random_word(); state.rules.threshold2=(uint8_t)random_word();
        state.queue.write_index=(uint8_t)(value&31u); state.queue.read_index=(uint8_t)((value>>5)&31u);
        movement_case(&state,0u,ghost,color,lookahead,(uint8_t)(value%257u==0u));
    }
    for (ghost=0u;ghost<4u;++ghost) for (direction=0u;direction<4u;++direction) {
        for (value=0u;value<512u;++value) {
            uint8_t column=(uint8_t)value;
            movement_seed(&state);
            state.ghost.pixel=coord(0x8484u); state.ghost.tile=coord((uint16_t)((value<<8)|0x30u));
            state.ghost.direction=direction; state.ghost.next_direction=(uint8_t)((direction+1u)&3u);
            state.ghost.step=coord(z80_word(&cpu,(uint16_t)(0x32ffu+direction*2u)));
            state.ghost.next_step=coord(z80_word(&cpu,(uint16_t)(0x32ffu+state.ghost.next_direction*2u)));
            state.ghost.reverse_pending=(uint8_t)(value>>8);
            state.ghost.frightened=(uint8_t)(value&1u);
            state.rules.game_substate=(value&2u)!=0u ? 0x22u : 0u;
            state.ghost.normal_pattern=0x80000000u; state.ghost.frightened_pattern=0x80000000u;
            state.queue.write_index=(uint8_t)(value&31u);
            movement_case(&state,0u,ghost,0u,(value&4u)!=0u?0x1au:0u,
                (uint8_t)(column==0x1cu||column==0x1du||column==0x1eu||column==0x20u||
                          column==0x21u||column==0x3au||column==0x3bu||column==0x3du||column==0x3eu));
        }
    }
}

/* Canonical player/collision records never contain host aggregate padding. */
typedef struct {
    arcade_player_motion_t player;
    arcade_player_rules_t rules;
    arcade_task_queue_t queue;
    arcade_collision_t collision;
    uint8_t score_parameter;
} player_test_t;

static FILE *player_fixture;
static uint32_t player_records;
static const uint16_t player_addresses[15] = {
    0x4d08,0x4d09,0x4d12,0x4d13,0x4d39,0x4d3a,0x4d1c,0x4d1d,
    0x4d26,0x4d27,0x4d30,0x4d3c,0x4d9d,0x4d9e,0x4dbf
};
static const uint16_t player_rule_addresses[8] = {
    0x4da6,0x4e0e,0x4e72,0x4e09,0x4e00,0x4e04,0x5000,0x5040
};
static const uint16_t collision_addresses[33] = {
    0x4d31,0x4d32,0x4d33,0x4d34,0x4d35,0x4d36,0x4d37,0x4d38,
    0x4d00,0x4d01,0x4d02,0x4d03,0x4d04,0x4d05,0x4d06,0x4d07,
    0x4dac,0x4dad,0x4dae,0x4daf,0x4da7,0x4da8,0x4da9,0x4daa,
    0x4d08,0x4d09,0x4d39,0x4d3a,0x4da6,0x4da4,0x4da5,0x4dd0,0x4ebc
};

static void player_bytes(const player_test_t *s, uint8_t out[131])
{
    uint8_t i;
    const arcade_player_motion_t *p=&s->player;
    const arcade_player_rules_t *r=&s->rules;
    const arcade_collision_t *c=&s->collision;
    out[0]=p->pixel.row; out[1]=p->pixel.column;
    out[2]=p->tile.row; out[3]=p->tile.column;
    out[4]=p->pixel_tile.row; out[5]=p->pixel_tile.column;
    out[6]=p->step.row; out[7]=p->step.column;
    out[8]=p->next_step.row; out[9]=p->next_step.column;
    out[10]=p->direction; out[11]=p->next_direction; out[12]=p->pause;
    out[13]=p->dots_snapshot; out[14]=p->suppress_interactions;
    for(i=0;i<4u;++i) {
        out[15u+i]=(uint8_t)(p->normal_pattern>>(8u*i));
        out[19u+i]=(uint8_t)(p->frightened_pattern>>(8u*i));
    }
    out[23]=r->frightened; out[24]=r->dots_eaten; out[25]=r->cabinet;
    out[26]=r->current_player; out[27]=r->game_mode; out[28]=r->game_state;
    out[29]=r->input0; out[30]=r->input1;
    for(i=0;i<32u;++i) {
        out[31u+2u*i]=s->queue.slots[i].command;
        out[32u+2u*i]=s->queue.slots[i].parameter;
    }
    out[95]=s->queue.write_index; out[96]=s->queue.read_index;
    for(i=0;i<4u;++i) {
        out[97u+2u*i]=c->ghost_tile[i].row; out[98u+2u*i]=c->ghost_tile[i].column;
        out[105u+2u*i]=c->ghost_pixel[i].row; out[106u+2u*i]=c->ghost_pixel[i].column;
        out[113u+i]=c->inactive[i]; out[117u+i]=c->frightened[i];
    }
    out[121]=c->player_pixel.row; out[122]=c->player_pixel.column;
    out[123]=c->player_tile.row; out[124]=c->player_tile.column;
    out[125]=c->frightened_global; out[126]=c->selected; out[127]=c->lethal;
    out[128]=c->combo; out[129]=c->sound; out[130]=s->score_parameter;
}

static uint16_t player_original_address(arcade_coord_t tile, arcade_coord_t step)
{
    z80_store_word(&cpu,0x7000u,coord_word(tile));
    z80_store_word(&cpu,0x7002u,coord_word(step));
    cpu.ix=0x7000u; cpu.iy=0x7002u; call(0x2000u); call(0x202du);
    return z80_hl(&cpu);
}

static void player_case(player_test_t *s,uint8_t op,uint8_t turn,uint8_t forward,uint8_t emit)
{
    uint8_t input[131],expected[132],actual[132],result=0u,i;
    uint16_t entry;
    player_bytes(s,input);
    memcpy(expected,input,131u);
    if(op==0u) {
        uint8_t ports=(s->rules.cabinet&s->rules.current_player)!=0u?s->rules.input1:s->rules.input0;
        uint8_t direction=4u;
        arcade_coord_t step=s->player.step;
        uint16_t turn_address,forward_address;
        if((ports&2u)==0u) direction=2u;
        else if((ports&4u)==0u) direction=0u;
        else if((ports&1u)==0u) direction=3u;
        else if((ports&8u)==0u) direction=1u;
        if(direction!=4u) step=coord(z80_word(&cpu,(uint16_t)(0x32ffu+2u*direction)));
        turn_address=player_original_address(s->player.pixel_tile,step);
        forward_address=player_original_address(s->player.pixel_tile,s->player.step);
        check(turn_address==bridge_player_turn_address(&s->player,&s->rules),"player turn address",turn_address,op);
        check(forward_address==bridge_player_forward_address(&s->player),"player forward address",forward_address,op);
        if(turn_address==forward_address) forward=turn;
        for(i=0;i<15u;++i) cpu.memory[player_addresses[i]]=input[i];
        for(i=0;i<8u;++i) cpu.memory[player_rule_addresses[i]]=input[23u+i];
        store_pattern(0x4d46u,s->player.normal_pattern);
        store_pattern(0x4d4au,s->player.frightened_pattern);
        memcpy(cpu.memory+0x4cc0u,input+31u,64u);
        z80_store_word(&cpu,0x4c80u,(uint16_t)(0x4cc0u+2u*s->queue.write_index));
        z80_store_word(&cpu,0x4c82u,(uint16_t)(0x4cc0u+2u*s->queue.read_index));
        cpu.memory[turn_address]=turn; cpu.memory[forward_address]=forward;
        entry=0x1806u;
    } else {
        for(i=0;i<33u;++i) cpu.memory[collision_addresses[i]]=input[97u+i];
        entry=op==1u?0x171du:op==2u?0x1789u:0x1783u;
    }
    ++oracle_calls;
    cpu.sp=0x6000u; z80_push(&cpu,0xffffu); cpu.pc=entry; cpu.instructions=0u;
    while(cpu.pc!=0xffffu&&cpu.pc!=0x199bu&&cpu.pc!=0x2a5au) {
        if(cpu.instructions>=5000u) check(0u,"player instruction budget",entry,cpu.pc);
        z80_step(&cpu);
    }
    if(cpu.pc==0x199bu) {
        check(cpu.sp==0x5ffeu,"player continuation stack",cpu.sp,op); result=1u;
    } else if(cpu.pc==0x2a5au) {
        check(cpu.sp==0x5ffcu&&z80_word(&cpu,cpu.sp)==0x1783u,"score continuation stack",cpu.sp,op);
        expected[130]=cpu.b; result=1u;
    } else check(cpu.sp==0x6000u,"player return stack",cpu.sp,op);
    if(op==0u) {
        uint32_t normal=load_pattern(0x4d46u),frightened=load_pattern(0x4d4au);
        for(i=0;i<15u;++i) expected[i]=cpu.memory[player_addresses[i]];
        for(i=0;i<4u;++i) {
            expected[15u+i]=(uint8_t)(normal>>(8u*i)); expected[19u+i]=(uint8_t)(frightened>>(8u*i));
        }
        memcpy(expected+31u,cpu.memory+0x4cc0u,64u);
        expected[95]=(uint8_t)((z80_word(&cpu,0x4c80u)-0x4cc0u)/2u);
        expected[96]=(uint8_t)((z80_word(&cpu,0x4c82u)-0x4cc0u)/2u);
    } else for(i=0;i<33u;++i) expected[97u+i]=cpu.memory[collision_addresses[i]];
    expected[131]=result;
    if(op==0u) result=bridge_player_move(&s->player,&s->rules,&s->queue,turn,forward);
    else if(op==1u) result=bridge_collide_tiles(&s->collision,&s->score_parameter);
    else if(op==2u) result=bridge_collide_pixels(&s->collision,&s->score_parameter);
    else {bridge_collision_finish(&s->collision);result=0u;}
    player_bytes(s,actual); actual[131]=result;
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0;i<132u;++i) if(expected[i]!=actual[i])
            fprintf(stderr,"player op %u byte %u expected %u actual %u\n",op,i,expected[i],actual[i]);
        check(0u,"player state",op,player_records);
    }
    check(1u,"player state",op,0u);
    if(player_fixture!=NULL&&emit!=0u) {
        uint8_t header[3]={op,turn,forward};
        if(fwrite(header,1,sizeof header,player_fixture)!=sizeof header||
           fwrite(input,1,sizeof input,player_fixture)!=sizeof input||
           fwrite(expected,1,sizeof expected,player_fixture)!=sizeof expected) exit(2);
        ++player_records;
    }
}

static void player_seed(player_test_t *s)
{
    uint8_t i;
    memset(s,0,sizeof *s);
    s->player.pixel=coord(0x8484u); s->player.tile=coord(0x3030u);
    s->player.pixel_tile=coord(0x3030u); s->player.step=coord(0xff00u);
    s->player.next_step=coord(0x0001u); s->player.next_direction=1u;
    s->player.pause=0xffu; s->player.dots_snapshot=0xa5u;
    s->player.normal_pattern=0x80000000u; s->player.frightened_pattern=0x12345678u;
    s->rules.dots_eaten=42u; s->rules.game_state=3u;
    s->rules.input0=0xffu; s->rules.input1=0xffu;
    for(i=0;i<32u;++i) {s->queue.slots[i].command=i;s->queue.slots[i].parameter=(uint8_t)~i;}
    s->queue.write_index=31u; s->queue.read_index=17u;
    for(i=0;i<4u;++i) {
        s->collision.ghost_tile[i]=coord((uint16_t)(0x1010u+i));
        s->collision.ghost_pixel[i]=coord((uint16_t)(0x2020u+i));
    }
    s->collision.player_tile=coord(0x3030u);s->collision.player_pixel=coord(0x8080u);
    s->collision.frightened_global=1u;s->collision.sound=0xa1u;
    s->score_parameter=0xabu;
}

static void player_tests(void)
{
    player_test_t s;
    uint32_t value;
    uint8_t i,j,mask,direction;
    /* Every pause byte, including zero->FF without movement. */
    for(value=0;value<256u;++value) {
        player_seed(&s);s.player.pause=(uint8_t)value;player_case(&s,0u,0u,0u,1u);
    }
    /* All active-low input bytes, center residues, direction parities and walls.
     * A distinct stale next_direction exposes the original B-counter wrap. */
    for(value=0;value<256u;++value) for(direction=0;direction<4u;++direction)
        for(i=0;i<8u;++i) for(mask=0;mask<4u;++mask) {
            player_seed(&s);s.rules.input0=(uint8_t)value;
            s.player.direction=direction;s.player.next_direction=(uint8_t)((direction+1u)&3u);
            s.player.step=coord(z80_word(&cpu,(uint16_t)(0x32ffu+2u*direction)));
            s.player.pixel=coord((uint16_t)(0x8080u+(uint16_t)i*0x101u));
            player_case(&s,0u,(mask&1u)!=0u?0xc0u:0u,(mask&2u)!=0u?0xffu:0u,
                (uint8_t)((value&0xf0u)==0xf0u&&(i==0u||i==4u)));
        }
    /* Stored tile, lookahead tile and control mode are deliberately independent. */
    for(value=0;value<256u;++value) for(i=0;i<4u;++i) for(j=0;j<2u;++j) {
        player_seed(&s);s.player.pixel_tile.column=(uint8_t)value;s.player.tile.column=(uint8_t)value;
        s.rules.game_mode=(uint8_t)(i==1u);s.rules.game_state=i==2u?0x10u:3u;
        s.rules.input0=i==3u?0xfcu:0xf9u;s.rules.cabinet=2u;s.rules.current_player=j!=0u?2u:1u;
        s.rules.input1=0xfeu;s.player.pixel.row=(uint8_t)(0x84u+j);
        player_case(&s,0u,0xc0u,0xc0u,(uint8_t)(value==0x1du||value==0x20u||value==0x21u||
            value==0x3au||value==0x3bu||value==0x3eu));
    }
    /* Exhaustive low word under several high-word/carry shapes, both masks. */
    for(value=0;value<131072u;++value) {
        player_seed(&s);s.rules.frightened=(uint8_t)(value>>16);
        s.player.normal_pattern=((value&1u)!=0u?0x80000000u:0u)|(value&65535u);
        s.player.frightened_pattern=((value&2u)!=0u?0xffff0000u:0x00010000u)|(value&65535u);
        player_case(&s,0u,0u,0u,(uint8_t)(value%8191u==0u));
    }
    /* Seeded byte states include inconsistent pending/current directions and
     * vectors, both input ports, off-axis correction and queue wrapping. */
    for(value=0;value<32768u;++value) {
        player_seed(&s);s.player.pixel=coord((uint16_t)random_word());
        s.player.tile=coord((uint16_t)random_word());s.player.pixel_tile=coord((uint16_t)random_word());
        s.player.step=coord((uint16_t)random_word());s.player.next_step=coord((uint16_t)random_word());
        s.player.direction=(uint8_t)random_word();s.player.next_direction=(uint8_t)random_word();
        s.player.normal_pattern=random_word();s.player.frightened_pattern=random_word();
        s.player.suppress_interactions=(value&7u)==0u?(uint8_t)random_word():0u;
        s.rules.frightened=(uint8_t)(value&1u);s.rules.dots_eaten=(uint8_t)random_word();
        s.rules.game_mode=value%3u==0u?1u:0u;s.rules.game_state=value%5u==0u?0x10u:3u;
        s.rules.cabinet=(uint8_t)random_word();s.rules.current_player=(uint8_t)random_word();
        s.rules.input0=(uint8_t)random_word();s.rules.input1=(uint8_t)random_word();
        s.queue.write_index=(uint8_t)(value&31u);s.queue.read_index=(uint8_t)((value>>5)&31u);
        player_case(&s,0u,(uint8_t)random_word(),(uint8_t)random_word(),(uint8_t)(value%127u==0u));
    }
    /* Collision priority, inactive masks and frightened scoring/counter wrap. */
    for(value=0;value<256u;++value) for(mask=0;mask<16u;++mask) for(i=0;i<2u;++i) {
        player_seed(&s);s.collision.combo=(uint8_t)value;
        for(j=0;j<4u;++j) {
            s.collision.ghost_tile[j]=s.collision.player_tile;
            s.collision.inactive[j]=(uint8_t)((mask>>j)&1u);s.collision.frightened[j]=i;
        }
        player_case(&s,1u,0u,0u,(uint8_t)(value==0u||value==254u||value==255u));
    }
    /* All wrapped pixel deltas, every ghost, preserving asymmetric <4. */
    for(value=0;value<65536u;++value) for(i=0;i<4u;++i) {
        player_seed(&s);s.collision.player_pixel=coord(0xfffeu);
        s.collision.ghost_pixel[i].row=(uint8_t)(0xfeu+(uint8_t)value);
        s.collision.ghost_pixel[i].column=(uint8_t)(0xffu+(uint8_t)(value>>8));
        s.collision.frightened[i]=1u;s.collision.combo=(uint8_t)value;
        player_case(&s,2u,0u,0u,(uint8_t)(((value&255u)<=4u||(value&255u)==255u)&&
            ((value>>8)<=4u||(value>>8)==255u)));
    }
    for(mask=0;mask<16u;++mask) {
        player_seed(&s);
        for(i=0;i<4u;++i) {
            s.collision.ghost_pixel[i]=s.collision.player_pixel;
            s.collision.inactive[i]=(uint8_t)((mask>>i)&1u);
            s.collision.frightened[i]=1u;
        }
        player_case(&s,2u,0u,0u,1u);
    }
    for(value=0;value<256u;++value) {
        player_seed(&s);s.collision.selected=(uint8_t)value;s.collision.lethal=0xabu;
        s.collision.frightened_global=0u;player_case(&s,2u,0u,0u,1u);
        player_seed(&s);s.collision.selected=(uint8_t)value;s.collision.lethal=0xabu;
        for(i=0;i<4u;++i) s.collision.ghost_pixel[i]=s.collision.player_pixel;
        player_case(&s,2u,0u,0u,1u);
        player_seed(&s);s.collision.sound=(uint8_t)value;player_case(&s,3u,0u,0u,1u);
    }
    /* Resume the actual CALL continuation after a synthetic score callback
     * changes shared state. Sound bit3 must be applied after that callback. */
    {
        static const uint8_t callback[] = {
            0x21,0xbc,0x4e,0x36,0x52, /* LD HL,$4EBC; LD (HL),$52 */
            0x21,0xd0,0x4d,0x34,     /* LD HL,$4DD0; INC (HL) */
            0x01,0xad,0xde,0xc9      /* LD BC,$DEAD; RET to original $1783 */
        };
        player_seed(&s);s.collision.ghost_tile[3]=s.collision.player_tile;
        s.collision.frightened[3]=1u;s.collision.combo=254u;
        player_case(&s,1u,0u,0u,0u);
        check(cpu.pc==0x2a5au&&s.collision.sound==0xa1u&&s.score_parameter==0u,
              "score before sound continuation",cpu.pc,s.score_parameter);
        memcpy(cpu.memory+0x7300u,callback,sizeof callback);
        memset(cpu.executable+0x7300u,1,sizeof callback);
        ++oracle_calls;z80_run_until(&cpu,0x7300u,0xffffu);
        s.collision.sound=0x52u;s.collision.combo=(uint8_t)(s.collision.combo+1u);
        bridge_collision_finish(&s.collision);
        check(cpu.sp==0x6000u&&cpu.memory[0x4ebcu]==s.collision.sound&&
              cpu.memory[0x4dd0u]==s.collision.combo,"score callback resumes original continuation",cpu.sp,0u);
    }

}

/* Complete interaction state, explicit bytes shared by host/native fixtures. */
typedef struct {
    arcade_interaction_t interaction;
    arcade_task_queue_t queue;
    arcade_timed_task_t timers[16];
    uint8_t tile;
} interaction_test_t;

static FILE *interaction_fixture;
static uint32_t interaction_records;
static const uint16_t interaction_addresses[43]={
    0x4d08,0x4d09,0x4d39,0x4d3a,0x4dd2,0x4dd3,0x4dd4,0x4d9d,0x4e0e,
    0x4e12,0x4d9f,0x4da1,0x4da2,0x4da3,0x4e0f,0x4e10,0x4e11,
    0x4dbd,0x4dbe,0x4dcb,0x4dcc,0x4da6,0x4da7,0x4da8,0x4da9,0x4daa,
    0x4db1,0x4db2,0x4db3,0x4db4,0x4db5,0x4dc8,0x4dd0,
    0x4c02,0x4c04,0x4c06,0x4c08,0x4c03,0x4c05,0x4c07,0x4c09,0x4ebc,0x4eac
};

static void interaction_bytes(const interaction_test_t *s,uint8_t out[158])
{
    const arcade_interaction_t *g=&s->interaction;
    uint8_t i;
    out[0]=g->pixel.row;out[1]=g->pixel.column;
    out[2]=g->pixel_tile.row;out[3]=g->pixel_tile.column;
    out[4]=g->fruit_pixel.row;out[5]=g->fruit_pixel.column;
    out[6]=g->fruit_points;out[7]=g->pause;out[8]=g->dots_eaten;
    out[9]=g->release_mode;out[10]=g->global_dots;
    for(i=0u;i<3u;++i) {out[11u+i]=g->ghost_state[i];out[14u+i]=g->release_dots[i];}
    out[17]=(uint8_t)g->frightened_duration;out[18]=(uint8_t)(g->frightened_duration>>8);
    out[19]=(uint8_t)g->frightened_remaining;out[20]=(uint8_t)(g->frightened_remaining>>8);
    for(i=0u;i<5u;++i) {out[21u+i]=g->frightened[i];out[26u+i]=g->reverse_pending[i];}
    out[31]=g->frightened_phase;out[32]=g->combo;
    for(i=0u;i<4u;++i) {out[33u+i]=g->ghost_sprite[i];out[37u+i]=g->ghost_color[i];}
    out[41]=g->sound_effects;out[42]=g->sound_frightened;
    for(i=0u;i<32u;++i) {
        out[43u+2u*i]=s->queue.slots[i].command;out[44u+2u*i]=s->queue.slots[i].parameter;
    }
    out[107]=s->queue.write_index;out[108]=s->queue.read_index;
    for(i=0u;i<16u;++i) {
        out[109u+3u*i]=s->timers[i].countdown;
        out[110u+3u*i]=s->timers[i].command;out[111u+3u*i]=s->timers[i].parameter;
    }
    out[157]=s->tile;
}

static void interaction_case(interaction_test_t *s,uint8_t op,uint8_t emit)
{
    static const uint16_t entries[4]={0x199bu,0x1b08u,0x1a6au,0x1004u};
    uint8_t input[158],expected[158],actual[158],i;
    uint16_t address;
    interaction_bytes(s,input);
    z80_set_hl(&cpu,coord_word(s->interaction.pixel_tile));call(0x202du);address=z80_hl(&cpu);
    for(i=0u;i<43u;++i) cpu.memory[interaction_addresses[i]]=input[i];
    memcpy(cpu.memory+0x4cc0u,input+43u,64u);
    z80_store_word(&cpu,0x4c80u,(uint16_t)(0x4cc0u+s->queue.write_index*2u));
    z80_store_word(&cpu,0x4c82u,(uint16_t)(0x4cc0u+s->queue.read_index*2u));
    memcpy(cpu.memory+0x4c90u,input+109u,48u);cpu.memory[address]=s->tile;
    call(entries[op]);
    for(i=0u;i<43u;++i) expected[i]=cpu.memory[interaction_addresses[i]];
    memcpy(expected+43u,cpu.memory+0x4cc0u,64u);
    expected[107]=(uint8_t)((z80_word(&cpu,0x4c80u)-0x4cc0u)/2u);
    expected[108]=(uint8_t)((z80_word(&cpu,0x4c82u)-0x4cc0u)/2u);
    memcpy(expected+109u,cpu.memory+0x4c90u,48u);expected[157]=cpu.memory[address];
    if(op==0u) bridge_player_interact(&s->interaction,&s->queue,s->timers,&s->tile);
    else if(op==1u) bridge_release_dot(&s->interaction);
    else if(op==2u) bridge_energize(&s->interaction);
    else bridge_fruit_clear(&s->interaction);
    interaction_bytes(s,actual);
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0u;i<158u;++i) if(expected[i]!=actual[i])
            fprintf(stderr,"interaction op %u byte %u expected %u actual %u\n",op,i,expected[i],actual[i]);
        check(0u,"interaction state",op,interaction_records);
    }
    check(1u,"interaction state",op,0u);
    if(interaction_fixture!=NULL&&emit!=0u) {
        if(fwrite(&op,1,1,interaction_fixture)!=1u||
           fwrite(input,1,sizeof input,interaction_fixture)!=sizeof input||
           fwrite(expected,1,sizeof expected,interaction_fixture)!=sizeof expected) exit(2);
        ++interaction_records;
    }
}

static void interaction_seed(interaction_test_t *s)
{
    arcade_interaction_t *g=&s->interaction;
    uint8_t i;
    memset(s,0,sizeof *s);
    g->pixel=coord(0x8094u);g->pixel_tile=coord(0x3030u);
    g->fruit_pixel=coord(0x0000u);g->fruit_points=7u;
    g->pause=0xa5u;g->dots_eaten=19u;g->global_dots=0xffu;
    for(i=0u;i<3u;++i) g->release_dots[i]=(uint8_t)(0xfeu+i);
    g->frightened_duration=0x1234u;g->frightened_remaining=0x5678u;
    for(i=0u;i<5u;++i) {g->frightened[i]=(uint8_t)(0xa0u+i);g->reverse_pending[i]=(uint8_t)(0xf0u+i);}
    g->frightened_phase=0xc3u;g->combo=0xffu;
    for(i=0u;i<4u;++i) {g->ghost_sprite[i]=(uint8_t)(0x50u+i);g->ghost_color[i]=(uint8_t)(0x60u+i);}
    g->sound_effects=0xe3u;g->sound_frightened=0xd5u;
    for(i=0u;i<32u;++i) {s->queue.slots[i].command=i;s->queue.slots[i].parameter=(uint8_t)~i;}
    s->queue.write_index=31u;s->queue.read_index=7u;
    for(i=0u;i<16u;++i) {
        s->timers[i].countdown=(uint8_t)(i+1u);
        s->timers[i].command=(uint8_t)(0x80u+i);s->timers[i].parameter=(uint8_t)(0x70u+i);
    }
    s->tile=0x40u;
}

static void interaction_tests(void)
{
    interaction_test_t s;
    uint32_t value;
    uint8_t i,j,mask,free_slot;
    /* Only glyphs10/14 are consumed; every eaten-dot wrap/parity is tested. */
    for(value=0u;value<65536u;++value) {
        interaction_seed(&s);s.tile=(uint8_t)value;s.interaction.dots_eaten=(uint8_t)(value>>8);
        s.interaction.sound_effects=(uint8_t)value;s.interaction.release_mode=(uint8_t)(value&1u);
        interaction_case(&s,0u,(uint8_t)((value>>8)==0u||(value>>8)==255u));
    }
    /* Fruit gates only the low position byte. Its score/display parameters
     * retain every index byte, including addition overflow. */
    for(value=0u;value<65536u;++value) {
        interaction_seed(&s);s.interaction.fruit_points=(uint8_t)value;
        s.interaction.fruit_pixel=coord((uint16_t)(0xff00u|(value>>8)));
        s.timers[value&15u].countdown=0u;s.queue.write_index=(uint8_t)(value&31u);
        s.tile=value%3u==0u?0x10u:value%3u==1u?0x14u:0x40u;
        interaction_case(&s,0u,(uint8_t)((value>>8)<=1u||(value>>8)==255u));
    }
    for(value=0u;value<65536u;++value) {
        interaction_seed(&s);s.interaction.fruit_pixel=coord(0x8094u);
        s.interaction.pixel=coord((uint16_t)value);s.timers[0].countdown=0u;
        interaction_case(&s,0u,(uint8_t)((uint8_t)value>=0x93u&&(uint8_t)value<=0x95u&&
            (value>>8)>=0x7fu&&(value>>8)<=0x81u));
    }
    /* Every first-free slot and FULL table, every ring producer index, with
     * no pellet/ordinary pellet/energizer after the fruit pickup. Full tables
     * execute original inline54/05/00 then continue; they are not excluded. */
    for(free_slot=0u;free_slot<=16u;++free_slot) for(i=0u;i<32u;++i) for(j=0u;j<3u;++j) {
        interaction_seed(&s);s.interaction.fruit_pixel=coord(0x8094u);
        s.interaction.fruit_points=0xf5u;s.queue.write_index=i;
        if(free_slot<16u) s.timers[free_slot].countdown=0u;
        s.tile=j==0u?0x40u:j==1u?0x10u:0x14u;
        interaction_case(&s,0u,1u);
    }
    for(value=0u;value<65536u;++value) {
        interaction_seed(&s);s.interaction.pause=(uint8_t)value;
        s.interaction.sound_frightened=(uint8_t)(value>>8);
        interaction_case(&s,2u,(uint8_t)((uint8_t)value==6u||(value>>8)==255u));
    }
    for(value=0u;value<65536u;++value) {
        interaction_seed(&s);s.interaction.pause=6u;
        s.interaction.frightened_duration=(uint16_t)value;
        s.interaction.frightened_remaining=(uint16_t)~value;
        interaction_case(&s,2u,(uint8_t)(value%4093u==0u||value==65535u));
    }
    for(mask=0u;mask<16u;++mask) for(value=0u;value<256u;++value) {
        interaction_seed(&s);s.interaction.release_mode=(mask&8u)!=0u?255u:0u;
        s.interaction.global_dots=(uint8_t)value;
        for(i=0u;i<3u;++i) {
            s.interaction.ghost_state[i]=(mask&(1u<<i))!=0u?255u:0u;
            s.interaction.release_dots[i]=(uint8_t)value;
        }
        interaction_case(&s,1u,(uint8_t)(value==0u||value==254u||value==255u));
    }
    for(value=0u;value<65536u;++value) {
        interaction_seed(&s);s.interaction.fruit_pixel=coord((uint16_t)value);
        s.interaction.fruit_points=(uint8_t)value;
        interaction_case(&s,3u,(uint8_t)(value%257u==0u));
    }
    for(value=0u;value<65536u;++value) {
        arcade_interaction_t *g=&s.interaction;
        interaction_seed(&s);g->pixel=value%3u==0u?coord(0x8094u):coord((uint16_t)random_word());
        g->pixel_tile=coord((uint16_t)random_word());g->fruit_pixel=coord((uint16_t)random_word());
        g->fruit_points=(uint8_t)random_word();g->pause=(uint8_t)random_word();
        g->dots_eaten=(uint8_t)random_word();g->release_mode=value%2u==0u?0u:(uint8_t)random_word();
        g->global_dots=(uint8_t)random_word();
        for(i=0u;i<3u;++i) {g->ghost_state[i]=value%3u==i?0u:(uint8_t)random_word();g->release_dots[i]=(uint8_t)random_word();}
        g->frightened_duration=(uint16_t)random_word();g->frightened_remaining=(uint16_t)random_word();
        for(i=0u;i<5u;++i) {g->frightened[i]=(uint8_t)random_word();g->reverse_pending[i]=(uint8_t)random_word();}
        g->frightened_phase=(uint8_t)random_word();g->combo=(uint8_t)random_word();
        for(i=0u;i<4u;++i) {g->ghost_sprite[i]=(uint8_t)random_word();g->ghost_color[i]=(uint8_t)random_word();}
        g->sound_effects=(uint8_t)random_word();g->sound_frightened=(uint8_t)random_word();
        s.queue.write_index=(uint8_t)(value&31u);s.queue.read_index=(uint8_t)((value>>5)&31u);
        for(i=0u;i<16u;++i) {
            s.timers[i].countdown=(uint8_t)random_word();s.timers[i].command=(uint8_t)random_word();
            s.timers[i].parameter=(uint8_t)random_word();
        }
        s.tile=value%3u==0u?0x10u:value%3u==1u?0x14u:(uint8_t)random_word();
        interaction_case(&s,0u,(uint8_t)(value%257u==0u));
    }
}

typedef struct {
    arcade_score_t score;
    arcade_video_writes_t writes;
} scoring_test_t;

static FILE *scoring_fixture;
static uint32_t scoring_records;
static const uint16_t scoring_addresses[17]={
    0x4e80,0x4e81,0x4e82,0x4e84,0x4e85,0x4e86,0x4e83,0x4e87,
    0x4e88,0x4e89,0x4e8a,0x4e09,0x4e00,0x4e71,0x4e14,0x4e15,0x4e9c
};

static void scoring_bytes(const scoring_test_t *s,uint8_t out[114])
{
    uint8_t i;
    for(i=0u;i<3u;++i) {
        out[i]=s->score.player_score[0][i];out[3u+i]=s->score.player_score[1][i];
        out[8u+i]=s->score.high_score[i];
    }
    out[6]=s->score.extra_life[0];out[7]=s->score.extra_life[1];
    out[11]=s->score.current_player;out[12]=s->score.game_mode;out[13]=s->score.bonus_threshold;
    out[14]=s->score.lives;out[15]=s->score.displayed_lives;out[16]=s->score.sound_extra_life;
    out[17]=s->writes.count;
    for(i=0u;i<32u;++i) {
        out[18u+3u*i]=(uint8_t)s->writes.address[i];
        out[19u+3u*i]=(uint8_t)(s->writes.address[i]>>8);out[20u+3u*i]=s->writes.value[i];
    }
}

static uint8_t scoring_video_store(uint16_t pc)
{
    return (uint8_t)(pc==0x2addu||pc==0x2b82u||pc==0x2b84u||pc==0x2b89u||pc==0x2b8bu||
        pc==0x2b94u||pc==0x2b97u||pc==0x2b9au||pc==0x2b9du);
}

static void scoring_case(scoring_test_t *s,uint8_t op,uint8_t index,uint16_t award,
                          uint16_t display_address,uint8_t count,uint8_t emit)
{
    uint8_t input[114],expected[117],actual[117],video[1024],i;
    uint8_t status=0u;
    uint16_t lookup=0u,entry;
    uint8_t writes=0u;
    scoring_bytes(s,input);memcpy(expected,input,114u);
    for(i=0u;i<17u;++i) cpu.memory[scoring_addresses[i]]=input[i];
    cpu.memory[0x4e7fu]=0x5au;cpu.memory[0x4e8bu]=0xa5u;
    memset(cpu.memory+0x4000u,0xa5,1024u);memset(video,0xa5,sizeof video);
    cpu.b=index;
    if(op==0u) entry=0x2a5au;
    else if(op==1u) {entry=0x2a64u;z80_set_hl(&cpu,award);}
    else if(op==2u) {entry=0x2abeu;z80_set_de(&cpu,0x4e82u);z80_set_hl(&cpu,display_address);z80_set_bc(&cpu,0x0304u);}
    else if(op==3u) {entry=0x2b4au;cpu.b=count;}
    else {entry=0x0018u;z80_set_hl(&cpu,0x2b17u);}
    ++oracle_calls;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entry;cpu.instructions=0u;
    while(cpu.pc!=0xffffu) {
        if(op==4u&&cpu.pc==0x0016u) {lookup=z80_hl(&cpu);break;}
        if(op==0u&&cpu.pc==0x2a60u&&(index&0x7fu)>=14u) {status=1u;break;}
        if(cpu.instructions>=5000u) check(0u,"scoring instruction budget",entry,cpu.pc);
        if(scoring_video_store(cpu.pc)!=0u) {
            uint16_t address=z80_hl(&cpu);
            if(writes>=32u||address<0x4000u||address>=0x4400u||cpu.memory[cpu.pc]!=0x77u)
                check(0u,"original video store boundary",address,writes);
            expected[18u+3u*writes]=(uint8_t)address;
            expected[19u+3u*writes]=(uint8_t)(address>>8);expected[20u+3u*writes]=cpu.a;
            video[address-0x4000u]=cpu.a;++writes;
        }
        z80_step(&cpu);
    }
    if(op!=4u) expected[17]=writes;
    for(i=0u;i<17u;++i) expected[i]=cpu.memory[scoring_addresses[i]];
    expected[114]=status;expected[115]=(uint8_t)lookup;expected[116]=(uint8_t)(lookup>>8);
    check((uint8_t)(memcmp(video,cpu.memory+0x4000u,1024u)==0&&
          cpu.memory[0x4e7fu]==0x5au&&cpu.memory[0x4e8bu]==0xa5u),
          "original video trace and score-region canaries",op,index);
    check((uint8_t)(cpu.pc==0xffffu?cpu.sp==0x6000u:
        op==4u?cpu.sp==0x5ffcu:cpu.sp==0x5ffeu),"scoring return/dependency stack",cpu.sp,op);
    status=0u;lookup=0u;
    if(op==0u) status=bridge_score(&s->score,index,&s->writes);
    else if(op==1u) bridge_score_award(&s->score,award,&s->writes);
    else if(op==2u) bridge_draw_score(s->score.player_score[0],display_address,&s->writes);
    else if(op==3u) bridge_draw_lives(count,&s->writes);
    else lookup=arcade_score_lookup_address(index);
    scoring_bytes(s,actual);actual[114]=status;actual[115]=(uint8_t)lookup;actual[116]=(uint8_t)(lookup>>8);
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0u;i<117u;++i) if(expected[i]!=actual[i])
            fprintf(stderr,"score op %u index %u award %04x byte %u expected %u actual %u\n",op,index,award,i,expected[i],actual[i]);
        check(0u,"scoring state and ordered writes",op,scoring_records);
    }
    check(1u,"scoring state and ordered writes",op,0u);
    if(scoring_fixture!=NULL&&emit!=0u) {
        uint8_t header[7]={op,index,(uint8_t)award,(uint8_t)(award>>8),
            (uint8_t)display_address,(uint8_t)(display_address>>8),count};
        if(fwrite(header,1,sizeof header,scoring_fixture)!=sizeof header||
           fwrite(input,1,sizeof input,scoring_fixture)!=sizeof input||
           fwrite(expected,1,sizeof expected,scoring_fixture)!=sizeof expected) exit(2);
        ++scoring_records;
    }
}

static void scoring_seed(scoring_test_t *s)
{
    uint8_t i;
    memset(s,0,sizeof *s);
    s->score.player_score[0][0]=0x12u;s->score.player_score[0][1]=0x34u;s->score.player_score[0][2]=0x56u;
    s->score.player_score[1][0]=0x78u;s->score.player_score[1][1]=0x9au;s->score.player_score[1][2]=0xbcu;
    s->score.extra_life[0]=0xa4u;s->score.extra_life[1]=0xa6u;
    s->score.high_score[0]=0x44u;s->score.high_score[1]=0x55u;s->score.high_score[2]=0x66u;
    s->score.lives=2u;s->score.displayed_lives=1u;s->score.sound_extra_life=0xa0u;
    s->writes.count=0xa5u;
    for(i=0u;i<32u;++i) {s->writes.address[i]=(uint16_t)(0xaa00u+i);s->writes.value[i]=(uint8_t)(0xa0u^i);}
}

static void scoring_tests(void)
{
    scoring_test_t s;
    uint32_t value;
    uint8_t phase,i,mode;
    for(value=0u;value<256u;++value) {
        scoring_seed(&s);scoring_case(&s,4u,(uint8_t)value,0u,0u,0u,1u);
        scoring_seed(&s);scoring_case(&s,3u,0u,0u,0u,(uint8_t)value,1u);
        for(mode=0u;mode<3u;++mode) {
            scoring_seed(&s);s.score.game_mode=mode;s.score.current_player=(value&1u)!=0u?255u:0u;
            scoring_case(&s,0u,(uint8_t)value,0u,0u,0u,1u);
        }
    }
    /* All raw byte pairs through ADD+DAA, then through ADC+DAA with both
     * incoming carries. Expected values come only from original instructions. */
    for(phase=0u;phase<3u;++phase) for(value=0u;value<65536u;++value) {
        uint16_t award;
        scoring_seed(&s);memset(s.score.player_score[0],0,3u);
        memset(s.score.high_score,0xff,3u);
        if(phase==0u) {s.score.player_score[0][0]=(uint8_t)value;award=(uint16_t)(value>>8);}
        else {
            s.score.player_score[0][0]=phase==2u?0x99u:0u;
            s.score.player_score[0][1]=(uint8_t)value;s.score.player_score[0][2]=(uint8_t)~value;
            award=(uint16_t)((value&0xff00u)|(phase==2u?1u:0u));
        }
        scoring_case(&s,1u,0u,award,0u,0u,(uint8_t)(value%4093u==0u||value==0x8a0fu||value==0xffffu));
    }
    /* Threshold compares the wrapped shifted word's high byte, not a decimal
     * conversion. Include every threshold and every raw high score byte. */
    for(value=0u;value<65536u;++value) {
        scoring_seed(&s);s.score.player_score[0][0]=0u;s.score.player_score[0][1]=0x90u;
        s.score.player_score[0][2]=(uint8_t)value;s.score.bonus_threshold=(uint8_t)(value>>8);
        scoring_case(&s,1u,0u,0u,0u,0u,(uint8_t)((value>>8)<=1u||(value>>8)==255u));
    }
    /* Every award-flag and life-count byte, with both players and wrapping
     * lives. Other flag/sound bits must survive the single-extra-life gate. */
    for(value=0u;value<65536u;++value) {
        uint8_t player=(uint8_t)((value>>9)&1u);
        scoring_seed(&s);s.score.current_player=player!=0u?0xffu:0u;
        s.score.player_score[player][0]=0u;s.score.player_score[player][1]=0x10u;s.score.player_score[player][2]=0u;
        s.score.bonus_threshold=1u;s.score.extra_life[player]=(uint8_t)value;
        s.score.lives=(uint8_t)(value>>8);s.score.displayed_lives=(uint8_t)(value>>8);
        s.score.sound_extra_life=(uint8_t)~value;
        scoring_case(&s,1u,0u,0u,0u,0u,(uint8_t)((value&255u)<=1u||(value&255u)==255u));
    }
    /* Every low/middle word and all high-byte nibbles in the six-digit
     * renderer. The output is an ordered byte-write list, not host pixels. */
    for(value=0u;value<65536u;++value) {
        scoring_seed(&s);s.score.player_score[0][0]=(uint8_t)value;
        s.score.player_score[0][1]=(uint8_t)(value>>8);s.score.player_score[0][2]=(uint8_t)(value^0xa5u);
        scoring_case(&s,2u,0u,0u,(value&1u)!=0u?0x43e9u:0x43fcu,0u,(uint8_t)(value%257u==0u));
    }
    /* Equal high score emits no second display. Each significant byte is
     * checked on both sides, including low-byte-only differences. */
    for(phase=0u;phase<2u;++phase) for(i=0u;i<3u;++i) for(mode=0u;mode<3u;++mode) {
        scoring_seed(&s);s.score.current_player=phase;
        s.score.player_score[phase][0]=0x12u;s.score.player_score[phase][1]=0x34u;s.score.player_score[phase][2]=0x56u;
        memcpy(s.score.high_score,s.score.player_score[phase],3u);
        s.score.high_score[i]=(uint8_t)(s.score.high_score[i]+mode-1u);
        scoring_case(&s,1u,0u,0u,0u,0u,1u);
    }
    scoring_seed(&s);memset(s.score.player_score[0],0,3u);scoring_case(&s,2u,0u,0u,0x43f2u,0u,1u);
    /* A newly awarded life followed by player and high-score updates reaches
     * all32 output slots; leadingzero limits and order remain observable. */
    scoring_seed(&s);memset(s.score.high_score,0,3u);s.score.bonus_threshold=1u;
    scoring_case(&s,1u,0u,0u,0u,0u,1u);
    for(value=0u;value<32768u;++value) {
        scoring_seed(&s);
        for(i=0u;i<3u;++i) {
            s.score.player_score[0][i]=(uint8_t)random_word();s.score.player_score[1][i]=(uint8_t)random_word();
            s.score.high_score[i]=(uint8_t)random_word();
        }
        s.score.extra_life[0]=(uint8_t)random_word();s.score.extra_life[1]=(uint8_t)random_word();
        s.score.current_player=(value&1u)!=0u?(uint8_t)random_word():0u;
        s.score.game_mode=(uint8_t)random_word();s.score.bonus_threshold=(uint8_t)random_word();
        s.score.lives=(uint8_t)random_word();s.score.displayed_lives=(uint8_t)random_word();
        s.score.sound_extra_life=(uint8_t)random_word();
        scoring_case(&s,1u,0u,(uint16_t)random_word(),0u,0u,(uint8_t)(value%127u==0u));
    }
}

typedef struct {
    arcade_ghost_motion_t ghosts[4];
    arcade_lifecycle_t life;
} lifecycle_test_t;

enum { LIFECYCLE_BYTES = 143, LIFECYCLE_RESULT_BYTES = 145 };
static FILE *lifecycle_fixture;
static uint32_t lifecycle_records;
static uint32_t lifecycle_operations[7];
static uint16_t lifecycle_addresses[LIFECYCLE_BYTES];

static void lifecycle_map(void)
{
    static const uint16_t coords[5] = { 0x4d00u,0x4d0au,0x4d31u,0x4d14u,0x4d1eu };
    static const uint16_t flags[7] = { 0x4d28u,0x4d2cu,0x4da0u,0x4dacu,0x4da7u,0x4db1u,0x4d99u };
    static const uint16_t life[27] = {
        0x4da4u,0x4d94u,0x4e02u,0x4e0eu,0x4d9eu,0x4e12u,0x4d9fu,
        0x4e0fu,0x4e10u,0x4e11u,0x4db8u,0x4db9u,0x4dbau,
        0x4d97u,0x4d98u,0x4d95u,0x4d96u,0x4da6u,0x4dcbu,0x4dccu,
        0x4dc8u,0x4dd0u,0x4c0bu,0x4eacu,0x4dc1u,0x4dc2u,0x4dc3u
    };
    uint8_t ghost, i;
    for (ghost=0u;ghost<4u;++ghost) {
        uint16_t base=(uint16_t)(ghost*29u);
        for(i=0u;i<10u;++i) lifecycle_addresses[base+i]=(uint16_t)(coords[i/2u]+ghost*2u+i%2u);
        for(i=0u;i<7u;++i) lifecycle_addresses[base+10u+i]=(uint16_t)(flags[i]+ghost);
        for(i=0u;i<12u;++i) lifecycle_addresses[base+17u+i]=
            (uint16_t)(0x4d56u+ghost*12u+(i/4u)*4u+((i%4u)^2u));
    }
    memcpy(lifecycle_addresses+116u,life,sizeof life);
}

static void lifecycle_bytes(const lifecycle_test_t *s,uint8_t out[LIFECYCLE_BYTES])
{
    const arcade_lifecycle_t *l=&s->life;
    uint8_t i;
    for(i=0u;i<4u;++i) {
        movement_test_t movement;
        uint8_t bytes[110];
        memset(&movement,0,sizeof movement);movement.ghost=s->ghosts[i];
        movement_bytes(&movement,bytes);memcpy(out+i*29u,bytes,29u);
    }
    out+=116u;
    out[0]=l->selected;out[1]=l->house_pattern;out[2]=l->game_substate;
    out[3]=l->dots_eaten;out[4]=l->dots_snapshot;out[5]=l->release_mode;out[6]=l->global_dots;
    memcpy(out+7u,l->release_dots,3u);memcpy(out+10u,l->release_limits,3u);
    out[13]=(uint8_t)l->starvation_elapsed;out[14]=(uint8_t)(l->starvation_elapsed>>8);
    out[15]=(uint8_t)l->starvation_limit;out[16]=(uint8_t)(l->starvation_limit>>8);
    out[17]=l->frightened;out[18]=(uint8_t)l->frightened_remaining;out[19]=(uint8_t)(l->frightened_remaining>>8);
    out[20]=l->frightened_phase;out[21]=l->combo;out[22]=l->player_color;
    out[23]=l->sound_frightened;out[24]=l->scatter_phase;
    out[25]=(uint8_t)l->scatter_elapsed;out[26]=(uint8_t)(l->scatter_elapsed>>8);
}

/* Samples for op6 are observed at the actual $0E52 read after the original
 * increment. RAM aliases therefore include the new counter value. Op5 starts
 * at $0E58, the continuation after the two threshold-byte reads, with exactly
 * the three live input registers supplied by that boundary. */
static void lifecycle_case(lifecycle_test_t *s,uint8_t op,uint8_t ghost,uint16_t sample,uint8_t emit)
{
    static const uint16_t entries[4]={0x2069u,0x13ddu,0x0c42u,0x1376u};
    uint8_t input[LIFECYCLE_BYTES],expected[LIFECYCLE_RESULT_BYTES],actual[LIFECYCLE_RESULT_BYTES];
    uint8_t before[768],mapped[768]={0};
    uint16_t i,address=0u,actual_address=0u;
    lifecycle_bytes(s,input);
    for(i=0u;i<768u;++i) cpu.memory[0x4c00u+i]=(uint8_t)((i*37u)^(i>>2)^0x5au);
    for(i=0u;i<LIFECYCLE_BYTES;++i) {
        cpu.memory[lifecycle_addresses[i]]=input[i];mapped[lifecycle_addresses[i]-0x4c00u]=1u;
    }
    memcpy(before,cpu.memory+0x4c00u,sizeof before);
    if(op<4u) {
        uint16_t entry=entries[op];
        if(op==0u) entry=ghost==1u?0x2069u:ghost==2u?0x208cu:0x20afu;
        call(entry);
    } else if(op==5u) {
        cpu.a=(uint8_t)(s->life.scatter_phase*2u);
        z80_set_hl(&cpu,s->life.scatter_elapsed);z80_set_de(&cpu,sample);call(0x0e58u);
    } else {
        ++oracle_calls;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=0x0e36u;cpu.instructions=0u;
        while(cpu.pc!=0xffffu&&cpu.pc!=0x0e52u) z80_step(&cpu);
        if(cpu.pc==0x0e52u) {
            address=cpu.ix;
            if(op==6u) { sample=z80_word(&cpu,address);z80_run_until(&cpu,cpu.pc,0xffffu); }
        }
        check((uint8_t)(cpu.sp==(cpu.pc==0xffffu?0x6000u:0x5ffeu)),"phase continuation stack",op,cpu.sp);
    }
    for(i=0u;i<LIFECYCLE_BYTES;++i) expected[i]=cpu.memory[lifecycle_addresses[i]];
    expected[143]=(uint8_t)address;expected[144]=(uint8_t)(address>>8);
    for(i=0u;i<768u;++i) if(mapped[i]==0u&&cpu.memory[0x4c00u+i]!=before[i])
        check(0u,"lifecycle writes outside mapped state",op,0x4c00u+i);
    if(op==0u) bridge_release_check(s->ghosts,&s->life,ghost);
    else if(op==1u) bridge_starvation_tick(s->ghosts,&s->life);
    else if(op==2u) bridge_house_step(s->ghosts,&s->life);
    else if(op==3u) bridge_frightened_tick(s->ghosts,&s->life);
    else if(op==5u) bridge_phase_finish(s->ghosts,&s->life,sample);
    else {
        actual_address=bridge_phase_begin(&s->life);
        if(op==6u&&actual_address!=0u) bridge_phase_finish(s->ghosts,&s->life,sample);
    }
    lifecycle_bytes(s,actual);actual[143]=(uint8_t)actual_address;actual[144]=(uint8_t)(actual_address>>8);
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0u;i<sizeof actual;++i) if(expected[i]!=actual[i])
            fprintf(stderr,"lifecycle op%u ghost%u sample%04x byte%u expected%02x actual%02x\n",
                    op,ghost,sample,i,expected[i],actual[i]);
        check(0u,"lifecycle original state",op,lifecycle_records);
    }
    check(1u,"lifecycle original state",op,0u);
    if(lifecycle_fixture!=NULL&&emit!=0u) {
        uint8_t header[4]={op,ghost,(uint8_t)sample,(uint8_t)(sample>>8)};
        if(fwrite(header,1,sizeof header,lifecycle_fixture)!=sizeof header||
           fwrite(input,1,sizeof input,lifecycle_fixture)!=sizeof input||
           fwrite(expected,1,sizeof expected,lifecycle_fixture)!=sizeof expected) exit(2);
        ++lifecycle_records;++lifecycle_operations[op];
    }
}

static void lifecycle_seed(lifecycle_test_t *s)
{
    uint8_t i;
    memset(s,0,sizeof *s);
    for(i=0u;i<4u;++i) {
        movement_test_t movement;
        movement_seed(&movement);s->ghosts[i]=movement.ghost;
        s->ghosts[i].pixel=coord((uint16_t)(0x807cu+i*0x1000u));
        s->ghosts[i].state=0u;s->ghosts[i].direction=(uint8_t)(i&3u);
        s->ghosts[i].next_direction=(uint8_t)((i+1u)&3u);
        s->ghosts[i].inactive=0u;s->ghosts[i].frightened=1u;
        s->ghosts[i].reverse_pending=(uint8_t)(0xa0u+i);
    }
    s->life.house_pattern=0x80u;s->life.dots_eaten=41u;s->life.dots_snapshot=41u;
    s->life.release_limits[0]=0u;s->life.release_limits[1]=30u;s->life.release_limits[2]=60u;
    s->life.starvation_limit=240u;s->life.frightened=1u;s->life.frightened_remaining=1u;
    s->life.frightened_phase=0xadu;s->life.combo=0xfeu;s->life.player_color=0x11u;
    s->life.sound_frightened=0xffu;s->life.scatter_elapsed=0x1234u;
}

static void lifecycle_tests(void)
{
    static const uint8_t positions[]={0u,0x63u,0x64u,0x65u,0x77u,0x78u,0x7fu,0x80u,0x81u,0xffu};
    static const uint8_t scenes[]={0u,0x22u,0x80u};
    static const uint16_t words[]={0u,1u,0x00ffu,0xffffu};
    lifecycle_test_t s;
    uint32_t value;
    uint8_t ghost,i,phase,mask,direction,scene;
    lifecycle_map();
    /* Every local dot/limit pair; the global mode instead tests exact 7/17/32. */
    for(ghost=1u;ghost<4u;++ghost) for(value=0u;value<65536u;++value) {
        lifecycle_seed(&s);s.life.release_dots[ghost-1u]=(uint8_t)value;
        s.life.release_limits[ghost-1u]=(uint8_t)(value>>8);
        lifecycle_case(&s,0u,ghost,0u,(uint8_t)(value%4093u==0u||value==65535u));
    }
    for(ghost=1u;ghost<4u;++ghost) for(value=0u;value<256u;++value) for(mask=0u;mask<2u;++mask) {
        lifecycle_seed(&s);s.life.release_mode=255u;s.life.global_dots=(uint8_t)value;
        s.ghosts[ghost].state=mask!=0u?255u:0u;
        lifecycle_case(&s,0u,ghost,0u,1u);
    }
    for(value=0u;value<65536u;++value) {
        lifecycle_seed(&s);s.life.house_pattern=(uint8_t)value;s.life.selected=(uint8_t)(value>>8);
        lifecycle_case(&s,2u,0u,0u,(uint8_t)((value>>8)==0u||value%4093u==0u));
    }
    /* Every house state byte, every direction, both bounce endpoints, and
     * noncanonical scene $80 that makes CP $80 observe CALL's returned A. */
    for(ghost=1u;ghost<4u;++ghost) for(value=0u;value<256u;++value) {
        for(i=0u;i<sizeof positions;++i) for(direction=0u;direction<4u;++direction) {
            for(scene=0u;scene<sizeof scenes;++scene) {
                lifecycle_seed(&s);s.ghosts[ghost].state=(uint8_t)value;
                s.ghosts[ghost].pixel.row=positions[i];s.ghosts[ghost].pixel.column=positions[i];
                s.ghosts[ghost].direction=direction;s.life.game_substate=scenes[scene];
                lifecycle_case(&s,2u,0u,0u,(uint8_t)((value<4u||value==255u)&&
                    (positions[i]==0x65u||positions[i]==0x78u||positions[i]==0x7fu||positions[i]==0x80u||positions[i]==0x81u)));
            }
        }
    }
    /* Complete pixel domains exercise component wrapping and exact arrival
     * checks for Blinky's vertical exit and the two horizontal exits. */
    for(value=0u;value<65536u;++value) {
        lifecycle_seed(&s);
        for(ghost=0u;ghost<4u;++ghost) { s.ghosts[ghost].pixel=coord((uint16_t)value);s.ghosts[ghost].state=ghost<2u?0u:3u; }
        lifecycle_case(&s,2u,0u,0u,(uint8_t)(value%4093u==0u||value==0xffffu));
    }
    for(value=0u;value<65536u;++value) {
        lifecycle_seed(&s);s.life.starvation_elapsed=(uint16_t)value;
        s.life.starvation_limit=(uint16_t)(value+1u);
        for(ghost=1u;ghost<4u;++ghost) s.ghosts[ghost].state=(value&(1u<<ghost))!=0u?255u:0u;
        lifecycle_case(&s,1u,0u,0u,(uint8_t)(value%4093u==0u||value==65535u));
        lifecycle_seed(&s);s.life.starvation_elapsed=(uint16_t)value;s.life.starvation_limit=(uint16_t)value;
        if((value&1u)!=0u) ++s.life.dots_eaten;
        lifecycle_case(&s,1u,0u,0u,(uint8_t)(value%8191u==0u));
        lifecycle_seed(&s);s.life.frightened_remaining=(uint16_t)value;
        for(ghost=0u;ghost<4u;++ghost) {
            s.ghosts[ghost].frightened=(value&(1u<<ghost))!=0u?255u:0u;
            s.ghosts[ghost].inactive=(value&(16u<<ghost))!=0u?255u:0u;
        }
        lifecycle_case(&s,3u,0u,0u,(uint8_t)(value<256u||value%4093u==0u));
        lifecycle_seed(&s);s.life.scatter_phase=(uint8_t)value;s.life.frightened=(uint8_t)(value>>8);
        s.life.scatter_elapsed=(uint16_t)value;
        lifecycle_case(&s,4u,0u,0u,(uint8_t)((value>>8)==0u||(value>>8)==255u));
    }
    for(value=0u;value<256u;++value) for(mask=0u;mask<16u;++mask) {
        lifecycle_seed(&s);s.life.sound_frightened=(uint8_t)value;
        s.life.frightened=value==0u?0u:255u;
        for(ghost=0u;ghost<4u;++ghost) s.ghosts[ghost].inactive=(mask&(1u<<ghost))!=0u?255u:0u;
        lifecycle_case(&s,3u,0u,0u,(uint8_t)(value==0u||value==255u));
    }
    for(mask=1u;mask<16u;++mask) {
        lifecycle_seed(&s);s.life.frightened_remaining=0u;
        for(ghost=0u;ghost<4u;++ghost) s.ghosts[ghost].frightened=(mask&(1u<<ghost))!=0u?1u:0u;
        lifecycle_case(&s,3u,0u,0u,1u);
        check((uint8_t)(s.life.frightened_remaining==0xffffu&&s.life.frightened==1u),
              "zero frightened countdown wraps while ghosts remain frightened",mask,0u);
    }
    for(mask=0u;mask<8u;++mask) {
        lifecycle_seed(&s);s.life.starvation_elapsed=0xffffu;s.life.starvation_limit=0u;
        for(ghost=1u;ghost<4u;++ghost) s.ghosts[ghost].state=(mask&(1u<<(ghost-1u)))!=0u?255u:0u;
        lifecycle_case(&s,1u,0u,0u,1u);
    }
    /* Consecutive original release and house calls establish the movement
     * state consumed by arcade_ghost_move, without an invented transition. */
    for(ghost=1u;ghost<4u;++ghost) {
        lifecycle_seed(&s);s.life.house_pattern=0xffu;
        for(i=0u;i<4u;++i) s.ghosts[i].state=1u;
        s.ghosts[ghost].state=0u;s.ghosts[ghost].pixel=coord(ghost==1u?0x807cu:ghost==2u?0x907cu:0x707cu);
        s.life.release_dots[ghost-1u]=s.life.release_limits[ghost-1u];
        lifecycle_case(&s,0u,ghost,0u,1u);
        for(i=0u;i<40u;++i) lifecycle_case(&s,2u,0u,0u,1u);
        check((uint8_t)(s.ghosts[ghost].state==1u&&coord_word(s.ghosts[ghost].pixel)==0x8064u&&
              coord_word(s.ghosts[ghost].tile)==0x2e2cu&&s.ghosts[ghost].direction==2u),
              "release and house calls reach original normal-movement state",ghost,0u);
    }
    for(value=0u;value<256u;++value) for(i=0u;i<sizeof words/sizeof words[0];++i) {
        for(phase=0u;phase<3u;++phase) {
            lifecycle_seed(&s);s.life.scatter_phase=(uint8_t)value;s.life.scatter_elapsed=words[i];
            lifecycle_case(&s,5u,0u,(uint16_t)(words[i]+phase-1u),1u);
        }
        lifecycle_seed(&s);s.life.scatter_phase=(uint8_t)value;s.life.scatter_elapsed=words[i];s.life.frightened=0u;
        lifecycle_case(&s,6u,0u,0u,1u);
    }
    /* These seeded cases run after the six earlier fixture streams, preserving
     * their existing random sequence and byte identities. */
    for(value=0u;value<4096u;++value) {
        lifecycle_seed(&s);
        for(ghost=0u;ghost<4u;++ghost) {
            arcade_ghost_motion_t *g=&s.ghosts[ghost];
            g->pixel=coord((uint16_t)random_word());g->tile=coord((uint16_t)random_word());
            g->pixel_tile=coord((uint16_t)random_word());g->step=coord((uint16_t)random_word());g->next_step=coord((uint16_t)random_word());
            g->direction=(uint8_t)(random_word()&3u);g->next_direction=(uint8_t)(random_word()&3u);
            g->state=value%5u==0u?(uint8_t)random_word():(uint8_t)(value%4u);
            g->inactive=(uint8_t)random_word();g->frightened=(uint8_t)random_word();g->reverse_pending=(uint8_t)random_word();
            g->tunnel=(uint8_t)random_word();g->normal_pattern=random_word();g->frightened_pattern=random_word();g->tunnel_pattern=random_word();
        }
        s.life.selected=(value&1u)!=0u?0u:(uint8_t)random_word();s.life.house_pattern=(uint8_t)random_word();
        s.life.game_substate=(uint8_t)random_word();s.life.dots_eaten=(uint8_t)random_word();
        s.life.dots_snapshot=(value&1u)!=0u?s.life.dots_eaten:(uint8_t)random_word();
        s.life.release_mode=(uint8_t)(value&1u);s.life.global_dots=(uint8_t)random_word();
        for(i=0u;i<3u;++i) {s.life.release_dots[i]=(uint8_t)random_word();s.life.release_limits[i]=(uint8_t)random_word();}
        s.life.starvation_elapsed=(uint16_t)random_word();s.life.starvation_limit=(uint16_t)random_word();
        s.life.frightened=(value&1u)!=0u?0u:(uint8_t)random_word();s.life.frightened_remaining=(uint16_t)random_word();
        s.life.frightened_phase=(uint8_t)random_word();s.life.combo=(uint8_t)random_word();s.life.player_color=(uint8_t)random_word();
        s.life.sound_frightened=(uint8_t)random_word();s.life.scatter_phase=(uint8_t)random_word();s.life.scatter_elapsed=(uint16_t)random_word();
        for(phase=0u;phase<7u;++phase) lifecycle_case(&s,phase,(uint8_t)(1u+value%3u),(uint16_t)random_word(),(uint8_t)(value%127u==0u));
    }
}

enum { STARTUP_BYTES = 211, STARTUP_RESULT_BYTES = 214 };
static FILE *startup_fixture;
static uint32_t startup_records;
static uint32_t startup_operations[4];
static uint16_t startup_addresses[STARTUP_BYTES];

static void startup_map(void)
{
    static const uint16_t motion[7]={0x4e02u,0x4e0eu,0x4da3u,0x4db6u,0x4db7u,0x4dbbu,0x4dbcu};
    uint8_t i;
    memcpy(startup_addresses,lifecycle_addresses,116u*sizeof(uint16_t));
    memcpy(startup_addresses+116u,player_addresses,sizeof player_addresses);
    for(i=0u;i<8u;++i) startup_addresses[131u+i]=(uint16_t)(0x4d46u+(i/4u)*4u+((i%4u)^2u));
    memcpy(startup_addresses+139u,motion,sizeof motion);
    for(i=0u;i<4u;++i) {
        startup_addresses[146u+i]=(uint16_t)(0x4d52u+(i^2u));
        startup_addresses[150u+i]=(uint16_t)(0x4d4eu+(i^2u));
    }
    memcpy(startup_addresses+154u,lifecycle_addresses+116u,27u*sizeof(uint16_t));
    for(i=0u;i<6u;++i) startup_addresses[181u+i]=(uint16_t)(0x4c02u+2u*i);
    for(i=0u;i<4u;++i) startup_addresses[187u+i]=(uint16_t)(0x4c03u+2u*i);
    startup_addresses[191]=0x4c0du;startup_addresses[192]=0x4dd2u;startup_addresses[193]=0x4dd3u;
    startup_addresses[194]=0x4db0u;startup_addresses[195]=0x4dbdu;startup_addresses[196]=0x4dbeu;
    for(i=0u;i<14u;++i) startup_addresses[197u+i]=(uint16_t)(0x4d86u+i);
}

static void startup_bytes(const arcade_startup_t *s,uint8_t out[STARTUP_BYTES])
{
    lifecycle_test_t lifecycle;
    movement_test_t movement;
    player_test_t player;
    uint8_t life[143],move[110],play[131],i;
    memcpy(lifecycle.ghosts,s->ghosts,sizeof lifecycle.ghosts);lifecycle.life=s->life;
    lifecycle_bytes(&lifecycle,life);memcpy(out,life,116u);memcpy(out+154u,life+116u,27u);
    memset(&movement,0,sizeof movement);movement.rules=s->motion;
    movement_bytes(&movement,move);memcpy(out+139u,move+29u,15u);
    memset(&player,0,sizeof player);player.player=s->player;
    player_bytes(&player,play);memcpy(out+116u,play,23u);
    memcpy(out+181u,s->sprite,6u);memcpy(out+187u,s->ghost_color,4u);
    out[191]=s->fruit_color;out[192]=s->fruit_pixel.row;out[193]=s->fruit_pixel.column;
    out[194]=s->difficulty_parameter;out[195]=(uint8_t)s->frightened_duration;out[196]=(uint8_t)(s->frightened_duration>>8);
    for(i=0u;i<7u;++i) {out[197u+2u*i]=(uint8_t)s->phase_thresholds[i];out[198u+2u*i]=(uint8_t)(s->phase_thresholds[i]>>8);}
}

/* Metadata selection is observed in IX after the actual byte arithmetic.
 * Unsupported profiles stop before $0724's first read. Supported setup stops
 * before $0792's synchronous display call, after all original state writes. */
static void startup_case(arcade_startup_t *s,uint8_t op,uint8_t parameter,uint8_t sample,uint8_t emit)
{
    uint8_t input[STARTUP_BYTES],expected[STARTUP_RESULT_BYTES],actual[STARTUP_RESULT_BYTES];
    uint8_t before[768],mapped[768]={0},status=0u;
    uint16_t i,lookup=0u;
    startup_bytes(s,input);
    for(i=0u;i<768u;++i) cpu.memory[0x4c00u+i]=(uint8_t)((i*37u)^(i>>2)^0x5au);
    for(i=0u;i<STARTUP_BYTES;++i) {
        uint16_t address=startup_addresses[i];
        if(mapped[address-0x4c00u]!=0u&&cpu.memory[address]!=input[i])
            check(0u,"startup duplicate state views agree",i,address);
        cpu.memory[address]=input[i];mapped[address-0x4c00u]=1u;
    }
    z80_store_word(&cpu,0x4e0au,0x4f00u);cpu.memory[0x4f00u]=sample;
    memcpy(before,cpu.memory+0x4c00u,sizeof before);cpu.b=parameter;
    if(op<2u) call(op==0u?0x253du:0x268bu);
    else {
        uint8_t selected=parameter!=0u?parameter:sample;
        ++oracle_calls;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);
        z80_run_until(&cpu,0x070eu,0x0724u);lookup=cpu.ix;
        if(op==3u&&(selected&0x7fu)<21u) {
            z80_run_until(&cpu,cpu.pc,0x0792u);status=1u;
        }
        check((uint8_t)(cpu.sp==0x5ffeu&&cpu.ix==lookup),"startup lookup/display continuation stack",op,cpu.sp);
    }
    for(i=0u;i<STARTUP_BYTES;++i) expected[i]=cpu.memory[startup_addresses[i]];
    expected[211]=status;expected[212]=(uint8_t)lookup;expected[213]=(uint8_t)(lookup>>8);
    for(i=0u;i<768u;++i) if(mapped[i]==0u&&cpu.memory[0x4c00u+i]!=before[i])
        check(0u,"startup writes outside mapped state",op,0x4c00u+i);
    status=0u;lookup=0u;
    if(op==0u) bridge_actor_init(s,parameter);
    else if(op==1u) bridge_house_seed(s,parameter);
    else {
        lookup=arcade_difficulty_address(parameter,sample);
        if(op==3u) status=bridge_difficulty_setup(s,parameter,sample);
    }
    startup_bytes(s,actual);actual[211]=status;actual[212]=(uint8_t)lookup;actual[213]=(uint8_t)(lookup>>8);
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0u;i<sizeof actual;++i) if(expected[i]!=actual[i])
            fprintf(stderr,"startup op%u parameter%u sample%u byte%u expected%02x actual%02x\n",
                    op,parameter,sample,i,expected[i],actual[i]);
        check(0u,"startup original state",op,startup_records);
    }
    check(1u,"startup original state",op,0u);
    if(startup_fixture!=NULL&&emit!=0u) {
        uint8_t header[3]={op,parameter,sample};
        if(fwrite(header,1,sizeof header,startup_fixture)!=sizeof header||
           fwrite(input,1,sizeof input,startup_fixture)!=sizeof input||
           fwrite(expected,1,sizeof expected,startup_fixture)!=sizeof expected) exit(2);
        ++startup_records;++startup_operations[op];
    }
}

static void startup_coherent(arcade_startup_t *s)
{
    s->motion.game_substate=s->life.game_substate;s->motion.dots_eaten=s->life.dots_eaten;
    s->motion.clyde_state=s->ghosts[3].state;s->player.dots_snapshot=s->life.dots_snapshot;
}

static void startup_seed(arcade_startup_t *s,uint8_t fill)
{
    uint8_t i;
    memset(s,fill,sizeof *s);
    for(i=0u;i<4u;++i) {
        s->ghosts[i].pixel=coord((uint16_t)(0xa57cu+i*0x1101u));
        s->ghosts[i].normal_pattern=0x12345678u+i;s->ghosts[i].frightened_pattern=0xabcdef01u+i;
        s->ghosts[i].tunnel_pattern=0x98765432u+i;
    }
    s->player.normal_pattern=0xa5c3f001u;s->player.frightened_pattern=0x13579bdfu;
    s->motion.elroy1_pattern=0x2468ace0u;s->motion.elroy2_pattern=0xfedcba98u;
    s->fruit_pixel=coord(0xa55au);s->frightened_duration=0x369cu;
    s->life.starvation_limit=0x1234u;s->life.starvation_elapsed=0x1233u;s->life.scatter_elapsed=0xfeffu;
    for(i=0u;i<7u;++i) s->phase_thresholds[i]=(uint16_t)(0x3210u+i*0x1001u);
    startup_coherent(s);
}

static uint16_t startup_reference_word(uint16_t address)
{
    return (uint16_t)((uint16_t)reference_rom[address]|((uint16_t)reference_rom[address+1u]<<8));
}

static void startup_table_tests(void)
{
    uint8_t profile,i;
    /* Validate retained records that no current metadata row selects, too.
     * Expected values are decoded from verified source bytes, never another
     * copy of the C constants or the translated initializer's output. */
    for(profile=0u;profile<7u;++profile) {
        const arcade_speed_profile_t *p=&arcade_speed_profiles[profile];
        uint32_t actual[7]={p->player.normal,p->player.frightened,p->player.elroy2,p->player.elroy1,
                            p->ghost.normal,p->ghost.frightened,p->ghost.tunnel};
        uint16_t base=(uint16_t)(0x330fu+42u*profile);
        for(i=0u;i<7u;++i) {
            uint16_t address=(uint16_t)(base+4u*i);
            uint32_t expected=((uint32_t)startup_reference_word(address)<<16)|
                              startup_reference_word((uint16_t)(address+2u));
            check((uint8_t)(actual[i]==expected),"original speed-mask data",profile,i);
            check((uint8_t)(p->phase.values[i]==startup_reference_word((uint16_t)(base+28u+2u*i))),
                  "original phase-threshold data",profile,i);
        }
    }
    for(profile=0u;profile<21u;++profile) for(i=0u;i<6u;++i)
        check((uint8_t)(arcade_difficulty_profiles[profile][i]==reference_rom[0x0796u+6u*profile+i]),
              "original difficulty metadata",profile,i);
    for(profile=0u;profile<4u;++profile) for(i=0u;i<3u;++i)
        check((uint8_t)(arcade_release_profiles[profile][i]==reference_rom[0x0843u+3u*profile+i]),
              "original release-limit data",profile,i);
    for(profile=0u;profile<9u;++profile) {
        for(i=0u;i<2u;++i) check((uint8_t)(arcade_elroy_profiles[profile][i]==reference_rom[0x084fu+2u*profile+i]),
              "original Elroy-limit data",profile,i);
        check((uint8_t)(arcade_frightened_profiles[profile]==startup_reference_word((uint16_t)(0x0861u+2u*profile))),
              "original frightened-duration data",profile,0u);
    }
    for(profile=0u;profile<3u;++profile)
        check((uint8_t)(arcade_starvation_profiles[profile]==startup_reference_word((uint16_t)(0x0873u+2u*profile))),
              "original starvation-duration data",profile,0u);
}

static void startup_tests(void)
{
    arcade_startup_t s;
    uint32_t value;
    uint8_t i,op;
    startup_map();
    startup_table_tests();
    for(value=0u;value<256u;++value) {
        startup_seed(&s,(uint8_t)value);startup_case(&s,0u,(uint8_t)value,0u,1u);
        check((uint8_t)(value==0u?coord_word(s.fruit_pixel)==0u:coord_word(s.fruit_pixel)==0xa55au),
              "alternate actor placement preserves fruit position",value,0u);
    }
    for(value=0u;value<65536u;++value) {
        uint8_t parameter=(uint8_t)value,sample=(uint8_t)(value>>8);
        startup_seed(&s,sample);s.ghosts[0].state=sample;
        startup_case(&s,1u,parameter,0u,(uint8_t)(parameter==1u||sample==0u||sample==1u||sample==255u));
        startup_seed(&s,(uint8_t)(value^(value>>8)));
        startup_case(&s,2u,parameter,sample,(uint8_t)(parameter==0u||sample==0u||sample==255u));
        startup_case(&s,3u,parameter,sample,(uint8_t)(parameter==0u||sample==0u||sample==255u));
    }
    /* Every coherent preexisting byte value survives unsupported/lookup-only
     * calls; valid initialization is checked against original writes as well. */
    for(value=0u;value<4096u;++value) {
        startup_seed(&s,(uint8_t)random_word());
        for(i=0u;i<4u;++i) {
            s.ghosts[i].pixel=coord((uint16_t)random_word());s.ghosts[i].tile=coord((uint16_t)random_word());
            s.ghosts[i].pixel_tile=coord((uint16_t)random_word());s.ghosts[i].step=coord((uint16_t)random_word());
            s.ghosts[i].next_step=coord((uint16_t)random_word());s.ghosts[i].state=(uint8_t)random_word();
            s.ghosts[i].normal_pattern=random_word();s.ghosts[i].frightened_pattern=random_word();s.ghosts[i].tunnel_pattern=random_word();
        }
        s.player.pixel=coord((uint16_t)random_word());s.player.tile=coord((uint16_t)random_word());
        s.player.normal_pattern=random_word();s.player.frightened_pattern=random_word();
        s.motion.elroy1_pattern=random_word();s.motion.elroy2_pattern=random_word();
        s.fruit_pixel=coord((uint16_t)random_word());s.frightened_duration=(uint16_t)random_word();
        s.life.starvation_limit=(uint16_t)random_word();s.life.starvation_elapsed=(uint16_t)random_word();
        s.life.scatter_elapsed=(uint16_t)random_word();
        for(i=0u;i<7u;++i) s.phase_thresholds[i]=(uint16_t)random_word();
        startup_coherent(&s);
        for(op=0u;op<4u;++op) startup_case(&s,op,(uint8_t)(value%3u==0u?0u:random_word()),
            (uint8_t)random_word(),(uint8_t)(value%127u==0u));
    }
    /* The original queued startup order: position actors, seed the house
     * mask/state, then select level data; the display remains a continuation. */
    for(value=0u;value<21u;++value) {
        startup_seed(&s,0u);startup_case(&s,0u,0u,0u,1u);
        startup_case(&s,1u,0u,0u,1u);startup_case(&s,3u,0u,(uint8_t)value,1u);
        check((uint8_t)(coord_word(s.ghosts[0].pixel)==0x8064u&&s.ghosts[0].state==1u&&
              s.life.house_pattern==0x55u&&coord_word(s.player.pixel)==0x80c4u),
              "original actor/house/difficulty initialization sequence",value,0u);
    }
}


/* The original dispatcher contains four direct CALLs at $1047..$1052. This
 * fixture executes those actual bytes and compares one coherent shared state;
 * queued target requests remain queued, exactly as in that original prefix. */
enum { SEQUENCE_BYTES=196 };
typedef struct {
    arcade_ghost_motion_t ghosts[4];
    arcade_motion_rules_t rules;
    arcade_task_queue_t queue;
} sequence_test_t;
static FILE *sequence_fixture;
static uint32_t sequence_records;
static uint16_t sequence_addresses[SEQUENCE_BYTES];

static void sequence_map(void)
{
    static const uint16_t flags[6]={0x4e02u,0x4e0eu,0x4db6u,0x4db7u,0x4dbbu,0x4dbcu};
    uint16_t i;
    memcpy(sequence_addresses,lifecycle_addresses,116u*sizeof(uint16_t));
    memcpy(sequence_addresses+116u,flags,sizeof flags);
    for(i=0u;i<4u;++i) {
        sequence_addresses[122u+i]=(uint16_t)(0x4d52u+(i^2u));
        sequence_addresses[126u+i]=(uint16_t)(0x4d4eu+(i^2u));
    }
    for(i=0u;i<64u;++i) sequence_addresses[130u+i]=(uint16_t)(0x4cc0u+i);
    /* Last two bytes encode pointer offsets, not raw RAM bytes. */
}
static void sequence_bytes(const sequence_test_t *s,uint8_t out[SEQUENCE_BYTES])
{
    movement_test_t m;
    uint8_t temp[110],i;
    memset(&m,0,sizeof m);m.rules=s->rules;m.queue=s->queue;
    for(i=0u;i<4u;++i) {
        m.ghost=s->ghosts[i];movement_bytes(&m,temp);memcpy(out+29u*i,temp,29u);
    }
    out[116]=temp[29];out[117]=temp[30];memcpy(out+118u,temp+32u,12u);
    memcpy(out+130u,temp+44u,66u);
}
static void sequence_case(sequence_test_t *s,uint8_t colors[8])
{
    uint8_t input[SEQUENCE_BYTES],expected[SEQUENCE_BYTES],actual[SEQUENCE_BYTES];
    uint16_t addresses[8],i;
    s->rules.clyde_state=s->ghosts[ARCADE_CLYDE].state;
    sequence_bytes(s,input);
    for(i=0u;i<194u;++i) cpu.memory[sequence_addresses[i]]=input[i];
    z80_store_word(&cpu,0x4c80u,(uint16_t)(0x4cc0u+2u*input[194]));
    z80_store_word(&cpu,0x4c82u,(uint16_t)(0x4cc0u+2u*input[195]));
    for(i=0u;i<4u;++i) {
        z80_set_hl(&cpu,coord_word(s->ghosts[i].pixel_tile));call(0x2052u);addresses[2u*i]=z80_hl(&cpu);
        z80_set_hl(&cpu,coord_word(s->ghosts[i].tile));call(0x2052u);addresses[2u*i+1u]=z80_hl(&cpu);
    }
    for(i=0u;i<8u;++i) cpu.memory[addresses[i]]=colors[i];
    for(i=0u;i<8u;++i) colors[i]=cpu.memory[addresses[i]];
    ++oracle_calls;cpu.sp=0x6000u;z80_run_until(&cpu,0x1047u,0x1053u);
    check(cpu.sp==0x6000u,"four original movement calls return",cpu.sp,sequence_records);
    for(i=0u;i<194u;++i) expected[i]=cpu.memory[sequence_addresses[i]];
    expected[194]=(uint8_t)((z80_word(&cpu,0x4c80u)-0x4cc0u)/2u);
    expected[195]=(uint8_t)((z80_word(&cpu,0x4c82u)-0x4cc0u)/2u);
    bridge_motion_load(&s->rules);
    for(i=0u;i<4u;++i) bridge_ghost_load(&s->ghosts[i],(uint8_t)i);
    arcade_game.queue=s->queue;
    arcade_move_blinky(colors[0],colors[1]);
    arcade_move_pinky(colors[2],colors[3]);
    arcade_move_inky(colors[4],colors[5]);
    arcade_move_clyde(colors[6],colors[7]);
    for(i=0u;i<4u;++i) bridge_ghost_save(&s->ghosts[i],(uint8_t)i);
    bridge_motion_save(&s->rules);s->queue=arcade_game.queue;
    sequence_bytes(s,actual);
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0u;i<SEQUENCE_BYTES;++i) if(expected[i]!=actual[i])
            fprintf(stderr,"sequence case%u byte%u expected%02x actual%02x\n",sequence_records,i,expected[i],actual[i]);
        check(0u,"sequential fixed ghost entries",sequence_records,0u);
    }
    check(1u,"sequential fixed ghost entries and ordered queue",sequence_records,0u);
    if(sequence_fixture!=NULL) {
        if(fwrite(colors,1,8u,sequence_fixture)!=8u||
           fwrite(input,1,sizeof input,sequence_fixture)!=sizeof input||
           fwrite(expected,1,sizeof expected,sequence_fixture)!=sizeof expected) exit(2);
    }
    ++sequence_records;
}
static void sequence_seed(sequence_test_t *s)
{
    movement_test_t m;
    uint8_t i;
    memset(s,0,sizeof *s);movement_seed(&m);s->rules=m.rules;s->queue=m.queue;
    s->rules.elroy1=0u;s->rules.elroy2=0u;
    for(i=0u;i<4u;++i) {
        s->ghosts[i]=m.ghost;
        s->ghosts[i].pixel=coord((uint16_t)(0x8484u+i*0x1010u));
        s->ghosts[i].tile=coord((uint16_t)(0x3028u+i*0x0303u));
        s->ghosts[i].pixel_tile=coord((uint16_t)(0x3029u+i*0x0303u));
        s->ghosts[i].state=1u;s->ghosts[i].inactive=0u;s->ghosts[i].frightened=0u;
        s->ghosts[i].reverse_pending=0u;s->ghosts[i].normal_pattern=0xffffffffu;
        s->ghosts[i].frightened_pattern=0xffffffffu;s->ghosts[i].tunnel_pattern=0xffffffffu;
    }
}
static void sequence_tests(void)
{
    sequence_test_t s;
    uint8_t colors[8],i;
    uint16_t sample;
    sequence_map();
    for(sample=0u;sample<64u;++sample) {
        sequence_seed(&s);memset(colors,0,sizeof colors);
        for(i=0u;i<4u;++i) {
            s.ghosts[i].frightened=(uint8_t)((sample>>i)&1u);
            s.ghosts[i].inactive=(uint8_t)((sample>>((i&1u)+4u))&1u);
        }
        sequence_case(&s,colors);
    }
    for(sample=0u;sample<32u;++sample) {
        sequence_seed(&s);memset(colors,0,sizeof colors);s.queue.write_index=(uint8_t)sample;
        sequence_case(&s,colors);
    }
    sequence_seed(&s);
    for(sample=0u;sample<32u;++sample) {
        memset(colors,0,sizeof colors);sequence_case(&s,colors);
    }
    for(sample=0u;sample<384u;++sample) {
        sequence_seed(&s);
        s.rules.game_substate=(uint8_t)random_word();s.rules.dots_eaten=(uint8_t)random_word();
        s.rules.elroy1=(uint8_t)(sample&1u);s.rules.elroy2=(uint8_t)((sample>>1)&1u);
        s.rules.threshold1=(uint8_t)random_word();s.rules.threshold2=(uint8_t)random_word();
        s.rules.elroy1_pattern=random_word();s.rules.elroy2_pattern=random_word();
        s.queue.write_index=(uint8_t)(random_word()&31u);s.queue.read_index=(uint8_t)(random_word()&31u);
        for(i=0u;i<4u;++i) {
            arcade_ghost_motion_t *g=&s.ghosts[i];
            g->pixel=coord((uint16_t)random_word());g->tile=coord((uint16_t)random_word());
            g->pixel_tile=coord((uint16_t)random_word());g->step=coord((uint16_t)random_word());
            g->next_step=coord((uint16_t)random_word());g->direction=(uint8_t)(random_word()&3u);
            g->next_direction=(uint8_t)(random_word()&3u);g->reverse_pending=(uint8_t)random_word();
            g->frightened=(uint8_t)((sample>>i)&1u);g->state=(sample&7u)==0u?(uint8_t)random_word():1u;
            g->inactive=(sample&15u)==0u?(uint8_t)random_word():0u;
            g->normal_pattern=random_word();g->frightened_pattern=random_word();g->tunnel_pattern=random_word();
            colors[2u*i]=(sample&3u)==0u?0x1bu:(uint8_t)random_word();colors[2u*i+1u]=(uint8_t)random_word();
        }
        sequence_case(&s,colors);
    }
    check(sequence_records==512u,"sequential fixture count",sequence_records,0u);
}


/* Canonical maze fixture: op1 + saved34 + tile memory1024, followed by
 * original saved34 + tile memory1024 + ordered access count2 =2119 bytes. */
static FILE *maze_fixture;
static FILE *maze_access_fixture;
static const char *maze_fixture_path;
static uint32_t maze_records,maze_operations[4];
static uint8_t maze_last_original[1024];
static void maze_state_bytes(uint8_t bytes[34])
{
    memcpy(bytes,arcade_game.pellet_bits,30u);memcpy(bytes+30u,arcade_game.energizer_tiles,4u);
}
static void maze_case(uint8_t op,uint8_t emit)
{
    static const uint16_t entries[4]={0x2419u,0x2448u,0x2487u,0x24c9u};
    uint8_t input[1059],expected[1060],actual[1060],before[768];
    maze_access_t expected_access[600];
    uint16_t i,count=0u;
    input[0]=op;maze_state_bytes(input+1u);memcpy(input+35u,test_video_tiles,1024u);
    for(i=0u;i<768u;++i)cpu.memory[0x4c00u+i]=(uint8_t)(i*37u+0x5au);
    memcpy(cpu.memory+0x4e16u,input+1u,34u);memcpy(cpu.memory+0x4000u,input+35u,1024u);
    memcpy(before,cpu.memory+0x4c00u,sizeof before);
    ++oracle_calls;cpu.sp=0x6000u;z80_push(&cpu,0xffffu);cpu.pc=entries[op];cpu.instructions=0u;
    while(cpu.pc!=0xffffu) {
        uint16_t address=0u;
        uint8_t kind=0u,value=0u;
        if(cpu.instructions>=20000u)check(0u,"maze original instruction budget",op,cpu.pc);
        if(cpu.pc==0x242du||cpu.pc==0x2442u) {kind=1u;address=z80_hl(&cpu);value=cpu.a;}
        else if(cpu.pc==0x2463u) {kind=1u;address=z80_hl(&cpu);value=0x10u;}
        else if(cpu.pc==0x2475u||cpu.pc==0x247au||cpu.pc==0x247fu||cpu.pc==0x2484u) {
            kind=1u;address=z80_de(&cpu);value=cpu.memory[z80_hl(&cpu)];
        } else if(cpu.pc==0x249cu||cpu.pc==0x24b7u||cpu.pc==0x24bcu||cpu.pc==0x24c1u||cpu.pc==0x24c6u) {
            kind=2u;address=z80_hl(&cpu);value=cpu.memory[address];
        }
        if(kind!=0u) {
            if(count>=600u||address<0x4000u||address>=0x4400u)check(0u,"maze access bounds",op,address);
            expected_access[count].address=address;expected_access[count].value=value;expected_access[count].kind=kind;
            memcpy(expected_access[count].state,cpu.memory+0x4e16u,34u);++count;
        }
        z80_step(&cpu);
    }
    check(cpu.sp==0x6000u,"maze original return",op,cpu.sp);
    memcpy(expected,cpu.memory+0x4e16u,34u);memcpy(expected+34u,cpu.memory+0x4000u,1024u);
    expected[1058]=(uint8_t)count;expected[1059]=(uint8_t)(count>>8);
    for(i=0u;i<768u;++i)if((i<0x216u||i>=0x238u)&&before[i]!=cpu.memory[0x4c00u+i])
        check(0u,"maze original writes outside saved pellet state",op,0x4c00u+i);
    /* Serialize only original accesses, before translated execution. The
     * fixed-size state fixture remains unchanged; this sidecar keeps order. */
    if(maze_access_fixture!=NULL&&emit!=0u) {
        uint8_t header[2]={(uint8_t)count,(uint8_t)(count>>8)};
        if(fwrite(header,1,2u,maze_access_fixture)!=2u)exit(2);
        for(i=0u;i<count;++i) {
            uint8_t event[4]={expected_access[i].kind,(uint8_t)expected_access[i].address,
                (uint8_t)(expected_access[i].address>>8),expected_access[i].value};
            if(fwrite(event,1,4u,maze_access_fixture)!=4u)exit(2);
        }
    }
    test_maze_access_count=0u;test_maze_active=1u;
    if(op==0u)arcade_maze_draw();else if(op==1u)arcade_pellets_draw();
    else if(op==2u)arcade_pellets_save();else arcade_pellets_init();
    test_maze_active=0u;maze_state_bytes(actual);memcpy(actual+34u,test_video_tiles,1024u);
    actual[1058]=(uint8_t)test_maze_access_count;actual[1059]=(uint8_t)(test_maze_access_count>>8);
    if(memcmp(expected,actual,sizeof actual)!=0) {
        for(i=0u;i<sizeof actual;++i)if(expected[i]!=actual[i])
            fprintf(stderr,"maze op%u byte%u expected%02x actual%02x\n",op,i,expected[i],actual[i]);
        check(0u,"maze canonical state and all tile memory",op,maze_records);
    }
    for(i=0u;i<count;++i) {
        const maze_access_t *a=&test_maze_access[i],*e=&expected_access[i];
        check((uint8_t)(a->address==e->address&&a->value==e->value&&a->kind==e->kind&&
            memcmp(a->state,e->state,34u)==0),"maze ordered access and intermediate pellet state",op,i);
    }
    check(1u,"maze original state",op,maze_records);memcpy(maze_last_original,expected+34u,1024u);
    if(maze_fixture!=NULL&&emit!=0u) {
        if(fwrite(input,1,sizeof input,maze_fixture)!=sizeof input||fwrite(expected,1,sizeof expected,maze_fixture)!=sizeof expected)exit(2);
        ++maze_records;++maze_operations[op];
    }
}
static void maze_seed(uint8_t state,uint8_t tile)
{
    memset(arcade_game.pellet_bits,state,30u);memset(arcade_game.energizer_tiles,state,4u);
    memset(test_video_tiles,tile,1024u);
}
static void maze_tests(void)
{
    static const uint8_t patterns[16]={0u,1u,2u,4u,8u,0x10u,0x20u,0x40u,0x80u,0xffu,0x55u,0xaau,0x7fu,0xfeu,0x81u,0x18u};
    uint16_t value,i,address;
    uint8_t op;
    for(i=0u;i<381u;++i)check(arcade_maze_stream[i]==reference_rom[0x3435u+i],"verified maze data",i,0u);
    for(i=0u;i<240u;++i)check(arcade_pellet_deltas[i]==reference_rom[0x35b5u+i],"verified pellet deltas",i,0u);
    for(value=0u;value<256u;++value) {
        maze_seed((uint8_t)~value,(uint8_t)value);maze_case(0u,(uint8_t)(value%8u==0u));
        maze_seed((uint8_t)value,(uint8_t)~value);maze_case(1u,(uint8_t)(value%16u==0u));
        maze_seed((uint8_t)~value,(uint8_t)value);maze_case(2u,(uint8_t)(value<4u||value==0x0fu||value==0x10u||value==0x14u||value==0xffu));
        maze_seed((uint8_t)value,(uint8_t)~value);maze_case(3u,(uint8_t)(value%16u==0u));
    }
    for(i=0u;i<240u;++i) {
        maze_seed(0u,0xa5u);arcade_game.pellet_bits[i/8u]=(uint8_t)(0x80u>>(i&7u));maze_case(1u,1u);
        maze_seed(0xa5u,0x40u);address=0x4000u;
        for(value=0u;value<=i;++value)address=(uint16_t)(address+reference_rom[0x35b5u+value]);
        test_video_tiles[address-0x4000u]=0x10u;maze_case(2u,1u);
    }
    for(value=0u;value<256u;++value) for(i=0u;i<4u;++i) {
        maze_seed(0u,0x40u);arcade_game.energizer_tiles[i]=(uint8_t)value;maze_case(1u,0u);
        maze_seed(0xa5u,0x40u);
        test_video_tiles[(i==0u?0x64u:i==1u?0x78u:i==2u?0x384u:0x398u)]=(uint8_t)value;maze_case(2u,0u);
    }
    for(value=0u;value<1024u;++value) {
        for(i=0u;i<30u;++i)arcade_game.pellet_bits[i]=(uint8_t)random_word();
        for(i=0u;i<4u;++i)arcade_game.energizer_tiles[i]=(uint8_t)random_word();
        for(i=0u;i<1024u;++i)test_video_tiles[i]=(uint8_t)random_word();
        op=(uint8_t)(value&3u);maze_case(op,(uint8_t)(value<32u));
    }
    /* Actual state continuation: blank tile memory -> walls -> fresh saved
     * dots -> drawn dots -> save -> erase one dot/energizer -> save -> redraw.
     * Tile data from the final frame is available for a diagnostic rendering. */
    maze_seed(0xa5u,0x40u);maze_case(0u,1u);maze_case(3u,1u);maze_case(1u,1u);maze_case(2u,1u);
    test_video_tiles[0x62u]=0x40u;test_video_tiles[0x64u]=0x40u;maze_case(2u,1u);
    maze_case(1u,1u);
    if(maze_fixture!=NULL) {
        char path[4096];FILE *out;
        /* This evidence file contains actual original and translated tile
         * bytes, not reconstructed glyphs or a substitute game renderer. */
        if(snprintf(path,sizeof path,"%s.tiles.csv",maze_fixture_path)>= (int)sizeof path)exit(2);
        out=fopen(path,"w");if(out==NULL)exit(2);fputs("offset,original,c\n",out);
        for(i=0u;i<1024u;++i)fprintf(out,"%u,%u,%u\n",i,maze_last_original[i],test_video_tiles[i]);
        if(fclose(out)!=0)exit(2);
    }
    /* Keep all sixteen named bit patterns visible in the full host corpus. */
    for(i=0u;i<16u;++i) {maze_seed(patterns[i],0x40u);maze_case(1u,0u);}
}

int main(int argc, char **argv)
{
    uint8_t range;
    if (argc > 11) return 2;
    if (argc >= 2 && strcmp(argv[1], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'Z', '8', '0', 'V', '1', 0 };
        fixture = fopen(argv[1], "wb");
        if (fixture == NULL || fwrite(magic, 1, sizeof magic, fixture) != sizeof magic) return 2;
    }
    if (argc >= 3 && strcmp(argv[2], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'S', 'C', 'H', 'V', '1', 0 };
        scheduler_fixture = fopen(argv[2], "wb");
        if (scheduler_fixture == NULL ||
            fwrite(magic, 1, sizeof magic, scheduler_fixture) != sizeof magic) return 2;
    }
    if (argc >= 4 && strcmp(argv[3], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'M', 'O', 'V', 'V', '1', 0 };
        movement_fixture = fopen(argv[3], "wb");
        if (movement_fixture == NULL ||
            fwrite(magic,1,sizeof magic,movement_fixture)!=sizeof magic) return 2;
    }
    if (argc >= 5 && strcmp(argv[4], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'P', 'L', 'Y', 'V', '1', 0 };
        player_fixture = fopen(argv[4], "wb");
        if (player_fixture == NULL || fwrite(magic,1,sizeof magic,player_fixture)!=sizeof magic) return 2;
    }
    if (argc >= 6 && strcmp(argv[5], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'I', 'N', 'T', 'V', '1', 0 };
        interaction_fixture = fopen(argv[5], "wb");
        if (interaction_fixture == NULL || fwrite(magic,1,sizeof magic,interaction_fixture)!=sizeof magic) return 2;
    }
    if (argc >= 7 && strcmp(argv[6], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'S', 'C', 'R', 'V', '1', 0 };
        scoring_fixture = fopen(argv[6], "wb");
        if (scoring_fixture == NULL || fwrite(magic,1,sizeof magic,scoring_fixture)!=sizeof magic) return 2;
    }
    if (argc >= 8 && strcmp(argv[7], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'L', 'I', 'F', 'V', '1', 0 };
        lifecycle_fixture = fopen(argv[7], "wb");
        if (lifecycle_fixture == NULL || fwrite(magic,1,sizeof magic,lifecycle_fixture)!=sizeof magic) return 2;
    }
    if (argc >= 9 && strcmp(argv[8], "-") != 0) {
        static const uint8_t magic[8] = { 'P', 'M', 'S', 'T', 'A', 'V', '1', 0 };
        startup_fixture=fopen(argv[8],"wb");
        if(startup_fixture==NULL||fwrite(magic,1,sizeof magic,startup_fixture)!=sizeof magic) return 2;
    }
    if(argc >= 10 && strcmp(argv[9], "-") != 0) {
        static const uint8_t magic[8]={'P','M','S','E','Q','V','1',0};
        sequence_fixture=fopen(argv[9],"wb");
        if(sequence_fixture==NULL||fwrite(magic,1,sizeof magic,sequence_fixture)!=sizeof magic) return 2;
    }
    if(argc == 11) {
        static const uint8_t magic[8]={'P','M','M','A','Z','V','1',0};
        char path[4096];
        static const uint8_t access_magic[8]={'P','M','M','A','I','O','1',0};
        maze_fixture_path=argv[10];maze_fixture=fopen(maze_fixture_path,"wb");
        if(snprintf(path,sizeof path,"%s.access.bin",maze_fixture_path)>=(int)sizeof path)return 2;
        maze_access_fixture=fopen(path,"wb");
        if(maze_access_fixture==NULL||fwrite(access_magic,1,8u,maze_access_fixture)!=8u)return 2;
        if(maze_fixture==NULL||fwrite(magic,1,sizeof magic,maze_fixture)!=sizeof magic)return 2;
    }
    memcpy(cpu.memory, reference_rom, sizeof reference_rom);
    for (range = 0u; range < sizeof reference_code_ranges / sizeof reference_code_ranges[0];
         ++range) {
        uint16_t start = reference_code_ranges[range][0];
        uint16_t end = reference_code_ranges[range][1];
        memset(cpu.executable + start, 1, (size_t)(end - start));
    }
    oracle_self_checks();
    coordinate_and_distance_tests();
    projected_target_tests();
    steering_tests();
    command_tests();
    scheduler_tests();
    movement_tests();
    player_tests();
    interaction_tests();
    scoring_tests();
    lifecycle_tests();
    startup_tests();
    sequence_tests();
    maze_tests();
    if(sequence_fixture!=NULL) {
        printf("Sequence fixture: %" PRIu32 " original-instruction records\n",sequence_records);
        if(fclose(sequence_fixture)!=0) return 2;
    }
    if(maze_fixture!=NULL) {
        printf("Maze fixture: %" PRIu32 " original-instruction records; ops",maze_records);
        for(range=0u;range<4u;++range)printf(" %" PRIu32,maze_operations[range]);
        putchar('\n');if(fclose(maze_fixture)!=0||fclose(maze_access_fixture)!=0)return 2;
    }
    printf("PASS: %" PRIu32 " comparisons, %" PRIu32 " original-instruction runs\n",
           checks, oracle_calls);
    if (fixture != NULL) {
        printf("Native fixture: %" PRIu32 " records from original Z80 outputs\n", fixture_records);
        if (fclose(fixture) != 0) return 2;
    }
    if (scheduler_fixture != NULL) {
        printf("Scheduler fixture: %" PRIu32 " original-instruction records\n", scheduler_records);
        if (fclose(scheduler_fixture) != 0) return 2;
    }
    if (movement_fixture != NULL) {
        printf("Movement fixture: %" PRIu32 " original-instruction records\n", movement_records);
        if (fclose(movement_fixture)!=0) return 2;
    }
    if (player_fixture != NULL) {
        printf("Player fixture: %" PRIu32 " original-instruction records\n", player_records);
        if (fclose(player_fixture)!=0) return 2;
    }
    if (interaction_fixture != NULL) {
        printf("Interaction fixture: %" PRIu32 " original-instruction records\n", interaction_records);
        if (fclose(interaction_fixture)!=0) return 2;
    }
    if (scoring_fixture != NULL) {
        printf("Scoring fixture: %" PRIu32 " original-instruction records\n", scoring_records);
        if (fclose(scoring_fixture)!=0) return 2;
    }
    if (lifecycle_fixture != NULL) {
        printf("Lifecycle fixture: %" PRIu32 " original-instruction records; ops",lifecycle_records);
        for(range=0u;range<7u;++range) printf(" %" PRIu32,lifecycle_operations[range]);
        putchar('\n');
        if(fclose(lifecycle_fixture)!=0) return 2;
    }
    if(startup_fixture!=NULL) {
        printf("Startup fixture: %" PRIu32 " original-instruction records; ops",startup_records);
        for(range=0u;range<4u;++range) printf(" %" PRIu32,startup_operations[range]);
        putchar('\n');
        if(fclose(startup_fixture)!=0) return 2;
    }
    return 0;
}
