/* Original-instruction frightened differential test; never linked in game. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t draft_video_read(uint16_t address);
#define ARCADE_VIDEO_READ(address) draft_video_read((address))
#define ARCADE_COLOR_READ(address) ((uint8_t)((void)(address), 0u))
#define ARCADE_COLOR_WRITE(address, value) ((void)(address), (void)(value))
#include "../pacman_arcade.c"
#include "../../../tests/support/z80_subset.h"
#include "frightened_reference.h"
static z80_t cpu;
static uint16_t actual_reads[4], expected_reads[4];
static uint8_t actual_count, expected_count;
static uint32_t calls, checks;

static void check(uint8_t ok, const char *name, uint32_t a, uint32_t b)
{
    ++checks;
    if (!ok) {
        fprintf(stderr, "%s at %lu/%lu, call %lu, check %lu\n", name,
                (unsigned long)a, (unsigned long)b, (unsigned long)calls, (unsigned long)checks);
        exit(1);
    }
}
static uint8_t draft_video_read(uint16_t address)
{
    if (actual_count >= 4u) abort();
    actual_reads[actual_count++] = address;
    return cpu.memory[address];
}
static void oracle(uint16_t entry)
{
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = entry;
    cpu.instructions = 0u;
    expected_count = 0u;
    while (cpu.pc != 0xffffu) {
        if (cpu.instructions > 2000u) abort();
        if (cpu.pc == 0x2015u || cpu.pc == 0x2998u) {
            if (expected_count >= 4u) abort();
            expected_reads[expected_count++] = z80_hl(&cpu);
        }
        z80_step(&cpu);
    }
    check((uint8_t)(cpu.sp == 0x6000u), "balanced original stack", entry, 0u);
    ++calls;
}
static uint16_t pack(arcade_coord_t p)
{
    return (uint16_t)((uint16_t)p.row | ((uint16_t)p.column << 8));
}
static arcade_coord_t unpack(uint16_t value)
{
    arcade_coord_t p = { (uint8_t)value, (uint8_t)(value >> 8) };
    return p;
}
static void rng_tests(void)
{
    uint32_t seed;
    for (seed = 0u; seed < 65536u; ++seed) {
        uint8_t direction;
        z80_store_word(&cpu, 0x4dc9u, (uint16_t)seed);
        z80_call(&cpu, 0x2a23u);
        ++calls;
        arcade_game.frightened_random = (uint16_t)seed;
        direction = arcade_frightened_random_direction();
        check((uint8_t)(direction == (cpu.a & 3u)), "all raw RNG words", seed, direction);
        check((uint8_t)(arcade_game.frightened_random == z80_word(&cpu, 0x4dc9u)),
              "RNG original pointer", seed, arcade_game.frightened_random);
    }
}
static void selection_case(uint16_t seed, uint8_t ghost, uint8_t inactive,
                           uint8_t direction, uint8_t walls, arcade_coord_t position)
{
    static const uint16_t entries[4] = { 0x283bu, 0x2865u, 0x288fu, 0x28b9u };
    arcade_game_t expected;
    uint8_t i;
    memset(&arcade_game, 0xa5, sizeof arcade_game);
    arcade_game.frightened_random = seed;
    for (i = 0u; i < 4u; ++i) {
        arcade_game.ghost_tile[i].row = (uint8_t)(0x24u + i);
        arcade_game.ghost_tile[i].column = (uint8_t)(0x28u + i);
        arcade_game.ghost_next_direction[i] = i;
    }
    arcade_game.ghost_tile[ghost] = position;
    arcade_game.ghost_next_direction[ghost] = direction;
    arcade_game.ghost_inactive[ghost] = inactive;
    expected = arcade_game;
    memset(cpu.memory + 0x4d00u, 0x5a, 0x100u);
    for (i = 0u; i < 4u; ++i) {
        z80_store_word(&cpu, (uint16_t)(0x4d0au + i * 2u), pack(arcade_game.ghost_tile[i]));
        z80_store_word(&cpu, (uint16_t)(0x4d1eu + i * 2u), pack(arcade_game.ghost_next_step[i]));
        cpu.memory[0x4d2cu + i] = arcade_game.ghost_next_direction[i];
        cpu.memory[0x4dacu + i] = arcade_game.ghost_inactive[i];
    }
    z80_store_word(&cpu, 0x4dc9u, seed);
    z80_store_word(&cpu, 0x4d40u, pack(arcade_game.steering_target));
    z80_store_word(&cpu, 0x4d44u, arcade_game.steering_distance);
    for (i = 0u; i < 4u; ++i) {
        /* Compute adapter addresses by the original coordinate/address code,
         * not the translated functions under test. The chosen tile byte cycles
         * through all high/low-bit combinations across the exhaustive seeds. */
        cpu.ix = (uint16_t)(0x32ffu + i * 2u);
        cpu.iy = (uint16_t)(0x4d0au + ghost * 2u);
        z80_call(&cpu, 0x2000u);
        z80_call(&cpu, 0x202du);
        cpu.memory[z80_hl(&cpu)] = (walls & (uint8_t)(1u << i)) != 0u
            ? (uint8_t)(0xc0u | ((seed + i) & 0x3fu))
            : (uint8_t)((seed + i) % 0xc0u);
    }
    oracle(entries[ghost]);
    expected.frightened_random = z80_word(&cpu, 0x4dc9u);
    expected.steering_direction = cpu.memory[0x4d3bu];
    expected.steering_target = unpack(z80_word(&cpu, 0x4d40u));
    expected.steering_distance = z80_word(&cpu, 0x4d44u);
    expected.ghost_next_direction[ghost] = cpu.memory[0x4d2cu + ghost];
    expected.ghost_next_step[ghost] = unpack(z80_word(&cpu, (uint16_t)(0x4d1eu + ghost * 2u)));
    actual_count = 0u;
    switch (ghost) {
    case 0u: arcade_frightened_blinky(); break;
    case 1u: arcade_frightened_pinky(); break;
    case 2u: arcade_frightened_inky(); break;
    case 3u: arcade_frightened_clyde(); break;
    default: abort();
    }
    check((uint8_t)(memcmp(&arcade_game, &expected, sizeof expected) == 0),
          "all canonical state including untouched fields", seed, (uint32_t)ghost * 256u + walls);
    check((uint8_t)(actual_count == expected_count), "tile read count", seed, walls);
    for (i = 0u; i < expected_count; ++i)
        check((uint8_t)(actual_reads[i] == expected_reads[i]), "tile read order/address", seed, i);
}
int main(void)
{
    uint32_t seed, position;
    uint16_t inactive;
    uint8_t direction, walls, ghost;
    size_t range;
    memcpy(cpu.memory, frightened_reference, sizeof frightened_reference);
    for (range = 0u; range < sizeof frightened_code_ranges / sizeof frightened_code_ranges[0]; ++range)
        memset(cpu.executable + frightened_code_ranges[range][0], 1,
               (size_t)(frightened_code_ranges[range][1] - frightened_code_ranges[range][0]));
    rng_tests();
    for (seed = 0u; seed < 8192u; ++seed) {
        arcade_coord_t tile = { 0x30u, 0x2eu };
        for (direction = 0u; direction < 4u; ++direction)
            for (walls = 0u; walls < 16u; ++walls) {
                uint8_t reverse = (uint8_t)(1u << (direction ^ 2u));
                if ((uint8_t)(walls | reverse) != 15u)
                    selection_case((uint16_t)seed, (uint8_t)(seed & 3u), 0u, direction, walls, tile);
            }
    }
    for (inactive = 1u; inactive < 256u; ++inactive)
        for (ghost = 0u; ghost < 4u; ++ghost)
            for (direction = 0u; direction < 4u; ++direction)
                for (walls = 0u; walls < 16u; ++walls) {
                    arcade_coord_t tile = { (uint8_t)(inactive ^ 0x35u), (uint8_t)(inactive + 0x2eu) };
                    selection_case((uint16_t)(inactive * 251u), ghost, (uint8_t)inactive, direction, walls, tile);
                }
    for (position = 0u; position < 65536u; ++position)
        selection_case((uint16_t)(position * 997u), (uint8_t)(position & 3u), 0u,
                       (uint8_t)((position >> 2) & 3u), 0u, unpack((uint16_t)position));
    printf("frightened: %lu comparisons, %lu principal original calls; "
           "65536 RNG words, 458752 live selections, 65280 inactive selections, "
           "65536 coordinate words; 5371648 total original calls including address adapters; "
           "exact ordered tile reads and untouched canonical state\n",
           (unsigned long)checks, (unsigned long)calls);
    return 0;
}
