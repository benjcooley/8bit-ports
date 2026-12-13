/* Compare the original Z80 program with the corresponding native C calls.
 * The launcher verifies all four program banks before piping them to stdin.
 */
#include <assert.h>
#include "../dkong_arcade.c"
#include "../preview/timing.h"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static uint8_t in0, in1, in2, dip;
static uint8_t step_output, reward_output, tune_output, tune_reset;
static unsigned frames, comparisons, score_calls;
static FILE *trace;
static int record;

/* The CB shift/bit group operates on a register, (HL), or the byte at
 * (IX/IY+d). This ROM uses only documented, memory-only indexed forms. */
static void cb_step(uint8_t op, uint8_t *operand)
{
    uint8_t value = *operand;
    uint8_t mask = (uint8_t)(1u << ((op >> 3) & 7u));
    switch (op >> 6) {
    case 1: /* BIT */
        cpu.f = (uint8_t)((cpu.f & Z80_C) | Z80_H | (value & mask & Z80_S) |
                          ((value & mask) == 0u ? Z80_Z : 0u));
        return;
    case 2: *operand &= (uint8_t)~mask; return; /* RES */
    case 3: *operand |= mask; return;           /* SET */
    }
    switch (op >> 3) {
    case 0: *operand = (uint8_t)((value << 1) | (value >> 7)); break; /* RLC */
    case 2: *operand = (uint8_t)((value << 1) | (cpu.f & Z80_C)); break; /* RL */
    case 3: *operand = (uint8_t)((value >> 1) | ((cpu.f & Z80_C) << 7)); break; /* RR */
    case 4: *operand = (uint8_t)(value << 1); break; /* SLA */
    case 7: *operand = (uint8_t)(value >> 1); break; /* SRL */
    default: z80_bad(&cpu, cpu.pc, op); return;
    }
    z80_flags(&cpu, *operand, (uint8_t)((op & 8u) ? (value & 1u) : (value >> 7)));
}

/* The low byte of a 24-bit score comparison supplies the first borrow.
 * SBC A,(HL) and the indexed forms use the same carry calculation. */
static void sbc_byte(uint8_t operand)
{
    uint8_t old = cpu.a;
    uint16_t rhs = (uint16_t)operand + (cpu.f & Z80_C);
    cpu.a = (uint8_t)(old - rhs);
    z80_flags(&cpu, cpu.a, (uint8_t)(Z80_N | (old < rhs ? Z80_C : 0u) |
                                     ((old ^ operand ^ cpu.a) & Z80_H)));
}

/* Additional documented instructions used by this ROM. Retain the shared
 * runner's fail-closed handling for any other unsupported instruction. */
static void step(void)
{
    uint8_t op = cpu.memory[cpu.pc];
    uint8_t second = cpu.memory[(uint16_t)(cpu.pc + 1u)];
    uint8_t carry;
    assert(cpu.executable[cpu.pc]);
    switch (op) {
    case 0x17: /* RLA */
        carry = (uint8_t)(cpu.a >> 7);
        cpu.a = (uint8_t)((cpu.a << 1) | (cpu.f & Z80_C));
        cpu.f = (uint8_t)((cpu.f & (Z80_S | Z80_Z)) | carry);
        break;
    case 0x1e: /* LD E,n */
        cpu.e = second;
        ++cpu.pc;
        break;
    case 0x1f: /* RRA */
        carry = (uint8_t)(cpu.a & 1u);
        cpu.a = (uint8_t)((cpu.a >> 1) | ((cpu.f & Z80_C) << 7));
        cpu.f = (uint8_t)((cpu.f & (Z80_S | Z80_Z)) | carry);
        break;
    case 0x2f: /* CPL */
        cpu.a = (uint8_t)~cpu.a;
        cpu.f |= Z80_N | Z80_H;
        break;
    case 0x31: /* LD SP,nn */
        cpu.sp = z80_word(&cpu, (uint16_t)(cpu.pc + 1u));
        cpu.pc += 2u;
        break;
    case 0x33: ++cpu.sp; break;
    case 0x9e: sbc_byte(cpu.memory[z80_hl(&cpu)]); break; /* SBC A,(HL) */
    case 0xa0: case 0xa4: case 0xa6: /* AND B/H/(HL) */
        cpu.a &= *z80_reg(&cpu, op);
        z80_flags(&cpu, cpu.a, Z80_H);
        break;
    case 0xb0: case 0xb1: case 0xb6: /* OR B/C/(HL) */
        cpu.a |= *z80_reg(&cpu, op);
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xae: /* XOR (HL) */
        cpu.a ^= cpu.memory[z80_hl(&cpu)];
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xd9: { /* EXX saves the barrel loop registers while stepping a barrel. */
        static uint16_t alt_bc, alt_de, alt_hl;
        uint16_t bc = z80_bc(&cpu), de = z80_de(&cpu), hl = z80_hl(&cpu);
        z80_set_bc(&cpu, alt_bc);
        z80_set_de(&cpu, alt_de);
        z80_set_hl(&cpu, alt_hl);
        alt_bc = bc;
        alt_de = de;
        alt_hl = hl;
        break;
    }
    case 0xf2: /* JP P,nn */
        cpu.pc = (cpu.f & Z80_S) == 0u ? z80_word(&cpu, (uint16_t)(cpu.pc + 1u))
                                      : (uint16_t)(cpu.pc + 3u);
        return;
    case 0xf6: /* OR n */
        cpu.a |= second;
        z80_flags(&cpu, cpu.a, 0u);
        ++cpu.pc;
        break;
    case 0xed:
        if (second == 0x44u) { /* NEG */
            uint8_t old = cpu.a;
            cpu.a = 0u;
            z80_sub_a(&cpu, old, 0u);
            ++cpu.pc;
            break;
        }
        if (second == 0xb1u) { /* CPIR, one comparison per step, preserves C */
            carry = cpu.f & Z80_C;
            z80_sub_a(&cpu, cpu.memory[z80_hl(&cpu)], 1u);
            cpu.f = (uint8_t)((cpu.f & ~Z80_C) | carry);
            z80_set_hl(&cpu, (uint16_t)(z80_hl(&cpu) + 1u));
            z80_set_bc(&cpu, (uint16_t)(z80_bc(&cpu) - 1u));
            if (z80_bc(&cpu) != 0u && (cpu.f & Z80_Z) == 0u) return;
            ++cpu.pc;
            break;
        }
        if (second == 0x4au) { /* ADC HL,BC */
            uint16_t lhs = z80_hl(&cpu), rhs = z80_bc(&cpu);
            uint32_t sum = (uint32_t)lhs + rhs + (cpu.f & Z80_C);
            z80_set_hl(&cpu, (uint16_t)sum);
            cpu.f = (uint8_t)((cpu.h & Z80_S) | ((uint16_t)sum == 0u ? Z80_Z : 0u) |
                              (sum > 65535u ? Z80_C : 0u) |
                              (((lhs ^ rhs ^ sum) & 0x1000u) ? Z80_H : 0u));
            ++cpu.pc;
            break;
        }
        z80_step(&cpu);
        return;
    case 0xcb:
        cb_step(second, z80_reg(&cpu, second));
        ++cpu.pc;
        break;
    case 0xdd: case 0xfd: {
        uint16_t *index = op == 0xddu ? &cpu.ix : &cpu.iy;
        uint8_t d = cpu.memory[(uint16_t)(cpu.pc + 2u)];
        uint8_t *operand = cpu.memory + (uint16_t)(*index + (d < 128u ? d : d - 256));
        if (second == 0x22u || second == 0x2au) { /* LD (nn),IX/IY or reverse */
            uint16_t address = z80_word(&cpu, (uint16_t)(cpu.pc + 2u));
            if (second == 0x22u) z80_store_word(&cpu, address, *index);
            else *index = z80_word(&cpu, address);
            cpu.pc += 3u;
            break;
        }
        if (second == 0xcbu) {
            uint8_t bit_op = cpu.memory[(uint16_t)(cpu.pc + 3u)];
            if ((bit_op & 7u) != 6u) z80_bad(&cpu, cpu.pc, bit_op);
            cb_step(bit_op, operand);
            cpu.pc += 3u;
            break;
        }
        switch (second) {
        case 0x35: z80_increment(&cpu, operand, 1u); break; /* DEC */
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77:
            *operand = *z80_reg(&cpu, second); /* LD (IX/IY+d),r */
            break;
        case 0x8e: z80_add_a_carry(&cpu, *operand, cpu.f & Z80_C); break; /* ADC */
        case 0x9e: sbc_byte(*operand); break; /* SBC A,(IX/IY+d) */
        case 0xbe: z80_sub_a(&cpu, *operand, 1u); break; /* CP */
        default: z80_step(&cpu); return;
        }
        cpu.pc += 2u;
        break;
    }
    default: z80_step(&cpu); return;
    }
    ++cpu.pc;
}

/* Cabinet inputs and sound outputs share addresses but have separate
 * latches. Restore the input side before each memory-mapped read. */
static void execute(uint16_t start, uint16_t stop)
{
    unsigned count;
    cpu.pc = start;
    for (count = 0u; cpu.pc != stop; ++count) {
        assert(count < 100000u);
        /* Capture the writes before the next read reuses these ports. */
        if (cpu.pc == 0x00f5u) {
            if (z80_de(&cpu) == 0x7d00u) step_output = cpu.a;
            if (z80_de(&cpu) == 0x7d05u) reward_output = cpu.a;
        }
        if (cpu.pc == 0x010bu) tune_output = cpu.a;
        if (cpu.pc == 0x0134u) tune_reset = 1u;
        if (cpu.memory[cpu.pc] == 0x3au) {
            cpu.memory[0x7c00] = in0;
            cpu.memory[0x7c80] = in1;
            cpu.memory[0x7d00] = in2;
            cpu.memory[0x7d80] = dip;
        }
        step();
    }
}

static void call(uint16_t start)
{
    cpu.sp = 0x6c00u;
    z80_push(&cpu, 0xffffu);
    execute(start, 0xffffu);
    assert(cpu.sp == 0x6c00u);
}

static void check(unsigned address, uint8_t value)
{
    if (cpu.memory[address] != value) {
        fprintf(stderr, "frame %u DIP=%02x IN=%02x/%02x/%02x $%04x: ROM=%02x C=%02x\n",
                frames, dip, in0, in1, in2, address, cpu.memory[address], value);
        abort();
    }
    ++comparisons;
}

static void check_score(unsigned address, uint32_t score)
{
    check(address, (uint8_t)score);
    check(address + 1u, (uint8_t)(score >> 8));
    check(address + 2u, (uint8_t)(score >> 16));
    assert(score < 0x1000000u);
}

static void check_player(unsigned address, dk_player_t player)
{
    check(address, player.lives);
    check(address + 1u, player.level);
    if (player.level != 0u)
        assert(z80_word(&cpu, (uint16_t)(address + 2u)) == 0x3a65u + player.stage_index);
    check(address + 4u, player.new_game);
    check(address + 5u, player.extra_life);
}

static void compare(void)
{
    unsigned i;
    check(0x6001, dk_game.credits);
    check(0x6002, dk_game.coins);
    check(0x6003, dk_game.coin_armed);
    check(0x6005, dk_game.mode);
    check(0x6007, dk_game.no_credits);
    check(0x6008, dk_game.wait_low);
    check(0x6009, dk_game.wait_high);
    check(0x600a, dk_game.phase);
    check(0x600d, dk_game.score_player);
    check(0x600e, dk_game.turn);
    check(0x600f, dk_game.two_player);
    check(0x6010, dk_game.input);
    check(0x6011, dk_game.raw_input);
    check(0x6018, dk_game.random);
    check(0x6019, dk_game.idle_counter);
    check(0x601a, dk_game.frame);
    check(0x6020, dk_game.initial_lives);
    check(0x6021, dk_game.bonus_thousands);
    check(0x6022, dk_game.one_price);
    check(0x6023, dk_game.two_price);
    check(0x6024, dk_game.coins_needed);
    check(0x6025, dk_game.credits_given);
    check(0x6026, dk_game.upright);
    check_player(0x6040, dk_game.saved[0]);
    check_player(0x6048, dk_game.saved[1]);
    check(0x6083, dk_game.coin_sound);
    check(0x60b0, (uint8_t)(0xc0u + 2u * dk_game.write_slot));
    check(0x60b1, (uint8_t)(0xc0u + 2u * dk_game.read_slot));
    check_score(0x60b2, dk_game.score[0]);
    check_score(0x60b5, dk_game.score[1]);
    check_score(0x60b8, dk_game.high_score);
    for (i = 0u; i < 32u; ++i) {
        check(0x60c0u + i * 2u, dk_game.tasks[i].kind);
        check(0x60c1u + i * 2u, dk_game.tasks[i].parameter);
    }
    check(0x6227, dk_game.screen);
    check(0x6228, dk_game.active.lives);
    check(0x6229, dk_game.active.level);
    check(0x622c, dk_game.active.new_game);
    check(0x622d, dk_game.active.extra_life);
    check(0x638c, dk_game.bonus);
}

static void drain(void)
{
    execute(0x02bdu, 0x02c7u);
    while (dk_run_task()) {}
    compare();
}

static void idle(void)
{
    execute(0x02c7u, 0x02bdu);
    dk_idle();
    compare();
}

static void frame(uint8_t first, uint8_t second, uint8_t switches)
{
    if (record) {
        /* Mark the original active-play dispatch before the interrupt.
         * Include the tick that ends play and exclude the spawn tick. */
        uint8_t playing = cpu.memory[0x6005] == DK_PLAYING && cpu.memory[0x600a] == 12u;
        const uint8_t sample[] = {playing ? 4u : 1u, first, second, switches, dip};
        assert(fwrite(sample, 1u, sizeof(sample), trace) == sizeof(sample));
    }
    in0 = first;
    in1 = second;
    in2 = switches;
    ++frames;
    call(0x0066u);
    dk_frame(in0, in1, in2, dip);
    compare();
    drain();
    idle();
}

static void boot(uint8_t settings)
{
    if (record) assert(fputc(0, trace) == 0);
    dip = settings;
    memset(cpu.memory + 0x6000, 0xa5, 0x2000u);
    execute(0x0000u, 0x02bdu);
    dk_reset();
    compare();
    frame(0u, 0u, 0u);
    frame(DK_RIGHT, DK_LEFT, 0u);
}

static void check_region(unsigned address, const void *data, unsigned size)
{
    const uint8_t *bytes = data;
    unsigned i;
    for (i = 0u; i < size; ++i) check(address + i, bytes[i]);
}

static void check_motion(void)
{
    check_region(0x6200u, &dk_stage.player, 16u);
    check(0x6210u, (uint8_t)(dk_stage.motion.vx >> 8));
    check(0x6211u, (uint8_t)dk_stage.motion.vx);
    check(0x6212u, (uint8_t)(dk_stage.motion.vy >> 8));
    check(0x6213u, (uint8_t)dk_stage.motion.vy);
    check_region(0x6214u, &dk_stage.motion.age, 18u);
}

static void check_fireballs(void)
{
    unsigned i;
    for (i = 0u; i < 5u; ++i) {
        const dk_fireball_t *f = &dk_stage.fireball[i];
        unsigned base = 0x6400u + 32u * i;
        check(base, f->active);
        check(base + 3u, f->x);
        check(base + 5u, f->y);
        check_region(base + 7u, &f->tile, 4u);
        check_region(base + 13u, &f->direction, 3u);
        check_region(base + 19u, &f->bob, 4u);
        check(base + 24u, f->launch);
        check(base + 25u, f->pursuit);
        unsigned arc = dk_game.screen == 2u ? 0x3aacu : 0x3a8cu;
        assert(z80_word(&cpu, base + 26u) == (f->path_index ? arc + f->path_index : 0u));
        check(base + 28u, f->pause);
        check(base + 29u, f->reached_top);
        check(base + 31u, f->ladder_end);
    }
}

