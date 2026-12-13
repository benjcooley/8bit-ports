/* The contact scan starts after the second CPU has wrapped Y into IXH.
 * Run those bytes against both kinds of shot, all states and hit colors. */
static void hit_run(uint8_t slot)
{
    uint8_t saved_a = 0u, saved_f = 0u;
    uint8_t y = (cpu.memory[0x9301 + slot] >> 1) | (cpu.memory[0x9b01 + slot] << 7);
    cpu.ix = (uint16_t)(y << 8) | cpu.memory[0x9300 + slot];
    z80_set_hl(&cpu, 0x9301u + slot);
    cpu.pc = slot == GALAGA_FIGHTER ? 0x05eeu : 0x0749u;
    cpu.sp = 0x6000u;
    cpu.instructions = 0u;
    z80_push(&cpu, 0xffffu);
    while (cpu.pc != 0xffffu) {
        uint8_t op = cpu.memory[cpu.pc], next = cpu.memory[cpu.pc + 1u];
        uint8_t a = cpu.a;
        assert(cpu.instructions < 10000u);
        if (op == 0x08u) {
            cpu.a = saved_a; saved_a = a;
            a = cpu.f; cpu.f = saved_f; saved_f = a;
        } else if (op == 0x1fu) {
            cpu.a = (a >> 1) | ((cpu.f & Z80_C) << 7);
            cpu.f = (cpu.f & (Z80_Z | Z80_S)) | (a & 1u);
        } else if (op == 0xb6u) {
            cpu.a |= cpu.memory[z80_hl(&cpu)];
            z80_flags(&cpu, cpu.a, 0u);
        } else if (op == 0xb7u) {
            z80_flags(&cpu, a, 0u);
        } else if (op == 0xebu) {
            uint16_t old = z80_de(&cpu);
            z80_set_de(&cpu, z80_hl(&cpu));
            z80_set_hl(&cpu, old);
        } else if (op == 0xcbu && (next == 0xfdu || next == 0xbdu)) {
            cpu.l = next == 0xfdu ? cpu.l | 128u : cpu.l & 127u;
            z80_fetch(&cpu);
        } else if (op == 0xcbu && (next == 0x09u || next == 0x18u)) {
            uint8_t *r = next == 0x09u ? &cpu.c : &cpu.b;
            a = *r;
            *r = (a >> 1) | ((next == 0x09u ? a : cpu.f) << 7);
            z80_flags(&cpu, *r, a & 1u);
            z80_fetch(&cpu);
        } else if (op == 0xddu && (next == 0x6fu || next == 0x60u)) {
            if (next == 0x6fu) cpu.ix = (cpu.ix & 0xff00u) | a;
            else cpu.ix = (cpu.ix & 255u) | (cpu.b << 8);
            z80_fetch(&cpu);
        } else if (op == 0xcbu && next == 0x0au) {
            a = cpu.d;
            cpu.d = (a >> 1) | (a << 7);
            z80_flags(&cpu, cpu.d, a & 1u);
            z80_fetch(&cpu);
        } else if (op == 0xddu && (next == 0x94u || next == 0x95u)) {
            z80_sub_a(&cpu, next == 0x94u ? cpu.ix >> 8 : cpu.ix & 255u, 0u);
            z80_fetch(&cpu);
        } else {
            z80_step(&cpu);
            continue;
        }
        z80_fetch(&cpu);
        ++cpu.instructions;
    }
    assert(cpu.sp == 0x6000u);
}

/* Transfer the input planes, then compare every byte, including unchanged
 * records and the bytes next to the request and score counters. */
