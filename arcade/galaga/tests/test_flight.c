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
        case 0x7d: cpu.a = (uint8_t)cpu.ix; cpu.pc += 2u; return;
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
    static const uint16_t entry[] = {
        0x1d,0x67,0x9f,0xd4,0x17b,0x1b0,0x1e8,0x1f5,
        0x20b,0x21b,0x22b,0x241,0x25d,0x279,0x29e,0x2ba,
        0x2d9,0x2fb,0x31d,0x333,0xfda,0xff0,0x22b,0x25d
    };
    uint8_t route = command & 0x3fu;
    uint8_t right = command & 0x40u, side = route < 22u && (command & 1u);
    uint8_t image = galaga_prompt.code_color[slot];
    uint8_t top_x = route == 2u ? 44u : 52u;
    assert(route < 24u);
    if (route == 10u || route == 12u) top_x = right ? 68u : 52u;
    if (route >= 22u) top_x = right ? 52u : 68u;
    cpu.memory[base + 1u] = side ? (route == 5u ? 43u : 35u) : 155u;
    cpu.memory[base + 3u] = side ? (right ? 120u : 0u) : (right ? 120u - top_x : top_x);
    cpu.memory[base + 5u] = side ? (right ? 2u : 0u) : 3u;
    z80_store_word(&cpu, base + 8u, entry[route]);
    cpu.memory[base + 13u] = 1u;
    cpu.memory[base + 14u] = (command & 1u) ? 68u : 8u;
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

/* Native fixtures contain the entry groups. Individual
 * dive paths use the same scanner and comparisons without emitting
 * snapshots, since those paths also read the fighter and grid planes. */
