/* Original main CPU task 8. Exercise the entry gate, all 24 selectors,
 * their flags, and every vacancy in the movement processor's pool. */
#include <assert.h>
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static unsigned cases;

static void launch_step(void)
{
    uint8_t op = cpu.memory[cpu.pc], sub = cpu.memory[cpu.pc + 1u];
    uint8_t length = 2u;
    uint8_t bit, *reg;
    if (op == 0xddu && sub == 0x5du) { /* LD E,IXL */
        cpu.e = (uint8_t)cpu.ix;
    } else if (op == 0xddu && (sub & 0xf8u) == 0x70u && sub != 0x76u) {
        cpu.memory[cpu.ix + (int8_t)cpu.memory[cpu.pc + 2u]] = *z80_reg(&cpu, sub & 7u);
        length = 3u;
    } else if (op == 0xddu && sub == 0xcbu) { /* BIT 0,(IX+d) */
        assert(cpu.memory[cpu.pc + 3u] == 0x46u);
        bit = cpu.memory[cpu.ix + (int8_t)cpu.memory[cpu.pc + 2u]] & 1u;
        z80_flags(&cpu, bit, (cpu.f & Z80_C) | Z80_H);
        length = 4u;
    } else if (op == 0xcbu && sub >= 0x40u && sub < 0xc0u) {
        reg = z80_reg(&cpu, sub & 7u);
        bit = 1u << ((sub >> 3) & 7u);
        if (sub < 0x80u) z80_flags(&cpu, *reg & bit, (cpu.f & Z80_C) | Z80_H);
        else *reg &= (uint8_t)~bit;
    } else if (op == 0xedu && sub == 0x6fu) { /* RLD into read-only program storage */
        assert(z80_hl(&cpu) < 0x4000u);
        cpu.a = (cpu.a & 0xf0u) | (cpu.memory[z80_hl(&cpu)] >> 4);
        z80_flags(&cpu, cpu.a, cpu.f & Z80_C);
    } else if (op == 0xb2u) {
        cpu.a |= cpu.d;
        z80_flags(&cpu, cpu.a, 0u);
        length = 1u;
    } else {
        z80_step(&cpu);
        return;
    }
    cpu.pc += length;
    ++cpu.instructions;
}

static void launch_case(uint8_t command, uint8_t actor, uint8_t frame, uint8_t vacancy,
                        uint8_t open, uint8_t airborne, uint8_t phase, uint8_t delay)
{
    uint8_t seed = (uint8_t)(cases * 43u + 1u), cursor = cases % 86u;
    uint8_t group = (uint8_t)(cases % 5u), i;
    uint8_t inputs[] = {command, actor, frame, vacancy, open, airborne, phase, delay,
                        seed, cursor, group};
    uint8_t outcome[5];
    memset(galaga_flights, seed, sizeof galaga_flights);
    memset(cpu.memory + 0x9100u, seed, 240u);
    for (i = 0u; i < 12u; ++i)
        cpu.memory[0x9113u + 20u * i] = galaga_flights[i].flags = (i < vacancy) | 0x80u;
    memset(galaga_prompt.enabled, 0x80, 128u);
    memset(cpu.memory + 0x8800u, 0x80, 128u);
    memset(galaga_prompt.code_color, seed, 128u);
    memset(cpu.memory + 0x8b00u, seed, 128u);
    cpu.memory[0x8920u + cursor] = galaga_wave.stream[cursor] = command;
    cpu.memory[0x8921u + cursor] = galaga_wave.stream[cursor + 1u] = actor;
    cpu.memory[0x92e3] = galaga_wave.bomb_mask = 0x35u;
    cpu.memory[0x92a0] = frame;
    cpu.memory[0x9287] = airborne;
    cpu.memory[0x92a8] = galaga_start.challenge_targets = seed;
    cpu.memory[0x92ac] = galaga_clock.wave_delay = delay;
    cpu.memory[0x9842] = galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = open;
    cpu.memory[0x9824] = galaga_start.player_one[GALAGA_FORMED] = 0u;
    cpu.memory[0x9825] = galaga_start.player_one[GALAGA_STAGE_PHASE] = phase;
    cpu.memory[0x9826] = galaga_start.player_one[GALAGA_GROUP_NUMBER] = group;
    galaga_start.player_one[GALAGA_WAVE_CURSOR] = cursor;
    z80_store_word(&cpu, 0x9822u, 0x8920u + cursor);
    cpu.pc = 0x2916u;
    cpu.sp = 0x6000u;
    cpu.instructions = 0u;
    z80_push(&cpu, 0xffffu);
    do {
        assert(cpu.instructions < 500u);
        launch_step();
    } while (cpu.pc != 0xffffu);
    assert(cpu.sp == 0x6000u);
    galaga_launch_tick(frame, airborne);
    assert(z80_word(&cpu, 0x9822) == 0x8920u + galaga_start.player_one[GALAGA_WAVE_CURSOR]);
    assert(cpu.memory[0x9824] == galaga_start.player_one[GALAGA_FORMED]);
    assert(cpu.memory[0x9826] == galaga_start.player_one[GALAGA_GROUP_NUMBER]);
    assert(cpu.memory[0x92ac] == galaga_clock.wave_delay);
    assert(cpu.memory[0x92a8] == galaga_start.challenge_targets);
    assert(memcmp(cpu.memory + 0x8800u, galaga_prompt.enabled, 128u) == 0);
    assert(memcmp(cpu.memory + 0x8b00u, galaga_prompt.code_color, 128u) == 0);
    assert(memcmp(cpu.memory + 0x9100u, galaga_flights, 240u) == 0);
    outcome[0] = (uint8_t)(z80_word(&cpu, 0x9822) - 0x8920u);
    outcome[1] = cpu.memory[0x9824];
    outcome[2] = cpu.memory[0x9826];
    outcome[3] = cpu.memory[0x92ac];
    outcome[4] = cpu.memory[0x92a8];
    assert(fwrite(inputs, 1, sizeof inputs, stdout) == sizeof inputs);
    assert(fwrite(outcome, 1, sizeof outcome, stdout) == sizeof outcome);
    assert(fwrite(cpu.memory + 0x8800u, 1, 128u, stdout) == 128u);
    assert(fwrite(cpu.memory + 0x8b00u, 1, 128u, stdout) == 128u);
    assert(fwrite(cpu.memory + 0x9100u, 1, 240u, stdout) == 240u);
    ++cases;
}

int main(void)
{
    unsigned i, flags, frame, vacancy;
    (void)z80_call;
    assert(fread(cpu.memory, 1, 0x4000u, stdin) == 0x4000u);
    memset(cpu.executable, 1, 0x4000u);
    assert(sizeof galaga_flights == 240u);
    for (i = 0; i < 24; ++i)
        for (flags = 0; flags < 4; ++flags)
            for (frame = 0; frame < 8; ++frame)
                for (vacancy = 0; vacancy <= 12; ++vacancy)
                    launch_case(i | flags * 64u, (cases & 63u) * 2u,
                                frame, vacancy, 1u, 3u, 2u, 0u);
    for (i = 0; i < 256; ++i)
        launch_case(0x7eu + (i & 1u), 0, 0, 0, (i >> 1) & 1u,
                    (i >> 2) & 1u, (i >> 3) & 3u, i >> 5);
    fprintf(stderr, "ROM agreement for %u launch and gate cases\n", cases);
    return 0;
}