static void check_stage(void)
{
    unsigned i;
    check(0x6080u, dk_game.footstep);
    check(0x6081u, dk_game.jump_sound);
    check(0x6084u, dk_game.fall_sound);
    check(0x6085u, dk_game.reward_sound);
    check(0x6088u, dk_game.death_sound);
    check(0x6340u, dk_stage.popup_phase);
    check(0x6341u, dk_stage.popup_ticks);
    check(0x6342u, dk_stage.popup_kind);
    check(0x639du, dk_stage.death_phase);
    check(0x639eu, dk_stage.spins);
    check(0x6386u, dk_stage.timeout_phase);
    check(0x6387u, dk_stage.timeout_ticks);
    check(0x6389u, dk_stage.saved_music);
    check(0x6394u, (uint8_t)dk_stage.hammer_age);
    check(0x6395u, (uint8_t)(dk_stage.hammer_age >> 8));
    check_motion();
    check_region(0x6280u, dk_stage.fixtures, sizeof(dk_stage.fixtures));
    /* The original keeps three little-endian pointers instead of indices. */
    assert(z80_word(&cpu, 0x62a8u) == 0x39c3u + dk_stage.path_index);
    assert(z80_word(&cpu, 0x62aau) == 0x6700u + dk_stage.throw_slot * 32u);
    assert(z80_word(&cpu, 0x62acu) == 0x6980u + dk_stage.throw_slot * 4u);
    check(0x62b0u, dk_stage.time_limit);
    check(0x62b1u, dk_stage.remaining);
    check(0x62b2u, dk_stage.blue_at);
    check(0x62b3u, dk_stage.speed);
    check(0x62b4u, dk_stage.bonus_ticks);
    check(0x62b8u, dk_stage.oil_delay);
    check(0x62b9u, dk_stage.ignite);
    check(0x62bau, dk_stage.oil_ticks);
    check(0x6380u, dk_stage.difficulty);
    check(0x6381u, dk_stage.difficulty_period);
    check(0x6383u, dk_stage.last_frame);
    check(0x6384u, dk_stage.difficulty_divider);
    check_region(0x6300u, dk_stage.ladder_x, 21u);
    check_region(0x6315u, dk_stage.top, 21u);
    check_region(0x632au, dk_stage.bottom, 21u);
    check(0x6348u, dk_stage.oil_lit);
    check(0x6382u, dk_stage.throw_type);
    check(0x638fu, dk_stage.throw_pose);
    check(0x6390u, dk_stage.help_tick);
    /* The rivet collapse reuses the HELP clock for the shaking pose. */
    if (dk_game.screen != 4u || dk_game.phase != 22u)
        check(0x6391u, dk_stage.help_tick != 0u);
    check(0x6392u, dk_stage.requested);
    check(0x6393u, dk_stage.throwing);
    check(0x63a0u, dk_stage.fire_request);
    check(0x63a1u, dk_stage.fire_count);
    check_fireballs();
    check_region(0x6680u, dk_stage.hammer, sizeof(dk_stage.hammer));
    check_region(0x66a0u, &dk_stage.oil, sizeof(dk_stage.oil));
    for (i = 0u; i < 10u; ++i) {
        const dk_barrel_t *barrel = &dk_stage.barrel[i];
        unsigned base = 0x6700u + i * 32u;
        check_region(base, &barrel->active, 11u);
        check(base + 14u, barrel->bounces);
        check(base + 15u, barrel->spin_wait);
        /* Velocities put integer pixels first, followed by fractions. */
        check(base + 16u, (uint8_t)(barrel->vx >> 8));
        check(base + 17u, (uint8_t)barrel->vx);
        check(base + 18u, (uint8_t)(barrel->vy >> 8));
        check(base + 19u, (uint8_t)barrel->vy);
        check(base + 20u, barrel->age);
        check(base + 21u, barrel->blue);
        check(base + 23u, barrel->ladder_end);
        check(base + 25u, barrel->last_floor);
    }
    check(0x63b8u, dk_game.timeout);
}

static void record_display(void)
{
    /* Store only observable original-machine output, never the C values.
     * Each record follows the corresponding frame and queue drain. */
    if (record) {
        assert(fputc(2, trace) == 2);
        assert(fwrite(cpu.memory + 0x7400, 1u, 1024u, trace) == 1024u);
        assert(fwrite(cpu.memory + 0x6900, 1u, 384u, trace) == 384u);
        if (dk_game.phase >= 11u) {
            assert(fputc(3, trace) == 3);
            assert(fwrite(cpu.memory + 0x6200, 1u, 38u, trace) == 38u);
        }
    }
}

static void check_display(void)
{
    unsigned i;
    record_display();
    check(0x6082, dk_game.impact);
    check(0x6089, dk_game.music);
    check(0x608a, dk_game.tune);
    check(0x608b, dk_game.tune_ticks);
    check(0x62af, dk_game.climb_tick);
    check(0x6385, dk_game.intro);
    check(0x638d, dk_game.jumps);
    check(0x638e, dk_game.ladder_row);
    check(0x622e, dk_game.active.height);
    check(0x622f, dk_game.active.last_stage);
    check(0x7d86, dk_game.palette & 1u);
    check(0x7d87, dk_game.palette >> 1);
    if (dk_game.phase < 11u && !dk_stage.death_phase && !dk_game.active.stage_index) {
        assert(z80_word(&cpu, 0x63c2u) == 0x38b4u + dk_game.leap);
        assert(z80_word(&cpu, 0x63c4u) == 0x38cbu + dk_game.bounce);
    } else if (dk_game.phase >= 11u) {
        check_stage();
    }
    for (i = 0u; i < sizeof(dk_sprites); ++i) check(0x6900u + i, dk_sprites[i]);
    for (i = 0u; i < sizeof(dk_tiles); ++i) {
        check(0x7400u + i, dk_tiles[i]);
    }
}

/* $2FF0 turns every pair of pixel bytes into an offset in video RAM. */
static void test_cells(void)
{
    unsigned xy;
    for (xy = 0; xy < 65536u; ++xy) {
        z80_set_hl(&cpu, (uint16_t)xy);
        call(0x2ff0u);
        assert(z80_hl(&cpu) == 0x7400u + dk_cell((uint8_t)(xy >> 8), (uint8_t)xy));
    }
}

static void test_cabinet(void)
{
    unsigned settings, players, i;
    for (settings = 0u; settings < 256u; ++settings) {
        for (players = 1u; players <= 2u; ++players) {
            record = trace != NULL && (settings == 0u || settings == 255u ||
                                       (settings == 128u && players == 1u));
            boot((uint8_t)settings);
            for (i = 0u; dk_game.credits < players; ++i) {
                assert(i < 10u);
                frame(0u, 0u, DK_COIN);
                frame(0u, 0u, DK_COIN);
                frame(0u, 0u, 0u);
            }
            assert(dk_game.mode == DK_WAIT_START && dk_game.phase == 1u);
            if (dk_game.credits == 1u) frame(0u, 0u, DK_START_TWO);
            else frame(0u, 0u, DK_START_ONE | DK_START_TWO);
            assert(dk_game.mode == DK_WAIT_START);
            /* Hold start across the redraw and then through acceptance. */
            while ((dk_game.frame & 7u) != 1u) frame(0u, 0u, 0u);
            frame(0u, 0u, players == 1u ? DK_START_ONE : DK_START_TWO);
            assert(dk_game.mode == DK_WAIT_START);
            frame(0u, 0u, players == 1u ? DK_START_ONE : DK_START_TWO);
            assert(dk_game.mode == DK_PLAYING);
            for (i = 0u; dk_game.phase != 7u; ++i) {
                assert(i < 130u);
                frame((uint8_t)(i & 31u), DK_DOWN, 0u);
            }
            assert(dk_game.active.lives == dk_game.initial_lives);
            for (i = 0u; dk_game.phase == 7u; ++i) {
                assert(i < 800u);
                frame(0u, 0u, 0u);
                check_display();
            }
            assert(i == 769u);
            assert(dk_game.phase == 8u && dk_game.wait_high == 1u);
            frame(0u, 0u, 0u);
            check_display();
            assert(dk_game.phase == 10u && dk_game.wait_high == 160u);
            for (i = 0u; i < 160u; ++i) {
                frame(0u, 0u, 0u);
                check_display();
            }
            assert(dk_game.phase == 11u && dk_game.wait_high == 64u);
            assert(dk_game.bonus == 0x50u);
            for (i = 0u; i < 64u; ++i) {
                frame(0u, 0u, 0u);
                check_display();
            }
            assert(dk_game.phase == 12u && dk_game.wait_high == 0u);
            if (settings == 0u || settings == 255u) {
                for (i = 0u; i < 600u; ++i) {
                    uint8_t controls = DK_RIGHT;
                    if (players == 1u && i >= 210u) controls = DK_UP;
                    if (players == 2u && i < 5u) controls |= DK_JUMP;
                    frame(controls, 0u, 0u);
                    check_display();
                }
                assert(dk_game.phase == 12u && dk_stage.oil_lit && dk_stage.fire_count == 1u);
                if (players == 1u) {
                    assert(dk_stage.player.x == 203u && dk_stage.player.y == 211u);
                    assert(!dk_stage.motion.climbing);
                }
            } else if (settings == 128u && players == 1u) {
                /* Stay at spawn. The first blue barrel hits the player
                 * before the oil drum. Follow the complete next life. */
                for (i = 0u; i < 198u; ++i) {
                    frame(0u, 0u, 0u);
                    check_display();
                }
                assert(!dk_stage.player.active && dk_game.phase == 13u);
                assert(dk_game.impact == 3u && dk_game.wait_high == 64u);
                for (i = 0u; i < 296u; ++i) {
                    frame(0u, 0u, 0u);
                    check_display();
                }
                assert(dk_game.phase == 14u && dk_sprites[19u * 4u] == 0u);
                for (i = 0u; i < 226u; ++i) {
                    frame(0u, 0u, 0u);
                    check_display();
                }
                assert(dk_stage.player.active && dk_game.phase == 12u);
                assert(dk_game.active.lives == 2u && dk_game.active.height == 1u);
            }
            record = 0;
        }
    }
}

/* Reuse the last cabinet run. Check all byte values, including wrap
 * before the cap, malformed packed digits and a timeout latch. These
 * are direct calls to the board and bonus routines, not extra frames. */
static void test_board_timer(void)
{
    unsigned level, value;
    for (level = 0u; level < 256u; ++level) {
        dk_game.phase = cpu.memory[0x600a] = 10u;
        dk_game.wait_high = cpu.memory[0x6009] = 1u;
        dk_game.active.level = cpu.memory[0x6229] = (uint8_t)level;
        call(0x0c91u);
        dk_board_ready();
        compare();
        drain();
        check_display();
        if (level == 22u) {
            assert(dk_stage.time_limit == 4u && dk_game.bonus == 0xa1u);
        }
    }
    for (value = 255u; value != 0u; --value) {
        dk_game.bonus = cpu.memory[0x638c] = (uint8_t)value;
        cpu.a = 1u;
        call(0x062au);
        dk_show_bonus();
        compare();
        check_display();
    }
    assert(dk_game.timeout == 1u && dk_game.bonus == 0u);
    cpu.a = 1u;
    call(0x062au);
    dk_show_bonus();
    compare();
    check_display();
}

static void start_board(void)
{
    unsigned i;
    boot(0x80u);
    frame(0u, 0u, DK_COIN);
    frame(0u, 0u, 0u);
    frame(0u, 0u, DK_START_ONE);
    for (i = 0u; dk_game.phase != 12u; ++i) {
        assert(i < 1100u);
        frame(0u, 0u, 0u);
    }
    check_display();
}

/* Screen 3 reuses the barrel sprites for springs. The path pointer
 * survives slot retirement. A reusable platform keeps its last Y. */
static void check_elevator_actors(void)
{
    unsigned i;
    check(0x6396u, dk_stage.spring_request);
    check(0x6398u, dk_stage.riding_lift);
    for (i = 0u; i < 10u; ++i) {
        const dk_spring_t *spring = &dk_stage.spring[i];
        unsigned base = 0x6500u + i * 16u;
        check(base, spring->active);
        check(base + 3u, spring->x);
        check(base + 5u, spring->y);
        check(base + 13u, spring->mode);
        assert(z80_word(&cpu, base + 14u) ==
               (spring->mode ? 0x39aau + spring->path_index : 0u));
    }
    check_region(0x6980u, dk_sprites + 32u * 4u, 40u);
    for (i = 0u; i < 6u; ++i) {
        const dk_elevator_t *lift = &dk_stage.elevator[i];
        unsigned base = 0x6600u + i * 16u;
        check(base, lift->active);
        check(base + 3u, lift->x);
        check(base + 5u, lift->y);
        check(base + 13u, lift->direction);
    }
    check_region(0x6958u, dk_sprites + 22u * 4u, 24u);
}

/* Enter at the last tick of the second 50 m card. */
static void start_elevators(void)
{
    unsigned i;
    start_board();
    dk_game.screen = cpu.memory[0x6227] = 3u;
    dk_game.active.level = cpu.memory[0x6229] = 2u;
    dk_game.active.stage_index = 3u;
    z80_store_word(&cpu, 0x622au, 0x3a68u);
    dk_game.phase = cpu.memory[0x600a] = 10u;
    dk_game.wait_high = cpu.memory[0x6009] = 1u;
    for (i = 0u; i < 65u; ++i) {
        frame(0u, 0u, 0u);
        check_display();
        check_elevator_actors();
    }
    assert(dk_game.phase == 12u && dk_stage.player.active);
    assert(dk_stage.player.x == 0x16u && dk_stage.player.y == 0xe0u);
    assert(dk_game.palette == 2u && dk_game.music == 10u);
}

/* Pies move on the previous belt deltas. Check the six records and
 * their displayed positions separately, including inactive slots. */
static void check_conveyor_actors(void)
{
    unsigned i;
    check(0x639au, dk_stage.pie_request);
    check(0x639bu, dk_stage.pie_delay);
    check_region(0x63a3u, &dk_stage.belt_top, 4u);
    for (i = 0u; i < 6u; ++i)
        check_region(0x65a0u + i * 16u, &dk_stage.pie[i], 16u);
    check_region(0x69b8u, dk_sprites + 46u * 4u, 24u);
}

/* Level three is the first time that 50 m selects the conveyors. */
static void start_conveyors(void)
{
    unsigned i;
    start_board();
    dk_game.screen = cpu.memory[0x6227] = 2u;
    dk_game.active.level = cpu.memory[0x6229] = 3u;
    dk_game.active.stage_index = 6u;
    z80_store_word(&cpu, 0x622au, 0x3a6bu);
    dk_game.phase = cpu.memory[0x600a] = 10u;
    dk_game.wait_high = cpu.memory[0x6009] = 1u;
    for (i = 0u; i < 65u; ++i) {
        frame(0u, 0u, 0u);
        check_display();
        check_conveyor_actors();
    }
    assert(dk_game.phase == 12u && dk_stage.player.active);
    assert(dk_stage.player.x == 0x3fu && dk_stage.player.y == 0xf0u);
    assert(dk_game.palette == 1u && dk_game.music == 9u);
}

/* $00E0 precedes movement. The sound board sees a three-frame pulse
 * starting one tick after $1D91 writes the countdown. */
static void test_step_pulses(void)
{
    unsigned tick;
    start_board();
    for (tick = 1u; tick <= 316u; ++tick) {
        uint8_t input = tick <= 210u ? DK_RIGHT : tick <= 267u ? DK_UP : DK_DOWN;
        uint8_t request = tick <= 210u ? tick % 12u == 8u :
                          tick <= 267u ? tick % 20u == 2u : tick % 16u == 8u;
        uint8_t pending = dk_game.footstep;
        step_output = 0xffu;
        frame(input, 0u, 0u);
        assert(step_output == (pending != 0u));
        check(0x6080u, dk_game.footstep);
        assert(dk_game.footstep == (request ? 3u : pending ? pending - 1u : 0u));
    }
    start_board();
    for (tick = 1u; tick <= 24u; ++tick) {
        step_output = 0xffu;
        frame(((tick - 1u) / 3u) & 1u ? DK_RIGHT : DK_LEFT, 0u, 0u);
        assert(step_output == (tick % 6u >= 3u));
        check(0x6080u, dk_game.footstep);
        assert((dk_game.footstep == 3u) == (tick % 6u == 2u));
    }
}

/* Start each probe with the verified spawn record and original board.
 * Only the player runs here. No barrels, fireballs or frame timers advance. */
static void place_player(const uint8_t spawn[16], uint8_t x, uint8_t y)
{
    memcpy(cpu.memory + 0x6200, spawn, 16u);
    memcpy(&dk_stage.player, spawn, 16u);
    memset(cpu.memory + 0x6210, 0, 22u);
    memset(&dk_stage.motion, 0, sizeof(dk_stage.motion));
    cpu.memory[0x694c] = cpu.memory[0x6203] = dk_stage.player.x = x;
    cpu.memory[0x694d] = spawn[7];
    cpu.memory[0x694e] = spawn[8];
    cpu.memory[0x694f] = cpu.memory[0x6205] = dk_stage.player.y = y;
    dk_draw_player();
}

/* $1AC3 receives the sampled directions and jump edge, not the raw port.
 * Clear the sound latches before each call to detect repeated triggers.
 * Compare sprite 19 separately because takeoff defers the display update. */
static void movement_tick(uint8_t input)
{
    cpu.memory[0x6010] = dk_game.input = input;
    cpu.memory[0x6080] = dk_game.footstep = 0u;
    cpu.memory[0x6081] = dk_game.jump_sound = 0u;
    cpu.memory[0x6084] = dk_game.fall_sound = 0u;
    call(0x1ac3u);
    dk_move_player();
    check_motion();
    check_region(0x694cu, dk_sprites + 19u * 4u, 4u);
    check(0x6080, dk_game.footstep);
    check(0x6081, dk_game.jump_sound);
    check(0x6084, dk_game.fall_sound);
}

/* $26FA. Both movement clocks run through multiple complete platform
 * cycles. Check the idle interval and reuse of each of the six slots. */
