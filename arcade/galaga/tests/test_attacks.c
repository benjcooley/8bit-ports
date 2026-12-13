/* Normal dives only. Exercise main CPU tasks 5 and 16 with the supplied
 * program. Isolate the scheduler from the motion and bomb processors. */
#include <assert.h>
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static uint8_t alt_a, alt_f;
static unsigned ticks;

/* Additional instructions used by the timer tables, the queued boss
 * selection loop and the shared 20-byte flight record initializer. */
static void step(void)
{
    uint8_t op = cpu.memory[cpu.pc], sub = cpu.memory[cpu.pc + 1u];
    uint8_t a = cpu.a, flags = cpu.f, *reg, value, mask;
    uint8_t length = 1;
    assert(cpu.executable[cpu.pc]);
    switch (op) {
    case 0x08: /* EX AF,AF' */
        cpu.a = alt_a; alt_a = a;
        cpu.f = alt_f; alt_f = flags;
        break;
    case 0x17:
        cpu.a = (a << 1) | (flags & Z80_C);
        cpu.f = (flags & (Z80_S | Z80_Z)) | (a >> 7);
        break;
    case 0x1f:
        cpu.a = (a >> 1) | ((flags & Z80_C) << 7);
        cpu.f = (flags & (Z80_S | Z80_Z)) | (a & 1u);
        break;
    case 0x2f: cpu.a = (uint8_t)~a; cpu.f |= Z80_N | Z80_H; break;
    case 0xf6: /* OR n */
        cpu.a |= sub;
        z80_flags(&cpu, cpu.a, 0u);
        length = 2u;
        break;
    case 0x8f:
        z80_add_a_carry(&cpu, a, flags & Z80_C);
        break;
    case 0xc4: case 0xd4: /* CALL NZ / NC */
        cpu.pc += 3u;
        if (!(flags & (op == 0xc4 ? Z80_Z : Z80_C))) {
            z80_push(&cpu, cpu.pc);
            cpu.pc = z80_word(&cpu, cpu.pc - 2u);
        }
        return;
    case 0xcb:
        reg = z80_reg(&cpu, sub);
        value = *reg;
        mask = 1u << ((sub >> 3) & 7u);
        length = 2u;
        if (sub >= 0xc0u) *reg |= mask;
        else if (sub >= 0x80u) *reg &= (uint8_t)~mask;
        else if (sub >= 0x40u) z80_flags(&cpu, value & mask, (flags & Z80_C) | Z80_H);
        else if ((sub & 0xe8u) == 8u) {
            /* RRC or RR, with the bit shifted out held in carry. */
            *reg = (value >> 1) | ((sub & 16u ? flags : value) << 7);
            z80_flags(&cpu, *reg, value & 1u);
        } else { z80_step(&cpu); return; }
        break;
    case 0xdd: case 0xfd: {
        uint16_t *index = op == 0xdd ? &cpu.ix : &cpu.iy;
        uint8_t low = (uint8_t)*index;
        length = 2u;
        switch (sub) {
        case 0x22: z80_store_word(&cpu, z80_word(&cpu, cpu.pc + 2u), *index); length = 4; break;
        case 0x2c: z80_increment(&cpu, &low, 0); *index = (*index & 0xff00u) | low; break;
        case 0x2e: *index = (*index & 0xff00u) | cpu.memory[cpu.pc + 2u]; length = 3; break;
        case 0x4c: cpu.c = *index >> 8; break;
        case 0x61: *index = (cpu.c << 8) | low; break;
        case 0x7c: cpu.a = *index >> 8; break;
        case 0x7d: cpu.a = low; break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x77:
            cpu.memory[*index + cpu.memory[cpu.pc + 2u]] = *z80_reg(&cpu, sub);
            length = 3;
            break;
        case 0xcb:
            assert(cpu.memory[cpu.pc + 3u] == 0x46u);
            z80_flags(&cpu, cpu.memory[*index + cpu.memory[cpu.pc + 2u]] & 1u,
                      (flags & Z80_C) | Z80_H);
            length = 4;
            break;
        default: z80_step(&cpu); return;
        }
        break;
    }
    case 0xed:
        if (sub == 0x43u) {
            z80_store_word(&cpu, z80_word(&cpu, cpu.pc + 2u), z80_bc(&cpu));
            length = 4;
        } else if (sub == 0x44u) {
            cpu.a = 0u;
            z80_sub_a(&cpu, a, 0u);
            length = 2;
        } else { z80_step(&cpu); return; }
        break;
    default: z80_step(&cpu); return;
    }
    cpu.pc += length;
}

static void task(uint16_t address)
{
    cpu.pc = address;
    cpu.sp = 0x6000;
    z80_push(&cpu, 0xffff);
    for (unsigned i = 0; cpu.pc != 0xffff; ++i) {
        assert(i < 2000u);
        step();
    }
    assert(cpu.sp == 0x6000);
}

static void setup(unsigned stage, unsigned alive, unsigned delay)
{
    memset(cpu.memory + 0x8800, 0, 0x1800);
    cpu.memory[0x9821] = galaga_start.player_one[GALAGA_STAGE_NUMBER] = stage;
    cpu.memory[0x92a7] = galaga_swarm.alive = alive;
    cpu.memory[0x92ae] = galaga_start.stage_delay = delay;
    cpu.memory[0x982d] = galaga_start.player_one[GALAGA_TRIO_LEADER] = 1;
    cpu.memory[0x982c] = galaga_start.player_one[GALAGA_ATTACK_PARITY] = 0;
    cpu.memory[0x920b] = galaga_prompt.display_phase = 3;
    cpu.memory[0x9015] = cpu.memory[0x9aa0] = galaga_front.requests[0] = 1;
    memset(cpu.memory + 0x92ca, 0xff, 12);
    memset(galaga_start.player_one + GALAGA_BOSS_AWARD, 0, 8);
    memset(galaga_prompt.enabled, 0x80, 128);
    memset(galaga_flights, 0x5c, sizeof galaga_flights);
    for (unsigned i = 0; i < 96; ++i) {
        cpu.memory[0x9300 + i] = galaga_prompt.position[i] = (uint8_t)(i * 3u + alive);
        cpu.memory[0x9b00 + i] = galaga_prompt.attributes[i] = (uint8_t)delay;
    }
    task(0x2c00);
    cpu.memory[0x92aa] = alive < cpu.memory[0x99c7];
    galaga_attacks_reset();
    assert(!memcmp(cpu.memory + 0x92c0, galaga_dive_delay, 3));
}

