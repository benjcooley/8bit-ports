/* Main $0310 and $3000..3344. Execute the score and name routines up to
 * their real wait loops, without running the audio CPU. Input and timers
 * arrive as they would after each interrupt. points.h seeds score tiles. */
static void initials_step(void)
{
    uint8_t opcode = cpu.memory[cpu.pc];
    uint8_t next = cpu.memory[cpu.pc + 1u];
    if (opcode == 0xedu && next == 0xb8u) { /* LDDR, one byte per step */
        z80_fetch(&cpu);
        z80_fetch(&cpu);
        cpu.memory[z80_de(&cpu)] = cpu.memory[z80_hl(&cpu)];
        z80_set_hl(&cpu, z80_hl(&cpu) - 1u);
        z80_set_de(&cpu, z80_de(&cpu) - 1u);
        z80_set_bc(&cpu, z80_bc(&cpu) - 1u);
        cpu.f &= Z80_S | Z80_Z | Z80_C;
        if (z80_bc(&cpu)) cpu.pc -= 2u;
        ++cpu.instructions;
    } else if (opcode == 0xcbu && (next == 0x66u || next == 0x44u)) {
        /* BIT 4,(HL) for fire and BIT 0,H for the last letter. */
        uint8_t bit = next == 0x66u ? cpu.memory[z80_hl(&cpu)] & 16u : cpu.h & 1u;
        z80_fetch(&cpu);
        z80_fetch(&cpu);
        z80_flags(&cpu, bit, (cpu.f & Z80_C) | Z80_H);
        ++cpu.instructions;
    } else display_step();
}

static void initials_call(uint16_t entry)
{
    cpu.sp = 0x6000u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = entry;
}

static uint8_t initials_poll(void)
{
    cpu.instructions = 0u;
    do {
        assert(cpu.instructions < 12000u);
        initials_step();
    } while (cpu.pc != 0xffffu && cpu.pc != 0x30aau &&
             cpu.pc != 0x30bfu && cpu.pc != 0x3179u);
    if (cpu.pc != 0xffffu) return 1u;
    assert(cpu.sp == 0x6000u);
    return 0u;
}

static void initials_compare(void)
{
    assert(!memcmp(cpu.memory + 0x8a20u, galaga_honors.scores, 30u));
    assert(!memcmp(cpu.memory + 0x8a3eu, galaga_honors.names, 15u));
    assert(!memcmp(cpu.memory + GALAGA_TILES, galaga_video, sizeof galaga_video));
    assert(cpu.memory[0x92a0] == galaga_clock.frame);
    assert(cpu.memory[0x92ae] == galaga_start.stage_delay);
    assert(cpu.memory[0x9aac] == galaga_front.requests[12]);
    assert(cpu.memory[0x9ab0] == galaga_front.requests[16]);
    assert(cpu.memory[0x8a02] == galaga_honors.direction);
    assert(cpu.memory[0x8a03] == galaga_honors.repeat);
}

static void test_initials(void)
{
    /* Build a live table. Insert at every rank, including an exact tie,
     * a seventh digit and a rolled-over six-digit field. */
    static const uint32_t scores[] = {
        0, 19990, 20000, 90000, 80000, 70000, 60000, 50000,
        50000, 60000, 65000, 75000, 85000, 100000, 1000020, 1999990
    };
    unsigned ticks = 0u, entries = 0u;
    for (unsigned player = 0; player < 2u; ++player) {
        memset(cpu.memory + 0x8a00u, 0, 0x50u);
        z80_run_until(&cpu, 0x0310u, 0x0333u);
        galaga_reset();
        cpu.memory[0x9840] = galaga_front.active_player = player;
        cpu.memory[0x9215] = player;
        cpu.memory[0x99b8] = galaga_front.last_credits = 0u;
        for (unsigned i = 0; i < sizeof scores / sizeof scores[0]; ++i) {
            memset(cpu.memory + GALAGA_TILES, 0x24, 0x400u);
            memset(cpu.memory + GALAGA_COLORS, 0, 0x400u);
            points_tiles(player ? 0x83e3u : 0x83f8u, scores[i]);
            memcpy(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video);
            cpu.memory[0x92a0] = galaga_clock.frame = 0u;
            cpu.memory[0x92ae] = galaga_start.stage_delay = 0u;
            cpu.memory[0x9aac] = galaga_front.requests[12] = 0u;
            cpu.memory[0x9ab0] = galaga_front.requests[16] = 0u;
            cpu.memory[0x99b5] = 0u;
            galaga_clock.timer_phase = 0u;
            initials_call(0x3000u);
            uint8_t active = initials_poll();
            assert(active == galaga_begin_initials());
            initials_compare();
            if (!active) continue;
            assert(galaga_honors.row + 1u == cpu.memory[0x8a11]);
            ++entries;
            for (unsigned frame = 1u; active; ++frame) {
                uint8_t controls = 0xffu;
                uint8_t credits = 0u;
                assert(frame <= 2000u);
                /* After 128 introductory ticks, sweep the entire alphabet
                 * in both directions. Vary coin, timeout and fire exits. */
                if (frame > 128u && frame < 590u) controls = player ? 0xf7u : 0xfdu;
                if (frame == 592u || frame == 608u || frame == 624u) controls = 0xefu;
                if (i == 3u) controls = 0xffu;
                if (i == 4u && frame == 598u) credits = 1u;
                if (i == 5u) credits = 0xa0u;
                cpu.memory[0x99b6] = cpu.memory[0x99b7] = 0xffu;
                cpu.memory[0x99b6u + player] = controls;
                cpu.memory[0x99b5] = credits;
                ++cpu.memory[0x92a0];
                if (!(cpu.memory[0x92a0] & 31u) && cpu.memory[0x92ae]) --cpu.memory[0x92ae];
                galaga_tick_timers();
                active = initials_poll();
                assert(active == galaga_enter_initials(controls, credits));
                initials_compare();
                ++ticks;
            }
            /* The next attract card must use the updated table. */
            initials_call(0x3214u);
            assert(!initials_poll());
            galaga_rankings();
            initials_compare();
        }
    }
    fprintf(stderr, "ROM agreement for 32 ranking decisions, %u entries and %u editor ticks\n",
            entries, ticks);
}