static void test_lifts(void)
{
    uint8_t spawn[16];
    unsigned level, tick, xy, x, y, direction;
    unsigned landings = 0u, glances = 0u, crushed = 0u;
    start_elevators();
    memcpy(spawn, cpu.memory + 0x6200u, sizeof spawn);
    for (level = 1u; level <= 3u; ++level) {
        dk_game.active.level = cpu.memory[0x6229u] = (uint8_t)level;
        for (tick = 0u; tick < 4096u; ++tick) {
            dk_game.frame = --cpu.memory[0x601au];
            call(0x26fau);
            dk_lift_tick();
            check(0x62a7u, dk_stage.fixtures[DK_LIFT_WAIT]);
            check_elevator_actors();
        }
    }
    /* Force a rider tick at every coordinate. A step off a lift sets
     * a latch that starts the fall on the following support test. */
    for (xy = 0u; xy < 65536u; ++xy) {
        place_player(spawn, (uint8_t)(xy >> 8), (uint8_t)xy);
        dk_stage.riding_lift = cpu.memory[0x6398u] = 1u;
        dk_game.frame = cpu.memory[0x601au] = 0u;
        call(0x26fau);
        dk_lift_tick();
        check(0x6398u, dk_stage.riding_lift);
        check_region(0x694cu, dk_sprites + 19u * 4u, 4u);
        check_motion();
        /* The support probe assumes the two feet fit between the walls. */
        if ((xy >> 8) < 0x15u || (xy >> 8) > 0xeau) continue;
        call(0x2a85u);
        call(0x1f46u);
        dk_test_support();
        check_motion();
    }
    /* $29AF. Across both shafts, try a drop and both jump directions.
     * Confirm that the sweep reaches all three contact branches. */
    for (x = 36u; x < 142u; ++x) {
        for (y = 80u; y < 240u; ++y) {
            for (direction = 0u; direction < 3u; ++direction) {
                uint16_t speed = !direction ? 0u : direction == 1u ? 0x80u : 0xff80u;
                place_player(spawn, (uint8_t)x, (uint8_t)y);
                dk_stage.riding_lift = cpu.memory[0x6398u] = 0u;
                dk_stage.motion.vx = speed;
                cpu.memory[0x6210] = (uint8_t)(speed >> 8);
                cpu.memory[0x6211] = (uint8_t)speed;
                if (direction) {
                    dk_stage.motion.vy = 0x0148u;
                    cpu.memory[0x6212] = 1u;
                    cpu.memory[0x6213] = 0x48u;
                }
                cpu.memory[0x6214] = dk_stage.motion.age = direction ? 5u : 23u;
                cpu.memory[0x6216] = dk_stage.motion.airborne = 1u;
                cpu.memory[0x621f] = dk_stage.motion.descending = !direction;
                movement_tick(0u);
                check(0x6398u, dk_stage.riding_lift);
                if (dk_stage.riding_lift) ++landings;
                if (!dk_stage.motion.age) ++glances;
                if (!dk_stage.player.active) ++crushed;
            }
        }
    }
    assert(landings && glances && crushed);
}

/* $2207. Try both retractable ladders at every height and in all four
 * phases. The same coordinates during a jump must leave the rider alone.
 * Compare both the stored player pose and the separately drawn sprite. */
static void test_conveyor_motion(void)
{
    static const uint8_t rows[] = {0x50u, 0x78u, 0xc8u, 0x80u};
    uint8_t spawn[16];
    unsigned side, state, height, y, sample, row;
    start_conveyors();
    memcpy(spawn, cpu.memory + 0x6200u, sizeof spawn);
    for (side = 0u; side < 2u; ++side) {
        uint8_t *ladder = dk_stage.fixtures + side * 8u;
        dk_game.frame = cpu.memory[0x601au] = (uint8_t)(1u - side);
        for (state = 0u; state < 4u; ++state) {
            for (height = 0x68u; height <= 0x78u; ++height) {
                for (y = 0x50u; y <= 0x7au; ++y) {
                    for (sample = 0u; sample < 4u; ++sample) {
                        place_player(spawn, ladder[DK_LADDER_X], (uint8_t)y);
                        dk_stage.motion.airborne = cpu.memory[0x6216u] = sample >> 1;
                        dk_game.random = cpu.memory[0x6018u] = (uint8_t)(sample << 2);
                        ladder[DK_LADDER_PHASE] = (uint8_t)state;
                        ladder[DK_LADDER_Y] = (uint8_t)height;
                        ladder[DK_LADDER_WAIT] = ladder[DK_LADDER_STEP] = 1u + (sample & 1u);
                        memcpy(cpu.memory + 0x6280u + side * 8u, ladder, 8u);
                        call(0x2207u);
                        dk_moving_ladders();
                        check_region(0x6280u, dk_stage.fixtures, 16u);
                        check_region(0x6944u, dk_sprites + 17u * 4u, 12u);
                        check_motion();
                    }
                }
            }
        }
    }
    /* $25F2. Sweep X and clock phase together on each belt and in the
     * gap. Verify both halves of the split belt, wall clamps and pulleys. */
    for (row = 0u; row < sizeof rows; ++row) {
        for (sample = 0u; sample < 65536u; ++sample) {
            place_player(spawn, (uint8_t)(sample >> 8), rows[row]);
            dk_game.frame = cpu.memory[0x601au] = (uint8_t)sample;
            call(0x25f2u);
            dk_conveyors();
            check_region(0x62a0u, dk_stage.fixtures + DK_TOP_WAIT, 7u);
            check_region(0x63a3u, &dk_stage.belt_top, 4u);
            check_region(0x69e4u, dk_sprites + 57u * 4u, 24u);
            check_region(0x694cu, dk_sprites + 19u * 4u, 4u);
            check(0x6203u, dk_stage.player.x);
        }
    }
}

static void test_movement(void)
{
    static const uint8_t launch[][2] = {
        {0x3f, 0xf0}, {0x15, 0xf0}, {0xea, 0xe9}, /* spawn and both walls */
        {0x80, 0xef}, {0x6b, 0x4c}, {0x92, 0x30}  /* slope, stack, fatal drop */
    };
    uint8_t spawn[16];
    unsigned i, tick, keys, ladders = 0u;
    start_board();
    memcpy(spawn, cpu.memory + 0x6200, sizeof(spawn));

    /* Cross both flat and sloped ground, walk into each wall, then
     * reverse direction in every phase of the animation. */
    for (tick = 0u; tick < 400u; ++tick) movement_tick(DK_RIGHT);
    assert(dk_stage.player.x == 0xeau && dk_stage.player.y == 0xe9u);
    for (tick = 0u; tick < 400u; ++tick) movement_tick(DK_LEFT);
    assert(dk_stage.player.x == 0x15u && dk_stage.player.y == 0xf0u);
    for (i = 0u; i < 12u; ++i) {
        place_player(spawn, 0x3fu, 0xf0u);
        for (tick = 0u; tick < i; ++tick) movement_tick(DK_RIGHT);
        for (tick = 0u; tick < 16u; ++tick) movement_tick(DK_LEFT);
    }

    /* Sweep all combinations, including opposing directions. Change
     * keys in flight and attempt another jump during landing recovery. */
    for (i = 0u; i < sizeof(launch) / sizeof(launch[0]); ++i) {
        for (keys = 0u; keys < 16u; ++keys) {
            place_player(spawn, launch[i][0], launch[i][1]);
            movement_tick((uint8_t)(keys | DK_JUMP_EDGE));
            assert(dk_stage.motion.airborne && dk_game.jump_sound == 3u);
            for (tick = 0u; dk_stage.motion.airborne; ++tick) {
                assert(tick < 96u);
                movement_tick((uint8_t)(tick & 15u));
            }
            assert(dk_stage.motion.landing == 4u);
            if (launch[i][1] == 0x30u && (keys & DK_RIGHT))
                assert(dk_stage.motion.fatal && !dk_stage.player.active);
            for (tick = 0u; tick < 4u; ++tick) movement_tick(DK_JUMP_EDGE);
            assert(!dk_stage.motion.landing && !dk_stage.motion.airborne);
        }
    }

    /* Approach every complete and broken ladder from both ends, including
     * repeated X coordinates. A pause leaves the climbing timer alone. */
    for (i = 0u; i < 21u; ++i) {
        uint8_t x = dk_stage.ladder_x[i];
        if (x == 0u) continue;
        ++ladders;
        /* Entry snaps to offset three in the eight-pixel column. */
        for (tick = 0u; tick < 8u; ++tick) {
            place_player(spawn, (uint8_t)((x & 0xf8u) | tick),
                         (uint8_t)(dk_stage.bottom[i] - 8u));
            movement_tick(DK_UP); /* first tick consumes the spawn delay */
            movement_tick(DK_UP);
            assert(dk_stage.player.x == x && dk_stage.motion.climbing);
            movement_tick(DK_UP | DK_DOWN | DK_JUMP_EDGE);
        }
        /* A carried hammer still allows walking, but blocks a climb or jump. */
        place_player(spawn, x, (uint8_t)(dk_stage.bottom[i] - 8u));
        cpu.memory[0x6217] = dk_stage.motion.carrying = 1u;
        movement_tick(DK_UP);
        movement_tick(DK_UP);
        movement_tick(DK_RIGHT | DK_JUMP_EDGE);
        movement_tick(DK_RIGHT | DK_JUMP_EDGE);
        assert(!dk_stage.motion.climbing && !dk_stage.motion.airborne);
        assert(dk_stage.player.x == x + 1u);
        for (keys = 0u; keys < 16u; ++keys) {
            place_player(spawn, x, (uint8_t)(dk_stage.bottom[i] - 8u));
            for (tick = 0u; tick < 8u; ++tick) movement_tick((uint8_t)keys);
        }
        place_player(spawn, x, (uint8_t)(dk_stage.bottom[i] - 8u));
        for (tick = 0u; tick < 180u; ++tick) movement_tick(tick == 8u ? 0u : DK_UP);
        if (i < 16u) assert(dk_stage.player.y == dk_stage.top[i] - 8u);
        else assert(dk_stage.motion.at_break && dk_stage.motion.climbing);
        place_player(spawn, x, (uint8_t)(dk_stage.top[i] - 8u));
        for (tick = 0u; tick < 180u; ++tick) movement_tick(DK_DOWN);
        if (i < 16u) assert(dk_stage.player.y == dk_stage.bottom[i] - 8u);
        else assert(!dk_stage.motion.climbing);
    }
    assert(ladders == 15u);
}

/* Enter from a real one-player start, then sweep $601A independently.
 * This covers both alignments of the every-other-frame motion tables.
 * The final height counters exercise all reachable first-six-level
 * combinations, including the cap-before-increment rule. */
static void test_intro_clock(void)
{
    unsigned clock, i;
    for (clock = 0u; clock < 256u; ++clock) {
        boot(0x80u);
        frame(0u, 0u, DK_COIN);
        frame(0u, 0u, 0u);
        frame(0u, 0u, DK_START_ONE);
        assert(dk_game.mode == DK_PLAYING);
        for (i = 0u; dk_game.phase != 7u; ++i) {
            assert(i < 10u);
            frame(0u, 0u, 0u);
        }
        dk_game.frame = cpu.memory[0x601a] = (uint8_t)clock;
        for (i = 0u; dk_game.phase == 7u; ++i) {
            assert(i < 770u);
            frame(0u, 0u, 0u);
            check_display();
        }
        assert(i == 768u + (clock & 1u));
        dk_game.active.height = cpu.memory[0x622e] = (uint8_t)(clock % 7u);
        if (clock >= 7u && dk_game.active.height != 0u)
            dk_game.active.last_stage = cpu.memory[0x622f] = 0x65u;
        frame(0u, 0u, 0u);
        check_display();
        assert(dk_game.phase == 10u);
    }
}

static void test_inputs(void)
{
    unsigned cabinet, player, raw, old;
    for (cabinet = 0u; cabinet < 2u; ++cabinet) {
        boot((uint8_t)(cabinet << 7));
        frame(0u, 0u, DK_COIN);
        frame(0u, 0u, 0u);
        for (player = 0u; player < 2u; ++player) {
            dk_game.turn = cpu.memory[0x600e] = (uint8_t)player;
            for (raw = 0u; raw < 32u; ++raw) {
                for (old = 0u; old < 32u; ++old) {
                    dk_game.raw_input = cpu.memory[0x6011] = (uint8_t)old;
                    frame((uint8_t)raw, (uint8_t)(raw ^ 31u), 0u);
                }
            }
        }
    }
    dk_game.credits = cpu.memory[0x6001] = 0x89u;
    dk_game.credits_given = cpu.memory[0x6025] = 4u;
    frame(0u, 0u, DK_COIN);
    frame(0u, 0u, 0u);
    frame(0u, 0u, DK_COIN);
    assert(dk_game.credits == 0x93u);
    in0 = DK_RESET;
    execute(0x0066u, 0x02bdu);
    dk_frame(in0, 0u, 0u, dip);
    compare();
}

static void check_idle_screen(void)
{
    record_display();
    check(0x7d86, dk_game.palette & 1u);
    check(0x7d87, dk_game.palette >> 1);
    check(0x638a, dk_stage.title_ticks);
    check(0x638b, dk_stage.title_cycle);
    check_region(0x7400u, dk_tiles, sizeof dk_tiles);
    check_region(0x6900u, dk_sprites, sizeof dk_sprites);
}

/* Real power-on through two demonstrations. The second run uses the
 * random state left by the first and takes a different path. */
static void test_attract_loop(void)
{
    unsigned frame_number, loops = 0u;
    record = trace != NULL;
    boot(0x80u);
    for (frame_number = 3u; loops < 2u; ++frame_number) {
        assert(frame_number < 8000u);
        frame(0u, 0u, 0u);
        check_idle_screen();
        if (dk_game.phase == 0u) ++loops;
        /* The first demo swing hits on frame 1613. On the later downswing
         * the hammer is seven pixels from the barrel, just out of reach.
         * The barrel moves inward and reaches the player three ticks later. */
        if (frame_number == 1613u) {
            check(0x6350u, dk_stage.smashing);
            assert(dk_stage.smashing && dk_stage.player.active);
        }
        if (frame_number >= 1795u && frame_number <= 1798u) {
            const dk_object_t *hammer = dk_stage.hammer[0].held ? &dk_stage.hammer[0] : &dk_stage.hammer[1];
            check_stage();
            check(0x6350u, dk_stage.smashing);
            assert(hammer->held && hammer->width == 5u && !dk_stage.smashing);
            if (frame_number == 1795u) assert(dk_stage.barrel[0].x == hammer->x + 7u);
            assert(dk_stage.player.active == (frame_number < 1798u));
        }
        if (frame_number == 2704u) assert(loops == 1u && dk_game.phase == 0u);
    }
    record = 0;
}

static void test_idle_screen(void)
{
    unsigned value, i;
    for (value = 0; value < 256u; ++value) {
        boot((uint8_t)value);
        check_idle_screen();
        for (i = 0; i < 20u; ++i) {
            frame(0u, 0u, i & 1u ? 0u : DK_COIN);
            check_idle_screen();
        }
        for (i = 0; i < 8u; ++i) {
            frame(0u, 0u, 0u);
            check_idle_screen();
        }
        frame(0u, 0u, DK_START_ONE);
        check_idle_screen();
    }
    boot(0x80u);
    cpu.memory[0x600a] = dk_game.phase = 5u;
    for (i = 0; i < 615u; ++i) {
        frame(0u, 0u, 0u);
        check_idle_screen();
    }
}

/* $1977. The first 15 inputs are followed by adjacent bytes if the
 * character survives. Exercise all RNG seeds through the end of the
 * death animation. The real controls must never override this script. */
static void test_demo(void)
{
    unsigned seed, tick, phase, delay, longest = 0u;
    for (seed = 0u; seed < 256u; ++seed) {
        boot(0x80u);
        dk_game.random = cpu.memory[0x6018] = (uint8_t)seed;
        for (tick = 3u; tick <= 578u; ++tick) {
            frame(DK_RESET | DK_JUMP, DK_RIGHT, 0u);
            if (tick == 514u) assert(dk_game.phase == 2u && dk_game.wait_high == 64u);
        }
        assert(dk_game.phase == 3u && dk_stage.player.active);
        delay = 0u;
        while (dk_game.phase < 5u) {
            ++tick;
            assert(tick < 4096u);
            phase = dk_game.phase;
            frame(DK_LEFT | DK_JUMP, DK_UP, 0u);
            if (phase == 4u) ++delay;
            check(0x63ccu, dk_stage.demo_step);
            check(0x63cdu, dk_stage.demo_ticks);
            check_stage();
            check_region(0x6900u, dk_sprites, sizeof(dk_sprites));
            if (dk_stage.demo_step > longest) longest = dk_stage.demo_step;
        }
        assert(delay == 296u && dk_game.phase == 5u);
        assert(dk_game.score[0] == 0x003700u);
    }
    assert(longest == 18u);
}

/* Interrupt the first demo just after the blue barrel lights the drum.
 * $03F2 updates the hidden flame at tick 805, after $0874 cleared X.
 * Watch two full label cycles, including a second coin and prompt change. */
static void test_credit_animation(void)
{
    unsigned tick;
    record = trace != NULL;
    boot(0x80u);
    for (tick = 3u; tick <= 800u; ++tick) frame(0u, 0u, 0u);
    assert(dk_stage.oil_lit && dk_sprites[74u * 4u]);
    frame(0u, 0u, DK_COIN);
    check_idle_screen();
    for (tick = 1u; tick <= 64u; ++tick) {
        frame(0u, 0u, tick == 32u ? DK_COIN : 0u);
        check_idle_screen();
        assert(dk_game.mode == DK_WAIT_START && !dk_sprites[74u * 4u]);
        if (tick == 4u) assert(dk_sprites[74u * 4u + 1u] != 0u);
        if (tick == 16u) assert(dk_tiles[0x09fu] == 1u && dk_tiles[0x340u] == 0x10u);
        if (tick == 64u) assert(dk_tiles[0x09fu] == 2u && dk_tiles[0x340u] == 1u);
    }
    record = 0;
}

/* $073C, $075C. A completed credit preempts the demo before controls
 * or death animation advance. The first prompt frame clears sprites. */
