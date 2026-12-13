/* Execute the verified main CPU program. Optional snapshots are input to
 * the independent 6502 and Z80 runners, never part of the translated code. */
#include <assert.h>
#include <stdint.h>
#include <stddef.h>

static uint8_t sound[11], commands, commits, step_writes, step_value, board_steps;

static void sound_command(uint8_t id, uint8_t value)
{
    if (id == 11u) {
        assert(!commits && !step_writes && (commands == 0u || commands == 11u));
        step_value = value;
        ++step_writes;
        return;
    }
    assert(id == commands && id < sizeof sound && !commits && !step_writes);
    sound[commands++] = value;
}

#define EB_HW_AUDIO_COMMAND sound_command
#define EB_HW_AUDIO_COMMIT() (++commits)
#include "../dkongjr_arcade.c"
#include "../../../tests/support/z80_subset.h"

static z80_t cpu;
static int snapshots;
static uint32_t cases;
static uint16_t request;

/* Instructions missing in the shared test CPU. Reject every other unknown
 * opcode and keep its normal stack for nested calls and restart vectors. */
static void step(void)
{
    uint8_t op = cpu.memory[cpu.pc];
    uint8_t next = cpu.memory[cpu.pc + 1u];
    assert(cpu.executable[cpu.pc]);
    if (cpu.pc == 0x0be6u) ++board_steps;
    if (op == 0x1fu) { /* RRA */
        uint8_t old = cpu.a;
        cpu.a = (uint8_t)((old >> 1) | ((cpu.f & Z80_C) << 7));
        cpu.f = (uint8_t)((cpu.f & (Z80_S | Z80_Z)) | (old & 1u));
        ++cpu.pc;
    } else if (op == 0xf6u) { /* OR immediate */
        cpu.a |= next;
        z80_flags(&cpu, cpu.a, 0u);
        cpu.pc += 2u;
    } else if (op == 0xcbu && next == 0x92u) { /* RES 2,D */
        cpu.d &= 0xfbu;
        cpu.pc += 2u;
    } else if (op == 0x17u) { /* RLA */
        uint8_t previous = cpu.a;
        cpu.a = (uint8_t)((previous << 1) | (cpu.f & Z80_C));
        cpu.f = (uint8_t)((cpu.f & (Z80_S | Z80_Z)) | (previous >> 7));
        ++cpu.pc;
    } else if (op == 0x2fu) { /* CPL */
        cpu.a ^= 0xffu;
        cpu.f |= Z80_N | Z80_H;
        ++cpu.pc;
    } else if (op == 0xa0u) { /* AND B */
        cpu.a &= cpu.b;
        z80_flags(&cpu, cpu.a, Z80_H);
        ++cpu.pc;
    } else if (op == 0x33u) { /* INC SP */
        ++cpu.sp;
        ++cpu.pc;
    } else if (op == 0xb0u || op == 0xb1u) { /* OR B / OR C */
        cpu.a |= op == 0xb0u ? cpu.b : cpu.c;
        z80_flags(&cpu, cpu.a, 0u);
        ++cpu.pc;
    } else if (op == 0xcbu && (next == 0x7eu || next == 0x50u || next == 0x60u || next == 0x77u || next == 0x7fu)) {
        /* BIT 7,(HL), BIT 2/4,B or BIT 6/7,A */
        uint8_t bit = *z80_reg(&cpu, next & 7u) & (1u << ((next >> 3) & 7u));
        cpu.f = (uint8_t)((cpu.f & Z80_C) | Z80_H | (bit ? bit & Z80_S : Z80_Z));
        cpu.pc += 2u;
    } else if (op == 0xddu && next == 0x77u) { /* LD (IX+0),A */
        assert(cpu.memory[cpu.pc + 2u] == 0u);
        cpu.memory[cpu.ix] = cpu.a;
        cpu.pc += 3u;
    } else if (op == 0xddu && (next == 0x70u || next == 0x71u)) {
        uint8_t d = cpu.memory[cpu.pc + 2u]; /* LD (IX+d),B or C */
        assert(d == 3u || d == 5u);
        cpu.memory[cpu.ix + d] = next == 0x70u ? cpu.b : cpu.c;
        cpu.pc += 3u;
    } else z80_step(&cpu);
}

static void run(uint16_t entry)
{
    unsigned steps = 0;
    request = 0u;
    cpu.sp = 0x6c00u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = entry;
    while (cpu.pc != 0xffffu) {
        assert(++steps < 256u);
        if (cpu.pc == 0x1278u) request = z80_de(&cpu);
        step();
    }
    assert(cpu.sp == 0x6c00u);
}

/* Run until the ROM returns to the poll loop. For tasks 3..5 stop at
 * the handler entry with its actual dispatch ID. */
