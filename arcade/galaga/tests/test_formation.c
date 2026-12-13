/* Replay the main CPU's four consecutive formation tasks. One continuous
 * trace covers the handoff to breathing. Mixed snapshots then exercise
 * both slot parities, clipping, hit acceptance and all visual states. */
#include <assert.h>
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static uint8_t alt_a, alt_f, ixl;
static unsigned tick;

/* Additional register, rotate and bit instructions used by these tasks. */
static void bit_step(uint8_t op)
{
    uint8_t *r = z80_reg(&cpu, op);
    uint8_t value = *r, mask = 1u << ((op >> 3) & 7u);
    switch (op >> 6) {
    case 1: z80_flags(&cpu, value & mask, (cpu.f & Z80_C) | Z80_H); return;
    case 2: *r &= (uint8_t)~mask; return;
    case 3: *r |= mask; return;
    }
    switch (op >> 3) {
    case 0: *r = (value << 1) | (value >> 7); break;
    case 1: *r = (value >> 1) | (value << 7); break;
    case 2: *r = (value << 1) | (cpu.f & Z80_C); break;
    case 4: *r = value << 1; break;
    default: z80_bad(&cpu, cpu.pc, op); return;
    }
    z80_flags(&cpu, *r, (op & 8u) ? value & 1u : value >> 7);
}

static void step(void)
{
    uint8_t op = cpu.memory[cpu.pc], second = cpu.memory[cpu.pc + 1u];
    uint8_t a = cpu.a, flags = cpu.f;
    assert(cpu.executable[cpu.pc]);
    switch (op) {
    case 0x08:
        cpu.a = alt_a; alt_a = a;
        cpu.f = alt_f; alt_f = flags;
        break;
    case 0x1f:
        cpu.a = (a >> 1) | ((flags & Z80_C) << 7);
        cpu.f = (flags & (Z80_S | Z80_Z)) | (a & 1u);
        break;
    case 0xed:
        if (second != 0x44u) { z80_step(&cpu); return; }
        cpu.a = 0u; /* NEG */
        z80_sub_a(&cpu, a, 0u);
        ++cpu.pc;
        break;
    case 0xb0:
        cpu.a |= cpu.b;
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xa8: case 0xa9: case 0xae:
        cpu.a ^= *z80_reg(&cpu, op);
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xcb:
        bit_step(second);
        ++cpu.pc;
        break;
    case 0xdd:
        switch (second) {
        case 0x6f: ixl = cpu.a; break;
        case 0x7d: cpu.a = ixl; break;
        case 0x2c: case 0x2d: z80_increment(&cpu, &ixl, second & 1u); break;
        case 0x2e: ixl = cpu.memory[cpu.pc + 2u]; ++cpu.pc; break;
        default: z80_bad(&cpu, cpu.pc, second);
        }
        ++cpu.pc;
        break;
    default: z80_step(&cpu); return;
    }
    ++cpu.pc;
}

static void run(uint16_t address)
{
    cpu.pc = address;
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    for (unsigned n = 0; cpu.pc != 0xffffu; ++n) {
        assert(n < 5000u);
        step();
    }
    assert(cpu.sp == 0x6000u);
}

/* Before calling the tasks, seed their input memory from C. After the
 * calls, compare every byte against the result of executing the image.
 * The native runner receives both snapshots in this same field order. */
static void region(uint16_t address, const void *state, size_t size, int after, int record)
{
    uint8_t *board = cpu.memory + address;
    const uint8_t *bytes = state;
    if (!after) memcpy(board, bytes, size);
    else if (memcmp(board, bytes, size)) {
        for (size_t i = 0; i < size; ++i) {
            if (bytes[i] == board[i]) continue;
            fprintf(stderr, "formation tick %u $%04x got %02x expected %02x\n",
                    tick, (unsigned)(address + i), bytes[i], board[i]);
            abort();
        }
    }
    if (record) fwrite(board, 1, size, stdout);
}

