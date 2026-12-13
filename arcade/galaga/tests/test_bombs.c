/* Compare the two original processors independently. The secondary
 * projects a moving attacker and may release a shot. The main moves
 * the whole pool one tick, including the ninth Y bit. */
#include <assert.h>
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static unsigned test_number;

/* Rotates, indexed operations and negation needed by these tasks. */
static void step(void)
{
    uint8_t op = cpu.memory[cpu.pc], arg = cpu.memory[cpu.pc + 1u];
    uint8_t a = cpu.a, carry = cpu.f & Z80_C, value;
    uint8_t *r;
    assert(cpu.executable[cpu.pc]);
    switch (op) {
    case 0x17:
        cpu.a = (a << 1) | carry;
        cpu.f = (cpu.f & (Z80_S | Z80_Z)) | (a >> 7);
        break;
    case 0x1f:
        cpu.a = (a >> 1) | (carry << 7);
        cpu.f = (cpu.f & (Z80_S | Z80_Z)) | (a & 1);
        break;
    case 0x2f: cpu.a ^= 255; cpu.f |= Z80_H | Z80_N; break;
    case 0x8f: z80_add_a_carry(&cpu, a, carry); break;
    case 0xcb:
        r = z80_reg(&cpu, arg);
        value = *r;
        if (arg == 0x41 || arg == 0x78) {
            z80_flags(&cpu, value & (1u << ((arg >> 3) & 7)), carry | Z80_H);
        } else if ((arg & 0xf8) == 0x18) {
            *r = (value >> 1) | (carry << 7);
            z80_flags(&cpu, *r, value & 1);
        } else if ((arg & 0xf8) == 8) {
            *r = (value >> 1) | (value << 7);
            z80_flags(&cpu, *r, value & 1);
        } else { z80_step(&cpu); return; }
        ++cpu.pc;
        break;
    case 0xdd:
        r = &cpu.memory[cpu.ix + cpu.memory[cpu.pc + 2u]];
        if (arg == 0x35) z80_increment(&cpu, r, 1);
        else if (arg == 0x77) *r = a;
        else if (arg == 0xbe) z80_sub_a(&cpu, *r, 1);
        else if (arg == 0xcb) {
            op = cpu.memory[cpu.pc + 3u];
            if (op == 0x76) z80_flags(&cpu, *r & 64, carry | Z80_H);
            else if (op == 0x3e) {
                value = *r;
                *r >>= 1;
                z80_flags(&cpu, *r, value & 1);
            } else z80_bad(&cpu, cpu.pc, op);
            ++cpu.pc;
        } else { z80_step(&cpu); return; }
        cpu.pc += 2;
        break;
    case 0xed:
        if (arg != 0x44) { z80_step(&cpu); return; }
        cpu.a = 0;
        z80_sub_a(&cpu, a, 0);
        ++cpu.pc;
        break;
    default: z80_step(&cpu); return;
    }
    ++cpu.pc;
}

static void compare(unsigned address, const void *data, unsigned count)
{
    const uint8_t *bytes = data;
    for (unsigned i = 0; i < count; ++i) {
        if (cpu.memory[address + i] == bytes[i]) continue;
        fprintf(stderr, "Bomb case %u, $%04x: got %02x expected %02x\n",
                test_number, address + i, bytes[i], cpu.memory[address + i]);
        abort();
    }
}

static void bomb_planes(int check)
{
    if (check) {
        compare(0x8800, galaga_prompt.enabled, 128);
        compare(0x9300, galaga_prompt.position, 128);
        compare(0x9b00, galaga_prompt.attributes, 128);
        compare(0x92b0, galaga_bombs, 16);
    } else {
        memcpy(cpu.memory + 0x8800, galaga_prompt.enabled, 128);
        memcpy(cpu.memory + 0x8b00, galaga_prompt.code_color, 128);
        memcpy(cpu.memory + 0x9300, galaga_prompt.position, 128);
        memcpy(cpu.memory + 0x9b00, galaga_prompt.attributes, 128);
        memcpy(cpu.memory + 0x92b0, galaga_bombs, 16);
    }
}

