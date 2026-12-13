/* Additional Galaga main CPU tasks. This test fragment shares the test-only
 * Z80 runner and video buffer from test_rom.c. */
enum { CREDIT_TASK = 0, LABEL_TASK = 1, SCORE_INIT = 2, FRONT_BYTES = 35 };

/* Map actual main CPU RAM explicitly. Preserve the unused byte between
 * the two sound request ranges and seed it with a nonzero sentinel. */
static const uint16_t locations[FRONT_BYTES] = {
    0x9201, 0x99b8, 0x99b3, 0x9840, 0x9a79, 0x9820, 0x9860,
    0x99e6, 0x99e7, 0x99e8, 0x99e9,
    0x9aa0, 0x9aa1, 0x9aa2, 0x9aa3, 0x9aa4, 0x9aa5, 0x9aa6, 0x9aa7,
    0x9aa8, 0x9aa9, 0x9aaa, 0x9aab, 0x9aac, 0x9aad, 0x9aae, 0x9aaf,
    0x9ab0, 0x9ab1, 0x9ab2, 0x9ab3, 0x9ab4, 0x9ab5, 0x9ab6, 0x9ab7
};

static uint8_t front_call(uint16_t entry)
{
    cpu.b = 0u; /* $0466 uses the caller's zero B for both LDIR lengths. */
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = entry;
    cpu.instructions = 0u;
    while (cpu.pc != 0xffffu && cpu.pc != 0x336cu) {
        uint8_t opcode = cpu.memory[cpu.pc];
        assert(cpu.instructions < 1000u);
        if (opcode == 0x2fu) { /* CPL */
            z80_fetch(&cpu);
            cpu.a ^= 0xffu;
            cpu.f |= Z80_N | Z80_H;
        } else if (opcode == 0xceu) { /* ADC A,n */
            z80_fetch(&cpu);
            z80_add_a_carry(&cpu, z80_fetch(&cpu), cpu.f & Z80_C);
        } else if (opcode == 0xedu && cpu.memory[cpu.pc + 1u] == 0xb8u) {
            /* LDDR, one byte per iteration. */
            z80_fetch(&cpu);
            z80_fetch(&cpu);
            cpu.memory[z80_de(&cpu)] = cpu.memory[z80_hl(&cpu)];
            z80_set_hl(&cpu, (uint16_t)(z80_hl(&cpu) - 1u));
            z80_set_de(&cpu, (uint16_t)(z80_de(&cpu) - 1u));
            z80_set_bc(&cpu, (uint16_t)(z80_bc(&cpu) - 1u));
            cpu.f &= Z80_S | Z80_Z | Z80_C;
            if (z80_bc(&cpu) != 0u) cpu.pc -= 2u;
        } else {
            z80_step(&cpu);
            continue;
        }
        ++cpu.instructions;
    }
    if (cpu.pc == 0x336cu) {
        assert(cpu.sp == 0x5ffeu);
        return 1u;
    }
    assert(cpu.sp == 0x6000u);
    return 0u;
}

static void front_case(uint8_t op, uint8_t input)
{
    static const uint16_t entries[] = {0x0977, 0x0935, 0x0466};
    uint8_t before[FRONT_BYTES], after[FRONT_BYTES];
    uint8_t i, result = 0u, service;
    uint8_t seed = (uint8_t)(input ^ galaga_front.last_credits ^ 0xc3u);
    uint8_t header[] = {op, input, seed, 0u};

    assert(sizeof galaga_front == FRONT_BYTES);
    memcpy(before, &galaga_front, FRONT_BYTES);
    prepare(seed);
    for (i = 0u; i < FRONT_BYTES; ++i) cpu.memory[locations[i]] = before[i];
    cpu.memory[0x99b5] = input;
    cpu.memory[0x92a0] = input;
    cpu.memory[0x9982] = input;
    service = front_call(entries[op]);
    for (i = 0u; i < FRONT_BYTES; ++i) after[i] = cpu.memory[locations[i]];

    if (op == CREDIT_TASK) result = galaga_credit_task(input);
    else if (op == LABEL_TASK) galaga_flash_players(input);
    else galaga_init_scores(input);

    if (service != result || memcmp(&galaga_front, after, FRONT_BYTES) != 0 ||
        memcmp(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video) != 0) {
        fprintf(stderr, "task %u input %u mode %u previous %u mismatch\n",
                op, input, before[0], before[1]);
        abort();
    }
    header[3] = service;
    assert(fwrite(header, 1, sizeof header, stdout) == sizeof header);
    assert(fwrite(before, 1, FRONT_BYTES, stdout) == FRONT_BYTES);
    assert(fwrite(after, 1, FRONT_BYTES, stdout) == FRONT_BYTES);
    /* Only these ranges may differ from the seed in a complete video image. */
    if (op == CREDIT_TASK) assert(fwrite(cpu.memory + 0x8033, 1, 10, stdout) == 10);
    else assert(fwrite(cpu.memory + 0x83c3, 1, 60, stdout) == 60);
}