static uint16_t poll(void)
{
    unsigned steps = 0u;
    uint16_t task = 0xffffu;
    cpu.sp = 0x6c00u;
    cpu.pc = 0x02bdu;
    do {
        assert(++steps < 1024u);
        if (cpu.pc == 0x0306u) {
            unsigned i;
            for (i = 0; i < 7u; ++i)
                if (z80_word(&cpu, (uint16_t)(0x0307u + i * 2u)) == z80_hl(&cpu)) break;
            assert(i < 7u && cpu.a == cpu.c);
            task = (uint16_t)((i << 8) | cpu.a);
            if (i >= 3u && i <= 5u) {
                assert(z80_pop(&cpu) == 0x02bdu);
                break;
            }
        }
        step();
    } while (cpu.pc != 0x02bdu);
    assert(cpu.sp == 0x6c00u);
    return task;
}

/* Copy byte fields explicitly. Host and native layouts consist entirely
 * of bytes. The original uses sparse RAM and a strided video surface. */
static void begin(void)
{
    memset(&dkjr_game, 0xa5, sizeof(dkjr_game));
    memset(&dkjr_player, 0, sizeof dkjr_player);
    dkjr_game.cabinet_mode = 3u;
    dkjr_game.popup_phase = 0u;
    dkjr_game.write_offset = dkjr_game.read_offset = 0u;
    memset(dkjr_game.tasks, 0xff, sizeof(dkjr_game.tasks));
    dkjr_game.no_credit = 0u;
    dkjr_game.lives = 3u;
    dkjr_game.level = 1u;
    dkjr_game.score_player = 0u;
    dkjr_game.awarded = 1u;
}

#define STATE_BYTES(X) \
    X(cabinet_mode, 0x6005) X(wait, 0x6009) X(phase, 0x600a) X(stage, 0x6227) \
    X(no_credit, 0x6007) X(lives, 0x6228) X(level, 0x6229) \
    X(score_player, 0x600d) X(bonus, 0x6021) X(awarded, 0x622d) \
    X(two_player, 0x600f) X(idle_counter, 0x6019) X(frame, 0x601a) \
    X(last_frame, 0x6383) X(divider, 0x6384) X(period, 0x6381) X(speed, 0x6380) \
    X(paused, 0x6350) X(delay, 0x62b8) X(mode, 0x62b9) X(remaining, 0x62ba) \
    X(signal, 0x63a0) X(step_x, 0x66a9) X(step_y, 0x66aa) X(code, 0x6a29) \
    X(random, 0x6018) X(input, 0x6010) X(held, 0x6011) X(turn, 0x600e) X(upright, 0x6026) \
    X(credits, 0x6001) X(coins, 0x6002) X(coin_armed, 0x6003) \
    X(coins_needed, 0x6024) X(credits_given, 0x6025) \
    X(tune_gate, 0x6088) X(tune, 0x6089) X(accent, 0x608a) \
    X(accent_ticks, 0x608b) X(music, 0x608c) X(aux_ticks, 0x608d) \
    X(step_voice, 0x7d07) X(blink_palette, 0x6a3a) X(popup_phase, 0x6340) \
    X(popup_ticks, 0x6341) X(popup_x, 0x6a30) X(idle_x, 0x6a28)

#define PLAYER_BYTES(X) \
    X(active, 0x6200) X(x, 0x6203) X(y, 0x6205) \
    X(pose, 0x6207) X(palette, 0x6208) X(timer, 0x620f) \
    X(stride, 0x6202) X(x_fraction, 0x6204) X(y_fraction, 0x6206) \
    X(previous_x, 0x620b) X(previous_y, 0x620c) \
    X(descending, 0x621f) X(long_fall, 0x6220) X(launch_platform, 0x6a8a) \
    X(ground_blocked, 0x6a8d) X(platform_ready, 0x6a8e) \
    X(takeoff_y, 0x620e) X(horizontal.whole, 0x6210) X(horizontal.fraction, 0x6211) \
    X(lift.whole, 0x6212) X(lift.fraction, 0x6213) X(flight_ticks, 0x6214) \
    X(climbing, 0x6215) X(airborne, 0x6216) X(jump_locked, 0x6217) \
    X(saved_lock, 0x6218) X(recovery_ticks, 0x621e) X(riding_platform, 0x6398) \
    X(jump_grip, 0x6a8c) X(grip_blocked, 0x6aa2)

static const uint16_t score_start[3] = { 0x7781u, 0x7521u, 0x7641u };
static dkjr_game_t before;
static dkjr_player_t previous_player;

/* The independent timing runner replays the same motion cases on the
 * original CPU. Share only field locations, never translated decisions. */