static void hit_planes(int compare, int emit)
{
    struct area {
        unsigned at;
        uint8_t *field;
        unsigned length;
    } areas[] = {
        {0x8800, galaga_prompt.enabled, 128},
        {0x8b00, galaga_prompt.code_color, 128},
        {0x9300, galaga_prompt.position, 128},
        {0x9b00, galaga_prompt.attributes, 128},
        {0x9200, galaga_hits.pending, 96},
        {0x9288, &galaga_hits.airborne, 1},
        {0x901d, &galaga_hits.rescuing, 1},
        {0x928b, &galaga_hits.rescue_step, 1},
        {0x928d, &galaga_hits.rescue_spin, 1},
        {0x99b0, &galaga_hits.trio_left, 3},
        {0x9821, galaga_start.player_one, 31},
        {0x9841, galaga_start.player_one_tail, 31},
        {0x9290, galaga_start.score_events, 16},
        {0x92a8, &galaga_start.challenge_targets, 1},
        {0x9aa0, galaga_front.requests, 24},
        {0x92ad, &galaga_clock.capture_delay, 1},
        {0x9284, &galaga_grid.group_hundreds, 2}
    };
    unsigned i;
    for (i = 0; i < sizeof areas / sizeof areas[0]; ++i) {
        struct area r = areas[i];
        uint8_t *bytes = cpu.memory + r.at;
        if (compare) {
            for (unsigned j = 0; j < r.length; ++j)
                if (bytes[j] != r.field[j]) {
                    fprintf(stderr, "Field $%04x board %02x C %02x\n", r.at + j, bytes[j], r.field[j]);
                    abort();
                }
        }
        else memcpy(r.field, bytes, r.length);
        if (emit) assert(fwrite(bytes, 1, r.length, stdout) == r.length);
    }
    for (i = 0; i < 12; ++i) {
        uint8_t flags = cpu.memory[0x9113u + i * 20u];
        if (compare) assert(flags == galaga_flights[i].flags);
        else galaga_flights[i].flags = flags;
        if (emit) assert(putchar(flags) == flags);
    }
}

static void hit_trial(uint8_t slot, int emit)
{
    if (emit) assert(putchar(slot) == slot);
    hit_planes(0, emit);
    hit_run(slot);
    galaga_shot_contacts(slot);
    hit_planes(1, emit);
}

static void hit_place(uint8_t slot, uint8_t x, uint8_t y, uint8_t state, uint8_t color)
{
    cpu.memory[0x8800 + slot] = state;
    cpu.memory[0x8801 + slot] = (slot / 2u % 12u) * 20u;
    cpu.memory[0x8b01 + slot] = color;
    cpu.memory[0x9300 + slot] = x;
    cpu.memory[0x9301 + slot] = (y << 1) | (slot & 2u ? 0u : 1u);
    cpu.memory[0x9b01 + slot] = 0xa4u | (y >> 7);
}

static void hit_setup(uint8_t slot, uint8_t dual)
{
    memset(cpu.memory + 0x8800, 0x80, 128);
    memset(cpu.memory + 0x9200, 0, 96);
    memset(cpu.memory + 0x9100, 0x81, 240);
    memset(cpu.memory + 0x9aa0, 0x25, 24);
    memset(cpu.memory + 0x9290, 0xff, 16);
    z80_store_word(&cpu, 0x9844, 0xffffu);
    cpu.memory[0x901d] = 0u;
    cpu.memory[0x9827] = dual;
    cpu.memory[0x9828] = cpu.memory[0x982d] = 1u;
    cpu.memory[0x92a8] = 0u;
    cpu.memory[0x9288] = 0xffu;
    cpu.memory[0x9284] = 20u;
    cpu.memory[0x9285] = 0xbcu;
    cpu.memory[0x99b0] = 2u;
    cpu.memory[0x99b1] = 10u;
    cpu.memory[0x99b2] = 0xb8u;
    hit_place(slot, 3u, 128u, 6u, 0u);
}