static void test_demo_credit(void)
{
    unsigned phase, elapsed;
    for (phase = 2u; phase <= 4u; ++phase) {
        boot(0x80u);
        for (elapsed = 0u; dk_game.phase != phase; ++elapsed) {
            assert(elapsed < 3000u);
            frame(DK_JUMP, DK_UP, 0u);
        }
        for (elapsed = 0u; elapsed < 16u; ++elapsed)
            frame(DK_RESET, DK_RIGHT, 0u);
        assert(dk_game.phase == phase);
        frame(DK_LEFT, DK_JUMP, DK_COIN | DK_START_ONE);
        assert(dk_game.mode == DK_WAIT_START && !dk_game.phase);
        check(0x63ccu, dk_stage.demo_step);
        check(0x63cdu, dk_stage.demo_ticks);
        check(0x6082u, dk_game.impact);
        check(0x6089u, dk_game.music);
        check(0x608au, dk_game.tune);
        check(0x608bu, dk_game.tune_ticks);
        check_stage();
        check_region(0x6900u, dk_sprites, sizeof(dk_sprites));
        frame(0u, 0u, DK_START_ONE);
        check_region(0x6900u, dk_sprites, sizeof(dk_sprites));
        assert(!dk_game.no_credits && dk_game.phase == 1u);
    }
}

static void test_frontend_edges(void)
{
    unsigned i;
    boot(0x80u);
    /* Take the last possible coin before demo setup. Vary the
     * foreground schedule so the random generator sees different addends. */
    for (i = 0u; i < 511u; ++i) {
        frame(DK_JUMP, 0u, 0u);
        if (i % 3u == 0u) idle();
    }
    assert(dk_game.wait_high == 1u && dk_game.wait_low == 1u);
    frame(0u, 0u, DK_COIN | DK_START_ONE);
    frame(0u, 0u, DK_START_ONE);
    assert(dk_game.mode == DK_WAIT_START);
    /* With only one credit the second button is masked out. */
    frame(0u, 0u, DK_START_ONE | DK_START_TWO);
    assert(dk_game.mode == DK_PLAYING && dk_game.two_player == 0u);
    frame(0u, 0u, 0u);
    frame(0u, 0u, DK_COIN);
    assert(dk_game.coin_sound == 0u && dk_game.credits == 1u);
}

static void set_score(unsigned player, uint32_t score)
{
    unsigned address = 0x60b2u + 3u * player;
    dk_game.score[player] = score;
    cpu.memory[address] = (uint8_t)score;
    cpu.memory[address + 1u] = (uint8_t)(score >> 8);
    cpu.memory[address + 2u] = (uint8_t)(score >> 16);
}

static void test_scores(void)
{
    static const uint32_t seeds[] = {
        0u, 0x006900u, 0x007650u, 0x009999u, 0x014900u, 0x019900u,
        0x099900u, 0x100000u, 0x998800u, 0x999999u
    };
    unsigned p, i, code, threshold;
    for (threshold = 0u; threshold < 4u; ++threshold) {
        boot((uint8_t)(threshold << 2));
        cpu.a = 8u;
        call(0x051cu);
        dk_add_score(8u);
        compare();
        frame(0u, 0u, DK_COIN);
        frame(0u, 0u, 0u);
        for (p = 0u; p < 2u; ++p) {
            dk_game.score_player = cpu.memory[0x600d] = (uint8_t)p;
            for (i = 0u; i < sizeof(seeds) / sizeof(seeds[0]); ++i) {
                for (code = 0u; code < 20u; ++code) {
                    set_score(p, seeds[i]);
                    dk_game.high_score = 0x007650u;
                    cpu.memory[0x60b8] = 0x50u;
                    cpu.memory[0x60b9] = 0x76u;
                    cpu.memory[0x60ba] = 0u;
                    dk_game.active.extra_life = cpu.memory[0x622d] = 0u;
                    dk_game.active.lives = cpu.memory[0x6228] = 3u;
                    cpu.a = (uint8_t)code;
                    call(0x051cu);
                    dk_add_score((uint8_t)code);
                    ++score_calls;
                    compare();
                    idle();
                    idle();
                }
            }
        }
    }
    /* Both nibbles matter. A rollover between the two updates must leave
     * the intermediate high score intact. */
    for (i = 0u; i < 100u; ++i) {
        set_score(1u, 0x999000u);
        dk_game.bonus = cpu.memory[0x638c] = (uint8_t)((i / 10u) * 16u + i % 10u);
        cpu.d = DK_BONUS;
        cpu.e = 0u;
        call(0x309fu);
        dk_enqueue(DK_BONUS, 0u);
        drain();
    }
    for (i = 0u; i < 35u; ++i) {
        uint8_t kind = (i & 1u) ? DK_SCORE : DK_BONUS;
        uint8_t parameter = (i & 1u) ? 7u : 0u;
        dk_game.bonus = cpu.memory[0x638c] = 0x43u;
        cpu.d = kind;
        cpu.e = parameter;
        call(0x309fu);
        dk_enqueue(kind, parameter);
        compare();
    }
    drain();
}

static void check_hammer(void)
{
    check_motion();
    check(0x6085u, dk_game.reward_sound);
    check(0x6089u, dk_game.music);
    check(0x6389u, dk_stage.saved_music);
    check(0x6394u, (uint8_t)dk_stage.hammer_age);
    check(0x6395u, (uint8_t)(dk_stage.hammer_age >> 8));
    check_region(0x6680u, dk_stage.hammer, sizeof(dk_stage.hammer));
    check_region(0x694cu, dk_sprites + 19u * 4u, 4u);
    check_region(0x6a18u, dk_sprites + 70u * 4u, 8u);
}

/* $2954 and $2ED4. Exercise every player position against the original
 * pickup boxes. Then jump to each hammer and compare both complete swings,
 * without advancing the barrels or the other independent stage logic. */
static void test_hammer(void)
{
    uint8_t spawn[16];
    unsigned i, xy, slot, hits[2] = {0u, 0u};
    start_board();
    memcpy(spawn, cpu.memory + 0x6200, sizeof(spawn));
    /* Stage three disables both routines. Death also freezes the swing. */
    place_player(spawn, dk_stage.hammer[0].x, dk_stage.hammer[0].y);
    cpu.memory[0x6227] = dk_game.screen = 3u;
    call(0x2954u);
    dk_grab_hammer();
    call(0x2ed4u);
    dk_hammer_tick();
    check_hammer();
    cpu.memory[0x6227] = dk_game.screen = 1u;
    cpu.memory[0x6200] = dk_stage.player.active = 0u;
    call(0x2ed4u);
    dk_hammer_tick();
    check_hammer();
    cpu.memory[0x6200] = dk_stage.player.active = 1u;
    for (xy = 0u; xy < 65536u; ++xy) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(xy >> 8);
        cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)xy;
        cpu.memory[0x6681] = dk_stage.hammer[0].held = 0u;
        cpu.memory[0x6691] = dk_stage.hammer[1].held = 0u;
        call(0x2954u);
        dk_grab_hammer();
        check(0x6218u, dk_stage.motion.picked_up);
        check(0x6085u, dk_game.reward_sound);
        check(0x6681u, dk_stage.hammer[0].held);
        check(0x6691u, dk_stage.hammer[1].held);
        hits[0] += dk_stage.hammer[0].held;
        hits[1] += dk_stage.hammer[1].held;
    }
    assert(hits[0] == 13u * 31u && hits[1] == 13u * 31u);

    for (slot = 0u; slot < 2u; ++slot) {
        uint8_t music = dk_game.music;
        unsigned swings = 0u;
        place_player(spawn, dk_stage.hammer[slot].x, slot == 0u ? 0x70u : 0xd2u);
        for (i = 0u; i < 600u; ++i) {
            uint8_t input = i == 0u ? DK_JUMP_EDGE : 0u;
            cpu.memory[0x601a] = --dk_game.frame;
            call(0x00e0u);
            if (dk_game.reward_sound) --dk_game.reward_sound;
            if (dk_stage.motion.carrying) {
                input = (uint8_t)(DK_JUMP_EDGE | ((i & 32u) ? DK_LEFT : DK_RIGHT));
            }
            movement_tick(input);
            if (i == 19u) assert(dk_stage.motion.picked_up && dk_game.reward_sound == 64u);
            if (dk_stage.motion.carrying) ++swings;
            call(0x2ed4u);
            dk_hammer_tick();
            check_hammer();
            if (!dk_stage.hammer[slot].active) break;
        }
        assert(swings == 512u && dk_game.music == music);
        assert(!dk_stage.motion.carrying && !dk_stage.hammer[slot].held);
        assert(!dk_stage.hammer[slot].active && !dk_stage.hammer[slot].x);
    }
}

static void check_popup(void)
{
    check(0x6225u, dk_stage.motion.scored);
    check(0x6340u, dk_stage.popup_phase);
    check(0x6341u, dk_stage.popup_ticks);
    check(0x6342u, dk_stage.popup_kind);
    check(0x6085u, dk_game.reward_sound);
    check_region(0x6a30u, dk_sprites + 76u * 4u, 4u);
}

/* $1C20 runs the apex test and then draws the player. Start with a
 * previous, visible award to catch an accidental reset on a miss. */
static void probe_apex(void)
{
    cpu.memory[0x6225] = dk_stage.motion.scored = 0u;
    cpu.memory[0x6340] = dk_stage.popup_phase = 2u;
    cpu.memory[0x6341] = dk_stage.popup_ticks = 17u;
    cpu.memory[0x6342] = dk_stage.popup_kind = 3u;
    call(0x1c20u);
    dk_jump_score();
    dk_draw_player();
    check_popup();
    check_region(0x694cu, dk_sprites + 19u * 4u, 4u);
}

/* $2853 / $3E88. Sweep both input widths over all player positions.
 * Putting the barrel at Y zero also covers the wrap at distance 255.
 * Then exhaust all ten-slot occupancy masks, including reserved slots. */
static void test_popup(void)
{
    uint8_t spawn[16];
    unsigned i, keys, xy, mask, count, tick;
    start_board();
    memcpy(spawn, cpu.memory + 0x6200, sizeof(spawn));
    cpu.memory[0x6700] = dk_stage.barrel[0].active = 1u;
    cpu.memory[0x6703] = dk_stage.barrel[0].x = 128u;
    cpu.memory[0x6705] = dk_stage.barrel[0].y = 0u;
    for (keys = 0u; keys <= 1u; ++keys) {
        unsigned hits = 0u;
        cpu.memory[0x6010] = dk_game.input = keys ? DK_LEFT | DK_RIGHT : 0u;
        for (xy = 0u; xy < 65536u; ++xy) {
            cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(xy >> 8);
            cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)xy;
            probe_apex();
            hits += dk_stage.motion.scored;
        }
        assert(hits == (keys ? 41u : 13u) * 10u);
    }
    place_player(spawn, 0x3fu, 0xe2u);
    for (i = 0u; i < 10u; ++i) {
        cpu.memory[0x6703 + i * 32u] = dk_stage.barrel[i].x = 0x3fu;
        cpu.memory[0x6705 + i * 32u] = dk_stage.barrel[i].y = 0xf0u;
    }
    for (mask = 0u; mask < 1024u; ++mask) {
        count = 0u;
        for (i = 0u; i < 10u; ++i) {
            uint8_t state = (mask & (1u << i)) ? 1u : 2u;
            cpu.memory[0x6700 + i * 32u] = dk_stage.barrel[i].active = state;
            if (state == 1u) ++count;
        }
        probe_apex();
        check(0x6060u, (uint8_t)count);
    }

    /* $197A before $1980. Hold the barrels still and run real jumps,
     * including landing, task consumption and the exact sprite expiry. */
    for (count = 0u; count <= 3u; ++count) {
        place_player(spawn, 0x3fu, 0xf0u);
        cpu.memory[0x6340] = dk_stage.popup_phase = 0u;
        cpu.memory[0x6341] = dk_stage.popup_ticks = 0u;
        for (i = 0u; i < 10u; ++i)
            cpu.memory[0x6700 + i * 32u] = dk_stage.barrel[i].active = (uint8_t)(i < count);
        for (tick = 0u; tick < 87u; ++tick) {
            cpu.memory[0x6085] = dk_game.reward_sound = 0u;
            call(0x1dbdu);
            dk_popup_tick();
            check_popup();
            movement_tick(tick == 0u ? DK_JUMP_EDGE : 0u);
            check_popup();
            compare();
            drain();
            if (tick == 20u) assert(dk_stage.motion.scored == (count != 0u));
            if (count && tick == 21u) assert(dk_stage.popup_ticks == 64u);
            if (count && tick == 84u) assert(dk_sprites[76u * 4u] == 0x3fu);
            if (tick >= 85u) assert(!dk_sprites[76u * 4u] && !dk_stage.popup_phase);
        }
        assert(!dk_stage.motion.scored && !dk_stage.motion.airborne);
    }
}


/* $1DF5. A barrel smash reuses the explosion coordinates. Check every
 * random byte for both barrel colors, including the unchanged RNG state,
 * score task, sprite handoff, sound trigger and all 64 visible ticks. */
static void test_smash_popup(void)
{
    unsigned kind, random, tick;
    start_board();
    z80_store_word(&cpu, 0x6343u, 0x6a2cu);
    for (kind = 2u; kind <= 4u; kind += 2u) {
        unsigned awards[9] = {0u};
        for (random = 0u; random < 256u; ++random) {
            uint8_t slot = dk_game.write_slot;
            uint8_t points;
            cpu.memory[0x6018] = dk_game.random = (uint8_t)random;
            cpu.memory[0x6340] = dk_stage.popup_phase = 1u;
            cpu.memory[0x6342] = dk_stage.popup_kind = (uint8_t)kind;
            cpu.memory[0x6a2c] = dk_stage.smash_x = (uint8_t)(random + 1u);
            cpu.memory[0x6a2d] = dk_stage.smash_tile = 0x63u;
            cpu.memory[0x6a2e] = 0x0cu;
            cpu.memory[0x6a2f] = dk_stage.smash_y = (uint8_t)(255u - random);
            memcpy(dk_sprites + 75u * 4u, cpu.memory + 0x6a2cu, 4u);
            for (tick = 0u; tick <= 64u; ++tick) {
                cpu.memory[0x6085] = dk_game.reward_sound = 0u;
                call(0x1dbdu);
                dk_popup_tick();
                check_popup();
                check(0x6a2cu, dk_stage.smash_x);
                check_region(0x6a2cu, dk_sprites + 75u * 4u, 4u);
                check(0x6018u, dk_game.random);
            }
            compare();
            assert(!dk_stage.popup_phase && !dk_stage.popup_ticks);
            assert(dk_game.tasks[slot].kind == DK_SCORE);
            points = dk_game.tasks[slot].parameter;
            assert(points == 3u || points == 5u || points == 8u);
            ++awards[points];
            drain();
        }
        assert(awards[3] == (kind == 2u ? 256u : 64u));
        assert(awards[5] == (kind == 2u ? 0u : 128u));
        assert(awards[8] == (kind == 2u ? 0u : 64u));
    }
}


static void probe_strike(void)
{
    cpu.memory[0x6350] = dk_stage.smashing = 0u;
    call(0x281du);
    dk_hammer_contact();
    check(0x6350u, dk_stage.smashing);
    check(0x6354u, dk_stage.smash_slot);
    if (dk_stage.smashing) {
        assert(z80_word(&cpu, 0x6351u) == 0x6700u);
        check(0x6353u, 32u);
    }
}

/* $281D and $1E8C. Each hammer can be overhead or horizontal. Check
 * every possible contact edge, then all barrel occupancy masks. */
static void test_smash(void)
{
    unsigned i, mask, tick;
    start_board();
    cpu.memory[0x6700] = dk_stage.barrel[0].active = 1u;
    cpu.memory[0x6703] = dk_stage.barrel[0].x = 128u;
    cpu.memory[0x6705] = dk_stage.barrel[0].y = 128u;
    for (i = 0u; i < 4u; ++i) {
        unsigned x, y, hits = 0u, slot = i >> 1;
        unsigned base = 0x6680u + 16u * slot;
        dk_object_t *hammer = &dk_stage.hammer[slot];
        cpu.memory[base + 1u] = hammer->held = 1u;
        cpu.memory[base + 9u] = hammer->width = (i & 1u) ? 5u : 6u;
        cpu.memory[base + 10u] = hammer->height = (i & 1u) ? 6u : 3u;
        for (x = 118u; x <= 138u; ++x) {
            for (y = 118u; y <= 138u; ++y) {
                cpu.memory[base + 3u] = hammer->x = (uint8_t)x;
                cpu.memory[base + 5u] = hammer->y = (uint8_t)y;
                probe_strike();
                hits += dk_stage.smashing;
            }
        }
        assert(hits == ((i & 1u) ? 13u * 13u : 15u * 7u));
        cpu.memory[base + 1u] = hammer->held = 0u;
    }
    cpu.memory[0x6693] = dk_stage.hammer[1].x = 138u;
    cpu.memory[0x6695] = dk_stage.hammer[1].y = 138u;
    for (i = 0u; i < 10u; ++i) {
        cpu.memory[0x6703 + i * 32u] = dk_stage.barrel[i].x = 138u;
        cpu.memory[0x6705 + i * 32u] = dk_stage.barrel[i].y = 138u;
    }
    probe_strike();
    assert(!dk_stage.smashing);
    cpu.memory[0x6691] = dk_stage.hammer[1].held = 1u;
    for (mask = 0u; mask < 1024u; ++mask) {
        for (i = 0u; i < 10u; ++i) {
            uint8_t state = (mask & (1u << i)) ? 1u : 2u;
            cpu.memory[0x6700 + i * 32u] = dk_stage.barrel[i].active = state;
        }
        probe_strike();
    }

    /* The final mask puts all ten barrels in reach. Each strike
     * removes just the first one, leaving the rest ready for the next. */
    /* Replay complete interrupts. The popup clock runs before the
     * freeze, but movement and barrel timers must remain untouched. */
    for (i = 0u; i < 10u; ++i) {
        dk_barrel_t *barrel = &dk_stage.barrel[i];
        unsigned base = 0x6700u + 32u * i;
        cpu.memory[base + 21u] = barrel->blue = (uint8_t)(i & 1u);
        cpu.memory[base + 7u] = barrel->tile = barrel->blue ? 0x19u : 0x15u;
        cpu.memory[base + 8u] = barrel->color = barrel->blue ? 0x0cu : 0x0bu;
        dk_buffer_sprite((uint8_t)(32u + i), barrel->x, barrel->y, barrel->tile, barrel->color);
        memcpy(cpu.memory + 0x6980u + i * 4u, dk_sprites + (32u + i) * 4u, 4u);
        probe_strike();
        assert(dk_stage.smashing && dk_stage.smash_slot == i);
        for (tick = 0u; tick < 73u; ++tick) {
            frame(DK_RIGHT, 0u, 0u);
            check_display();
            check(0x6340u, dk_stage.popup_phase);
            check(0x6341u, dk_stage.popup_ticks);
            check(0x6342u, dk_stage.popup_kind);
            check(0x6345u, dk_stage.smash_phase);
            check(0x6346u, dk_stage.smash_ticks);
            check(0x6347u, dk_stage.smash_steps);
            check(0x6350u, dk_stage.smashing);
            assert(dk_stage.smashing == (tick < 72u));
        }
        assert(!barrel->active && dk_stage.popup_phase == 1u);
        assert(z80_word(&cpu, 0x6343u) == 0x6a2cu);
        call(0x1dbdu);
        dk_popup_tick();
        check_display();
        compare();
        drain();
    }
}