static void write_layout(void)
{
    uint8_t sizes[] = { sizeof before, sizeof previous_player };
    size_t i;
    uint16_t addresses[sizeof before + sizeof previous_player] = { 0 };
#define GAME_ADDRESS(field, address) addresses[offsetof(dkjr_game_t, field)] = address;
    STATE_BYTES(GAME_ADDRESS)
#undef GAME_ADDRESS
#define PLAYER_ADDRESS(field, address) addresses[sizeof before + offsetof(dkjr_player_t, field)] = address;
    PLAYER_BYTES(PLAYER_ADDRESS)
#undef PLAYER_ADDRESS
    for (i = 0u; i < 4u; ++i) {
        addresses[offsetof(dkjr_game_t, first) + i] = (uint16_t)(0x694cu + i);
        addresses[offsetof(dkjr_game_t, second) + i] = (uint16_t)(0x6954u + i);
    }
    for (i = 0u; i < 7u; ++i)
        addresses[offsetof(dkjr_game_t, effect_ticks) + i] = (uint16_t)(0x6080u + i);
    assert(fwrite(sizes, sizeof sizes, 1, stdout) == 1);
    for (i = 0u; i < sizeof addresses / sizeof addresses[0]; ++i) {
        uint8_t pair[2] = {(uint8_t)addresses[i], (uint8_t)(addresses[i] >> 8)};
        assert(fwrite(pair, sizeof pair, 1, stdout) == 1);
    }
}

static void load_state(void)
{
    uint8_t *m = cpu.memory;
    unsigned i;
    before = dkjr_game;
    previous_player = dkjr_player;
    commands = commits = step_writes = board_steps = 0u;
    m[0x6a9e] = 0u; /* no scripted input */
    m[0x6a8b] = 0u; /* no special platform */
#define LOAD_PLAYER(field, address) m[address] = previous_player.field;
    PLAYER_BYTES(LOAD_PLAYER)
#undef LOAD_PLAYER
#define LOAD(field, address) m[address] = before.field;
    STATE_BYTES(LOAD)
#undef LOAD
    memcpy(m + 0x694c, &before.first, 4u);
    memcpy(m + 0x6954, &before.second, 4u);
    m[0x60b0] = (uint8_t)(0xc0u + before.write_offset);
    m[0x60b1] = (uint8_t)(0xc0u + before.read_offset);
    memcpy(m + 0x60c0, before.tasks, 64u);
    memcpy(m + 0x60b2, before.scores, 9u);
    memcpy(m + 0x6080, before.effect_ticks, 7u);
    for (i = 0; i < 18u; ++i) m[score_start[i/6u] - 32u*(i%6u)] = before.score_tiles[i];
    for (i = 0; i < 7u; ++i) m[0x74e2 - 32u*i] = before.life_tiles[i];
    for (i = 0; i < 3u; ++i) {
        m[0x7740 - 32u*i] = before.labels[i];
        m[0x74e0 - 32u*i] = before.labels[3+i];
    }
}

static void record_snapshot(uint16_t entry, uint32_t input, uint16_t result)
{
    if (snapshots) {
        uint8_t header[7] = { (uint8_t)entry, (uint8_t)(entry >> 8),
            (uint8_t)input, (uint8_t)(input >> 8), (uint8_t)(input >> 16),
            (uint8_t)result, (uint8_t)(result >> 8) };
        assert(fwrite(header, sizeof(header), 1, stdout) == 1);
        assert(fwrite(&before, sizeof(before), 1, stdout) == 1);
        assert(fwrite(&previous_player, sizeof previous_player, 1, stdout) == 1);
        assert(fwrite(&dkjr_game, sizeof(dkjr_game), 1, stdout) == 1);
        assert(fwrite(&dkjr_player, sizeof dkjr_player, 1, stdout) == 1);
    }
}

static void check(uint16_t entry, uint32_t input, uint16_t result)
{
    const uint8_t *m = cpu.memory;
    unsigned i;
#define CHECK(field, address) assert(dkjr_game.field == m[address]);
    STATE_BYTES(CHECK)
#undef CHECK
#define CHECK_PLAYER(field, address) assert(dkjr_player.field == m[address]);
    PLAYER_BYTES(CHECK_PLAYER)
#undef CHECK_PLAYER
    assert(step_writes == board_steps);
    if (step_writes) assert(step_value == m[0x7d07]);
    assert(memcmp(&dkjr_game.first, m + 0x694c, 4u) == 0);
    assert(memcmp(&dkjr_game.second, m + 0x6954, 4u) == 0);
    assert(dkjr_game.write_offset + 0xc0u == m[0x60b0]);
    assert(dkjr_game.read_offset + 0xc0u == m[0x60b1]);
    assert(memcmp(dkjr_game.tasks, m + 0x60c0, 64u) == 0);
    assert(memcmp(dkjr_game.scores, m + 0x60b2, 9u) == 0);
    assert(memcmp(dkjr_game.effect_ticks, m + 0x6080, 7u) == 0);
    for (i = 0; i < 18u; ++i) assert(dkjr_game.score_tiles[i] == m[score_start[i/6u] - 32u*(i%6u)]);
    for (i = 0; i < 7u; ++i) assert(dkjr_game.life_tiles[i] == m[0x74e2 - 32u*i]);
    for (i = 0; i < 3u; ++i) {
        assert(dkjr_game.labels[i] == m[0x7740 - 32u*i]);
        assert(dkjr_game.labels[3+i] == m[0x74e0 - 32u*i]);
    }
    record_snapshot(entry, input, result);
    ++cases;
}

