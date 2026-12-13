/* Execute the supplied main and movement CPU chips. The second CPU sees
 * a clear playfield. Its normal scan runs with all enemies inactive. */
#include <assert.h>
#include <stdint.h>
static unsigned cues;
static void fire_cue(uint8_t id, uint8_t value)
{
    assert(id == 15u && value == 1u);
    ++cues;
}
#define EB_HW_AUDIO_COMMAND fire_cue
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

enum { SPAWN, MOVE, FIRE, FLY };
static z80_t cpu;
static unsigned counts[4];
static uint8_t alt_a, alt_f;

/* Extra opcodes reached by $1F0E..1FE6 and the second CPU at $06F5. */
static void pilot_step(void)
{
    uint8_t op = cpu.memory[cpu.pc], a = cpu.a;
    uint8_t next = cpu.memory[cpu.pc + 1u];
    uint8_t *reg;
    if (op == 0x08u) {
        cpu.a = alt_a; alt_a = a;
        a = cpu.f; cpu.f = alt_f; alt_f = a;
    } else if (op == 0x1fu) {
        cpu.a = (uint8_t)((a >> 1) | ((cpu.f & Z80_C) << 7));
        cpu.f = (uint8_t)((cpu.f & (Z80_S | Z80_Z)) | (a & 1u));
    } else if (op == 0x2fu) {
        cpu.a ^= 0xffu;
        cpu.f |= Z80_N | Z80_H;
    } else if (op == 0xa9u) {
        cpu.a ^= cpu.c;
        z80_flags(&cpu, cpu.a, 0u);
    } else if ((op & 0xf8u) == 0xb0u) {
        cpu.a |= *z80_reg(&cpu, op & 7u);
        z80_flags(&cpu, cpu.a, 0u);
    } else if (op == 0xcbu && (next & 0xc0u) == 0x40u) {
        uint8_t bit = *z80_reg(&cpu, next & 7u) & (1u << ((next >> 3) & 7u));
        z80_flags(&cpu, bit, (cpu.f & Z80_C) | Z80_H);
        z80_fetch(&cpu);
    } else if (op == 0xcbu && (next & 0xf8u) == 8u) {
        reg = z80_reg(&cpu, next & 7u);
        a = *reg;
        *reg = (uint8_t)((a >> 1) | (a << 7));
        z80_flags(&cpu, *reg, a & Z80_C);
        z80_fetch(&cpu);
    } else if (op == 0xddu && (next == 0x67u || next == 0x6fu)) {
        cpu.ix = next == 0x67u ? (cpu.ix & 255u) | ((uint16_t)a << 8)
                               : (cpu.ix & 0xff00u) | a;
        z80_fetch(&cpu);
    } else if (op == 0xedu && next == 0x44u) {
        cpu.a = 0u;
        z80_sub_a(&cpu, a, 0u);
        z80_fetch(&cpu);
    } else if (op == 0xedu && next == 0xa8u) {
        cpu.memory[z80_de(&cpu)] = cpu.memory[z80_hl(&cpu)];
        z80_set_hl(&cpu, z80_hl(&cpu) - 1u);
        z80_set_de(&cpu, z80_de(&cpu) - 1u);
        z80_set_bc(&cpu, z80_bc(&cpu) - 1u);
        cpu.f &= (Z80_S | Z80_Z | Z80_C);
        z80_fetch(&cpu);
    } else {
        z80_step(&cpu);
        return;
    }
    z80_fetch(&cpu);
    ++cpu.instructions;
}