static void test_front(void)
{
    uint16_t value, old;
    uint8_t mode, pair, active;
    for (mode = 0u; mode < 4u; ++mode) {
        for (old = 0u; old < 256u; ++old) {
            for (value = 0u; value < 256u; ++value) {
                memset(&galaga_front, 0x99, sizeof galaga_front);
                galaga_front.mode = mode;
                galaga_front.last_credits = (uint8_t)old;
                galaga_front.clock[3] = (uint8_t)old;
                galaga_front.clock[2] = (uint8_t)value;
                front_case(CREDIT_TASK, (uint8_t)value);
            }
        }
        for (pair = 0u; pair < 2u; ++pair) {
            for (active = 0u; active < 2u; ++active) {
                for (value = 0u; value < 256u; ++value) {
                    memset(&galaga_front, 0x5a, sizeof galaga_front);
                    galaga_front.mode = mode;
                    galaga_front.two_player = pair;
                    galaga_front.active_player = active;
                    front_case(LABEL_TASK, (uint8_t)value);
                }
            }
        }
    }
    for (pair = 0u; pair < 2u; ++pair) {
        for (value = 0u; value < 256u; ++value) {
            memset(&galaga_front, 0xa5, sizeof galaga_front);
            galaga_front.two_player = pair;
            front_case(SCORE_INIT, (uint8_t)value);
        }
    }
    fprintf(stderr, "ROM agreement for 262144 credit inputs, 4096 player labels and 512 score initializations\n");
}

static void read_prompt(galaga_prompt_t *out)
{
    out->display_phase = cpu.memory[0x920b];
    memcpy(out->enabled, cpu.memory + 0x8800, 128);
    memcpy(out->code_color, cpu.memory + 0x8b00, 128);
    memcpy(out->position, cpu.memory + 0x9300, 128);
    memcpy(out->attributes, cpu.memory + 0x9b00, 128);
}

/* Execute the whole foreground path up to the first poll for a start.
 * Test all 65536 bonus byte pairs including special controller values. */
static void test_prompt(const uint8_t *table)
{
    uint32_t pair;
    for (pair = 0u; pair < 65536u; ++pair) {
        uint8_t first = (uint8_t)pair, second = (uint8_t)(pair >> 8);
        uint8_t seed = first ^ second ^ 0xacu;
        galaga_prompt_t expected;
        uint8_t head[] = {first, second, seed, 0u, 0u};
        prepare(seed);
        memset(&galaga_prompt, seed, sizeof galaga_prompt);
        memset(cpu.memory + 0x8800, seed, 0x1400);
        cpu.memory[0x9980] = first;
        cpu.memory[0x9981] = second;
        cpu.sp = 0x6000u;
        display_run(0x039du, 0x03d8u);
        assert(cpu.sp == 0x6000u);
        read_prompt(&expected);
        galaga_start_prompt(table, first, second);
        if (memcmp(&expected, &galaga_prompt, sizeof expected) != 0 ||
            galaga_bonus_cursor != z80_word(&cpu, 0x9280u) ||
            memcmp(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video) != 0) {
            fprintf(stderr, "start prompt mismatch, bonuses %u and %u\n", first, second);
            abort();
        }
        head[3] = cpu.memory[0x9280];
        head[4] = cpu.memory[0x9281];
        assert(fwrite(head, 1, sizeof head, stdout) == sizeof head);
        assert(fwrite(&expected, 1, sizeof expected, stdout) == sizeof expected);
        assert(fwrite(cpu.memory + GALAGA_TILES, 1, sizeof galaga_video, stdout) == sizeof galaga_video);
    }
    fprintf(stderr, "ROM agreement for 65536 start prompts\n");
}