static void check_task(void)
{
    uint16_t expected;
    load_state();
    expected = poll();
    assert(dkjr_run_task() == expected);
    check(0x02bdu, 0u, expected);
}

/* Convert each possible physical stick combination to portable input.
 * The original receives the unconverted ports, even for opposing directions. */
static uint8_t actions(uint8_t stick)
{
    static const uint8_t directions[16] = {
        0, 8, 2, 10, 1, 9, 3, 11, 4, 12, 6, 14, 5, 13, 7, 15
    };
    return (uint8_t)(directions[stick & 15u] | (stick & 16u));
}

/* Execute the actual NMI, including its inline restart tables. At phase 12
 * stop after player movement and before the first enemy update. */
static void check_frame(uint8_t p1, uint8_t p2, uint8_t system)
{
    static const uint16_t sound_ports[] = {
        0x7d00, 0x7d01, 0x7d02, 0x7d03, 0x7d04, 0x7d05, 0x7d06,
        0x7c81, 0x7c00, 0x7d80, 0x7d81
    };
    unsigned i, steps = 0;
    load_state();
    cpu.memory[0x6005] = 3u;
    cpu.memory[0x7c00] = p1;
    cpu.memory[0x7c80] = p2;
    cpu.memory[0x7d00] = (system & (EB_SYSTEM_COIN1 | EB_SYSTEM_COIN2)) ? 0x80u : 0u;
    cpu.sp = 0x6c00u;
    z80_push(&cpu, 0xffffu);
    cpu.pc = 0x0066u;
    while (cpu.pc != 0xffffu && cpu.pc != 0x1983u) {
        assert(++steps < 1024u);
        step();
    }
    if (before.phase == 12u) {
        assert(cpu.pc == 0x1983u && z80_word(&cpu, cpu.sp) == 0x00d2u);
    } else {
        assert(before.phase == 11u && cpu.pc == 0xffffu && cpu.sp == 0x6c00u);
        assert(cpu.memory[0x7d84] == 1u);
    }
    commands = commits = 0u;
    dkjr_frame(actions(p1), actions(p2), system);
    if (before.no_credit == 0u) {
        assert(commands == sizeof sound && commits == 1u);
        for (i = 0; i < sizeof sound; ++i)
            assert(sound[i] == cpu.memory[sound_ports[i]]);
    } else assert(!commands && !commits);
    check(0x0066u, actions(p1) | ((uint32_t)actions(p2) << 8) | ((uint32_t)system << 16), 0u);
}

static void frame_cases(void)
{
    static const uint8_t waits[] = { 0u, 1u, 2u, 255u };
    unsigned frame, idle, stage, i;
    /* Every frame / idle pair. Vary simultaneous switches, held jump,
     * pricing, FIFO wrap, and audio expiration independently of the frame. */
    for (frame = 0; frame < 256; ++frame) {
        for (idle = 0; idle < 256; ++idle) {
            begin();
            dkjr_game.phase = 11u;
            dkjr_game.wait = (uint8_t)(idle & 3u);
            dkjr_game.stage = (uint8_t)(1u + (frame & 3u));
            dkjr_game.frame = (uint8_t)frame;
            dkjr_game.idle_counter = (uint8_t)idle;
            dkjr_game.no_credit = (uint8_t)((idle >> 6) & 1u);
            dkjr_game.turn = (uint8_t)((frame >> 5) & 1u);
            dkjr_game.upright = (uint8_t)((frame >> 6) & 1u);
            dkjr_game.held = (uint8_t)(idle >> 1);
            dkjr_game.coin_armed = (uint8_t)((idle >> 1) & 1u);
            dkjr_game.coins_needed = 2u;
            dkjr_game.coins = (uint8_t)(idle & 1u);
            dkjr_game.credits = (uint8_t)frame;
            dkjr_game.credits_given = (uint8_t)(1u + ((idle >> 2) & 3u));
            dkjr_game.write_offset = 62u;
            if (idle & 128u) dkjr_game.tasks[62] = 0u;
            for (i = 0u; i < 7u; ++i) dkjr_game.effect_ticks[i] = (uint8_t)(frame + i);
            dkjr_game.aux_ticks = (uint8_t)idle;
            dkjr_game.accent_ticks = (uint8_t)(frame & 3u);
            dkjr_game.tune = (uint8_t)idle;
            dkjr_game.tune_gate = (uint8_t)(idle & 7u);
            check_frame((uint8_t)(frame & 31u), (uint8_t)(idle & 31u), (uint8_t)(idle & 12u));
        }
    }
    /* Keep the live C state across calls. A zero timer waits 256 ticks.
     * Drain the spawn request and make two idle polls before the next IRQ. */
    for (stage = 1; stage <= 4; ++stage) {
        for (i = 0; i < sizeof waits; ++i) {
            unsigned ticks = waits[i] ? waits[i] : 256u;
            begin();
            dkjr_game.phase = 11u;
            dkjr_game.stage = (uint8_t)stage;
            dkjr_game.wait = waits[i];
            dkjr_player.active = 0u;
            dkjr_game.paused = 0u;
            dkjr_game.frame = 1u;
            dkjr_game.last_frame = 1u;
            while (ticks--) {
                check_frame(0x10u, 0u, 0u);
                if (!ticks) {
                    assert(dkjr_player.active && dkjr_game.tasks[0] == 6u);
                    check_task();
                    assert(dkjr_game.read_offset == 2u);
                } else assert(!dkjr_player.active);
                check_task();
                check_task();
            }
            assert(dkjr_game.phase == 12u);
            check_frame(0x11u, 0u, 0u);
        }
    }
}

