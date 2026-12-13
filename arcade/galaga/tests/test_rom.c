/* Execute the verified main CPU chip bytes and compare the entire video RAM.
 * stdout carries the original results to the two optional native runners. */
#include <assert.h>
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;

/* Extend the shared subset locally for the original message, sprite and
 * decimal display instructions. Stop at a return or foreground wait. */
static uint8_t alt_a, alt_f;

static void display_step(void)
{
    if (cpu.memory[cpu.pc] == 0x08u) {
        uint8_t a = cpu.a, f = cpu.f;
        z80_fetch(&cpu);
        cpu.a = alt_a;
        cpu.f = alt_f;
        alt_a = a;
        alt_f = f;
        ++cpu.instructions;
    } else if (cpu.memory[cpu.pc] == 0x2fu) { /* CPL */
        z80_fetch(&cpu);
        cpu.a ^= 0xffu;
        cpu.f |= Z80_N | Z80_H;
        ++cpu.instructions;
    } else if (cpu.memory[cpu.pc] == 0x8fu) { /* ADC A,A */
        z80_fetch(&cpu);
        z80_add_a_carry(&cpu, cpu.a, cpu.f & Z80_C);
        ++cpu.instructions;
    } else if (cpu.memory[cpu.pc] == 0x17u) { /* RLA */
        uint8_t old = cpu.a;
        z80_fetch(&cpu);
        cpu.a = (uint8_t)((old << 1) | (cpu.f & Z80_C));
        cpu.f = (uint8_t)((cpu.f & (Z80_S | Z80_Z)) | (old >> 7));
        ++cpu.instructions;
    } else if (cpu.memory[cpu.pc] == 0xf6u) { /* OR n */
        z80_fetch(&cpu);
        cpu.a |= z80_fetch(&cpu);
        z80_flags(&cpu, cpu.a, 0u);
        ++cpu.instructions;
    } else if (cpu.memory[cpu.pc] == 0xcbu && cpu.memory[cpu.pc + 1u] != 0x27u
               && cpu.memory[cpu.pc + 1u] != 0x47u) {
        uint8_t op;
        z80_fetch(&cpu);
        op = z80_fetch(&cpu);
        if (op == 0xd4u) cpu.h |= 4u;
        else if (op == 0xedu) cpu.l |= 0x20u;
        else if (op == 0xadu) cpu.l &= 0xdfu;
        else if (op == 0x94u) cpu.h &= 0xfbu;
        else if (op == 0x79u || op == 0x7fu) {
            uint8_t bit = (op == 0x79u ? cpu.c : cpu.a) & 0x80u;
            z80_flags(&cpu, bit, (cpu.f & Z80_C) | Z80_H);
        } else z80_bad(&cpu, cpu.pc - 2u, op);
        ++cpu.instructions;
    } else {
        z80_step(&cpu);
    }
}

static void display_run(uint16_t entry, uint16_t stop)
{
    alt_a = alt_f = 0u;
    cpu.pc = entry;
    cpu.instructions = 0u;
    /* Equal endpoints execute precisely one iteration of a wait loop. */
    do {
        assert(cpu.instructions < 10000u);
        display_step();
    } while (cpu.pc != stop);
}

static void message_call(uint8_t id, uint16_t address)
{
    cpu.c = id;
    z80_set_hl(&cpu, address);
    z80_set_de(&cpu, 0x5aa5u);
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    display_run(address == 0u ? 0x0030u : 0x13b5u, 0xffffu);
    assert(cpu.sp == 0x6000u && z80_de(&cpu) == 0x5aa5u);
}

static void prepare(uint8_t seed)
{
    memset(cpu.memory + GALAGA_TILES, seed, sizeof galaga_video);
    memset(galaga_video, seed, sizeof galaga_video);
}

static void compare(uint8_t id, uint16_t address, uint8_t seed, uint16_t result)
{
    uint8_t header[] = { id, (uint8_t)address, (uint8_t)(address >> 8), seed,
                         cpu.l, cpu.h };
    const uint8_t *video = cpu.memory + GALAGA_TILES;
    if ((id != 0u && result != z80_hl(&cpu)) ||
        memcmp(video, galaga_video, sizeof galaga_video) != 0) {
        fprintf(stderr, "video mismatch at id %u, address $%04x, seed %u\n", id, address, seed);
        abort();
    }
    assert(fwrite(header, 1, sizeof header, stdout) == sizeof header);
    assert(fwrite(video, 1, sizeof galaga_video, stdout) == sizeof galaga_video);
}

#include "front.h"
#include "badges.h"
#include "timers.h"
#include "grid.h"
#include "wave.h"
#include "hits.h"
#include "points.h"
#include "initials.h"
#include "turns_rom.h"

int main(void)
{
    uint32_t i;
    uint8_t id;
    unsigned messages = 0u;
    const uint8_t *table = cpu.memory + GALAGA_MESSAGE_TABLE;
    assert(fread(cpu.memory, 1, 0x4000u, stdin) == 0x4000u);
    memset(cpu.executable, 1, 0x4000u);
    assert(fwrite(table, 1, GALAGA_MESSAGE_BYTES, stdout) == GALAGA_MESSAGE_BYTES);
    for (i = 0u; i <= 65535u; ++i) {
        z80_set_de(&cpu, (uint16_t)i);
        z80_call(&cpu, 0x0020u);
        assert(galaga_step_screen((uint16_t)i) == z80_de(&cpu));
    }
    for (i = 0u; i < 256u; ++i) {
        prepare((uint8_t)i);
        z80_call(&cpu, 0x0160u);
        galaga_clear_screen();
        compare(0u, 0u, (uint8_t)i, 0u);
    }
    for (id = 1u; id <= 30u; ++id) {
        for (i = 0u; i <= 32u; ++i) {
            uint16_t address = i == 32u ? 0u : (uint16_t)(0x83e0u + i);
            uint8_t seed = (uint8_t)(0xc0u + i);
            prepare(seed);
            /* Four continuation strings have no default word. Calling
             * RST $30 for those would write over unrelated memory. */
            if (address == 0u && (id == 5u || id == 23u || id == 26u || id == 30u)) {
                assert(galaga_draw_message(table, id, address) == 0u);
                assert(memcmp(cpu.memory + GALAGA_TILES, galaga_video, sizeof galaga_video) == 0);
                continue;
            }
            message_call(id, address);
            compare(id, address, seed, galaga_draw_message(table, id, address));
            ++messages;
        }
    }
    fprintf(stderr, "ROM agreement for 65536 screen steps, 256 clears and %u messages\n", messages);
    test_prompt(table);
    test_start(table);
    test_front();
    test_start_sequence(table, 1u);
    test_start_sequence(table, 2u);
    fprintf(stderr, "ROM agreement for both starts and 6000 clock ticks each\n");
    test_badges();
    test_grid();
    test_wave();
    test_points();
    test_initials();
    test_player_exchange();
    test_statistics(table);
    uint8_t sub[4096];
    uint8_t has_sub = fread(sub, 1, sizeof sub, stdin) == sizeof sub;
    putchar(has_sub);
    if (has_sub) {
        test_timers(sub);
        test_hits(sub);
        test_fighter_contacts();
    }
    return 0;
}