static void trial(uint8_t task, uint8_t controls, uint8_t flipped)
{
    static const uint16_t entry[] = {0x1355u, 0x1f8fu, 0x1f0eu, 0x06f5u};
    const uint8_t head[] = {task, controls, flipped};
    /* The same regions, before and after, go to the linked targets. */
    struct region {
        uint16_t at;
        uint8_t *actual;
        uint8_t length;
    } regions[] = {
        {0x9213u, &galaga_pilot.loss, 1u},
        {0x92a3u, &galaga_pilot.stride, 3u},
        {0x99b9u, &galaga_start.credit_flag, 1u},
        {0x9827u, &galaga_start.player_one[GALAGA_DUAL], 1u},
        {0x9846u, &galaga_start.player_one_tail[GALAGA_SHOTS_FIRED], 2u},
        {0x9aafu, &galaga_front.requests[GALAGA_SOUND_FIRE], 1u},
        {0x8860u, galaga_prompt.enabled + 96u, 8u},
        {0x8b60u, galaga_prompt.code_color + 96u, 8u},
        {0x9360u, galaga_prompt.position + 96u, 8u},
        {0x9b60u, galaga_prompt.attributes + 96u, 8u}
    };
    unsigned i;
    const unsigned total = sizeof regions / sizeof regions[0];
    assert(fwrite(head, 1, sizeof head, stdout) == sizeof head);
    for (i = 0; i < total; ++i) {
        struct region r = regions[i];
        memcpy(r.actual, cpu.memory + r.at, r.length);
        assert(fwrite(r.actual, 1, r.length, stdout) == r.length);
    }
    cpu.memory[0x9215] = flipped;
    cpu.memory[0x99b6u + flipped] = controls;
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = entry[task];
    cpu.instructions = 0;
    cues = 0;
    unsigned pulses = 0u;
    while (cpu.pc != 0xffffu) {
        assert(cpu.instructions < 2000u);
        if (cpu.pc == 0x1f84u) ++pulses;
        pilot_step();
    }
    assert(cpu.sp == 0x6000u);
    switch (task) {
    case SPAWN: galaga_spawn_fighter(flipped); break;
    case MOVE: galaga_move_fighter(controls, flipped); break;
    case FIRE: galaga_fire(controls, flipped); break;
    case FLY: galaga_move_shots(); break;
    }
    assert(cues == pulses);
    for (i = 0; i < total; ++i) {
        struct region r = regions[i];
        if (memcmp(r.actual, cpu.memory + r.at, r.length)) {
            fprintf(stderr, "Task %u case %u at %04x controls %02x flip %u\n",
                    task, counts[task], r.at, controls, flipped);
            abort();
        }
        assert(fwrite(cpu.memory + r.at, 1, r.length, stdout) == r.length);
    }
    ++counts[task];
}

int main(void)
{
    unsigned flip, dual, i;
    assert(fread(cpu.memory, 1, 0x4000, stdin) == 0x4000u);
    memset(cpu.executable, 1, 0x4000);
    /* Also verify the original sprite slot initializer. */
    z80_call(&cpu, 0x127bu);
    for (flip = 0; flip < 2; ++flip) {
        for (i = 0; i < 256u; ++i) {
            cpu.memory[0x9213] = cpu.memory[0x99b9] = (uint8_t)i;
            trial(SPAWN, 255u, (uint8_t)flip);
        }
        for (dual = 0; dual < 2; ++dual) {
            cpu.memory[0x9827] = (uint8_t)dual;
            /* Every X, stride and directional combination. */
            for (i = 0; i < 2048u; ++i) {
                cpu.memory[0x9362] = (uint8_t)i;
                cpu.memory[0x92a3] = (i >> 8) & 1u;
                trial(MOVE, (uint8_t)(((i >> 8) & 2u) | ((i >> 7) & 8u)), flip);
            }
            /* Rotate through eight ship images, all flip flags and both
             * shot slots, including disabled, released and occupied cases. */
            for (i = 0; i < 1024u; ++i) {
                cpu.memory[0x8b62] = i & 7u;
                cpu.memory[0x9b62] = (i >> 3) & 3u;
                cpu.memory[0x9b63] = ((i >> 5) & 1u) | ((i >> 4) & 4u);
                cpu.memory[0x9362] = 122u;
                cpu.memory[0x9364] = i & 128u;
                cpu.memory[0x9366] = (i >> 8) & 1u;
                z80_store_word(&cpu, 0x9846u, i & 1u ? 65535u : 255u);
                trial(FIRE, (uint8_t)((i >> 5) & 16u), flip);
            }
        }
    }
    if (fread(cpu.memory, 1, 4096u, stdin) == 4096u) {
        memset(cpu.memory + 0x8800u, 0x80, 96u);
        memset(galaga_prompt.enabled, 0x80, 96u);
        /* Every vertical coordinate and X byte for all 64 choices of
         * direction and slope. Exercise both slots, one per axis. */
        for (i = 0; i < 64u * 512u; ++i) {
            uint8_t motion = (uint8_t)(((i >> 9) & 7u) | ((i >> 7) & 0xe0u));
            cpu.memory[0x92a4] = cpu.memory[0x92a5] = motion;
            cpu.memory[0x9364] = 122u;
            cpu.memory[0x9365] = i & 255u;
            cpu.memory[0x9b65] = (i >> 8) | 0xa0u;
            cpu.memory[0x9366] = i & 255u;
            cpu.memory[0x9367] = 128u;
            cpu.memory[0x9b67] = 0u;
            cpu.memory[0x9b64] = cpu.memory[0x9b66] = 0x0bu;
            trial(FLY, 0u, 0u);
        }
    }
    fprintf(stderr, "Pilot agreement: %u spawn, %u movement, %u fire, %u flight\n",
            counts[0], counts[1], counts[2], counts[3]);
    return 0;
}