/* Exercise the complete $1AC3 call for fixed ground with an uncluttered
 * board. The case group accompanies the trace for per-path timing. */
static void check_move(uint8_t group)
{
    load_state();
    run(0x1ac3u);
    dkjr_move_player();
    check(0x1ac3u, group, 0u);
}

static void motion_cases(void)
{
    unsigned x, y, stage, i, j;
    for (x = 0u; x < 256u; ++x) {
        for (y = 0u; y < 256u; ++y) {
            /* Every pixel, with and without the upper-left wall. */
            for (stage = 1u; stage <= 3u; stage += 2u) {
                begin();
                dkjr_game.stage = (uint8_t)stage;
                dkjr_game.input = DKJR_LEFT;
                dkjr_player.x = (uint8_t)x;
                dkjr_player.y = (uint8_t)y;
                dkjr_player.timer = 1u;
                check_move(0u);
            }
            /* Every raw input byte against every previous pose. Use nonzero
             * fractional state to catch missing clears on a jump edge. */
            begin();
            dkjr_game.stage = 2u;
            dkjr_game.input = (uint8_t)x;
            dkjr_player.pose = (uint8_t)y;
            dkjr_player.x = 0x80u;
            dkjr_player.y = 0x90u;
            dkjr_player.x_fraction = dkjr_player.y_fraction = 0x81u;
            dkjr_player.horizontal.whole = 0x55u;
            dkjr_player.horizontal.fraction = 0x22u;
            dkjr_player.grip_blocked = 1u;
            dkjr_player.flight_ticks = 0xffu;
            check_move((x & 128u) ? 1u : 2u);
        }
        /* Both directions, every stride and every byte timer. Include
         * the upper ledge and the jump lock's alternate sound selection. */
        for (i = 0u; i < 5u; ++i) {
            for (j = 0u; j < 4u; ++j) {
                begin();
                dkjr_game.stage = 4u;
                dkjr_game.input = (uint8_t)((j & 1u) ? DKJR_RIGHT : DKJR_LEFT);
                dkjr_player.x = 0x80u;
                dkjr_player.y = 0x48u;
                dkjr_player.timer = (uint8_t)x;
                dkjr_player.stride = (uint8_t)i;
                if (j & 2u) {
                    dkjr_game.input |= DKJR_JUMP_EDGE;
                    dkjr_player.jump_locked = dkjr_player.climbing = 1u;
                }
                check_move(3u);
            }
        }
        for (i = 0u; i < 4u; ++i) {
            begin();
            dkjr_game.stage = 3u;
            dkjr_game.input = (uint8_t)i;
            dkjr_player.x = (uint8_t)x;
            dkjr_player.y = 0x80u;
            dkjr_player.timer = 1u;
            check_move(4u);

            begin();
            dkjr_game.stage = 1u;
            dkjr_game.input = DKJR_RIGHT;
            dkjr_player.x = 0x80u;
            dkjr_player.pose = 0x8fu;
            dkjr_player.stride = 4u;
            dkjr_player.climbing = (uint8_t)(i & 1u);
            dkjr_player.saved_lock = (uint8_t)(i >> 1);
            dkjr_player.recovery_ticks = (uint8_t)x;
            if (x != 0u) check_move(5u);
        }
        for (i = 0u; i < 3u; ++i) {
            begin();
            dkjr_game.stage = 3u;
            dkjr_game.phase = DKJR_PLAY;
            dkjr_game.frame = (uint8_t)x;
            dkjr_game.paused = 0u;
            dkjr_game.popup_phase = 2u;
            dkjr_game.popup_ticks = (uint8_t)x;
            dkjr_player.pose = i == 0u ? 4u : (i == 1u ? 0x84u : 5u);
            check_frame(0u, 0u, 0u);
        }
    }

    /* The driver supplies a prepared stage. Walk out, turn, walk back and
     * take off. The input ports are the only stimulus after spawn. */
    for (stage = 1u; stage <= 4u; ++stage) {
        begin();
        dkjr_game.phase = DKJR_SPAWN;
        dkjr_game.wait = 1u;
        dkjr_game.stage = (uint8_t)stage;
        dkjr_game.paused = 0u;
        dkjr_game.held = 0u;
        check_frame(0u, 0u, 0u);
        check_task();
        for (i = 0; i < 128u; ++i) {
            check_frame(i < 64u ? 1u : 2u, 0u, 0u);
            check_task();
        }
        assert(dkjr_player.x == (stage == 3u ? 0x30u : 0x18u));
        check_frame(0x12u, 0u, 0u);
        assert(dkjr_player.airborne && dkjr_player.horizontal.whole == 0xffu);
    }
}

