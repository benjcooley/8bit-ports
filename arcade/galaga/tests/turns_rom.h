/* Reuse the main CPU runner. These extra instructions are specific to
 * the results screen's fixed-point formatter and the player-bank swap. */
static void turn_step(void)
{
    uint8_t op = cpu.memory[cpu.pc], next = cpu.memory[cpu.pc + 1u];
    if (op == 0xe3u) { /* EX (SP),HL */
        uint16_t value = z80_pop(&cpu);
        z80_push(&cpu, z80_hl(&cpu));
        z80_set_hl(&cpu, value);
    } else if (op == 0xb1u || op == 0xb3u) { /* OR C / OR E */
        cpu.a |= op == 0xb1u ? cpu.c : cpu.e;
        z80_flags(&cpu, cpu.a, 0u);
    } else if (op == 0xedu && next == 0x6fu) { /* RLD */
        uint8_t *digits = &cpu.memory[z80_hl(&cpu)];
        uint8_t incoming = *digits >> 4;
        *digits = (uint8_t)((*digits << 4) | (cpu.a & 15u));
        cpu.a = (cpu.a & 0xf0u) | incoming;
        z80_flags(&cpu, cpu.a, cpu.f & Z80_C);
        ++cpu.pc;
    } else if (op == 0xcbu && next == 0xc1u) { /* SET 0,C */
        cpu.c |= 1u;
        ++cpu.pc;
    } else if (op == 0xcbu && (next == 0x40u || next == 0x41u ||
                              next == 0x7au || next == 0x7cu)) {
        uint8_t value = *z80_reg(&cpu, next & 7u);
        z80_flags(&cpu, value & (next < 0x78u ? 1u : 128u), (cpu.f & Z80_C) | Z80_H);
        ++cpu.pc;
    } else {
        if (op == 0xcbu && (next == 0x3fu || next == 0x23u || next == 0x12u)) z80_step(&cpu);
        else display_step();
        return;
    }
    ++cpu.pc;
    ++cpu.instructions;
}

static void turn_run(uint16_t entry, uint16_t stop)
{
    cpu.pc = entry;
    cpu.sp = 0x6000u;
    cpu.instructions = 0;
    if (stop == 0xffffu) z80_push(&cpu, stop);
    while (cpu.pc != stop) {
        assert(cpu.instructions < 16000u);
        turn_step();
    }
    assert(cpu.sp == 0x6000u);
}

static void test_player_exchange(void)
{
    /* All 256 packed values and multiple live, absent and transitional
     * states in every slot, with different byte patterns in both banks. */
    for (unsigned n = 0; n < 1024; ++n) {
        for (unsigned i = 0; i < 128; ++i) {
            cpu.memory[0x9820 + i] = n + 43*i;
            cpu.memory[0x8b00 + i] = galaga_prompt.code_color[i] = n * 37 + i;
            cpu.memory[0x9300 + i] = galaga_prompt.position[i] = n * 13 + i;
            cpu.memory[0x8800 + i] = galaga_prompt.enabled[i] = (i / 2 + n / 256) & 3u;
        }
        for (unsigned i = 0; i < 48; ++i) cpu.memory[0x98b0 + i] = n + 3*i;
        galaga_front.active_player = cpu.memory[0x9840];
        galaga_front.reserves[0] = cpu.memory[0x9820];
        galaga_front.reserves[1] = cpu.memory[0x9860];
        read_start(&galaga_start);
        turn_run(0x110cu, 0x1169u);
        galaga_exchange_players();
        galaga_start_t expected;
        read_start(&expected);
        assert(memcmp(&expected, &galaga_start, sizeof expected) == 0);
        assert(galaga_front.active_player == cpu.memory[0x9840]);
        assert(galaga_front.reserves[0] == cpu.memory[0x9820]);
        assert(galaga_front.reserves[1] == cpu.memory[0x9860]);
        assert(!memcmp(galaga_prompt.enabled, cpu.memory + 0x8800, 128));
        assert(!memcmp(galaga_prompt.code_color, cpu.memory + 0x8b00, 128));
        assert(!memcmp(galaga_prompt.position, cpu.memory + 0x9300, 128));
    }
    fprintf(stderr, "ROM agreement for 1,024 player exchanges including all 256 packed states per slot\n");
}

static void test_statistics(const uint8_t *table)
{
    /* Every byte shot count with 0..100 percent accuracy, followed by
     * word totals including multiple hits per shot and decimal carries. */
    unsigned cases = 0;
    for (unsigned shots = 0; shots <= 65535; ++shots) {
        unsigned limit = shots < 256 ? shots : 0;
        for (unsigned i = 0; i <= limit; ++i) {
            unsigned hits = shots < 256 ? i : (shots * 37u) % (shots * 2u + 1u) & 65535u;
            prepare((uint8_t)shots);
            z80_store_word(&cpu, 0x9844, hits);
            z80_store_word(&cpu, 0x9846, shots);
            memcpy(galaga_start.player_one_tail, cpu.memory + 0x9841, 31);
            turn_run(0x0514u, 0x0540u);
            galaga_statistics(table);
            if (memcmp(galaga_video, cpu.memory + GALAGA_TILES, sizeof galaga_video)) {
                fprintf(stderr, "Results mismatch for %u hits and %u shots\n", hits, shots);
                abort();
            }
            assert(galaga_start.stage_delay == cpu.memory[0x92ae]);
            ++cases;
        }
    }
    fprintf(stderr, "ROM agreement for %u end-of-game totals, ratios and captions\n", cases);
}
