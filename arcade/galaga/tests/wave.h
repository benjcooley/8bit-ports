/* Check the deterministic wave builder. Stepping into the random draw
 * would require an externally timed refresh register, so reject it here. */
static void wave_call(void)
{
    cpu.pc = 0x25a2u;
    cpu.sp = 0x6000u;
    cpu.instructions = 0u;
    z80_push(&cpu, 0xffffu);
    while (cpu.pc != 0xffffu) {
        uint8_t op = cpu.memory[cpu.pc];
        assert(cpu.instructions < 5000u && cpu.pc != 0x1000u);
        if (op == 0xcbu && (cpu.memory[cpu.pc + 1u] == 0xddu ||
                            cpu.memory[cpu.pc + 1u] == 0x9du)) {
            z80_fetch(&cpu);
            if (z80_fetch(&cpu) == 0xddu) cpu.l |= 8u; /* SET 3,L */
            else cpu.l &= 0xf7u;                       /* RES 3,L */
            ++cpu.instructions;
        } else if (op == 0xa0u) {                      /* AND B */
            z80_fetch(&cpu);
            cpu.a &= cpu.b;
            z80_flags(&cpu, cpu.a, Z80_H);
            ++cpu.instructions;
        } else z80_step(&cpu);
    }
    assert(cpu.sp == 0x6000u);
}

static void test_wave(void)
{
    unsigned stage, flags, cases = 0u;
    for (stage = 1u; stage < 256u; ++stage) {
        if ((stage & 3u) != 3u && stage != 1u && stage != 2u &&
            stage != 6u && stage != 14u) continue;
        for (flags = 0u; flags < 4u; ++flags) {
            uint8_t seed = (uint8_t)(stage ^ flags ^ 0xb5u);
            uint8_t header[] = {(uint8_t)stage, flags & 1u, flags >> 1, seed, 0u};
            memset(&galaga_wave, seed, sizeof galaga_wave);
            memset(cpu.memory + 0x8920u, seed, 128u);
            memset(cpu.memory + 0x9100u, seed, 16u);
            cpu.memory[0x9984] = 0u;
            cpu.memory[0x9821] = galaga_start.player_one[GALAGA_STAGE_NUMBER] = header[0];
            cpu.memory[0x9825] = galaga_start.player_one[GALAGA_STAGE_PHASE] = (stage + 1u) & 3u;
            cpu.memory[0x9827] = galaga_start.player_one[6] = header[1];
            cpu.memory[0x982b] = galaga_start.player_one[10] = header[2];
            cpu.memory[0x8b04] = galaga_prompt.code_color[4] = seed;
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
    assert(cases == 272u);
    fprintf(stderr, "ROM agreement for %u deterministic wave streams\n", cases);
}