/* These additional host traces go to the native Z80 runner, which
 * handles the original CPIR, alternate flags and indexed bit operations.
 * Each record describes an injected stage row, not a computed collision. */
static unsigned flight_calls;

static void fly(uint8_t group, uint8_t row, uint8_t tile, uint8_t column)
{
    before = dkjr_game;
    previous_player = dkjr_player;
    memset(dkjr_terrain, 0, sizeof dkjr_terrain);
    for (unsigned x = 0; x < 32; ++x)
        if (column == 255 || column == x) dkjr_terrain[32u * x + row] = tile;
    dkjr_move_player();
    record_snapshot(0x1ac3u, group | ((uint32_t)row << 8) | ((uint32_t)tile << 16), column);
    ++flight_calls;
}

static void start_flight(uint8_t stage, uint8_t x, uint8_t y, uint8_t direction)
{
    begin();
    dkjr_game.phase = DKJR_PLAY;
    dkjr_game.stage = stage;
    dkjr_game.input = direction | DKJR_JUMP_EDGE;
    dkjr_player.active = 1;
    dkjr_player.x = x;
    dkjr_player.y = y;
    dkjr_player.pose = direction == DKJR_RIGHT ? 0x80u : 0u;
    dkjr_move_player();
    dkjr_game.input = 0;
}

static void flight_cases(void)
{
    /* A complete jump and recovery with neither, either or both
     * directions. A continuous fixed floor runs below the launch point. */
    for (unsigned stage = 1; stage <= 4; ++stage) {
        for (unsigned direction = 0; direction < 4; ++direction) {
            start_flight(stage, 128, 144, direction);
            for (unsigned tick = 1; tick <= 46; ++tick) {
                fly(7, 19, 0xd0, 255);
                if (tick == 20) assert(dkjr_player.descending);
                if (tick == 42) {
                    assert(!dkjr_player.airborne && dkjr_player.y == 144);
                    assert(dkjr_player.recovery_ticks == 4 && dkjr_game.effect_ticks[2] == 3);
                }
            }
            assert(!dkjr_player.recovery_ticks && !(dkjr_player.pose & 127));
        }
    }
    for (unsigned x = 0; x < 256; ++x) {
        for (unsigned y = 0; y < 256; ++y) {
            /* Every pair of starting fractions with rotating tick, lift,
             * side and platform inputs. Include the flight timer wrap. */
            start_flight(3, 128, 144, y & 3u);
            dkjr_player.x_fraction = x;
            dkjr_player.y_fraction = y;
            dkjr_player.flight_ticks = (uint8_t)(x + y);
            dkjr_player.launch_platform = 0x4fu + (x % 6u);
            fly(8, 0, 0, 255);
        }
        for (unsigned side = 0; side < 3; ++side) {
            start_flight(1, side == 0 ? 18 : side == 1 ? 236 : 79,
                         side == 2 ? 80 : 144, side == 1 ? 1 : 2);
            dkjr_player.flight_ticks = x;
            dkjr_player.x_fraction = 128;
            fly(9, 0, 0, 255);
        }
        /* Test every tile code under either foot and the upper edge
         * of every possible pixel row. The empty neighbor cannot catch. */
        for (unsigned side = 0; side < 2; ++side) {
            for (unsigned y = 0; y < 8; ++y) {
                start_flight(3, 128, 145 + y, 0);
                dkjr_player.lift.whole = dkjr_player.lift.fraction = 0;
                fly(10, 19, x, 15 + side);
                assert(!dkjr_player.airborne == (x >= 0xd0 && y < 3));
            }
        }
        for (unsigned mode = 1; mode <= 3; mode += 2) {
            start_flight(3, 128, x, 0);
            dkjr_game.cabinet_mode = mode;
            dkjr_player.lift.whole = dkjr_player.lift.fraction = 0;
            dkjr_player.descending = 1;
            dkjr_player.takeoff_y = 128;
            fly(11, 0, 0, 255);
            if (x >= 248) assert(dkjr_game.phase == (mode == 1 ? 4 : 13));
        }
    }
}

