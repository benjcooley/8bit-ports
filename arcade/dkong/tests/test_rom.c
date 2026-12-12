/* Compare the original Z80 program with the corresponding native C calls.
 * The launcher verifies all four program banks before piping them to stdin.
 */
#include <assert.h>
#include "../dkong_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static uint8_t in0, in1, in2, dip;
static unsigned frames, comparisons, score_calls;
static FILE *trace;
static int record;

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
    case 0x2f: /* CPL */
        cpu.a = (uint8_t)~cpu.a;
        cpu.f |= Z80_N | Z80_H;
        break;
    case 0x31: /* LD SP,nn */
        cpu.sp = z80_word(&cpu, (uint16_t)(cpu.pc + 1u));
        cpu.pc += 2u;
        break;
    case 0x33: ++cpu.sp; break;
    case 0xa0: cpu.a &= cpu.b; z80_flags(&cpu, cpu.a, Z80_H); break;
    case 0xb0: cpu.a |= cpu.b; z80_flags(&cpu, cpu.a, 0u); break;
    case 0xb1: cpu.a |= cpu.c; z80_flags(&cpu, cpu.a, 0u); break;
    case 0xae: /* XOR (HL) */
        cpu.a ^= cpu.memory[z80_hl(&cpu)];
        z80_flags(&cpu, cpu.a, 0u);
        break;
    case 0xf2: /* JP P,nn */
        cpu.pc = (cpu.f & Z80_S) == 0u ? z80_word(&cpu, (uint16_t)(cpu.pc + 1u))
                                      : (uint16_t)(cpu.pc + 3u);
        return;
    case 0xed:
        if (second == 0x44u) { /* NEG */
            uint8_t old = cpu.a;
            cpu.a = 0u;
            z80_sub_a(&cpu, old, 0u);
            ++cpu.pc;
            break;
        }
        z80_step(&cpu);
        return;
    case 0xcb:
        if ((second & 0xc0u) == 0x40u) {
            uint8_t mask = (uint8_t)(1u << ((second >> 3) & 7u));
            uint8_t bit = *z80_reg(&cpu, (uint8_t)(second & 7u)) & mask;
            cpu.f = (uint8_t)((cpu.f & Z80_C) | Z80_H |
                              (bit == 0u ? Z80_Z : 0u) | (bit & Z80_S));
            ++cpu.pc;
            break;
        }
        z80_step(&cpu);
        return;
    case 0xdd: case 0xfd:
        if (op == 0xddu && second == 0x2au) { /* LD IX,(nn) */
            cpu.ix = z80_word(&cpu, z80_word(&cpu, (uint16_t)(cpu.pc + 2u)));
            cpu.pc += 3u;
            break;
        }
        if ((second & 0xf8u) == 0x70u && second != 0x76u) { /* LD (IX/IY+d),r */
            uint8_t d = cpu.memory[cpu.pc + 2u];
            uint16_t index = op == 0xddu ? cpu.ix : cpu.iy;
            cpu.memory[(uint16_t)(index + (d < 128u ? d : d - 256))] =
                *z80_reg(&cpu, (uint8_t)(second & 7u));
            cpu.pc += 2u;
            break;
        }
        z80_step(&cpu);
        return;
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
    execute(0x02cau, 0x02d1u);
    dk_idle();
    compare();
}

static void frame(uint8_t first, uint8_t second, uint8_t switches)
{
    if (record) {
        const uint8_t sample[] = {1u, first, second, switches, dip};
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

static void check_stage(void)
{
    unsigned i;
    check_region(0x6200u, &dk_stage.player, sizeof(dk_stage.player));
    check_region(0x6280u, dk_stage.params, sizeof(dk_stage.params));
    check_region(0x6300u, dk_stage.ladder_x, 21u);
    check_region(0x6315u, dk_stage.top, 21u);
    check_region(0x632au, dk_stage.bottom, 21u);
    for (i = 0u; i < 5u; ++i) check_region(0x6407u + i * 32u, dk_stage.fireball[i], 4u);
    check_region(0x6680u, dk_stage.hammer, sizeof(dk_stage.hammer));
    check_region(0x66a0u, &dk_stage.oil, sizeof(dk_stage.oil));
    for (i = 0u; i < 10u; ++i) check_region(0x6707u + i * 32u, dk_stage.barrel[i], 4u);
    check(0x63b8u, dk_game.timeout);
}

static void check_display(void)
{
    unsigned i;
    /* Store only observable original-machine output, never the C values.
     * Each record follows the corresponding frame and queue drain. */
    if (record) {
        assert(fputc(2, trace) == 2);
        assert(fwrite(cpu.memory + 0x7400, 1u, 1024u, trace) == 1024u);
        assert(fwrite(cpu.memory + 0x6900, 1u, 384u, trace) == 384u);
    }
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
    if (dk_game.phase < 11u) {
        assert(z80_word(&cpu, 0x63c2u) == 0x38b4u + dk_game.leap);
        assert(z80_word(&cpu, 0x63c4u) == 0x38cbu + dk_game.bounce);
    } else {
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
            record = trace != NULL && (settings == 0u || settings == 255u);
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
        dk_first_board();
        compare();
        drain();
        check_display();
        if (level == 22u) {
            assert(dk_stage.params[0x30] == 4u && dk_game.bonus == 0xa1u);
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

static void test_frontend_edges(void)
{
    unsigned i;
    boot(0x80u);
    /* Take the last possible coin before the omitted demo setup. Vary the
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

int main(int argc, char **argv)
{
    if (argc == 2) {
        trace = fopen(argv[1], "wb");
        assert(trace != NULL);
    }
    assert(fread(cpu.memory, 1u, 0x4000u, stdin) == 0x4000u);
    memset(cpu.executable, 1, 0x4000u);
    test_cells();
    test_cabinet();
    test_board_timer();
    if (trace != NULL) assert(fclose(trace) == 0);
    test_intro_clock();
    test_inputs();
    test_frontend_edges();
    test_scores();
    z80_call(&cpu, 0x0057u);
    assert(dk_random() == cpu.a);
    compare();
    printf("ROM agreement for %u frames, %u score cases, %u state bytes checked\n",
           frames, score_calls, comparisons);
    return 0;
}
