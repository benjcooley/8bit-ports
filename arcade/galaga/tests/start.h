/* Run one foreground phase to its actual next PC, including self-branches.
 * Compare all four sprite planes and the full cleared RAM regions. */
static void read_start(galaga_start_t *out)
{
    memcpy(out->player_one, cpu.memory + 0x9821, 31);
    memcpy(out->player_one_tail, cpu.memory + 0x9841, 31);
    memcpy(out->player_two, cpu.memory + 0x9861, 31);
    memcpy(out->other, cpu.memory + 0x9880, 48);
    memcpy(out->formation, cpu.memory + 0x98b0, 48);
    memcpy(out->score_events, cpu.memory + 0x9290, 16);
    out->delay = cpu.memory[0x92af];
    out->task = cpu.memory[0x9012];
    out->stage_flag = cpu.memory[0x98f2];
    out->credit_flag = cpu.memory[0x99b9];
    out->challenge_targets = cpu.memory[0x92a8];
    out->stage_delay = cpu.memory[0x92ae];
}

enum { BEGIN_GAME, FINISH_START, ANNOUNCE_STAGE };

static void start_case(const uint8_t *table, uint8_t operation, uint8_t pair,
                       uint8_t input, uint8_t poll)
{
    uint8_t seed = (uint8_t)(input ^ pair ^ 0xacu);
    uint8_t header[] = {operation, pair, input, poll, seed, 0u, seed};
    uint8_t front[FRONT_BYTES], i;
    galaga_prompt_t prompt;
    galaga_start_t start;
    prepare(seed);
    memset(cpu.memory + 0x8800, seed, 0x1400);
    memset(&galaga_prompt, seed, sizeof galaga_prompt);
    memset(&galaga_front, seed, sizeof galaga_front);
    memset(&galaga_start, seed, sizeof galaga_start);
    galaga_start_latch = cpu.memory[0xa005] = seed;
    galaga_front.two_player = cpu.memory[0x99b3] = pair;
    cpu.sp = 0x6000u;
    if (operation == ANNOUNCE_STAGE) {
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = cpu.memory[0x9821] = input;
        display_run(0x060fu, 0x01bcu);
        /* The announcement leaves the $060f return address on the stack. */
        assert(z80_pop(&cpu) == 0x0612u);
        galaga_announce_stage(table);
    } else if (operation == FINISH_START) {
        header[5] = poll == 0u;
        galaga_start.delay = cpu.memory[0x92af] = poll;
        cpu.memory[0x9980] = input;
        z80_set_hl(&cpu, 0x92afu);
        display_run(0x0414u, header[5] ? 0x060fu : 0x0414u);
        assert(galaga_finish_start(table, input) == header[5]);
    } else {
        header[5] = poll != GALAGA_WAIT_START;
        galaga_front.mode = cpu.memory[0x9201] = poll;
        cpu.memory[0x9982] = input;
        display_run(0x03d8u, header[5] ? 0x0414u : 0x03d8u);
        assert(galaga_begin_game(table, input) == header[5]);
    }
    assert(cpu.sp == 0x6000u);
    header[6] = cpu.memory[0xa005];
    assert(galaga_start_latch == header[6]);
    for (i = 0u; i < FRONT_BYTES; ++i) front[i] = cpu.memory[locations[i]];
    read_prompt(&prompt);
    read_start(&start);
    assert(memcmp(&galaga_front, front, FRONT_BYTES) == 0);
    assert(memcmp(&galaga_prompt, &prompt, sizeof prompt) == 0);
    assert(memcmp(&galaga_start, &start, sizeof start) == 0);
    assert(memcmp(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video) == 0);
    assert(fwrite(header, 1, sizeof header, stdout) == sizeof header);
    assert(fwrite(front, 1, FRONT_BYTES, stdout) == FRONT_BYTES);
    assert(fwrite(&prompt, 1, sizeof prompt, stdout) == sizeof prompt);
    assert(fwrite(&start, 1, sizeof start, stdout) == sizeof start);
    assert(fwrite(cpu.memory + GALAGA_TILES, 1, sizeof galaga_video, stdout) == sizeof galaga_video);
}

static void test_start(const uint8_t *table)
{
    uint16_t input;
    uint8_t mode, pair;
    for (pair = 0u; pair < 2u; ++pair) {
        for (input = 0u; input < 256u; ++input) {
            for (mode = 0u; mode < 4u; ++mode)
                start_case(table, BEGIN_GAME, pair, (uint8_t)input, mode);
            start_case(table, FINISH_START, pair, (uint8_t)input, 0u);
            if (input != 0u) start_case(table, FINISH_START, pair, 0x5au, (uint8_t)input);
            start_case(table, ANNOUNCE_STAGE, pair, (uint8_t)input, 0u);
        }
    }
    fprintf(stderr, "ROM agreement for 2048 start polls, 1022 timer polls and 512 stage announcements\n");
}