static void test_hits(const uint8_t *sub)
{
    unsigned dual, dx, dy, i, color;
    memcpy(cpu.memory, sub, 4096);
    memset(cpu.executable, 1, 4096);
    for (dual = 0; dual < 2; ++dual) {
        uint8_t slot = dual ? 102u : 100u;
        for (dx = 0; dx < 256; ++dx) {
            for (dy = 0; dy < 256; ++dy) {
                hit_setup(slot, dual);
                hit_place(94, 3u + dx, 128u + dy, 1u, 2u);
                /* Linked runs get both full axes and the window boundaries. */
                hit_trial(slot, !dx || !dy || ((uint8_t)(dx + 7) < 28 && (uint8_t)(dy + 4) < 8));
            }
        }
    }
    for (i = 0; i < 256; ++i) {
        hit_setup(100u, 0u);
        hit_place(8, 3u, 128u, i, 3u);
        hit_place(10, 3u, 128u, 2u, 2u);
        cpu.memory[0x920a] = i;
        hit_trial(100u, 1);
    }
    for (color = 0; color < 16; ++color) {
        for (i = 0; i < 48; ++i) {
            uint8_t enemy = i * 2u;
            hit_setup(102u, 1u);
            hit_place(enemy, 22u, 130u, 7u, color);
            cpu.memory[0x9830 + (enemy & 7u)] = i;
            cpu.memory[0x9831 + (enemy & 7u)] = 0xb5u;
            cpu.memory[0x9828] = enemy;
            cpu.memory[0x982b] = 1u;
            cpu.memory[0x99b0] = 1u;
            hit_trial(102u, 1);
        }
    }
    for (i = 0; i < 32; ++i) {
        hit_setup(100u, 0u);
        cpu.memory[0x901d] = i & 1u;
        cpu.memory[0x92a8] = (i >> 1) & 3u;
        cpu.memory[0x928b] = cpu.memory[0x928d] = 3u;
        hit_place(2, 200u, 100u, 9u, 7u);
        hit_place(4, 3u, 128u, 1u, 0u);
        hit_place(42, 3u, 128u, 7u, 1u);
        hit_place(58, 3u, 128u, 7u, 2u);
        hit_place(60, 3u, 128u, 7u, i & 8u ? 11u : 3u);
        hit_place(62, 3u, 128u, 7u, 3u);
        hit_place(94, 3u, 128u, 2u, 2u);
        if (i & 16u) cpu.memory[0x982d] = 42u;
        hit_trial(100u, 1);
    }
    fprintf(stderr, "ROM agreement for 131072 shot offsets and 1056 enemy state, color and overlap cases\n");
}

/* Sub $05ee, single and paired fighters. Hold the ship at its upright spawn and
 * sweep the entire byte X by half-resolution Y domain for both a
 * projectile and a diving butterfly. Preserve the previous sprite copy
 * used to recenter the blast. The IRQ writes to odd control bytes in
 * the same page as the even hit flags. Compare these separately. */
static void fighter_trial(uint8_t slot, uint8_t x, uint8_t y, uint8_t entering, uint8_t dual)
{
    hit_setup(98u, dual);
    memset(cpu.memory + 0x9260, 0, 24);
    cpu.memory[0x9008] = galaga_swarm.entry = entering;
    cpu.memory[0x9014] = cpu.memory[0x9015] = 1u;
    cpu.memory[0x99b9] = 1u;
    cpu.memory[0x9201] = 3u;
    cpu.memory[0x9ab9] = 0u;
    cpu.memory[0x93e2] = 122u;
    cpu.memory[0x9b60] = cpu.memory[0x9b62] = 0u;
    hit_place(98u, 122u, 148u, 0x80u, 9u);
    cpu.memory[0x9363] = 41u;
    cpu.memory[0x9b63] = 1u;
    if (dual) {
        cpu.memory[0x982b] = 1u;
        cpu.memory[0x93e0] = 137u;
        hit_place(96u, 137u, 148u, 0x80u, 9u);
        cpu.memory[0x9361] = 41u;
        cpu.memory[0x9b61] = 1u;
    }
    hit_place(slot, x, y, slot < 96u ? 9u : 6u, slot < 96u ? 2u : 11u);
    hit_planes(0, 0);
    galaga_pilot.loss = 0u;
    galaga_start.credit_flag = 1u;
    hit_run(98u);
    galaga_fighter_contacts();
    assert(galaga_pilot.loss == cpu.memory[0x9213]);
    assert(galaga_start.credit_flag == cpu.memory[0x99b9]);
    assert(cpu.memory[0x9ab9] == 2u * (galaga_pilot.loss || (dual && !galaga_start.player_one[GALAGA_DUAL])));
    for (unsigned i = 1; i < 96; i += 2)
        galaga_hits.pending[i] = cpu.memory[0x9200 + i];
    hit_planes(1, 0);
}

static void test_fighter_contacts(void)
{
    for (unsigned x = 0; x < 256; ++x)
        for (unsigned y = 0; y < 256; ++y) {
            fighter_trial(64u, x, y, 0u, 0u);
            fighter_trial(104u, x, y, 1u, 0u);
            fighter_trial(64u, x, y, 0u, 1u);
            fighter_trial(104u, x, y, 1u, 1u);
        }
    for (unsigned slot = 0; slot < 96; slot += 2)
        fighter_trial(slot, 122u, 148u, 1u, 0u);
    fprintf(stderr, "Fighter contact agreement for 262144 single/dual positions and 48 entry slots\n");
}
