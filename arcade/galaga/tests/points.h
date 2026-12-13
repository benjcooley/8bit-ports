/* Score oracle, main CPU $0728. Extend only the two IXL transfers used
 * by the score loop and reuse the display stepper for reserve drawing. */
static void points_run(void)
{
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = 0x0728u;
    cpu.instructions = 0u;
    while (cpu.pc != 0xffffu) {
        assert(cpu.instructions < 20000u);
        if (cpu.memory[cpu.pc] != 0xddu) {
            display_step();
            continue;
        }
        z80_fetch(&cpu);
        uint8_t opcode = z80_fetch(&cpu);
        if (opcode == 0x6fu) cpu.ix = (cpu.ix & 0xff00u) | cpu.a;
        else if (opcode == 0x7du) cpu.a = (uint8_t)cpu.ix;
        else z80_bad(&cpu, cpu.pc - 2u, opcode);
        ++cpu.instructions;
    }
    assert(cpu.sp == 0x6000u);
}

static void points_tiles(uint16_t cell, uint32_t score)
{
    uint8_t digits = 0;
    do {
        cpu.memory[cell++] = (uint8_t)(score % 10u);
        score /= 10u;
        ++digits;
    } while (score || digits < 2u);
}

static void points_snapshot(void)
{
    fwrite(cpu.memory + 0x8000u, 1u, 64u, stdout);
    fwrite(cpu.memory + 0x83e0u, 1u, 32u, stdout);
    fwrite(cpu.memory + 0x9290u, 1u, 16u, stdout);
    putchar(cpu.memory[0x983e]);
    putchar(cpu.memory[0x9820]);
    putchar(cpu.memory[0x9aaa]);
    putchar(cpu.memory[0x99eb]);
    putchar(cpu.memory[0x99ea]);
}

static void test_points(void)
{
    /* Exercise every event, both banks, decimal carries, the seventh
     * digit, two award settings and rollover of the packed audit. */
    static const uint32_t seed[16] = {
        0, 50, 90, 920, 9950, 19900, 19950, 19990,
        20000, 20010, 30500, 69950, 70000, 99990, 139950, 999990
    };
    for (unsigned n = 0; n < 4096u; ++n) {
        uint8_t player = n & 1u;
        uint8_t event = (n >> 1) & 15u;
        uint8_t count = (n >> 5) & 3u;
        uint8_t index = (n >> 7) & 15u;
        uint8_t repeat = n & 2048u ? 0x87u : 7u;
        memset(cpu.memory + GALAGA_TILES, 0x24, sizeof galaga_video);
        memset(cpu.memory + 0x9290u, 0, 16u);
        for (unsigned i = 0; i < 64u; ++i)
            cpu.memory[0x8000u + i] = (uint8_t)(n + 13u * i);
        points_tiles(0x83edu, 20000u);
        points_tiles(player ? 0x83e3u : 0x83f8u, seed[index]);
        memcpy(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video);
        if (count == 3u) cpu.memory[0x929fu] = 10u;
        cpu.memory[0x9290u + event] += count;
        memcpy(galaga_start.score_events, cpu.memory + 0x9290u, 16u);
        cpu.memory[0x9840] = galaga_front.active_player = player;
        cpu.memory[0x9981] = repeat;
        cpu.memory[0x983e] = galaga_start.player_one[GALAGA_FIRST_BONUS] =
            index <= 9u ? 2u : index <= 13u ? 7u : 14u;
        cpu.memory[0x9820] = galaga_front.reserves[0] = event;
        cpu.memory[0x9aaa] = galaga_front.requests[10] = 0xa5u;
        cpu.memory[0x99eb] = event & 1u ? 0x99u : 0x08u;
        cpu.memory[0x99ea] = event & 2u ? 0x99u : 0x19u;
        galaga_bonus_audit = cpu.memory[0x99eb] | ((uint16_t)cpu.memory[0x99ea] << 8);
        putchar(player);
        putchar(repeat);
        points_snapshot();
        points_run();
        galaga_collect_points(repeat);
        assert(!memcmp(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video));
        assert(!memcmp(galaga_start.score_events, cpu.memory + 0x9290u, 16u));
        assert(galaga_start.player_one[GALAGA_FIRST_BONUS] == cpu.memory[0x983e]);
        assert(galaga_front.reserves[0] == cpu.memory[0x9820]);
        assert(galaga_front.requests[10] == cpu.memory[0x9aaa]);
        assert((uint8_t)galaga_bonus_audit == cpu.memory[0x99eb]);
        assert((galaga_bonus_audit >> 8) == cpu.memory[0x99ea]);
        points_snapshot();
    }
    fprintf(stderr, "ROM agreement for 4096 score and bonus cases\n");
}
