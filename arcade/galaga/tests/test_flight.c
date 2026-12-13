/* Compare the movement processor's full 12-record scan using the supplied
 * secondary CPU bank. Seed the launch records at their handover point. */
#include <assert.h>
#include "../galaga_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;

/* Extended bit/rotate opcodes used by the motion interpreter. */
static void bit_step(uint8_t op, uint8_t *dst)
{
    uint8_t value = *dst;
    uint8_t mask = (uint8_t)(1u << ((op >> 3) & 7u));
    switch (op >> 6) {
    case 1:
        z80_flags(&cpu, value & mask, (cpu.f & Z80_C) | Z80_H);
        return;
    case 2: *dst &= (uint8_t)~mask; return;
    case 3: *dst |= mask; return;
    }
    switch (op >> 3) {
    case 0: *dst = (value << 1) | (value >> 7); break;
    case 1: *dst = (value >> 1) | (value << 7); break;
    case 2: *dst = (value << 1) | (cpu.f & Z80_C); break;
    case 3: *dst = (value >> 1) | ((cpu.f & Z80_C) << 7); break;
    case 4: *dst = value << 1; break;
    case 5: *dst = (value >> 1) | (value & 0x80u); break;
    case 7: *dst = value >> 1; break;
    default: z80_bad(&cpu, cpu.pc, op); return;
    }
    z80_flags(&cpu, *dst, (op & 8u) ? value & 1u : value >> 7);
}

static void step(void)
{
    uint8_t op = cpu.memory[cpu.pc], second = cpu.memory[cpu.pc + 1u];
    uint8_t a = cpu.a, c = cpu.f & Z80_C;
    uint8_t *indexed;
    assert(cpu.executable[cpu.pc]);
    switch (op) {
    case 0x17:
        cpu.a = (a << 1) | c;
        cpu.f = (cpu.f & (Z80_S | Z80_Z)) | (a >> 7);
        break;
    case 0x1e: cpu.e = second; ++cpu.pc; break;
    case 0x1f:
        cpu.a = (a >> 1) | (c << 7);
        cpu.f = (cpu.f & (Z80_S | Z80_Z)) | (a & 1u);
        break;
    case 0x2f: cpu.a ^= 255u; cpu.f |= Z80_H | Z80_N; break;
    case 0x89: case 0x8f:
        z80_add_a_carry(&cpu, *z80_reg(&cpu, op), c);
        break;
    case 0xa8: case 0xa9: case 0xaa:
        cpu.a ^= *z80_reg(&cpu, op);
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xb0: case 0xb7:
        cpu.a |= *z80_reg(&cpu, op);
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xcb:
        bit_step(second, z80_reg(&cpu, second));
        ++cpu.pc;
        break;
    case 0xdd:
        indexed = &cpu.memory[cpu.ix + cpu.memory[cpu.pc + 2u]];
        switch (second) {
        case 0x35: z80_increment(&cpu, indexed, 1u); break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77:
            *indexed = *z80_reg(&cpu, second);
            break;
        case 0xbe: z80_sub_a(&cpu, *indexed, 1u); break;
        case 0xae: cpu.a ^= *indexed; z80_flags(&cpu, cpu.a, 0u); break;
        case 0xcb: bit_step(cpu.memory[cpu.pc + 3u], indexed); ++cpu.pc; break;
        default: z80_step(&cpu); return;
        }
        cpu.pc += 2u;
        break;
    case 0xe3: {
        uint16_t old = z80_hl(&cpu);
        z80_set_hl(&cpu, z80_word(&cpu, cpu.sp));
        z80_store_word(&cpu, cpu.sp, old);
        break;
    }
    case 0xed:
        if (second != 0x44u) { z80_step(&cpu); return; }
        cpu.a = 0u;
        z80_sub_a(&cpu, a, 0u);
        ++cpu.pc;
        break;
    case 0xf2:
        cpu.pc = cpu.f & Z80_S ? cpu.pc + 3u : z80_word(&cpu, cpu.pc + 1u);
        return;
    case 0xf6:
        cpu.a |= second;
        z80_flags(&cpu, cpu.a, 0u);
        ++cpu.pc;
        break;
    default: z80_step(&cpu); return;
    }
    ++cpu.pc;
}

static void run_scan(void)
{
    unsigned steps = 0;
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = 0x08d3u;
    while (cpu.pc != 0xffffu) {
        assert(++steps < 40000u);
        step();
    }
    assert(cpu.sp == 0x6000u);
}

static uint8_t frame, flipped;
static unsigned frames;

static void compare(uint16_t at, const void *actual, size_t len)
{
    const uint8_t *p = actual;
    for (size_t i = 0; i < len; ++i) if (cpu.memory[at + i] != p[i]) {
        fprintf(stderr, "flight tick %u frame %u flip %u at $%04x got %02x expected %02x\n",
                frames, frame, flipped, (unsigned)(at + i), p[i], cpu.memory[at + i]);
        abort();
    }
}

