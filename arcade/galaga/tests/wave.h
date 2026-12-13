/* Execute the original wave builder, substituting the same controlled
 * draws at $1000 for the two refresh-register reads. The supplied Z80
 * routines still divide, resolve collisions and interleave each group. */
static void wave_call(void)
{
    uint8_t draw = cpu.memory[0x9821] ^ cpu.memory[0x92a0];
    cpu.pc = 0x25a2u;
    cpu.sp = 0x6000u;
    cpu.instructions = 0u;
    z80_push(&cpu, 0xffffu);
    while (cpu.pc != 0xffffu) {
        uint8_t op = cpu.memory[cpu.pc];
        uint8_t sub = cpu.memory[cpu.pc + 1u];
        assert(cpu.instructions < 16000u);
        if (cpu.pc == 0x1000u) {
            draw = (uint8_t)(5u * draw + 1u);
            cpu.a = draw >> 3;
            cpu.pc = z80_pop(&cpu);
        } else if (op == 0xcbu && sub == 0x01u) { /* RLC C */
            cpu.c = (cpu.c << 1) | (cpu.c >> 7);
            z80_flags(&cpu, cpu.c, cpu.c & 1u);
            cpu.pc += 2u;
        } else if (op == 0xcbu && sub == 0xdfu) { /* SET 3,A */
            cpu.a |= 8u;
            cpu.pc += 2u;
        } else if (op == 0xcbu && sub == 0x40u) { /* BIT 0,B */
            z80_flags(&cpu, cpu.b & 1u, (cpu.f & Z80_C) | Z80_H);
            cpu.pc += 2u;
        } else if (op == 0xcbu && (sub == 0xddu || sub == 0x9du)) {
            if (sub == 0xddu) cpu.l |= 8u; /* SET 3,L */
            else cpu.l &= 0xf7u;             /* RES 3,L */
            cpu.pc += 2u;
        } else if (op == 0xa0u) {           /* AND B */
            cpu.a &= cpu.b;
            z80_flags(&cpu, cpu.a, Z80_H);
            ++cpu.pc;
        } else {
            if (op == 0x8fu || op == 0xf6u) display_step();
            else z80_step(&cpu);
            continue;
        }
        ++cpu.instructions;
    }
    assert(cpu.sp == 0x6000u);
}

static void test_wave(void)
{
    unsigned stage, flags, cases = 0u;
    for (stage = 1u; stage < 256u; ++stage) {
        for (flags = 0u; flags < 4u; ++flags) {
            uint8_t seed = (uint8_t)(stage * 37u + flags * 61u);
            uint8_t header[] = {(uint8_t)stage, flags & 1u, flags >> 1, seed, 0u};
            memset(&galaga_wave, seed, sizeof galaga_wave);
            memset(cpu.memory + 0x8920u, seed, 128u);
            memset(cpu.memory + 0x9100u, seed, 16u);
            cpu.memory[0x9984] = 0u;
            cpu.memory[0x92a0] = galaga_clock.frame = seed;
            cpu.memory[0x9821] = galaga_start.player_one[GALAGA_STAGE_NUMBER] = header[0];
            cpu.memory[0x9825] = galaga_start.player_one[GALAGA_STAGE_PHASE] = (stage + 1u) & 3u;
            cpu.memory[0x9827] = galaga_start.player_one[6] = header[1];
            cpu.memory[0x982b] = galaga_start.player_one[10] = header[2];
            cpu.memory[0x8b04] = galaga_prompt.code_color[4] = seed;
            unsigned row = stage;
            while (row >= 27) row -= 4;
            uint8_t speed = cpu.memory[0x2cefu + 5u * (row - 1u) + 4u];
            assert(galaga_fast_entry() == (speed >> 4));
            assert(galaga_fast_dive() == (speed & 15u));
            wave_call();
            galaga_first_wave();
            assert(memcmp(cpu.memory + 0x8920, galaga_wave.stream, 128) == 0);
            assert(cpu.memory[0x92e2] == galaga_wave.interval);
            assert(cpu.memory[0x92e3] == galaga_wave.bomb_mask);
            header[4] = cpu.memory[0x8b04];
            assert(header[4] == galaga_prompt.code_color[4]);
            assert(fwrite(header, 1, 5, stdout) == 5);
            assert(fwrite(cpu.memory + 0x8920, 1, 128, stdout) == 128);
            assert(fwrite(cpu.memory + 0x92e2, 1, 2, stdout) == 2);
            ++cases;
        }
    }
    assert(cases == 1020u);
    fprintf(stderr, "ROM agreement for %u wave streams with controlled draws\n", cases);
}