#include "start.h"

/* Integrate the independently tested calls with persistent state. */
static void check_transition(void)
{
    uint8_t i;
    uint8_t state[FRONT_BYTES];
    galaga_prompt_t prompt;
    galaga_start_t start;
    read_prompt(&prompt);
    read_start(&start);
    assert(memcmp(&galaga_prompt, &prompt, sizeof prompt) == 0);
    assert(memcmp(&galaga_start, &start, sizeof start) == 0);
    assert(galaga_start_latch == cpu.memory[0xa005]);
    assert(galaga_bonus_cursor == z80_word(&cpu, 0x9280u));
    memcpy(state, &galaga_front, sizeof state);
    for (i = 0u; i < FRONT_BYTES; ++i) assert(state[i] == cpu.memory[locations[i]]);
    assert(memcmp(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video) == 0);
}

static void test_start_sequence(const uint8_t *table, uint8_t spent)
{
    uint16_t tick;
    prepare(0u);
    memset(cpu.memory + 0x8800, 0, 0x1400);
    memset(&galaga_start, 0, sizeof galaga_start);
    galaga_start_latch = cpu.memory[0xa005] = 0u;
    galaga_bonus_cursor = 0u;
    memset(&galaga_front, 0, sizeof galaga_front);
    memset(&galaga_prompt, 0, sizeof galaga_prompt);
    galaga_front.mode = cpu.memory[0x9201] = GALAGA_ATTRACT;
    cpu.memory[0x99b5] = 2u;
    assert(front_call(0x0977u) == galaga_credit_task(2u));
    assert(galaga_front.mode == GALAGA_WAIT_START);
    check_transition();

    z80_call(&cpu, 0x0160u);
    galaga_clear_screen();
    cpu.memory[0x9980] = 2u;
    cpu.memory[0x9981] = 7u;
    display_run(0x039du, 0x03d8u);
    galaga_start_prompt(table, 2u, 7u);
    check_transition();

    display_run(0x03d8u, 0x03d8u);
    assert(galaga_begin_game(table, 3u) == 0u);
    check_transition();
    cpu.memory[0x99b5] = (uint8_t)(2u - spent);
    assert(front_call(0x0977u) == galaga_credit_task((uint8_t)(2u - spent)));
    assert(galaga_front.mode == GALAGA_PLAYING && galaga_front.two_player == spent - 1u);
    check_transition();
    cpu.memory[0x9982] = 3u;
    display_run(0x03d8u, 0x0414u);
    assert(galaga_begin_game(table, 3u) == 1u);
    check_transition();
    assert(galaga_start.delay == 8u);
    while (galaga_start.delay != 0u) {
        display_run(0x0414u, 0x0414u);
        assert(galaga_finish_start(table, 2u) == 0u);
        check_transition();
        cpu.memory[0x92af] = --galaga_start.delay;
    }
    display_run(0x0414u, 0x060fu);
    assert(galaga_finish_start(table, 2u) == 1u);
    check_transition();

    display_run(0x060fu, 0x01bcu);
    assert(z80_pop(&cpu) == 0x0612u);
    galaga_announce_stage(table);
    assert(galaga_start.player_one[GALAGA_STAGE_NUMBER] == 1u);
    assert(galaga_start.stage_delay == 3u);
    check_transition();

    for (tick = 0u; tick < 6000u; ++tick) {
        cpu.memory[0x92a0] = (uint8_t)tick;
        assert(front_call(0x0935u) == 0u);
        galaga_flash_players((uint8_t)tick);
        assert(front_call(0x0977u) == galaga_credit_task((uint8_t)(2u - spent)));
        check_transition();
    }
    assert(galaga_front.clock[0] == 0u && galaga_front.clock[1] == 1u);
    assert(galaga_front.clock[2] == 0u && galaga_front.clock[3] == 0u);
}