static void launch(uint8_t number, uint8_t slot, uint8_t command)
{
    uint16_t base = 0x9100u + number * 20u;
    /* Main $29d1 launch poses, independent of the C launch helper. */
    static const uint16_t entry[] = {0x1d, 0x67, 0x9f, 0xd4, 0x17b, 0x1b0, 0x1e8, 0x1f5};
    uint8_t route = command & 0x3fu;
    uint8_t right = command & 0x40u, side = command & 1u;
    uint8_t image = galaga_prompt.code_color[slot];
    uint8_t top_x = route == 2u ? 44u : 52u;
    assert(route < 8u);
    cpu.memory[base + 1u] = side ? (route == 5u ? 43u : 35u) : 155u;
    cpu.memory[base + 3u] = side ? (right ? 120u : 0u) : (right ? 120u - top_x : top_x);
    cpu.memory[base + 5u] = side ? (right ? 2u : 0u) : 3u;
    z80_store_word(&cpu, base + 8u, entry[route]);
    cpu.memory[base + 13u] = 1u;
    cpu.memory[base + 14u] = side ? 68u : 8u;
    if (image & 0x80u) cpu.memory[base + 15u] = galaga_wave.bomb_mask;
    cpu.memory[base + 16u] = slot;
    cpu.memory[base + 19u] = right ? 0x81u : 1u;
    cpu.memory[0x8800u + slot] = 7u;
    cpu.memory[0x8801u + slot] = number * 20u;
    cpu.memory[0x8b00u + slot] = image & 0x78u;
    cpu.memory[0x8b01u + slot] = image & 7u;
}

/* For optional native replay, write each pair of snapshots in board order. */
static void snapshot(void)
{
    fwrite(cpu.memory + 0x9100u, 1u, 240u, stdout);
    fwrite(cpu.memory + 0x8800u, 1u, 128u, stdout);
    fwrite(cpu.memory + 0x8b00u, 1u, 128u, stdout);
    fwrite(cpu.memory + 0x9300u, 1u, 128u, stdout);
    fwrite(cpu.memory + 0x9b00u, 1u, 128u, stdout);
    fwrite(cpu.memory + 0x9286u, 1u, 2u, stdout);
}

static void run_flight(uint8_t group, uint8_t first_frame, uint8_t offset)
{
    unsigned i;
    memset(cpu.memory + 0x8800u, 0, 0x1400u);
    memset(cpu.memory + 0x8800u, 0x80, 128u);
    cpu.memory[0x9215] = flipped;
    /* Keep enemy bombing disabled. The scanner still shifts out the
     * nonzero stage-two drop mask and reloads its timer on schedule. */
    cpu.memory[0x92e2] = galaga_wave.interval;
    galaga_seed_enemies();
    galaga_formation(flipped, 0u);
    for (i = 0; i < 32; i += 2u)
        galaga_grid.motion[i] = (uint8_t)(i < 20u ? offset : 0u - offset);
    memcpy(cpu.memory + 0x9900u, galaga_grid.motion, 32u);
    /* Exercise every actor in a full group, rotating the
     * motion records so the last four records get covered as well. */
    const uint8_t *pair = galaga_wave.stream + 17u * group + 1u;
    for (i = 0; i < 8; ++i)
        launch((uint8_t)((4u * group + i) % 12u), pair[i*2+1], pair[i*2]);
    memcpy(galaga_flights, cpu.memory + 0x9100u, sizeof galaga_flights);
    memcpy(galaga_prompt.enabled, cpu.memory + 0x8800u, 128u);
    memcpy(galaga_prompt.code_color, cpu.memory + 0x8b00u, 128u);
    memcpy(galaga_prompt.position, cpu.memory + 0x9300u, 128u);
    memcpy(galaga_prompt.attributes, cpu.memory + 0x9b00u, 128u);
    galaga_flying = galaga_previous_flying = 0u;
    frame = first_frame;
    for (i = 0; i < 512u; ++i) {
        cpu.memory[0x92a0] = frame;
        fputc(frame, stdout);
        fputc(flipped, stdout);
        fputc(galaga_wave.interval, stdout);
        fwrite(cpu.memory + 0x9900u, 1u, 32u, stdout);
        snapshot();
        run_scan();
        snapshot();
        assert(galaga_move_flights(frame, flipped));
        compare(0x9100u, galaga_flights, sizeof galaga_flights);
        compare(0x8800u, galaga_prompt.enabled, 128u);
        compare(0x8b00u, galaga_prompt.code_color, 128u);
        compare(0x9300u, galaga_prompt.position, 128u);
        compare(0x9b00u, galaga_prompt.attributes, 128u);
        assert(galaga_flying == cpu.memory[0x9286]);
        assert(galaga_previous_flying == cpu.memory[0x9287]);
        ++frame;
        ++frames;
        if (i && !galaga_previous_flying) break;
    }
    assert(i < 512u);
    /* Without the foreground clipping pass challenge targets continue
     * to the path terminator. Ordinary entrants instead land in state 2. */
    uint8_t final = galaga_start.player_one[GALAGA_STAGE_PHASE] ? 2u : 0x80u;
    for (i = 0; i < 8; ++i) assert(galaga_prompt.enabled[pair[i*2+1]] == final);
}

int main(void)
{
    (void)z80_call;
    assert(sizeof(galaga_flight_t) == 20u);
    assert(fread(cpu.memory,1,4096u,stdin) == 4096u);
    memset(cpu.executable, 1, 4096u);
    for (uint8_t stage = 1; stage <= 3; ++stage) {
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = stage;
        galaga_start.player_one[GALAGA_STAGE_PHASE] = (stage + 1u) & 3u;
        galaga_first_wave();
        for (flipped = 0u; flipped < 2u; ++flipped) {
            for (uint8_t group = 0u; group < 5u; ++group) {
                run_flight(group, 0u, 0u);
                run_flight(group, 1u, 0u);
                run_flight(group, 0x80u, 7u);
                run_flight(group, 0x81u, 249u);
            }
        }
    }
    fprintf(stderr, "Motion record agreement: %u ticks\n", frames);
    return 0;
}