static void snapshot(int after, int record)
{
    region(0x9008, &galaga_swarm.entry, 3, after, record);
    region(0x92a6, &galaga_swarm.counting, 2, after, record);
    region(0x920b, &galaga_prompt.display_phase, 1, after, record);
    region(0x8800, galaga_prompt.enabled, 128, after, record);
    region(0x8b00, galaga_prompt.code_color, 128, after, record);
    region(0x9300, galaga_prompt.position, 128, after, record);
    region(0x9b00, galaga_prompt.attributes, 128, after, record);
    region(0x9100, galaga_flights, 240, after, record);
    region(0x9900, galaga_grid.motion, 32, after, record);
    region(0x9800, galaga_grid.position, 32, after, record);
    region(0x920f, &galaga_grid.direction, 1, after, record);
    region(0x9824, &galaga_start.player_one[GALAGA_FORMED], 1, after, record);
    region(0x9aa0, galaga_front.requests, 1, after, record);
    region(0x92a2, &galaga_clock.timer_phase, 1, after, record);
    for (unsigned slot = 0; slot < 96; slot += 2)
        region(0x9200 + slot, &galaga_hits.pending[slot], 1, after, record);
}

static void scan(void)
{
    /* Sample 512 consecutive-phase cases from each section for cc8b. */
    int record = tick < 2048u ? (tick & 15u) >= 12u : (tick - 2048u) % 112u < 4u;
    cpu.memory[0x92a0] = (uint8_t)tick;
    if (record) putchar((uint8_t)tick);
    snapshot(0, record);
    memcpy(cpu.memory + 0x9380, galaga_prompt.position, 128);
    memcpy(cpu.memory + 0x9b80, galaga_prompt.attributes, 128);
    galaga_latch_bounds((uint8_t)tick);
    /* $254d clips using the shadow planes above. Change live coordinates
     * after the copy in the mixed cases, crossing both edges and Y bit 8. */
    if (tick >= 2048u && (tick & 1u)) {
        for (unsigned i = tick & 2u; i < 128u; i += 4u) {
            if (galaga_prompt.enabled[i] != 3u && galaga_prompt.enabled[i] != 6u) continue;
            galaga_prompt.position[i] ^= 0x80u;
            galaga_prompt.position[i + 1u] += 6u;
            galaga_prompt.attributes[i + 1u] ^= 1u;
        }
    }
    region(0x9300, galaga_prompt.position, 128, 0, record);
    region(0x9b00, galaga_prompt.attributes, 128, 0, record);
    if (galaga_swarm.pulsing) run(0x1dec);
    if (galaga_swarm.drifting) run(0x2a90);
    run(0x1db9);
    run(0x23dd);
    galaga_formation_step((uint8_t)tick);
    snapshot(1, record);
}

static uint8_t random_byte(void)
{
    static uint32_t rng = 7;
    rng = rng * 1664525u + 1013904223u;
    return rng >> 24;
}

static void seed_objects(void)
{
    galaga_start.player_one[GALAGA_FORMED] = random_byte() & 1u;
    galaga_swarm.entry = random_byte() & 1u;
    galaga_swarm.drifting = 1u;
    galaga_swarm.pulsing = 0u;
    galaga_swarm.counting = random_byte();
    galaga_swarm.alive = random_byte() % 5u;
    galaga_clock.timer_phase = random_byte();
    galaga_prompt.display_phase = random_byte() % 4u;
    galaga_grid.direction = random_byte() & 1u;
    for (unsigned i = 0; i < 32; ++i) {
        galaga_grid.position[i] = random_byte();
        galaga_grid.motion[i] = random_byte();
    }
    for (unsigned i = 0; i < 240; ++i) ((uint8_t *)galaga_flights)[i] = random_byte();
    for (unsigned i = 0; i < 128; ++i) {
        galaga_prompt.position[i] = random_byte();
        galaga_prompt.attributes[i] = random_byte();
        galaga_prompt.code_color[i] = random_byte();
    }
    for (unsigned i = 0; i < 128; i += 2) {
        uint8_t state = i < 96 ? random_byte() % 11u : (random_byte() & 1u ? 6u : 8u);
        galaga_prompt.enabled[i] = state == 10u ? 0x80u : state;
        if (state == 3u || state == 9u)
            galaga_prompt.enabled[i + 1u] = (random_byte() % 12u) * 20u;
        else if (state == 4u) galaga_prompt.enabled[i + 1u] = 0x40u + random_byte() % 6u;
        else galaga_prompt.enabled[i + 1u] = random_byte() % 20u;
        if (i >= 96) continue;
        if (!(random_byte() & 7u)) galaga_hits.pending[i] = 0x81u;
        else galaga_hits.pending[i] = (random_byte() & 1u) ? 1u : 0x35u + random_byte() % 10u;
    }
}