/* $2A85, $1F46. Cover all legal horizontal positions and all possible
 * rows, including the screen wrap. Seed nonzero fractions and velocities
 * to distinguish the reset on a drop from the no-change path. */
static void test_support(void)
{
    unsigned x, y, unsupported = 0u;
    start_board();
    for (x = 0x15u; x <= 0xeau; ++x) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)x;
        for (y = 0u; y < 256u; ++y) {
            cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)y;
            cpu.memory[0x6204] = dk_stage.player.sub_x = 77u;
            cpu.memory[0x6206] = dk_stage.player.sub_y = 22u;
            memset(cpu.memory + 0x6210, 0x42, 4u);
            dk_stage.motion.vx = dk_stage.motion.vy = 0x4242u;
            cpu.memory[0x6214] = dk_stage.motion.age = 9u;
            cpu.memory[0x6216] = dk_stage.motion.airborne = 0u;
            cpu.memory[0x621f] = dk_stage.motion.descending = 0u;
            call(0x2a85u);
            call(0x1f46u);
            dk_test_support();
            check_motion();
            unsupported += dk_stage.motion.airborne;
        }
    }
    assert(unsupported && unsupported < 214u * 256u);
}

/* $19B9. End-of-board takes priority over a simultaneous timeout.
 * Test both facing directions, the one-pixel boundary, the wrapping
 * 256-tick delay, and the extension until the player lands. */
static void test_finish(void)
{
    unsigned x, i;
    uint8_t spawn[16];
    start_board();
    memcpy(spawn, cpu.memory + 0x6200, sizeof(spawn));
    cpu.memory[0x6386] = dk_stage.timeout_phase = 1u;
    for (x = 0x7fu; x <= 0x80u; ++x) {
        place_player(spawn, (uint8_t)x, 0x30u);
        call(0x19b9u);
        dk_end_play();
        compare();
        check_display();
        assert(dk_game.phase == 22u && dk_stage.timeout_phase == 1u);
        cpu.memory[0x600a] = dk_game.phase = 12u;
    }
    place_player(spawn, 0x7fu, 0x31u);
    for (i = 0u; i < 261u; ++i) {
        cpu.memory[0x6216] = dk_stage.motion.airborne = (uint8_t)(i >= 256u && i < 260u);
        call(0x19b9u);
        dk_end_play();
        compare();
        check_display();
        assert(dk_game.phase == (i < 260u ? 12u : 13u));
    }
    assert(dk_game.wait_high == 64u && dk_stage.player.active);
}

/* $30ED. Check each difficulty against every frame byte. Start with
 * five empty slots, then busy slots with hammers and repeated requests. */
static void test_launch(void)
{
    unsigned frame_byte, difficulty;
    start_board();
    for (difficulty = 0u; difficulty <= 5u; ++difficulty) {
        cpu.memory[0x6380] = dk_stage.difficulty = (uint8_t)difficulty;
        for (frame_byte = 0u; frame_byte < 256u; ++frame_byte) {
            cpu.memory[0x601a] = dk_game.frame = (uint8_t)frame_byte;
            cpu.memory[0x6018] = dk_game.random = (uint8_t)(frame_byte ^ 0xf0u);
            cpu.memory[0x6217] = dk_stage.motion.carrying = (uint8_t)(frame_byte & 1u);
            cpu.memory[0x63a0] = dk_stage.fire_request = 1u;
            call(0x30edu);
            dk_fireballs();
            check(0x63a0u, dk_stage.fire_request);
            check(0x63a1u, dk_stage.fire_count);
            check_fireballs();
            check_region(0x69d0u, dk_sprites + 52u * 4u, 20u);
        }
        assert(dk_stage.fire_count == 5u);
    }
}

/* $281D saves a base address, stride and index for the next frame. */
static void probe_fire_strike(void)
{
    static const uint16_t base[] = {0x6700u, 0x6400u, 0x65a0u, 0x66a0u};
    static const uint8_t stride[] = {32u, 32u, 16u, 0u};
    cpu.memory[0x6350] = dk_stage.smashing = 0u;
    call(0x281du);
    dk_hammer_contact();
    check(0x6350u, dk_stage.smashing);
    check(0x6354u, dk_stage.smash_slot);
    if (dk_stage.smashing) {
        assert(dk_stage.smash_target < 4u);
        assert(z80_word(&cpu, 0x6351u) == base[dk_stage.smash_target]);
        check(0x6353u, stride[dk_stage.smash_target]);
    }
}

/* $2808, $2853. Check every contact edge and both jump widths.
 * Jump scoring combines all fifteen objects, even across the two lists. */
static void test_firehits(void)
{
    unsigned i, x, y, mask, count, tick, wait;
    start_board();
    cpu.memory[0x6400] = dk_stage.fireball[0].active = 1u;
    cpu.memory[0x6403] = dk_stage.fireball[0].x = 128u;
    cpu.memory[0x6405] = dk_stage.fireball[0].y = 128u;
    cpu.memory[0x6681] = dk_stage.hammer[0].held = 1u;
    cpu.memory[0x6689] = dk_stage.hammer[0].width = 5u;
    cpu.memory[0x668a] = dk_stage.hammer[0].height = 6u;
    for (x = 104u; x <= 152u; ++x) {
        for (y = 104u; y <= 138u; ++y) {
            cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)x;
            cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)y;
            cpu.memory[0x6200] = dk_stage.player.active = 1u;
            call(0x2808u);
            dk_player_contact();
            check(0x6200u, dk_stage.player.active);
            cpu.memory[0x6683] = dk_stage.hammer[0].x = (uint8_t)x;
            cpu.memory[0x6685] = dk_stage.hammer[0].y = (uint8_t)y;
            probe_fire_strike();
            cpu.memory[0x6010] = dk_game.input = 0u;
            probe_apex();
            cpu.memory[0x6010] = dk_game.input = DK_RIGHT;
            probe_apex();
        }
    }
    cpu.memory[0x6203] = dk_stage.player.x = 128u;
    cpu.memory[0x6205] = dk_stage.player.y = 116u;
    cpu.memory[0x6683] = dk_stage.hammer[0].x = 128u;
    cpu.memory[0x6685] = dk_stage.hammer[0].y = 128u;
    for (i = 0u; i < 10u; ++i) {
        cpu.memory[0x6703 + i * 32u] = dk_stage.barrel[i].x = 128u;
        cpu.memory[0x6705 + i * 32u] = dk_stage.barrel[i].y = 128u;
    }
    for (i = 0u; i < 5u; ++i) {
        cpu.memory[0x6403 + i * 32u] = dk_stage.fireball[i].x = 128u;
        cpu.memory[0x6405 + i * 32u] = dk_stage.fireball[i].y = 128u;
    }
    for (mask = 0u; mask < 32768u; ++mask) {
        count = 0u;
        for (i = 0u; i < 10u; ++i) {
            uint8_t state = (mask & (1u << i)) ? 1u : 2u;
            cpu.memory[0x6700 + i * 32u] = dk_stage.barrel[i].active = state;
            count += state & 1u;
        }
        for (i = 0u; i < 5u; ++i) {
            uint8_t state = (uint8_t)((mask >> (i + 10u)) & 1u);
            cpu.memory[0x6400 + i * 32u] = dk_stage.fireball[i].active = state;
            count += state;
        }
        probe_apex();
        check(0x6060u, (uint8_t)count);
        probe_fire_strike();
    }

    /* $1ED3 reads the animation timer for fireballs. Run the entire
     * freeze, sprite handoff and score task for every slot and timer. */
    start_board();
    cpu.memory[0x6691] = dk_stage.hammer[1].held = 1u;
    cpu.memory[0x6699] = dk_stage.hammer[1].width = 6u;
    cpu.memory[0x669a] = dk_stage.hammer[1].height = 3u;
    for (i = 0u; i < 5u; ++i) {
        dk_fireball_t *fire = &dk_stage.fireball[i];
        unsigned base = 0x6400u + i * 32u;
        cpu.memory[0x6693] = dk_stage.hammer[1].x = (uint8_t)(90u + i);
        cpu.memory[0x6695] = dk_stage.hammer[1].y = (uint8_t)(100u - i);
        cpu.memory[base + 3u] = fire->x = dk_stage.hammer[1].x;
        cpu.memory[base + 5u] = fire->y = dk_stage.hammer[1].y;
        for (wait = 0u; wait <= 2u; ++wait) {
            cpu.memory[base] = fire->active = 1u;
            cpu.memory[base + 21u] = fire->sprite_wait = (uint8_t)wait;
            call(0x34f3u);
            dk_buffer_sprite((uint8_t)(52u + i), fire->x, fire->y, fire->tile, fire->color);
            probe_fire_strike();
            assert(dk_stage.smashing && dk_stage.smash_target == DK_SMASH_FIRE &&
                   dk_stage.smash_slot == i);
            for (tick = 0u; tick < 73u; ++tick) {
                frame(DK_RIGHT, 0u, 0u);
                check_display();
                check(base, fire->active);
                assert(!fire->active && dk_stage.smashing == (tick < 72u));
                assert(dk_stage.popup_kind == (wait ? 4u : 2u));
            }
            call(0x1dbdu);
            dk_popup_tick();
            check_display();
            compare();
            drain();
        }
    }
}

/* Call the object dispatcher with a fireball just past launch. The
 * support check at $298C reads the slot pointer independently of IX. */
static void place_roamer(uint8_t x, uint8_t y, uint8_t direction, uint8_t pursuit)
{
    dk_fireball_t *f = &dk_stage.fireball[0];
    memset(cpu.memory + 0x6400, 0, 32u);
    memset(f, 0, sizeof(*f));
    z80_store_word(&cpu, 0x63c8u, 0x6400u);
    cpu.memory[0x6400] = f->active = 1u;
    cpu.memory[0x6403] = cpu.memory[0x640e] = f->x = f->base_x = x;
    cpu.memory[0x6405] = cpu.memory[0x640f] = f->y = f->base_y = y;
    cpu.memory[0x6407] = f->tile = 0x3du;
    cpu.memory[0x6408] = f->color = 1u;
    cpu.memory[0x6409] = f->width = 3u;
    cpu.memory[0x640a] = f->height = 2u;
    cpu.memory[0x640d] = f->direction = direction;
    cpu.memory[0x6416] = f->turn_wait = 1u;
    cpu.memory[0x6419] = f->pursuit = pursuit;
}

static void roam_tick(uint8_t random)
{
    cpu.memory[0x6018] = dk_game.random = random;
    call(0x3202u);
    dk_roam(&dk_stage.fireball[0]);
    check_fireballs();
    check(0x6018u, dk_game.random);
}

/* $320E..342B. Sweep every on-board X and every Y, including wrap,
 * in both directions and the zero-direction left step. Then approach
 * each ladder from both ends with and without pursuit, on either side
 * of the player. Long runs cover the full post-climb pause. */
static void test_roaming(void)
{
    unsigned x, y, direction, i, flags, tick, ladders = 0u;
    start_board();
    for (direction = 0u; direction <= 2u; ++direction) {
        for (x = 16u; x < 240u; ++x) {
            for (y = 0u; y < 256u; ++y) {
                place_roamer((uint8_t)x, (uint8_t)y, (uint8_t)direction, 0u);
                roam_tick(3u);
            }
        }
    }
    for (i = 0u; i < 21u; ++i) {
        if (!dk_stage.ladder_x[i]) continue;
        ++ladders;
        for (flags = 0u; flags < 8u; ++flags) {
            uint8_t feet = (flags & 1u) ? dk_stage.bottom[i] : dk_stage.top[i];
            cpu.memory[0x6205] = dk_stage.player.y = (flags & 4u) ? 0xf0u : 0x30u;
            place_roamer(dk_stage.ladder_x[i], (uint8_t)(feet - 8u), DK_RIGHT,
                         (uint8_t)(flags & 2u));
            for (tick = 0u; tick < 450u; ++tick)
                roam_tick((uint8_t)(tick * 29u));
        }
    }
    assert(ladders == 15u);
}

static void check_foreground(void)
{
    check(0x6380u, dk_stage.difficulty);
    check(0x6381u, dk_stage.difficulty_period);
    check(0x6383u, dk_stage.last_frame);
    check(0x6384u, dk_stage.difficulty_divider);
    check(0x62b8u, dk_stage.oil_delay);
    check(0x62b9u, dk_stage.ignite);
    check(0x62bau, dk_stage.oil_ticks);
    check(0x63a0u, dk_stage.fire_request);
    check_region(0x66a0u, &dk_stage.oil, sizeof(dk_stage.oil));
    check_region(0x6a28u, dk_sprites + 74u * 4u, 4u);
}

static void foreground_step(void)
{
    cpu.memory[0x601a] = --dk_game.frame;
    cpu.memory[0x6019] = ++dk_game.idle_counter;
    execute(0x02d1u, 0x02bdu);
    dk_foreground();
    check_foreground();
}

static void test_foreground(void)
{
    unsigned i, j;
    start_board();
    check_foreground();
    /* Isolate the board clock after spawn. Reissue the same idle pass
     * each frame so a duplicate update would advance the oil too soon. */
    for (i = 1u; i <= 300u; ++i) {
        if (i == 222u) cpu.memory[0x62b9] = dk_stage.ignite = 3u;
        foreground_step();
        execute(0x02d1u, 0x02bdu);
        dk_foreground();
        check_foreground();
        assert(dk_stage.oil.height == (i >= 223u && i < 287u ? 2u : 0u));
        assert(dk_stage.fire_request == (i >= 283u));
    }

    /* Check the board bit mask, active and smash gates, both idle
     * parities, and all four ignition states against the program. */
    for (i = 0u; i < 256u; ++i) {
        cpu.memory[0x6227] = dk_game.screen = (uint8_t)i;
        for (j = 0u; j < 32u; ++j) {
            cpu.memory[0x6200] = dk_stage.player.active = (j >> 1) & 1u;
            cpu.memory[0x6350] = dk_stage.smashing = (j >> 2) & 1u;
            cpu.memory[0x62b9] = dk_stage.ignite = j >> 3;
            cpu.memory[0x62b8] = dk_stage.oil_delay = 1u;
            foreground_step();
        }
    }

    /* All levels and every period byte, including the addition wrap. */
    cpu.memory[0x6200] = dk_stage.player.active = 0u;
    for (i = 0u; i < 256u; ++i) {
        cpu.memory[0x6229] = dk_game.active.level = (uint8_t)i;
        for (j = 0u; j < 256u; ++j) {
            cpu.memory[0x6384] = dk_stage.difficulty_divider = 0u;
            cpu.memory[0x6381] = dk_stage.difficulty_period = (uint8_t)j;
            foreground_step();
        }
    }
}

/* Climb all six ladders with hazards enabled. Each pair holds one input
 * for a fixed number of frames, starting at the ordinary one-player spawn.
 * Eight jumps and 1,376 ticks lead to 700 points and a 3,700 bonus. */