static void check_setup(void)
{
    load_state();
    run(0x1247u);
    assert(dkjr_setup_player() == request);
    check(0x1247u, 0u, request);
}

static void check_bonus(void)
{
    load_state();
    run(0x0350u);
    dkjr_check_bonus();
    check(0x0350u, 0u, 0u);
}

static void queue_cases(void)
{
    unsigned offset, kind;
    uint32_t n;
    begin();
    memset(dkjr_game.tasks, 0, 64u);
    dkjr_game.write_offset = 60u;
    dkjr_game.read_offset = 32u;
    load_state();
    cpu.pc = 0x0291u;
    for (n = 0; cpu.pc != 0x02a4u; ++n) {
        assert(n < 256u);
        step();
    }
    dkjr_reset_queue();
    check(0x0291u, 0u, 0u);
    /* Every DE pair, including values the real scheduler never dispatches. */
    for (n = 0; n < 65536u; ++n) {
        begin();
        dkjr_game.write_offset = 62u;
        load_state();
        z80_set_de(&cpu, (uint16_t)n);
        run(0x309fu);
        dkjr_enqueue((uint8_t)(n >> 8), (uint8_t)n);
        check(0x309fu, (uint16_t)n, 0u);
    }
    for (offset = 0; offset < 64u; offset += 2u) {
        for (kind = 0; kind < 256u; ++kind) {
            begin();
            dkjr_game.write_offset = dkjr_game.read_offset = (uint8_t)offset;
            dkjr_game.tasks[offset] = (uint8_t)kind;
            dkjr_game.tasks[offset + 1] = 0u;
            load_state();
            cpu.d = 6u;
            cpu.e = 1u;
            run(0x309fu);
            dkjr_enqueue(6u, 1u);
            check(0x309fu, 0x0601u, 0u);
            if ((kind & 0x80u) || (kind & 15u) < 7u) {
                check_task();
                /* Poll the original marker too, including all empty encodings. */
                dkjr_game.read_offset = (uint8_t)offset;
                dkjr_game.tasks[offset] = (uint8_t)kind;
                dkjr_game.tasks[offset + 1u] = 0u;
                check_task();
            }
        }
    }
}

static void score_cases(void)
{
    static const uint8_t seeds[][3] = {
        {0, 0, 0}, {0x99, 0x99, 0x99}, {0x56, 0x34, 0x12},
        {0x57, 0x34, 0x12}, {0x55, 0x34, 0x12}
    };
    unsigned n, player, gate, i;
    for (n = 0; n < 256u; ++n) {
        for (player = 0; player < 2u; ++player) {
            for (gate = 0; gate < 2u; ++gate) {
                for (i = 0; i < sizeof(seeds) / sizeof(seeds[0]); ++i) {
                    begin();
                    dkjr_game.score_player = (uint8_t)player;
                    dkjr_game.no_credit = (uint8_t)(0x80u | gate);
                    memcpy(dkjr_game.scores + 3u*player, seeds[i], 3u);
                    memcpy(dkjr_game.scores + 6u, seeds[2], 3u);
                    dkjr_game.tasks[0] = 0u;
                    dkjr_game.tasks[1] = (uint8_t)n;
                    check_task();
                }
            }
            /* Every byte at each position including malformed BCD. Exercise
             * the incoming carry from a lower pair of nines as well. */
            for (i = 0; i < 3u; ++i) {
                for (gate = 0; gate < 2u; ++gate) {
                    begin();
                    dkjr_game.score_player = (uint8_t)player;
                    memset(dkjr_game.scores + 3u*player, gate ? 0x99 : 0, 3u);
                    dkjr_game.scores[3u*player + i] = (uint8_t)n;
                    dkjr_game.tasks[0] = 0u;
                    dkjr_game.tasks[1] = 20u;
                    check_task();
                }
            }
        }
        begin();
        dkjr_game.tasks[0] = 2u;
        dkjr_game.tasks[1] = (uint8_t)n;
        check_task();
        if (n < 4u) {
            begin();
            dkjr_game.tasks[0] = 1u;
            dkjr_game.tasks[1] = (uint8_t)n;
            check_task();
        }
    }

    /* Cross the threshold during the last queue slot. Only the next idle
     * poll awards the life, and subsequent polls cannot pay it again. */
    begin();
    dkjr_game.read_offset = 62u;
    dkjr_game.tasks[62] = 0u;
    dkjr_game.tasks[63] = 1u;
    memset(dkjr_game.scores, 0, sizeof(dkjr_game.scores));
    dkjr_game.scores[1] = 0x99u;
    dkjr_game.awarded = 0u;
    dkjr_game.bonus = 0x10u;
    check_task();
    assert(dkjr_game.lives == 3u && dkjr_game.scores[8] == 1u);
    check_task();
    check_task();
    assert(dkjr_game.lives == 4u && dkjr_game.awarded == 1u);
}

