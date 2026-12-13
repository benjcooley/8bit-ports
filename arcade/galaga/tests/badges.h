/* Run until the actual wait at $121d or until the caller resumes.
 * Keep both flag banks live across the simulated vertical blanks. */
static void badge_case(uint8_t stage, uint8_t reserves, uint8_t immediate)
{
    uint8_t phase = (uint8_t)((stage + 1u) & 3u);
    uint8_t now = 255u - stage;
    uint8_t done;
    unsigned i, steps = 0;
    uint16_t end = immediate ? 0x05e9u : 0x01bfu;
    uint8_t header[4] = {stage, reserves, now, immediate};
    assert(fwrite(header, 1, 4, stdout) == 4);
    /* Exercise every tile value, including both ends of the protected
     * badge and reserve ranges. Make every adjacent cell different. */
    for (i = 0; i < sizeof galaga_video; ++i)
        cpu.memory[GALAGA_TILES + i] = galaga_video[i] = (uint8_t)(stage + i * 23u);
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = cpu.memory[0x9821] = stage;
    galaga_start.player_one[GALAGA_STAGE_PHASE] = cpu.memory[0x9825] = phase;
    galaga_front.reserves[0] = cpu.memory[0x9820] = reserves;
    galaga_front.requests[GALAGA_SOUND_BADGE] = cpu.memory[0x9ab5] = 0xa5u;
    cpu.memory[0x92a0] = now;
    cpu.sp = 0x6000u;
    cpu.pc = immediate ? 0x05e4u : 0x01b7u;
    done = galaga_begin_badges(now, immediate);
    for (;;) {
        /* One busy-loop iteration per frame is sufficient because this
         * loop's only observable read is the frame counter. */
        do {
            display_step();
            assert(++steps < 10000);
        } while (cpu.pc != 0x121du && cpu.pc != end);
        assert(done == (cpu.pc == end));
        assert(cpu.memory[0x9ab5] == galaga_front.requests[GALAGA_SOUND_BADGE]);
        assert(!memcmp(cpu.memory + GALAGA_TILES, galaga_video, sizeof galaga_video));
        putchar(done);
        putchar(cpu.memory[0x9ab5]);
        assert(fwrite(cpu.memory + GALAGA_TILES, 1, 64, stdout) == 64);
        assert(fwrite(cpu.memory + GALAGA_COLORS, 1, 64, stdout) == 64);
        if (done) break;
        cpu.memory[0x92a0] = ++now;
        done = galaga_step_badges(now);
    }
    assert(cpu.sp == 0x6000u);
}

static void test_badges(void)
{
    unsigned stage;
    for (stage = 0; stage < 256u; ++stage) {
        badge_case((uint8_t)stage, stage % 9u, 0u);
        badge_case((uint8_t)stage, (uint8_t)stage, 1u);
    }
    fprintf(stderr, "ROM agreement for all 256 stage badges in timed and immediate mode\n");
}