static void compare(unsigned frame, unsigned flying)
{
    cpu.memory[0x92a0] = galaga_clock.frame = frame;
    cpu.memory[0x9287] = galaga_previous_flying = flying;
    cpu.memory[0x9ab3] = galaga_front.requests[GALAGA_SOUND_DIVE] = 0;
    memcpy(cpu.memory + 0x8800, galaga_prompt.enabled, 128);
    memcpy(cpu.memory + 0x9100, galaga_flights, 240);
    task(0x0857);
    task(0x1b6b);
    galaga_attacks_tick();
    assert(!memcmp(cpu.memory + 0x92c0, galaga_dive_delay, 3));
    assert(!memcmp(cpu.memory + 0x8800, galaga_prompt.enabled, 128));
    assert(!memcmp(cpu.memory + 0x9100, galaga_flights, 240));
    assert(!memcmp(cpu.memory + 0x9830, galaga_start.player_one + GALAGA_BOSS_AWARD, 8));
    assert(cpu.memory[0x9ab3] == galaga_front.requests[GALAGA_SOUND_DIVE]);
    assert(cpu.memory[0x9aa0] == galaga_front.requests[0]);
    ++ticks;
}

int main(void)
{
    static const uint8_t delays[] = {0,1,39,40,59,60,120};
    static const uint8_t slots[] = {48,50,52,54,72,74,80,82,88,90};
    (void)z80_call;
    assert(fread(cpu.memory, 1, 0x4000, stdin) == 0x4000);
    memset(cpu.executable, 1, 0x4000);
    assert(sizeof galaga_flights == 240);

    /* Every ordinary difficulty-zero row and the first repeat. Check
     * all formation counts, each table boundary and all three lanes. */
    for (unsigned stage = 1; stage <= 30; ++stage) {
        if (stage % 4 == 3) continue;
        for (unsigned alive = 1; alive <= 40; ++alive)
            for (unsigned i = 0; i < sizeof delays; ++i)
                for (unsigned lane = 0; lane < 3; ++lane)
                    for (unsigned flying = 0; flying <= 7; ++flying) {
                        setup(stage, alive, delays[i]);
                        cpu.memory[0x92c0 + lane] = galaga_dive_delay[lane] = 1;
                        galaga_prompt.enabled[48] = 1;
                        galaga_prompt.enabled[64 + (alive & 14)] = 1;
                        galaga_prompt.enabled[8 + (alive & 14)] = 1;
                        compare(0, flying);
                    }

    }

    /* Every entry-to-formation transition phase, including timer
     * boundaries. The shared divider continues running across waves. */
    for (unsigned start = 0; start < 16; ++start) {
        setup(1, 40, 90);
        galaga_prompt.enabled[64] = galaga_prompt.enabled[8] = 1;
        for (unsigned i = 0; i < 48; ++i) compare(start + i, 0);
        assert(galaga_prompt.enabled[64] == 9 && galaga_prompt.enabled[8] == 9);
    }

    /* Every single attacker slot against all twelve vacancies and a
     * full pool. Odd and even heights test both half-pixel phases. */
    for (unsigned slot = 8; slot < 96; slot += 2) {
        if (slot >= 48 && slot < 64) continue;
        unsigned lane = slot < 48 ? 2 : 1;
        for (unsigned vacancy = 0; vacancy <= 12; ++vacancy) {
            setup(2, vacancy + 20, vacancy);
            for (unsigned i = 0; i < vacancy; ++i) galaga_flights[i].flags |= 1u;
            galaga_prompt.enabled[slot] = 1;
            cpu.memory[0x92c0 + lane] = galaga_dive_delay[lane] = 1;
            compare(16, 0);
        }
    }

    /* All four bosses and their six possible escorts, including an
     * absent boss or a completely empty team. Drain each pending queue. */
    for (unsigned mask = 0; mask < 1024; ++mask) {
        setup(1, 40, 90);
        for (unsigned i = 0; i < 10; ++i)
            if (mask & (1u << i)) galaga_prompt.enabled[slots[i]] = 1;
        cpu.memory[0x92c0] = galaga_dive_delay[0] = 1;
        for (unsigned i = 0; i <= 3; ++i) compare(i, 0);
    }
    /* Destroy one member while the team waits to launch. Its old
     * command still consumes a tick but must not revive the sprite. */
    for (unsigned lost = 0; lost < 3; ++lost) {
        static const uint8_t team[] = {48,72,80};
        setup(1, 10, 0);
        for (unsigned i = 0; i < 3; ++i) galaga_prompt.enabled[team[i]] = 1;
        cpu.memory[0x92c0] = galaga_dive_delay[0] = 1;
        compare(0, 0);
        galaga_prompt.enabled[team[lost]] = 4;
        for (unsigned i = 1; i <= 3; ++i) compare(i, 1);
    }
    fprintf(stderr, "Ordinary attack scheduler matches on %u ticks\n", ticks);
    return 0;
}