static void test_release(uint8_t busy, uint8_t x, uint8_t y, uint8_t target, uint8_t block)
{
    ++test_number;
    galaga_flight_t *f = &galaga_flights[0];
    f->slot = 8;
    f->x = (uint16_t)x << 7;
    f->y = (uint16_t)(353u - y) << 7;
    f->flags = 1;
    f->bomb_mask = block & 1 ? 2 : 3;
    f->bomb_ticks = 1;
    galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = !(block & 2);
    galaga_pilot.loss = (block & 4) != 0;
    galaga_clock.capture_delay = (block & 8) != 0;
    galaga_prompt.position[GALAGA_FIGHTER] = target;
    for (unsigned i = 0; i < 8; ++i)
        galaga_prompt.enabled[0x68 + i * 2] = (busy >> i) & 1 ? 6 : 0x80;

    bomb_planes(0);
    cpu.memory[0x9015] = (block & 6) == 0;
    cpu.memory[0x92ad] = (block & 8) != 0;
    cpu.memory[0x92e2] = galaga_wave.interval;
    cpu.memory[0x9215] = 0;
    cpu.ix = 0x9100;
    memcpy(cpu.memory + cpu.ix, f, sizeof *f);
    z80_set_hl(&cpu, 0x9308);
    cpu.pc = 0x0d03;
    cpu.sp = 0x6000;
    for (unsigned n = 0; cpu.pc != 0x0dff; ++n) {
        assert(n < 500u);
        step();
    }
    galaga_project_flight(f, 0);
    assert(cpu.sp == 0x6000);
    compare(0x9100, f, sizeof *f);
    bomb_planes(1);
}

/* The main task also reads the halves of IX independently. */
static void test_fall(unsigned seed)
{
    ++test_number;
    uint8_t high = 0, low = 0;
    cpu.memory[0x92a0] = galaga_clock.frame = seed;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned slot = 0x68 + i * 2;
        galaga_prompt.position[slot] = (seed + i * 131u) >> 1;
        galaga_prompt.position[slot + 1] = seed / 2 + 37 * i;
        galaga_prompt.attributes[slot + 1] = seed / 128 + i;
        galaga_prompt.enabled[slot] = 6;
        galaga_prompt.code_color[slot] = (seed + i) % 17 ? 0x30 : 0x31;
        galaga_bombs[i].rate = (seed >> 5) + i;
        galaga_bombs[i].fraction = seed & 31u;
    }
    bomb_planes(0);
    cpu.pc = 0x1eaa;
    cpu.sp = 0x6000;
    z80_push(&cpu, 0xffff);
    for (unsigned n = 0; cpu.pc != 0xffff; ++n) {
        assert(n < 1000u);
        if (cpu.memory[cpu.pc] == 0xdd) {
            switch (cpu.memory[cpu.pc + 1]) {
            case 0x67: high = cpu.a; break;
            case 0x2e: low = cpu.memory[cpu.pc + 2]; ++cpu.pc; break;
            case 0x2d: z80_increment(&cpu, &low, 1); break;
            case 0x84: z80_add_a(&cpu, high); break;
            case 0xac: cpu.a ^= high; z80_flags(&cpu, cpu.a, 0); break;
            default: z80_bad(&cpu, cpu.pc, 0xdd);
            }
            cpu.pc += 2;
        } else step();
    }
    galaga_bombs_tick();
    assert(cpu.sp == 0x6000);
    bomb_planes(1);
}

int main(void)
{
    static uint8_t main_program[16384];
    (void)z80_call;
    assert(sizeof(galaga_flight_t) == 20u && sizeof(galaga_bombs) == 16u);
    assert(fread(main_program, 1, sizeof main_program, stdin) == sizeof main_program);
    assert(fread(cpu.memory, 1, 4096u, stdin) == 4096u);
    memset(cpu.executable, 1, 4096u);
    galaga_clear_objects();
    galaga_start_objects();
    galaga_bombs_reset();
    galaga_wave.interval = 20;
    /* Every occupied-slot mask crossed with four release gates. */
    for (unsigned busy = 0; busy < 256; ++busy)
        for (unsigned gate = 0; gate < 16; ++gate)
            test_release(busy, 200, 109, 50, gate);
    /* Every X and low Y byte on the upright display. Rotate the first
     * available bomb slot to exercise the low byte of the dividend. */
    for (unsigned x = 0; x < 256; ++x)
        for (unsigned y = 0; y < 256; ++y)
            test_release((1u << (x & 7)) - 1u, x, y, 120, 0);

    memcpy(cpu.memory, main_program, sizeof main_program);
    memset(cpu.executable, 1, sizeof main_program);
    /* Cover all 256 rate bytes and all 32 possible X remainders. */
    for (unsigned seed = 0; seed < 8192; ++seed) test_fall(seed);
    fprintf(stderr, "Bomb agreement: 69632 release cases and 8192 eight-slot steps\n");
    return 0;
}