static void test_girder_clear(void)
{
    static const uint8_t route[][2] = {
        /* Ladder at X = 203. */
        {0u, 47u}, {DK_RIGHT, 8u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 216u}, {DK_UP, 9u}, {0u, 8u},
        {DK_UP, 47u},
        /* Ladder at X = 115. */
        {0u, 76u}, {DK_LEFT, 101u}, {DK_LEFT | DK_JUMP, 1u},
        {DK_LEFT, 39u}, {DK_UP, 2u}, {DK_RIGHT, 5u},
        {DK_UP, 10u}, {0u, 12u}, {DK_UP, 67u},
        /* Ladder at X = 131. */
        {DK_RIGHT, 22u}, {DK_UP, 76u},
        /* Ladder at X = 91. */
        {DK_LEFT, 17u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 45u},
        {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 13u}, {DK_UP, 2u},
        {DK_RIGHT, 50u}, {DK_UP, 66u},
        /* Ladder at X = 203. */
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 88u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 48u}, {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 75u},
        {DK_UP, 56u},
        /* Ladder at X = 147. */
        {DK_LEFT, 26u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 70u},
        {DK_UP, 67u},
    };
    unsigned i, j;
    start_board();
    for (i = 0u; i < sizeof(route) / sizeof(route[0]); ++i) {
        for (j = 0u; j < route[i][1]; ++j) {
            assert(dk_game.phase == 12u);
            frame(route[i][0], 0u, 0u);
            check_display();
        }
    }
    assert(dk_game.score[0] == 0x000700u && dk_game.bonus == 0x37u);
    assert(dk_game.phase == 22u);
    for (i = 1u; i <= 281u; ++i) {
        frame(0u, 0u, 0u);
        check(0x6388u, dk_stage.clear_phase);
        check_display();
        check_player(0x6228u, dk_game.active);
        if (i == 1u) assert(dk_game.tune == 7u && dk_game.tune_ticks == 3u);
        if (i == 105u) assert(dk_sprites[72u * 4u + 1u] == 0x77u);
        if (i < 233u) assert(dk_game.phase == 22u);
        else if (i < 281u) assert(dk_game.phase == 8u);
        if (i == 233u) {
            assert(dk_game.screen == 4u && dk_game.active.stage_index == 1u);
            assert(dk_game.score[0] == 0x004400u);
        }
    }
    assert(dk_game.phase == 10u && dk_game.active.height == 2u);
    assert(dk_game.tune == 2u && dk_game.tune_ticks == 3u);
}

static void check_rivet_fixtures(void)
{
    unsigned i;
    check_display();
    for (i = 0u; i < 2u; ++i)
        check_region(0x64a0u + i * 32u, &dk_stage.kong[i], 16u);
    for (i = 0u; i < 3u; ++i) check(0x6a0cu + i * 4u, dk_stage.prize_x[i]);
}

/* Enter the second US stage at the last tick of its height display.
 * The board initializer erases the old playfield and all actor records. */
static void start_rivets(void)
{
    unsigned i;
    start_board();
    dk_game.screen = cpu.memory[0x6227] = 4u;
    dk_game.active.stage_index = 1u;
    z80_store_word(&cpu, 0x622au, 0x3a66u);
    dk_game.phase = cpu.memory[0x600a] = 10u;
    dk_game.wait_high = cpu.memory[0x6009] = 1u;
    frame(0u, 0u, 0u);
    check_rivet_fixtures();
    assert(dk_game.phase == 11u && dk_game.wait_high == 64u);
    assert(dk_game.palette == 3u && dk_game.music == 11u);
    assert(dk_stage.fixtures[DK_RIVET_COUNT] == 8u);
    for (i = 0u; i < 64u; ++i) {
        frame(0u, 0u, 0u);
        check_rivet_fixtures();
    }
    assert(dk_game.phase == 12u && dk_stage.player.active == 1u);
    assert(dk_stage.player.x == 0x3fu && dk_stage.player.y == 0xf0u);
}

/* The rivet board counts one hit even when two fireballs overlap.
 * Also test the fixed pair of collision boxes under Kong. */
static void test_rivet_jump(void)
{
    unsigned i, xy;
    start_rivets();
    for (i = 0u; i < 2u; ++i) {
        unsigned base = 0x6400u + i * 32u;
        dk_fireball_t *f = &dk_stage.fireball[i];
        cpu.memory[base] = f->active = 1u;
        cpu.memory[base + 3u] = f->x = 80u;
        cpu.memory[base + 5u] = f->y = 120u;
    }
    for (xy = 0u; xy < 65536u; ++xy) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(xy >> 8);
        cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)xy;
        cpu.memory[0x6010] = dk_game.input = 0u;
        probe_apex();
        cpu.memory[0x6010] = dk_game.input = DK_LEFT;
        probe_apex();
    }
}

static void rivet_tick(void)
{
    call(0x1a33u);
    dk_remove_rivet();
    check_region(0x6290u, dk_stage.fixtures + DK_RIVET_COUNT, 10u);
    check(0x608au, dk_game.tune);
    check(0x608bu, dk_game.tune_ticks);
    check_popup();
}

/* $1A33. Sweep every X and Y, including the Y-1 wrap, every row
 * boundary, and both center pixels. Alternate standing and airborne. */
static void test_rivet_coordinates(void)
{
    unsigned xy;
    start_rivets();
    for (xy = 0u; xy < 65536u; ++xy) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(xy >> 8);
        cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)xy;
        cpu.memory[0x6216] = dk_stage.motion.airborne = (uint8_t)((xy ^ (xy >> 8)) & 1u);
        cpu.memory[0x6225] = dk_stage.motion.scored = 0u;
        cpu.memory[0x6340] = dk_stage.popup_phase = 0u;
        cpu.memory[0x6342] = dk_stage.popup_kind = 0u;
        cpu.memory[0x608a] = dk_game.tune = 0u;
        cpu.memory[0x608b] = dk_game.tune_ticks = 0u;
        memcpy(cpu.memory + 0x6290u, dk_stage_defaults + 16u, 10u);
        memcpy(dk_stage.fixtures + DK_RIVET_COUNT, dk_stage_defaults + 16u, 10u);
        rivet_tick();
    }
}


/* $2B53. Probe both feet on a cleared row, including landings on
 * the lip and glancing collisions that cancel horizontal motion. */
static void test_rivet_edges(void)
{
    uint8_t spawn[16];
    unsigned x, y, direction, hits = 0u, lands = 0u;
    start_rivets();
    memcpy(spawn, cpu.memory + 0x6200u, sizeof spawn);
    place_player(spawn, 0x4au, 0x50u);
    rivet_tick();
    assert(!dk_stage.fixtures[DK_RIVET_FIRST]);
    for (x = 0x40u; x < 0x58u; ++x) {
        for (y = 0x4cu; y < 0x5au; ++y) {
            for (direction = 0u; direction < 3u; ++direction) {
                uint16_t speed = !direction ? 0u : direction == 1u ? 0x80u : 0xff80u;
                place_player(spawn, (uint8_t)x, (uint8_t)y);
                dk_stage.motion.vx = speed;
                cpu.memory[0x6210] = (uint8_t)(speed >> 8);
                cpu.memory[0x6211] = (uint8_t)speed;
                cpu.memory[0x6214] = dk_stage.motion.age = 23u;
                cpu.memory[0x6216] = dk_stage.motion.airborne = 1u;
                cpu.memory[0x621f] = dk_stage.motion.descending = 1u;
                movement_tick(0u);
                if (!dk_stage.motion.age) ++hits;
                if (dk_stage.motion.landing) ++lands;
            }
        }
    }
    assert(hits && lands);
}

/* Walk and jump through all eight rivets in both directions. The
 * removal precedes the support test and the award is dispatched on
 * the following tick. After the last rivet even a timeout must wait. */
static void test_rivets(void)
{
    uint8_t spawn[16];
    unsigned mode, i, tick;
    test_rivet_coordinates();
    test_rivet_edges();
    for (mode = 0u; mode < 4u; ++mode) {
        uint8_t direction = (mode & 1u) ? DK_LEFT : DK_RIGHT;
        start_rivets();
        memcpy(spawn, cpu.memory + 0x6200u, sizeof spawn);
        rivet_tick();
        for (i = 0u; i < 8u; ++i) {
            uint8_t center = (i & 1u) ? 0xb3u : 0x4bu;
            uint8_t y = (uint8_t)(0x50u + (i >> 1) * 40u);
            uint8_t slot = dk_game.write_slot;
            place_player(spawn, (uint8_t)(center + (direction == DK_LEFT ? 10 : -10)), y);
            for (tick = 0u; tick < 60u; ++tick) {
                uint8_t input = direction;
                if (tick == 0u && (mode & 2u)) input |= DK_JUMP_EDGE;
                cpu.memory[0x608a] = dk_game.tune = 0u;
                cpu.memory[0x608b] = dk_game.tune_ticks = 0u;
                movement_tick(input);
                rivet_tick();
                call(0x2a85u);
                call(0x1f46u);
                dk_test_support();
                check_motion();
                check_region(0x7400u, dk_tiles, sizeof dk_tiles);
                if (!dk_stage.fixtures[DK_RIVET_FIRST + i]) break;
            }
            assert(tick < 60u && dk_stage.fixtures[DK_RIVET_COUNT] == 7u - i);
            assert(dk_stage.popup_phase == 1u && dk_stage.popup_kind == 1u);
            if (i == 7u) cpu.memory[0x6386] = dk_stage.timeout_phase = 1u;
            call(0x19b9u);
            dk_end_play();
            compare();
            check_region(0x694cu, dk_sprites + 19u * 4u, 4u);
            assert(dk_game.phase == (i == 7u ? 22u : 12u));
            call(0x1dbdu);
            dk_popup_tick();
            check_popup();
            assert(dk_game.tasks[slot].kind == DK_SCORE && dk_game.tasks[slot].parameter == 1u);
            drain();
            if (i == 7u) break;
            if (mode & 2u) {
                for (tick = 0u; dk_stage.motion.airborne; ++tick) {
                    assert(tick < 60u);
                    movement_tick(0u);
                    rivet_tick();
                }
                assert(dk_game.tune == 13u && dk_game.tune_ticks == 3u);
            }
            place_player(spawn, center, y);
            rivet_tick();
            call(0x2a85u);
            call(0x1f46u);
            dk_test_support();
            check_motion();
            assert(dk_stage.motion.airborne);
            for (tick = 0u; dk_stage.motion.airborne; ++tick) {
                assert(tick < 70u);
                movement_tick(0u);
                rivet_tick();
            }
            assert(!dk_stage.player.active);
            assert(dk_stage.fixtures[DK_RIVET_COUNT] == 7u - i);
            dk_stage.fixtures[DK_RIVET_CONTACT] = cpu.memory[0x6291] = 0u;
        }
    }
}

/* Grounded rivets request on removal. Airborne rivets defer the cue
 * to landing, unless the board has already ended. Sound runs one IRQ
 * before movement, so the latch reflects the previous frame's request. */
static void test_rivet_pulses(void)
{
    unsigned trial, tick;
    for (trial = 0u; trial < 4u; ++trial) {
        uint8_t spawn[16];
        unsigned jump = trial & 1u, last = trial & 2u;
        unsigned remove = jump ? 23u : 16u;
        unsigned request = jump ? 43u : remove;
        start_rivets();
        memcpy(spawn, cpu.memory + 0x6200, sizeof spawn);
        rivet_tick();
        place_player(spawn, 65u, 200u);
        if (last) cpu.memory[0x6290] = dk_stage.fixtures[DK_RIVET_COUNT] = 1u;
        for (tick = 1u; tick <= (last ? remove + 4u : request + 4u); ++tick) {
            uint8_t expected = 11u;
            if (tick > request && tick <= request + 3u) expected = 13u;
            if (last && tick > remove + 1u) expected = 14u;
            tune_output = reward_output = 0xffu;
            tune_reset = 0u;
            frame(DK_RIGHT | (jump && tick == 1u ? DK_JUMP : 0u), 0u, 0u);
            check_display();
            assert(tune_output == expected && !reward_output);
            assert(tune_reset == (last && tick == remove + 1u));
            if (tick == request) assert(dk_game.tune == 13u && dk_game.tune_ticks == 3u);
            if (last && tick == remove + 1u)
                assert(dk_game.tune == 14u && dk_game.tune_ticks == 3u);
        }
    }
}

/* $24EA, $2DDB, $30ED. Exercise both launch directions, the idle
 * counter left by the random draw, all five fireball limits and
 * the previous tick's belt movement. */
static void test_conveyor_enemies(void)
{
    unsigned i, tick, difficulty, xy;
    start_conveyors();
    for (difficulty = 1u; difficulty <= 5u; ++difficulty) {
        cpu.memory[0x6380] = dk_stage.difficulty = (uint8_t)difficulty;
        for (tick = 0u; tick < 1024u; ++tick) {
            uint8_t dx = !(tick & 1u) ? 0u : (tick & 256u ? 1u : 0xffu);
            cpu.memory[0x601a] = dk_game.frame = (uint8_t)(255u - tick);
            cpu.memory[0x6018] = dk_game.random = (uint8_t)(tick * 17u);
            cpu.memory[0x6019] = dk_game.idle_counter = (uint8_t)(tick * 5u);
            cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(tick >> 1);
            cpu.memory[0x62a3] = dk_stage.fixtures[DK_MIDDLE_DIRECTION] = tick & 512u ? 1u : 0xffu;
            cpu.memory[0x62a6] = dk_stage.fixtures[DK_BOTTOM_DIRECTION] = tick & 256u ? 1u : 0xffu;
            cpu.memory[0x63a4] = dk_stage.belt_left = dx;
            cpu.memory[0x63a5] = dk_stage.belt_right = (uint8_t)(0u - dx);
            cpu.memory[0x63a6] = dk_stage.belt_bottom = dx;
            call(0x30edu);
            dk_fireballs();
            check_fireballs();
            check(0x63a1u, dk_stage.fire_count);
            check_region(0x69d0u, dk_sprites + 52u * 4u, 20u);
            call(0x24eau);
            dk_pies();
            check(0x6018u, dk_game.random);
            check(0x6019u, dk_game.idle_counter);
            call(0x2ddbu);
            dk_request_fireball();
            check(0x63a0u, dk_stage.fire_request);
            check_conveyor_actors();
        }
        assert(dk_stage.fire_count == difficulty);
    }

    /* $28B0. Each pie can be jumped, struck or lethal. Keep one
     * fireball directly on a pie to check the order of the two lists. */
    for (i = 0u; i < 6u; ++i) {
        dk_object_t *pie = &dk_stage.pie[i];
        pie->active = 1u;
        pie->x = (uint8_t)(34u + 38u * i);
        pie->y = i & 1u ? 124u : 204u;
        pie->width = 8u;
        pie->height = 3u;
        memcpy(cpu.memory + 0x65a0u + 16u * i, pie, 16u);
    }
    cpu.memory[0x63a4] = dk_stage.belt_left = 0u;
    cpu.memory[0x63a5] = dk_stage.belt_right = 0u;
    cpu.memory[0x63a6] = dk_stage.belt_bottom = 0u;
    call(0x24eau);
    dk_pies();
    cpu.memory[0x6403] = dk_stage.fireball[0].x = dk_stage.pie[0].x;
    cpu.memory[0x6405] = dk_stage.fireball[0].y = dk_stage.pie[0].y;
    cpu.memory[0x6681] = dk_stage.hammer[0].held = 1u;
    cpu.memory[0x6689] = dk_stage.hammer[0].width = 5u;
    cpu.memory[0x668a] = dk_stage.hammer[0].height = 6u;
    for (xy = 0u; xy < 65536u; ++xy) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(xy >> 8);
        cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)xy;
        cpu.memory[0x6200] = dk_stage.player.active = 1u;
        call(0x2808u);
        dk_player_contact();
        check(0x6200u, dk_stage.player.active);
        cpu.memory[0x6010] = dk_game.input = 0u;
        probe_apex();
        cpu.memory[0x6010] = dk_game.input = DK_RIGHT;
        probe_apex();
        cpu.memory[0x6683] = dk_stage.hammer[0].x = dk_stage.player.x;
        cpu.memory[0x6685] = dk_stage.hammer[0].y = dk_stage.player.y;
        probe_fire_strike();
    }
    for (i = 0u; i < 5u; ++i)
        cpu.memory[0x6400u + i * 32u] = dk_stage.fireball[i].active = 0u;
    for (i = 0u; i < 7u; ++i) {
        dk_object_t *target = i == 6u ? &dk_stage.oil : &dk_stage.pie[i];
        cpu.memory[0x6683] = dk_stage.hammer[0].x = target->x;
        cpu.memory[0x6685] = dk_stage.hammer[0].y = target->y;
        probe_fire_strike();
        assert(dk_stage.smashing);
        for (tick = 0u; tick < 73u; ++tick) {
            call(0x1e96u);
            dk_smash_tick();
            check(0x6350u, dk_stage.smashing);
            check(0x6342u, dk_stage.popup_kind);
            check_region(0x66a0u, &dk_stage.oil, 16u);
            check_region(0x6a2cu, dk_sprites + 75u * 4u, 4u);
            check_conveyor_actors();
        }
        assert(!target->active);
    }
}

/* $2E04. Cover every launch offset and sprite animation phase. Fill all
 * ten slots, pause them for one tick and leave a request pending until
 * the first spring drops out. A reused sprite retains its last tile. */