/* A handoff scroll calls both object parities on every tick. Check
 * the upright six-row displacement, wrapping ninth bit and wing pose
 * against $1d38, including a parked red fighter in the top row. */
static void turn_scroll(void)
{
    for (uint8_t direction = 0; direction < 2; ++direction) {
        galaga_reset();
        galaga_formation(0, direction ? 63 : 0);
        galaga_prompt.display_phase = 3;
        galaga_session.phase = direction ? GALAGA_RETURN : GALAGA_LEAVE;
        galaga_scroll = 126;
        cpu.memory[0x9215] = 0;
        cpu.memory[0x99b4] = direction << 7;
        for (unsigned i = 0; i < 96; i += 2) {
            galaga_prompt.enabled[i] = i % 6 ? 1 : 0x80;
            galaga_prompt.code_color[i] = i & 0x78;
            galaga_prompt.code_color[i + 1] = i == 2 ? 7 : 2;
        }
        for (tick = 0; tick < 126; ++tick) {
            galaga_clock.timer_phase = tick >> 3;
            cpu.memory[0x92a0] = galaga_clock.frame = tick;
            snapshot(0, 0);
            run(0x1d38);
            galaga_scroll_turn(NULL);
            /* The two extra scans update the CPU's partial count. The
             * portable core freezes that scratch count until play resumes. */
            cpu.memory[0x92a6] = galaga_swarm.counting;
            snapshot(1, 0);
            assert(galaga_scroll == 125 - tick);
        }
    }
    fprintf(stderr, "ROM agreement for 252 outgoing and incoming formation scroll ticks\n");
}

int main(void)
{
    (void)z80_call;
    assert(sizeof galaga_flights == 240u);
    assert(sizeof galaga_swarm == 5u);
    assert(fread(cpu.memory, 1, 0x4000, stdin) == 0x4000);
    memset(cpu.executable, 1, 0x4000);
    assert(!memcmp(galaga_anchors, cpu.memory + 0x0100, 96));
    galaga_formation(0u, 0u);
    galaga_formation_start();
    galaga_prompt.display_phase = 3u;
    for (unsigned i = 8u; i < 96u; i += 2u) {
        galaga_prompt.enabled[i] = 2u;
        galaga_prompt.code_color[i] = i;
        galaga_prompt.attributes[i] = i >> 2;
    }
    for (tick = 0; tick < 2048u; ++tick) {
        galaga_clock.timer_phase = tick >> 3;
        if (tick == 600u) {
            galaga_start.player_one[GALAGA_FORMED] = 1u;
            galaga_swarm.entry = 0u;
        }
        if (tick == 1352u) {
            for (unsigned i = 8u; i < 96u; i += 2u)
                galaga_hits.pending[i] = i & 2u ? 0x81u : 0xb8u;
        }
        scan();
    }
    assert(galaga_swarm.pulsing && !galaga_swarm.drifting && !galaga_swarm.alive);
    for (; tick < 16384u; ++tick) {
        seed_objects();
        scan();
    }
    fprintf(stderr, "Formation agreement: %u ticks\n", tick);
    turn_scroll();
    return 0;
}