static void idle_cases(void)
{
    unsigned i, j;
    for (i = 0; i < 256u; ++i) {
        for (j = 0; j < 8u; ++j) {
            begin();
            dkjr_game.frame = (uint8_t)i;
            dkjr_game.no_credit = (uint8_t)(j & 1u);
            dkjr_game.score_player = (uint8_t)((j >> 1) & 1u);
            dkjr_game.two_player = (uint8_t)(j >> 2);
            dkjr_game.idle_counter = 255u;
            check_task();
            check_task(); /* Same frame, fresh idle pass. */
        }
        for (j = 0; j < 256u; ++j) {
            begin();
            dkjr_game.frame = 1u;
            dkjr_game.divider = 0u;
            dkjr_game.level = (uint8_t)i;
            dkjr_game.period = (uint8_t)j;
            check_task();
            begin();
            dkjr_game.frame = 1u;
            dkjr_game.stage = 1u;
            dkjr_game.paused = 0u;
            dkjr_game.delay = 1u;
            dkjr_player.active = 1u;
            dkjr_game.mode = (uint8_t)i;
            dkjr_game.remaining = (uint8_t)j;
            dkjr_game.idle_counter = (uint8_t)j;
            check_task();
        }
        /* Exercise the restart vectors, including a zero stage (256 rotates). */
        for (j = 0; j < 4u; ++j) {
            begin();
            dkjr_game.stage = (uint8_t)i;
            dkjr_player.active = (uint8_t)(j & 1u);
            dkjr_game.paused = (uint8_t)(j >> 1);
            dkjr_game.delay = 1u;
            dkjr_game.mode = 3u;
            dkjr_game.remaining = 1u;
            dkjr_game.frame = 32u;
            dkjr_game.awarded = 0u;
            dkjr_game.bonus = 0x10u;
            dkjr_game.scores[1] = 0u;
            dkjr_game.scores[2] = 1u;
            check_task();
        }
    }
}

int main(int argc, char **argv)
{
    unsigned i, j, k;
    snapshots = argc == 2 && strcmp(argv[1], "--snapshots") == 0;
    assert(fread(cpu.memory, 1u, 0x6000u, stdin) == 0x6000u);
    memset(cpu.executable, 1, 0x6000u);
    assert(sizeof(dkjr_game_t) == 168u && sizeof(dkjr_player_t) == 30u);
    if (snapshots) write_layout();
    idle_cases();
    queue_cases();
    score_cases();
    for (i = 0; i < 256u; ++i) {
        begin();
        dkjr_game.stage = (uint8_t)i;
        load_state();
        z80_call(&cpu, 0x4f24u);
        assert(dkjr_start_coordinates((uint8_t)i) == z80_bc(&cpu));
        check(0x4f24u, (uint16_t)i, z80_bc(&cpu));
        for (j = 0; j < 256u; ++j) {
            begin();
            dkjr_game.stage = (uint8_t)i;
            dkjr_game.wait = (uint8_t)j;
            dkjr_game.phase = (uint8_t)i;
            check_setup();
            dkjr_player.pose = (uint8_t)i;
            dkjr_player.x = (uint8_t)j;
            dkjr_player.y = (uint8_t)(i + j);
            load_state();
            run(0x40aau);
            dkjr_player_sprites();
            check(0x40aau, 0u, 0u);
            for (k = 0; k < 2u; ++k) {
                begin();
                dkjr_game.score_player = (uint8_t)k;
                dkjr_game.awarded = 0u;
                dkjr_game.bonus = (uint8_t)j;
                dkjr_game.scores[1 + 3*k] = (uint8_t)((i << 4) | 5u);
                dkjr_game.scores[2 + 3*k] = (uint8_t)((i >> 4) | 0xa0u);
                check_bonus();
                if (dkjr_game.awarded) check_bonus();
            }
        }
        for (j = 1u; j <= 7u; ++j) {
            for (k = 0; k < 4u; ++k) {
                begin();
                dkjr_game.level = (uint8_t)i;
                dkjr_game.lives = (uint8_t)j;
                dkjr_game.no_credit = (uint8_t)(0x80u | (k >> 1));
                dkjr_game.tasks[0] = 6u;
                dkjr_game.tasks[1] = (uint8_t)(k & 1u);
                check_task();
            }
        }
    }
    /* Fill the queue, drop an additional request, drain and poll once empty. */
    begin();
    for (i = 0; i < 33u; ++i) {
        dkjr_game.wait = 1u;
        dkjr_game.stage = (uint8_t)(1u + (i & 3u));
        check_setup();
    }
    for (i = 0; i < 33u; ++i) check_task();
    assert(cases == 565578u);
    frame_cases();
    assert(cases == 637314u);
    motion_cases();
    fprintf(stderr, "ROM agreement for %u state and result comparisons\n", cases);
    flight_cases();
    fprintf(stderr, "Prepared %u flight snapshots for the independent native runner\n", flight_calls);
    return 0;
}