static void test_springs(void)
{
    unsigned phase, tick, i, xy;
    start_elevators();
    cpu.memory[0x6019] = dk_game.idle_counter = 0u;
    for (phase = 0u; phase < 16u; ++phase) {
        for (tick = 0u; tick < 320u; ++tick) {
            cpu.memory[0x601a] = dk_game.frame = (uint8_t)(phase - tick);
            cpu.memory[0x6018] = dk_game.random = (uint8_t)(2u * tick);
            cpu.memory[0x6200] = dk_stage.player.active = tick != 4u;
            if (tick < 12u) cpu.memory[0x6396] = dk_stage.spring_request = 3u;
            cpu.memory[0x6083] = dk_game.coin_sound = 0u;
            cpu.memory[0x6084] = dk_game.fall_sound = 0u;
            call(0x2e04u);
            dk_springs();
            check(0x6018u, dk_game.random);
            check(0x6083u, dk_game.coin_sound);
            check(0x6084u, dk_game.fall_sound);
            check_elevator_actors();
            if (!tick) assert(dk_stage.spring[0].x == (uint8_t)(phase - 8u));
            if (tick == 11u) assert(dk_stage.spring_request == 3u);
        }
        assert(!dk_stage.spring_request);
        for (i = 0u; i < 10u; ++i) assert(!dk_stage.spring[i].active);
    }

    /* $28E0. Overlap the first pair so a jump across both still scores
     * a single hit. Sweep the player and both jump widths past all ten
     * springs and the two fireballs already on the board. */
    for (i = 0u; i < 10u; ++i) {
        dk_spring_t *spring = &dk_stage.spring[i];
        unsigned base = 0x6500u + 16u * i;
        unsigned row = i ? i : 1u;
        cpu.memory[base] = spring->active = 1u;
        cpu.memory[base + 3u] = spring->x = (uint8_t)(row * 25u);
        cpu.memory[base + 5u] = spring->y = (uint8_t)(row * 24u);
    }
    for (xy = 0u; xy < 65536u; ++xy) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(xy >> 8);
        cpu.memory[0x6205] = dk_stage.player.y = (uint8_t)xy;
        cpu.memory[0x6200] = dk_stage.player.active = 1u;
        call(0x2808u);
        dk_player_contact();
        check(0x6200u, dk_stage.player.active);
        cpu.memory[0x6010] = dk_game.input = 0u;
        probe_apex();
        cpu.memory[0x6010] = dk_game.input = DK_RIGHT;
        probe_apex();
    }
}

/* $2DDB, $34B9. Rivets schedule new opponents from the frame clock.
 * Sweep all request gates, both sides of the player and every idle
 * counter. A reused slot keeps its bob, facing and animation timing. */
static void test_rivet_fireballs(void)
{
    dk_fireball_t *f = &dk_stage.fireball[0];
    unsigned level, active, tick, i, flags, ladders = 0u;
    start_rivets();
    for (level = 0u; level <= 5u; ++level) {
        cpu.memory[0x6380] = dk_stage.difficulty = (uint8_t)level;
        for (active = 0u; active <= 1u; ++active) {
            cpu.memory[0x6200] = dk_stage.player.active = (uint8_t)active;
            for (tick = 0u; tick < 256u; ++tick) {
                cpu.memory[0x601a] = dk_game.frame = (uint8_t)tick;
                cpu.memory[0x63a0] = dk_stage.fire_request = 0u;
                call(0x2ddbu);
                dk_request_fireball();
                check(0x63a0u, dk_stage.fire_request);
            }
        }
    }
    z80_store_word(&cpu, 0x63c8u, 0x6400u);
    cpu.memory[0x6400] = f->active = 1u;
    cpu.memory[0x6407] = f->tile = 0xceu;
    cpu.memory[0x6413] = f->bob = 11u;
    cpu.memory[0x6415] = f->sprite_wait = 2u;
    for (i = 0u; i < 65536u; ++i) {
        cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(i >> 8);
        cpu.memory[0x6019] = dk_game.idle_counter = (uint8_t)i;
        cpu.memory[0x640d] = f->direction = DK_LEFT;
        cpu.memory[0x6418] = f->launch = 1u;
        cpu.memory[0x641c] = f->pause = 15u;
        call(0x3202u);
        dk_launch(f);
        check_fireballs();
    }

    /* $33A1 permits the top ladder entries on the rivet board.
     * Run up, down and off both ends with all pursuit settings. */
    for (i = 0u; i < 21u; ++i) {
        if (!dk_stage.ladder_x[i]) continue;
        ++ladders;
        for (flags = 0u; flags < 8u; ++flags) {
            uint8_t feet = (flags & 1u) ? dk_stage.bottom[i] : dk_stage.top[i];
            cpu.memory[0x6205] = dk_stage.player.y = (flags & 4u) ? 0xf0u : 0x30u;
            place_roamer(dk_stage.ladder_x[i], (uint8_t)(feet - 8u), DK_RIGHT,
                         (uint8_t)(flags & 2u));
            cpu.memory[0x6407] = f->tile = 0x4du;
            cpu.memory[0x6409] = f->width = 4u;
            cpu.memory[0x640a] = f->height = 1u;
            for (tick = 0u; tick < 450u; ++tick)
                roam_tick((uint8_t)(tick * 29u));
        }
    }
    assert(ladders == 14u);

    /* $198C before $1995. A request from this tick is consumed by a
     * later movement tick. Compare all five sprites as the slots fill. */
    for (level = 0u; level <= 5u; ++level) {
        start_rivets();
        cpu.memory[0x6380] = dk_stage.difficulty = (uint8_t)level;
        for (tick = 0u; tick < 1536u; ++tick) {
            cpu.memory[0x601a] = dk_game.frame = (uint8_t)(0u - tick);
            cpu.memory[0x6019] = dk_game.idle_counter = (uint8_t)(tick ^ (tick >> 6));
            cpu.memory[0x6018] = dk_game.random = (uint8_t)(tick * 17u);
            cpu.memory[0x6203] = dk_stage.player.x = (uint8_t)(tick >> 2);
            cpu.memory[0x6217] = dk_stage.motion.carrying = (uint8_t)((tick >> 5) & 1u);
            call(0x30edu);
            dk_fireballs();
            check(0x63a0u, dk_stage.fire_request);
            check(0x63a1u, dk_stage.fire_count);
            check_fireballs();
            check_region(0x69d0u, dk_sprites + 52u * 4u, 20u);
            call(0x2ddbu);
            dk_request_fireball();
            check(0x63a0u, dk_stage.fire_request);
        }
        assert(dk_stage.fire_count == 5u);
    }
}

/* Let the original and the C game run the preview's foreground schedule.
 * Start at the ordinary rivet spawn and leave the stick alone. No edits
 * to the random byte, fireball records or ladder coordinates. */
static void test_rivet_timing(void)
{
    unsigned clocks = 0u, entrances = 0u, arrivals = 0u;
    start_rivets();
    for (unsigned tick = 0; tick < 1800u; ++tick) {
        uint8_t previous = dk_stage.fire_count;
        frame(0u, 0u, 0u);
        assert(dk_game.phase == 12u);
        for (unsigned n = extra_idle_passes(&clocks); n; --n) {
            execute(0x02bdu, 0x02c7u);
            idle();
        }
        check_rivet_fixtures();
        if (dk_stage.fire_count > previous) {
            uint8_t y = dk_stage.fireball[previous].base_y;
            assert(y >= 120u && y <= 240u && y % 40u == 0u);
            entrances |= 1u << ((y - 120u) / 40u);
        }
        for (unsigned i = 0; i < 5u; ++i) {
            const dk_fireball_t *fire = &dk_stage.fireball[i];
            if (fire->active && fire->direction == DK_FIRE_DESCEND &&
                fire->base_y + 8u == fire->ladder_end) arrivals |= 1u << i;
        }
    }
    assert(entrances == 15u && arrivals != 0u);
}

static void test_rivet_clear(void)
{
    static const uint8_t last_board[3] = {1u, 4u, 19u};
    static const uint8_t next_board[3] = {2u, 5u, 14u};
    unsigned trial, i;
    for (trial = 0u; trial < 3u; ++trial) {
        start_board();
        cpu.memory[0x6227] = dk_game.screen = 4u;
        cpu.memory[0x6229] = dk_game.active.level = (uint8_t)(trial + 1u);
        dk_game.active.stage_index = last_board[trial];
        z80_store_word(&cpu, 0x622au, (uint16_t)(0x3a65u + dk_game.active.stage_index));
        cpu.memory[0x6290] = dk_stage.fixtures[DK_RIVET_COUNT] = 0u;
        cpu.memory[0x6203] = dk_stage.player.x = trial ? 0x80u : 0x7fu;
        call(0x1da6u);
        dk_draw_player();
        call(0x19b9u);
        dk_end_play();
        assert(dk_game.phase == 22u);
        for (i = 1u; i <= 769u; ++i) {
            frame(0u, 0u, 0u);
            check(0x6388u, dk_stage.clear_phase);
            check_display();
            check_player(0x6228u, dk_game.active);
            if (i == 1u) assert(dk_game.tune == 14u && dk_game.tune_ticks == 3u);
            if (i == 193u) assert(dk_game.fall_sound == 3u);
            if (i == 289u) assert(dk_game.impact == 3u);
            if (i == 321u) assert(dk_sprites[19u * 4u] == (trial ? 0x9fu : 0x5fu));
            if (i == 353u) assert(dk_game.tune == (trial == 1u ? 5u : 12u));
            if (i < 545u) assert(dk_game.phase == 22u);
            else if (i < 769u) assert(dk_game.phase == 8u);
            if (i == 545u) {
                assert(dk_game.screen == 1u && dk_game.active.stage_index == next_board[trial]);
                assert(dk_game.score[0] == 0x005000u);
                assert(dk_game.active.height == 0u && dk_game.active.level == trial + 2u);
            }
        }
        assert(dk_game.phase == 10u && dk_game.active.height == 1u);
        assert(dk_game.tune == 2u && dk_game.tune_ticks == 3u);
        /* The next level starts back on the girders. */
        for (i = 0u; i < 224u; ++i) {
            frame(0u, 0u, 0u);
            check_display();
        }
        assert(dk_game.phase == 12u && dk_game.screen == 1u && dk_stage.player.active);
    }
}

/* $2ED4, $2808, $281D. A horizontal swing leaves space between the
 * player and hammer. Sweep both sides of each real downswing. */
static void test_hammer_gap(void)
{
    unsigned side, fire, x;
    start_board();
    cpu.memory[0x6203] = dk_stage.player.x = 128u;
    cpu.memory[0x6205] = dk_stage.player.y = 128u;
    cpu.memory[0x6217] = dk_stage.motion.carrying = 1u;
    cpu.memory[0x6705] = dk_stage.barrel[0].y = 128u;
    cpu.memory[0x6405] = dk_stage.fireball[0].y = 128u;
    for (side = 0u; side < 2u; ++side) {
        cpu.memory[0x6207] = dk_stage.player.tile = side ? 0x80u : 0u;
        cpu.memory[0x6681] = dk_stage.hammer[0].held = !side;
        cpu.memory[0x6691] = dk_stage.hammer[1].held = (uint8_t)side;
        cpu.memory[0x6394] = dk_stage.hammer_age = 8u;
        call(0x1da6u);
        dk_draw_player();
        call(0x2ed4u);
        dk_hammer_tick();
        check_hammer();
        assert(dk_stage.hammer[side].x == (side ? 144u : 112u));
        for (fire = 0u; fire < 2u; ++fire) {
            cpu.memory[0x6700] = dk_stage.barrel[0].active = !fire;
            cpu.memory[0x6400] = dk_stage.fireball[0].active = (uint8_t)fire;
            for (x = 0u; x < 256u; ++x) {
                int distance = side ? (int)x - 128 : 128 - (int)x;
                int width = fire ? 3 : 2;
                cpu.memory[0x6703] = dk_stage.barrel[0].x = (uint8_t)x;
                cpu.memory[0x6403] = dk_stage.fireball[0].x = (uint8_t)x;
                cpu.memory[0x6200] = dk_stage.player.active = 1u;
                call(0x2808u);
                dk_player_contact();
                check(0x6200u, dk_stage.player.active);
                probe_fire_strike();
                assert(dk_stage.player.active == (abs(distance) >= 4 + width));
                assert(dk_stage.smashing == (abs(distance - 16) < 5 + width));
            }
        }
    }
}

/* Cover all 32 clock positions with and without a credit, then
 * check the two-player case with either player taking a turn. */
static void test_score_labels(void)
{
    unsigned mode, tick;
    for (mode = 0u; mode < 4u; ++mode) {
        boot(0x80u);
        if (mode) {
            frame(0u, 0u, DK_COIN);
            frame(0u, 0u, 0u);
        }
        /* A real second turn has already cleared the blank score tiles. */
        if (mode == 3u) set_score(1u, 0u);
        dk_game.two_player = cpu.memory[0x600f] = mode >= 2u;
        dk_game.score_player = cpu.memory[0x600d] = mode == 3u;
        for (tick = 0u; tick < 64u; ++tick) {
            frame(0u, 0u, 0u);
            check_idle_screen();
        }
    }
}

/* Continue the input-only girder route through level two's first spawn.
 * On the upper pair of beams, climb to the left prize, double back down
 * the inner ladder and jump across the newly opened gap. This avoids
 * crossing the center of the top beam while Kong is still standing. */
static void test_first_level(void)
{
    static const uint16_t route[][2] = {
        {DK_LEFT, 54u}, {DK_UP, 97u}, {DK_RIGHT, 286u}, {DK_UP, 96u},
        {DK_LEFT, 262u}, {DK_UP, 96u}, {DK_RIGHT, 10u}, {DK_UP, 96u},
        {DK_RIGHT, 46u}, {DK_DOWN, 77u}, {DK_LEFT, 30u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 226u}, {DK_UP, 96u}, {DK_LEFT, 36u}
    };
    unsigned i, j;
    test_girder_clear();
    for (i = 0u; i < 224u; ++i) {
        frame(0u, 0u, 0u);
        check_rivet_fixtures();
    }
    assert(dk_game.phase == 12u && dk_game.screen == 4u);
    for (i = 0u; i < sizeof route / sizeof route[0]; ++i) {
        for (j = 0u; j < route[i][1]; ++j) {
            assert(dk_game.phase == 12u);
            frame((uint8_t)route[i][0], 0u, 0u);
            check_rivet_fixtures();
        }
    }
    assert(dk_game.phase == 22u && !dk_stage.fixtures[DK_RIVET_COUNT]);
    assert(dk_stage.player.x == 178u && dk_stage.player.y == 80u);
    assert(!dk_stage.prize_x[0] && dk_stage.prize_x[1] && !dk_stage.prize_x[2]);
    assert(dk_game.score[0] == 0x005700u && dk_game.bonus == 0x38u);
    for (i = 1u; i <= 993u; ++i) {
        frame(0u, 0u, 0u);
        check(0x6388u, dk_stage.clear_phase);
        check_display();
        check_player(0x6228u, dk_game.active);
        if (i == 1u) assert(dk_game.score[0] == 0x005800u);
        if (i == 545u) assert(dk_game.score[0] == 0x009600u);
    }
    assert(dk_game.phase == 12u && dk_game.screen == 1u && dk_stage.player.active);
    assert(dk_game.active.level == 2u && dk_game.active.lives == 4u);
}

/* Continue from the real level-two spawn. These are cabinet input
 * runs including the waits on the ladders and between the springs.
 * Neither route needs practice protection or a state edit. */
static void test_second_level(void)
{
    static const uint8_t girders[][2] = {
        {DK_RIGHT, 210u}, {DK_UP, 49u}, {0u, 10u}, {DK_UP, 8u}, {DK_LEFT, 66u},
        {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 78u}, {DK_UP, 45u}, {0u, 10u},
        {DK_UP, 32u}, {DK_RIGHT, 22u}, {DK_UP, 55u}, {0u, 41u}, {DK_UP, 21u},
        {DK_LEFT, 23u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 49u}, {DK_UP, 55u},
        {0u, 32u}, {DK_UP, 12u}, {0u, 5u}, {DK_RIGHT, 12u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 141u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 38u}, {DK_LEFT, 8u}, {DK_UP, 55u}, {0u, 14u}, {DK_UP, 1u},
        {DK_LEFT, 5u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 47u},
        {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 57u}, {DK_UP, 55u}, {0u, 42u},
        {DK_UP, 11u},
    };
    static const uint8_t elevators[][2] = {
        {DK_RIGHT, 8u}, {DK_UP, 100u}, {DK_RIGHT, 12u}, {DK_UP, 145u},
        {DK_RIGHT, 6u}, {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 49u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 80u}, {0u, 50u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 43u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 76u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 42u},
        {DK_UP, 85u}, {0u, 51u}, {DK_LEFT, 48u}, {DK_UP, 77u}
    };
    unsigned board, i, tick;
    test_first_level();
    for (board = 0u; board < 2u; ++board) {
        const uint8_t (*route)[2] = board ? elevators : girders;
        unsigned runs = board ? sizeof elevators / sizeof elevators[0]
                              : sizeof girders / sizeof girders[0];
        unsigned exit_ticks = board ? 513u : 505u;
        for (i = 0u; i < runs; ++i) {
            for (tick = 0u; tick < route[i][1]; ++tick) {
                assert(dk_game.phase == 12u);
                frame(route[i][0], 0u, 0u);
                check_display();
                if (board) check_elevator_actors();
            }
        }
        assert(dk_game.phase == 22u && dk_stage.player.y == 48u);
        for (tick = 1u; tick <= exit_ticks; ++tick) {
            frame(0u, 0u, 0u);
            check_display();
            check_player(0x6228u, dk_game.active);
            if (tick == exit_ticks - 224u) {
                assert(dk_game.phase == 10u && dk_game.wait_high == 160u);
                assert(dk_game.active.height == 2u + board);
            }
            if (!board && tick > exit_ticks - 65u) check_elevator_actors();
        }
        assert(dk_game.screen == 3u + board && dk_game.phase == 12u);
        assert(dk_game.active.level == 2u && dk_game.active.lives == 4u);
        assert(dk_game.score[0] == (board ? 0x020100u : 0x014900u));
    }
}

/* Finish the second set of rivets, then climb from level three's
 * girders to the conveyors. The right ladder must extend before the
 * last climb. The 75 m card then selects the elevators. */
