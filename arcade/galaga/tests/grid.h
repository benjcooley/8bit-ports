/* The main program uses the separate halves of IX as byte registers.
 * Execute those instructions here alongside the shared Z80 test runner. */
static void grid_call(uint16_t entry)
{
    cpu.pc = entry;
    cpu.sp = 0x6000u;
    cpu.instructions = 0u;
    z80_push(&cpu, 0xffffu);
    while (cpu.pc != 0xffffu) {
        uint8_t op = cpu.memory[cpu.pc];
        uint8_t old = cpu.a;
        assert(cpu.instructions < 1500u);
        if (op == 0xddu) {
            uint8_t low = (uint8_t)cpu.ix, high = (uint8_t)(cpu.ix >> 8);
            z80_fetch(&cpu);
            op = z80_fetch(&cpu);
            switch (op) {
            case 0x2du: z80_increment(&cpu, &low, 1u); break;
            case 0x2eu: low = z80_fetch(&cpu); break;
            case 0x26u: high = z80_fetch(&cpu); break;
            case 0x62u: high = cpu.d; break;
            case 0x63u: high = cpu.e; break;
            case 0x6fu: low = cpu.a; break;
            case 0x7cu: cpu.a = high; break;
            case 0x85u: z80_add_a(&cpu, low); break;
            default: z80_bad(&cpu, cpu.pc - 2u, op);
            }
            cpu.ix = (uint16_t)((uint16_t)high << 8 | low);
        } else if (op == 0x1fu || op == 0x17u) { /* RRA, RLA */
            uint8_t carry = cpu.f & Z80_C;
            z80_fetch(&cpu);
            cpu.a = op == 0x1fu ? (uint8_t)((old >> 1) | (carry << 7))
                               : (uint8_t)((old << 1) | carry);
            cpu.f = (cpu.f & (Z80_Z | Z80_S)) | (op == 0x1fu ? old & 1u : old >> 7);
        } else if (op == 0x2fu) { /* CPL */
            z80_fetch(&cpu);
            cpu.a = (uint8_t)~cpu.a;
            cpu.f |= Z80_H | Z80_N;
        } else if (op == 0xcbu && cpu.memory[cpu.pc + 1u] == 0x01u) { /* RLC C */
            z80_fetch(&cpu);
            z80_fetch(&cpu);
            old = cpu.c;
            cpu.c = (uint8_t)((old << 1) | (old >> 7));
            z80_flags(&cpu, cpu.c, old >> 7);
        } else if (op == 0xcbu && cpu.memory[cpu.pc + 1u] == 0x41u) { /* BIT 0,C */
            z80_fetch(&cpu);
            z80_fetch(&cpu);
            z80_flags(&cpu, cpu.c & 1u, (cpu.f & Z80_C) | Z80_H);
        } else {
            z80_step(&cpu);
            continue;
        }
        ++cpu.instructions;
    }
    assert(cpu.sp == 0x6000u);
}

static void test_grid(void)
{
    unsigned i;
    for (i = 0; i < 65536u; ++i) {
        uint8_t flipped = (uint8_t)(i >> 8), offset = (uint8_t)i;
        uint8_t seed = flipped ^ offset;
        memset(cpu.memory + 0x9900, seed, 32);
        memset(cpu.memory + 0x9800, seed, 32);
        memset(&galaga_grid, seed, sizeof galaga_grid);
        cpu.memory[0x9215] = flipped;
        cpu.memory[0x920f] = seed;
        cpu.a = offset;
        grid_call(0x12d5u);
        galaga_formation(flipped, offset);
        assert(memcmp(cpu.memory + 0x9900, galaga_grid.motion, 32) == 0);
        assert(memcmp(cpu.memory + 0x9800, galaga_grid.position, 32) == 0);
        assert(cpu.memory[0x920f] == galaga_grid.direction);
        assert(galaga_grid.group_hundreds == seed && galaga_grid.group_image == seed);
        assert(fwrite(cpu.memory + 0x9900, 1, 32, stdout) == 32);
        assert(fwrite(cpu.memory + 0x9800, 1, 32, stdout) == 32);
        assert(fwrite(cpu.memory + 0x920f, 1, 1, stdout) == 1);
    }
    for (i = 0; i < 65536u; ++i) {
        uint8_t stage = (uint8_t)i, phase = (uint8_t)(i >> 8);
        uint8_t seed = phase ^ stage;
        memset(cpu.memory + 0x8b00, seed, 128);
        memset(galaga_prompt.code_color, seed, 128);
        cpu.memory[0x9821] = galaga_start.player_one[GALAGA_STAGE_NUMBER] = stage;
        cpu.memory[0x9825] = galaga_start.player_one[GALAGA_STAGE_PHASE] = phase;
        cpu.memory[0x9284] = galaga_grid.group_hundreds = seed;
        cpu.memory[0x9285] = galaga_grid.group_image = seed;
        galaga_start.player_one[1] = galaga_start.player_one[2] = 0xffu;
        z80_store_word(&cpu, 0x9822u, 0xffffu);
        grid_call(0x2896u);
        galaga_seed_enemies();
        assert(z80_word(&cpu, 0x9822u) == 0x8920u);
        assert(!galaga_start.player_one[1] && !galaga_start.player_one[2]);
        assert(memcmp(cpu.memory + 0x8b00, galaga_prompt.code_color, 128) == 0);
        assert(cpu.memory[0x9284] == galaga_grid.group_hundreds);
        assert(cpu.memory[0x9285] == galaga_grid.group_image);
        assert(fwrite(cpu.memory + 0x8b00, 1, 128, stdout) == 128);
        assert(fwrite(cpu.memory + 0x9284, 1, 2, stdout) == 2);
    }
    fprintf(stderr, "ROM agreement for 65536 formation and 65536 enemy image cases\n");
}