static void scan_flights(uint8_t first_frame, uint8_t record)
{
    unsigned i;
    memcpy(galaga_flights, cpu.memory + 0x9100u, sizeof galaga_flights);
    memcpy(galaga_prompt.enabled, cpu.memory + 0x8800u, 128u);
    memcpy(galaga_prompt.code_color, cpu.memory + 0x8b00u, 128u);
    memcpy(galaga_prompt.position, cpu.memory + 0x9300u, 128u);
    memcpy(galaga_prompt.attributes, cpu.memory + 0x9b00u, 128u);
    galaga_flying = galaga_previous_flying = 0u;
    frame = first_frame;
    for (i = 0; i < 1024u; ++i) {
        if (i == 490u && cpu.memory[0x92aa]) {
            /* Simulate fighter loss midway through the second run. */
            assert(cpu.memory[0x9ab3] && galaga_front.requests[GALAGA_SOUND_DIVE]);
            cpu.memory[0x92aa] = cpu.memory[0x9015] = 0u;
            galaga_pilot.loss = 1u;
        }
        cpu.memory[0x92a0] = frame;
        if (record) {
            fputc(frame, stdout);
            fputc(flipped, stdout);
            fputc(galaga_wave.interval, stdout);
            fputc(galaga_start.player_one[GALAGA_STAGE_NUMBER], stdout);
            fwrite(cpu.memory + 0x9900u, 1u, 32u, stdout);
            snapshot();
        }
        run_scan();
        if (record) snapshot();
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
    assert(i < 1024u);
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
    /* Main $2c23 expands the difficulty row. $93e2 is the latched
     * fighter position read on a bonus flyby. Hold it still per run. */
    uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
    cpu.memory[0x99c8] = stage >= 8u && stage != 14u && stage % 4u != 3u;
    static const uint8_t aim[8] = {16u, 46u, 76u, 106u, 136u, 166u, 196u, 226u};
    cpu.memory[0x93e2] = cpu.memory[0x9362] =
        first_frame ? aim[(stage + group + first_frame) & 7u] : 0u;
    galaga_seed_enemies();
    galaga_formation(flipped, 0u);
    for (i = 0; i < 32; i += 2u)
        galaga_grid.motion[i] = (uint8_t)(i < 20u ? offset : 0u - offset);
    memcpy(cpu.memory + 0x9900u, galaga_grid.motion, 32u);
    /* Exercise every actor in a full group, rotating the
     * motion records so the last four records get covered as well. */
    const uint8_t *pair = galaga_wave.stream;
    for (i = 0; i < group; ++i) {
        assert(*pair == GALAGA_GROUP_BREAK);
        ++pair;
        while (*pair != GALAGA_GROUP_BREAK) {
            assert(*pair != GALAGA_ENTRY_END && pair < galaga_wave.stream + 126u);
            pair += 2;
        }
    }
    assert(*pair == GALAGA_GROUP_BREAK);
    ++pair;
    uint8_t count = 0u;
    uint8_t slots[12];
    while (*pair != GALAGA_GROUP_BREAK && *pair != GALAGA_ENTRY_END) {
        assert(count < 12u && pair < galaga_wave.stream + 126u);
        uint8_t slot = pair[1];
        if ((slot & 0x78u) == 0x78u) slot &= 0xbfu;
        if ((slot & 0x38u) == 0x38u)
            galaga_prompt.code_color[slot] = (pair[1] & 0x40u) ? 0x12u : group == 1u ? 8u : 0x1bu;
        launch((uint8_t)((4u * group + count) % 12u), slot, pair[0]);
        slots[count++] = slot;
        pair += 2;
    }
    assert(count >= 8u);
    scan_flights(first_frame, stage <= 3u || (!first_frame && !flipped));
    /* Without the foreground clipping pass challenge targets continue
     * to the path terminator. Ordinary entrants instead land in state 2. */
    uint8_t final = galaga_start.player_one[GALAGA_STAGE_PHASE] ? 2u : 0x80u;
    for (i = 0; i < count; ++i) {
        uint8_t slot = slots[i];
        assert(galaga_prompt.enabled[slot] == ((slot & 0x38u) == 0x38u ? 0x80u : final));
    }
}

/* Start from the main CPU's $108a handoff. Read each home position
 * from the motion CPU's own anchor table. All ordinary dives must both
 * match the original throughout the run and finish by returning home. */
static void run_dive(uint8_t slot, uint16_t path, uint8_t fighter, uint8_t parity)
{
    memset(cpu.memory + 0x8800u, 0, 0x1400u);
    memset(cpu.memory + 0x8800u, 0x80, 128u);
    cpu.memory[0x9215] = flipped;
    cpu.memory[0x92e2] = galaga_wave.interval = 33u;
    cpu.memory[0x9362] = fighter;
    cpu.memory[0x99c9] = galaga_start.player_one[GALAGA_STAGE_NUMBER] == 12u;
    if (galaga_swarm.alive == 5u) {
        galaga_pilot.loss = 0u;
        cpu.memory[0x92aa] = cpu.memory[0x9015] = 1u;
        cpu.memory[0x92c8] = cpu.memory[0x99c9] ? 7u : 3u;
        /* Suppress actual drops here. The reload and shift still run. */
        galaga_clock.capture_delay = cpu.memory[0x92ad] = 1u;
        galaga_front.requests[GALAGA_SOUND_DIVE] = 0u;
    }
    galaga_formation(flipped, 0u);
    memcpy(cpu.memory + 0x9900u, galaga_grid.motion, 32u);
    memcpy(cpu.memory + 0x9800u, galaga_grid.position, 32u);
    uint8_t row = cpu.memory[0x100u + slot];
    uint8_t column = cpu.memory[0x101u + slot];
    cpu.memory[0x8800u + slot] = 9u;
    cpu.memory[0x8801u + slot] = 0u;
    if (path == 0xf1u) {
        /* The score card's outer bosses start at (52,184) and (196,184)
         * from main $195c, independent of the formation offsets. */
        z80_store_word(&cpu, 0x9100u, (353u - 184u) << 7);
        z80_store_word(&cpu, 0x9102u, (slot == 52u ? 52u : 196u) << 7);
    } else {
        cpu.memory[0x9101] = cpu.memory[0x9901u + row];
        z80_store_word(&cpu, 0x9102u, (uint16_t)cpu.memory[0x9901u + column] << 7);
    }
    z80_store_word(&cpu, 0x9104u, 0x100u);
    z80_store_word(&cpu, 0x9108u, path);
    cpu.memory[0x910d] = 1u;
    cpu.memory[0x910e] = 30u;
    cpu.memory[0x9110] = slot;
    cpu.memory[0x9113] = (slot & 2u) ? 0x81u : 1u;
    scan_flights(parity, 0u);
    if (path == 0xf1u || path == 0x444u) {
        assert(galaga_prompt.enabled[slot] == 0x80u);
        assert(!galaga_prompt.position[slot] && !galaga_flights[0].flags);
    } else assert(galaga_prompt.enabled[slot] == 2u);
}

int main(void)
{
    (void)z80_call;
    assert(sizeof(galaga_flight_t) == 20u);
    assert(fread(cpu.memory,1,4096u,stdin) == 4096u);
    memset(cpu.executable, 1, 4096u);
    /* All ordinary presets and each of the eight distinct challenges. */
    for (uint8_t stage = 1; stage <= 31; ++stage) {
        if (stage > 22u && stage % 4u != 3u) continue;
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
    frames = 0;
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = 1u;
    galaga_attacks_reset();
    galaga_swarm.alive = 6u;
    for (flipped = 0u; flipped < 2u; ++flipped) {
        for (uint8_t parity = 0u; parity < 2u; ++parity) {
            run_dive(52u, 0xf1u, 122u, parity);
            run_dive(54u, 0xf1u, 122u, parity);
        }
    }
    fprintf(stderr, "Score-card dive agreement: %u ticks\n", frames);
    frames = 0;
    galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 1u;
    for (flipped = 0u; flipped < 2u; ++flipped) {
        for (uint8_t parity = 0u; parity < 2u; ++parity) {
            for (uint8_t slot = 8u; slot < 48u; slot += 2u)
                run_dive(slot, 0x34fu, 122u, parity);
            for (uint8_t slot = 48u; slot < 56u; slot += 2u)
                run_dive(slot, 0x411u, 122u, parity);
            for (uint8_t slot = 64u; slot < 96u; slot += 2u)
                for (unsigned x = 0; x < 256u; x += 29u)
                    run_dive(slot, 0x3a9u, (uint8_t)x, parity);
        }
    }
    fprintf(stderr, "Dive motion agreement: %u ticks\n", frames);
    frames = 0;
    /* Run the capture approach and missed-beam exit without the main
     * CPU's beam timer override. Also check a freed captive's flyaway
     * and the return path used to carry a fighter back to the grid. */
    for (flipped = 0u; flipped < 2u; ++flipped) {
        for (uint8_t parity = 0u; parity < 2u; ++parity) {
            for (uint8_t slot = 48u; slot < 56u; slot += 2u) {
                run_dive(slot & 7u, 0x444u, 122u, parity);
                run_dive(slot, 0x46bu, 122u, parity);
                for (unsigned x = 16u; x < 226u; x += 8u)
                    run_dive(slot, 0x454u, (uint8_t)x, parity);
            }
        }
    }
    fprintf(stderr, "Capture approach and flyaway agreement: %u ticks\n", frames);
    frames = 0;
    galaga_swarm.alive = 5u;
    /* Stage 12 selects the fast second pass at the $99c9 fork.
     * Inject the same five-enemy repeat condition in both runs. */
    for (uint8_t fast = 0u; fast < 2u; ++fast) {
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = fast ? 12u : 1u;
        galaga_attacks_reset();
        for (flipped = 0u; flipped < 2u; ++flipped) {
            for (uint8_t parity = 0u; parity < 2u; ++parity) {
                for (uint8_t side = 0u; side < 4u; side += 2u) {
                    run_dive(8u + side, 0x34fu, 122u, parity);
                    run_dive(48u + side, 0x411u, 122u, parity);
                    run_dive(64u + side, 0x3a9u, 122u, parity);
                }
            }
        }
    }
    fprintf(stderr, "Repeated dive motion agreement: %u ticks\n", frames);
    return 0;
}