static void test_conveyor_route(void)
{
    static const uint8_t rivets[][2] = {
        {DK_LEFT, 54u}, {DK_UP, 97u}, {0u, 36u}, {DK_RIGHT, 49u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 62u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 132u}, {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 51u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 50u}, {DK_UP, 29u}, {0u, 64u}, {DK_UP, 67u},
        {DK_LEFT, 10u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 47u}, {DK_LEFT | DK_JUMP, 1u},
        {DK_LEFT, 42u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 4u}, {DK_LEFT | DK_JUMP, 1u},
        {DK_LEFT, 147u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 69u}, {DK_UP, 96u},
        {DK_RIGHT, 10u}, {DK_UP, 96u}, {DK_RIGHT, 46u}, {DK_DOWN, 29u}, {0u, 76u},
        {DK_DOWN, 48u}, {DK_LEFT, 29u}, {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 116u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 63u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 74u}, {DK_UP, 96u}, {DK_LEFT, 14u}, {DK_LEFT | DK_JUMP, 1u},
        {DK_LEFT, 29u},
    };

    static const uint8_t girders[][2] = {
        {DK_RIGHT, 18u}, {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 121u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 56u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 59u}, {DK_UP, 55u}, {0u, 10u}, {DK_UP, 1u}, {DK_LEFT, 32u},
        {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 63u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 62u},
        {0u, 9u}, {DK_UP, 8u}, {0u, 13u}, {DK_UP, 68u}, {0u, 2u}, {DK_RIGHT, 22u},
        {DK_UP, 27u}, {0u, 6u}, {DK_UP, 49u}, {DK_LEFT, 3u}, {DK_LEFT | DK_JUMP, 1u},
        {DK_LEFT, 69u}, {DK_UP, 67u}, {DK_RIGHT, 2u}, {DK_RIGHT | DK_JUMP, 1u},
        {DK_RIGHT, 67u}, {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 73u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 69u}, {0u, 34u}, {DK_UP, 55u}, {0u, 16u},
        {DK_UP, 1u}, {DK_LEFT, 12u}, {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 54u},
        {DK_LEFT | DK_JUMP, 1u}, {DK_LEFT, 41u}, {DK_RIGHT, 5u}, {DK_UP, 55u}, {0u, 24u},
        {DK_UP, 11u},
    };

    static const uint8_t conveyors[][2] = {
        {DK_RIGHT, 138u}, {DK_UP, 100u}, {DK_RIGHT, 80u}, {DK_UP, 100u},
        {DK_LEFT, 12u}, {0u, 1u}, {DK_UP, 98u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 46u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 46u},
        {DK_RIGHT | DK_JUMP, 1u}, {DK_RIGHT, 126u}, {DK_UP, 98u}
    };
    static const struct {
        const uint8_t (*input)[2];
        unsigned runs, exit_ticks;
        uint8_t screen;
        uint32_t score;
    } stages[] = {
        {rivets, sizeof rivets / sizeof *rivets, 993u, 1u, 0x026600u},
        {girders, sizeof girders / sizeof *girders, 505u, 2u, 0x033100u},
        {conveyors, sizeof conveyors / sizeof *conveyors, 555u, 3u, 0x039900u}
    };
    unsigned board, i, tick;
    test_second_level();
    for (board = 0u; board < sizeof stages / sizeof *stages; ++board) {
        const uint8_t (*input)[2] = stages[board].input;
        for (i = 0u; i < stages[board].runs; ++i) {
            for (tick = 0u; tick < input[i][1]; ++tick) {
                assert(dk_game.phase == 12u);
                frame(input[i][0], 0u, 0u);
                check_display();
                if (board == 2u) check_conveyor_actors();
            }
        }
        assert(dk_game.phase == 22u);
        if (board == 2u) assert(dk_stage.player.x == 218u && dk_stage.player.y == 80u);
        for (tick = 1u; tick <= stages[board].exit_ticks; ++tick) {
            frame(0u, 0u, 0u);
            check_display();
            check(0x6388u, dk_stage.clear_phase);
            if (tick + 224u == stages[board].exit_ticks) {
                assert(dk_game.phase == 10u && dk_game.active.height == board + 1u);
                assert(dk_game.wait_high == 160u && dk_game.tune == 2u);
            }
        }
        assert(dk_game.screen == stages[board].screen && dk_game.phase == 12u);
        assert(dk_game.active.level == 3u && dk_game.active.lives == 4u);
        assert(dk_game.score[0] == stages[board].score);
    }
}

/* $12F2..1614, $196B. An end-of-turn interrupt still runs the foreground
 * queue and idle loop. Compare the stored scores and saved player state
 * as well as the full tile and sprite buffers, even during a blank frame. */
static void turn_frame(uint8_t first, uint8_t second, uint8_t switches)
{
    unsigned row;
    frame(first, second, switches);
    check(0x6046u, dk_game.saved[0].height);
    check(0x6047u, dk_game.saved[0].last_stage);
    check(0x604eu, dk_game.saved[1].height);
    check(0x604fu, dk_game.saved[1].last_stage);
    check(0x6082u, dk_game.impact);
    check(0x6088u, dk_game.death_sound);
    check(0x6089u, dk_game.music);
    check(0x608au, dk_game.tune);
    check(0x608bu, dk_game.tune_ticks);
    check(0x622eu, dk_game.active.height);
    check(0x622fu, dk_game.active.last_stage);
    check(0x7d86u, dk_game.palette & 1u);
    check(0x7d87u, dk_game.palette >> 1);
    for (row = 0; row < 5u; ++row) {
        unsigned base = 0x6100u + row * 34u;
        check_region(base + 15u, dk_ranks[row].name, 3u);
        check(base + 28u, dk_ranks[row].pending);
        check_score(base + 29u, dk_ranks[row].score);
    }
    if (dk_game.phase == 21u && dk_game.wait_high) {
        check(0x6030u, dk_entry.repeat);
        check(0x6031u, dk_entry.hidden);
        check(0x6032u, dk_entry.blink);
        check(0x6033u, dk_entry.seconds);
        check(0x6034u, dk_entry.ticks);
        check(0x6035u, dk_entry.cursor);
        assert(z80_word(&cpu, 0x6036u) == 0x75e8u - 32u * dk_entry.length);
        assert(z80_word(&cpu, 0x6038u) == 0x611cu + 34u * dk_entry.row);
        assert(z80_word(&cpu, 0x603au) == 0x610fu + 34u * dk_entry.row);
    }
    check_region(0x6900u, dk_sprites, sizeof dk_sprites);
    check_region(0x7400u, dk_tiles, sizeof dk_tiles);
    if (dk_game.phase >= 11u) check_motion();
    record_display();
}

/* Keep the original level-three run going. Holding Right walks off the
 * first ledge four times. 39,900 is earned entirely with cabinet inputs. */
static void test_name_replay(void)
{
    static const uint8_t edit[][2] = {
        {0, 1}, {DK_JUMP, 2},                            /* A, held */
        {0, 1}, {DK_LEFT, 1}, {0, 1}, {DK_LEFT, 1},     /* wrap to DEL */
        {DK_JUMP, 1}, {0, 1}, {DK_JUMP, 1},             /* erase twice */
        {0, 1}, {DK_RIGHT, 1}, {0, 1}, {DK_RIGHT, 21},  /* END to C */
        {DK_JUMP, 1}, {0, 1}, {DK_LEFT, 1}, {DK_JUMP, 1},
        {0, 1}, {DK_LEFT, 1}, {DK_JUMP, 1},             /* CBA */
        {0, 1}, {DK_JUMP, 1},                           /* fourth ignored */
        {0, 1}, {DK_LEFT, 1}, {DK_JUMP, 1}              /* END */
    };
    unsigned tick, i;
    assert(dk_game.active.lives == 4u && dk_game.score[0] == 0x039900u);
    for (tick = 1u; tick <= 2272u; ++tick) {
        turn_frame(dk_game.phase == 12u ? DK_RIGHT : 0u, 0u, 0u);
        if (tick == 2079u) assert(dk_game.phase == 16u && dk_game.wait_high == 192u);
        if (tick == 2271u) assert(dk_game.phase == 20u && dk_game.wait_high == 1u);
    }
    assert(dk_game.phase == 21u && dk_ranks[0].pending == 1u);
    for (i = 0u; i < sizeof edit / sizeof *edit; ++i) {
        for (tick = 0u; tick < edit[i][1]; ++tick) {
            assert(dk_game.phase == 21u);
            turn_frame(edit[i][0], 0u, 0u);
        }
    }
    assert(dk_game.phase == 20u && dk_game.wait_high == 128u);
    assert(!memcmp(dk_ranks[0].name, "\x13\x12\x11", 3u));
    for (tick = 0u; tick < 128u; ++tick) turn_frame(0u, 0u, 0u);
    assert(dk_game.mode == DK_ATTRACT && dk_game.no_credits);
    turn_frame(0u, 0u, 0u);
    turn_frame(0u, 0u, DK_COIN);
    turn_frame(0u, 0u, 0u);
    assert(dk_game.mode == DK_WAIT_START && dk_game.credits == 1u);
    assert(dk_ranks[0].score == 0x039900u && !dk_ranks[0].pending);
}

/* A fresh upright game, with no writes to either machine's state. The
 * barrel reaches each stationary player on tick 198 of all six lives. */
static void test_turn_replay(void)
{
    unsigned i, spawns = 0u, ticks = frames;
    boot(0x80u);
    for (i = 0u; i < 2u; ++i) {
        turn_frame(0u, 0u, DK_COIN);
        turn_frame(0u, 0u, 0u);
    }
    turn_frame(0u, 0u, DK_START_TWO);
    while (dk_game.mode == DK_PLAYING) {
        uint8_t phase = dk_game.phase;
        assert(frames - ticks < 7003u);
        turn_frame(0u, 0u, 0u);
        if (phase == 11u && dk_game.phase == 12u) {
            assert(dk_game.turn == (spawns & 1u));
            assert(dk_game.active.lives == 3u - spawns / 2u);
            ++spawns;
        }
    }
    assert(spawns == 6u && frames - ticks == 7003u);
    assert(dk_game.mode == DK_ATTRACT && !dk_game.turn && dk_game.two_player);
    turn_frame(0u, 0u, 0u);
}

/* Resume player one on the level-three elevators while player two still
 * has the opening climb. Seed only the saved progress. Use real falls,
 * barrel contact and turn changes to catch a shared board or height. */
static void test_different_boards(void)
{
    unsigned i, turn;
    boot(0x80u);
    for (i = 0; i < 2u; ++i) {
        turn_frame(0u, 0u, DK_COIN);
        turn_frame(0u, 0u, 0u);
    }
    turn_frame(0u, 0u, DK_START_TWO);
    assert(dk_game.mode == DK_PLAYING && !dk_game.phase);
    dk_game.saved[0].level = cpu.memory[0x6041] = 3u;
    dk_game.saved[0].stage_index = 7u;
    z80_store_word(&cpu, 0x6042u, 0x3a6cu);
    dk_game.saved[0].new_game = cpu.memory[0x6044] = 0u;
    dk_game.saved[0].height = cpu.memory[0x6046] = 3u;
    dk_game.saved[0].last_stage = cpu.memory[0x6047] = 0x6cu;
    for (turn = 0; turn < 4u; ++turn) {
        unsigned player = turn & 1u;
        for (i = 0; dk_game.phase != 12u; ++i) {
            assert(i < 1600u);
            turn_frame(0u, 0u, 0u);
        }
        assert(dk_game.turn == player && dk_game.active.lives == 3u - turn / 2u);
        assert(dk_game.screen == (player ? 1u : 3u));
        assert(dk_game.active.stage_index == (player ? 0u : 7u));
        assert(dk_game.active.height == (player ? 1u : 3u));
        for (i = 0; dk_game.phase == 12u; ++i) {
            assert(i < 400u);
            turn_frame(player ? 0u : DK_RIGHT, 0u, 0u);
        }
        assert(dk_game.phase == 13u);
    }
}

/* With both scores tied at 6100, player two ranks above player one,
 * who signs first. The cocktail selects the second stick for player two.
 * Only the two packed scores are injected at the final death dispatches. */
static void test_paired_scores(void)
{
    unsigned i;
    boot(0u);
    for (i = 0u; i < 2u; ++i) {
        turn_frame(0u, 0u, DK_COIN);
        turn_frame(0u, 0u, 0u);
    }
    turn_frame(0u, 0u, DK_START_TWO);
    for (i = 0u; dk_game.phase != 21u; ++i) {
        assert(i < 7000u);
        if ((dk_game.phase == 14u || dk_game.phase == 15u) && dk_game.active.lives == 1u)
            set_score(dk_game.turn, 0x006100u);
        turn_frame(0u, 0u, 0u);
    }
    assert(!dk_game.turn && dk_ranks[1].pending == 3u && dk_ranks[2].pending == 1u);
    /* Visit all 30 cursor positions in both directions, then allow expiry. */
    for (i = 0u; i < 1860u; ++i) {
        assert(dk_game.phase == 21u);
        turn_frame(i < 300u ? DK_RIGHT : i < 600u ? DK_LEFT : 0u, DK_JUMP, 0u);
    }
    assert(dk_game.phase == 20u && !dk_ranks[2].pending);
    for (i = 0u; i < 128u; ++i) turn_frame(0u, 0u, 0u);
    assert(dk_game.phase == 21u && dk_game.turn == 1u);
    turn_frame(DK_RIGHT, 0u, 0u);
    turn_frame(DK_RIGHT, DK_JUMP, 0u);
    turn_frame(DK_RIGHT, 0u, 0u);
    turn_frame(DK_RIGHT, DK_LEFT, 0u);
    turn_frame(DK_RIGHT, DK_JUMP, 0u);
    assert(dk_game.phase == 20u && !dk_ranks[1].pending);
    assert(!memcmp(dk_ranks[1].name, "\x11\x10\x10", 3u));
    turn_frame(0u, 0u, DK_COIN);
    for (i = 1u; i < 128u; ++i) turn_frame(0u, 0u, 0u);
    assert(dk_game.mode == DK_ATTRACT && dk_game.credits == 1u);
    turn_frame(0u, 0u, 0u);
    turn_frame(0u, 0u, 0u);
    assert(dk_game.mode == DK_WAIT_START && !dk_game.no_credits);
}

/* Force the last-life decision with the bonus life already collected.
 * Compare insertion immediately below, at and above every factory score,
 * including 24-bit packed values and an earlier pending player dropped
 * below fifth place by the second score. */
static void test_rank_boundaries(void)
{
    static const uint32_t scores[] = {
        0x000000u, 0x004299u, 0x004300u, 0x004301u, 0x005049u, 0x005050u,
        0x005051u, 0x005949u, 0x005950u, 0x005951u, 0x006099u, 0x006100u,
        0x006101u, 0x007649u, 0x007650u, 0x007651u, 0x010000u, 0x999999u
    };
    unsigned i, j, player;
    for (i = 0u; i < sizeof scores / sizeof *scores; ++i) {
        for (j = 0u; j < sizeof scores / sizeof *scores; ++j) {
            boot(0x80u);
            for (player = 0u; player < 2u; ++player) {
                turn_frame(0u, 0u, DK_COIN);
                turn_frame(0u, 0u, 0u);
            }
            turn_frame(0u, 0u, DK_START_TWO);
            for (player = 0u; player < 2u; ++player) {
                /* Dispatch after the active player has been restored. */
                unsigned wait;
                for (wait = 0u; dk_game.phase != 2u + 2u * player; ++wait) {
                    assert(wait < 200u);
                    turn_frame(0u, 0u, 0u);
                }
                assert(dk_game.turn == player);
                set_score(player, scores[player ? j : i]);
                cpu.memory[0x6228] = dk_game.active.lives = 1u;
                cpu.memory[0x622d] = dk_game.active.extra_life = 1u;
                cpu.memory[0x600a] = dk_game.phase = (uint8_t)(14u + player);
                turn_frame(0u, 0u, 0u);
                assert(dk_game.phase == 16u + player);
            }
            for (player = 0u; player < 194u; ++player) turn_frame(0u, 0u, 0u);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        trace = fopen(argv[1], "wb");
        assert(trace != NULL);
    }
    assert(fread(cpu.memory, 1u, 0x4000u, stdin) == 0x4000u);
    memset(cpu.executable, 1, 0x4000u);
    test_lifts();
    test_conveyor_motion();
    test_cells();
    test_cabinet();
    test_board_timer();
    test_movement();
    test_step_pulses();
    test_hammer();
    test_popup();
    test_smash_popup();
    test_smash();
    test_support();
    test_finish();
    test_score_labels();
    test_hammer_gap();
    record = trace != NULL;
    test_conveyor_route();
    test_name_replay();
    test_turn_replay();
    record = 0;
    test_different_boards();
    test_paired_scores();
    test_rank_boundaries();
    test_rivets();
    test_rivet_pulses();
    test_rivet_jump();
    test_conveyor_enemies();
    test_springs();
    test_rivet_fireballs();
    test_rivet_timing();
    test_rivet_clear();
    test_foreground();
    test_launch();
    test_roaming();
    test_firehits();
    test_attract_loop();
    test_credit_animation();
    if (trace != NULL) assert(fclose(trace) == 0);
    test_intro_clock();
    test_inputs();
    test_idle_screen();
    test_demo();
    test_demo_credit();
    test_frontend_edges();
    test_scores();
    z80_call(&cpu, 0x0057u);
    assert(dk_random() == cpu.a);
    compare();
    printf("ROM agreement for %u frames, %u score cases, %u state bytes checked\n",
           frames, score_calls, comparisons);
    return 0;
}
