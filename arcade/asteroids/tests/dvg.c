/* Exercise display-list semantics with a synthetic beam recorder. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t event_count, draw, level;
static int16_t beam_x, beam_y;

static void record(int16_t x, int16_t y, uint8_t intensity, uint8_t visible)
{
    ++event_count;
    beam_x = x;
    beam_y = y;
    level = intensity;
    draw = visible;
}

#define AST_VECTOR_MOVE(x, y) record(x, y, 0u, 0u)
#define AST_VECTOR_DRAW(x, y, z) record(x, y, z, 1u)
#include "../asteroids_arcade.c"

/* Emit a replay stream for the linked targets. Write each field explicitly
 * so the host machine can use arbitrary byte order, padding and alignment. */
static FILE *trace;

static void word(uint16_t value)
{
    fputc(value & 255u, trace);
    fputc(value >> 8, trace);
}

static void snapshot(uint8_t step, uint16_t first, uint16_t second)
{
    if (!trace) return;
    fputc(step, trace);
    word(first);
    word(second);
    word(dvg.pc);
    word((uint16_t)dvg.x);
    word((uint16_t)dvg.y);
    for (uint8_t i = 0; i < 4; ++i) word(dvg.return_to[i]);
    fputc(dvg.depth, trace);
    fputc(dvg.scale, trace);
    fputc(dvg.intensity, trace);
    fputc(dvg.status, trace);
}

static void restart(void)
{
    event_count = 0;
    dvg_reset();
    assert(!event_count && dvg.status == DVG_RUNNING);
    assert(!dvg.pc && !dvg.x && !dvg.y && !dvg.scale && !dvg.intensity && !dvg.depth);
    snapshot(0, 0, 0);
}

static void step(uint16_t first, uint16_t second, uint8_t status, uint8_t events)
{
    uint16_t pc = dvg.pc;
    uint16_t next = (uint16_t)((pc + 1u) % 4096u);
    dvg_words[pc] = first;
    dvg_words[next] = second;
    event_count = 0;
    uint8_t result = dvg_step();
    assert(result == status && dvg.status == result);
    assert(event_count == events);
    if (events) {
        assert(beam_x == dvg.x && beam_y == dvg.y && level == dvg.intensity);
        assert(draw == (level != 0u));
    }
    assert(dvg_words[pc] == first && dvg_words[next] == second);
    snapshot(1, first, second);
}

/* Evaluate displacement independently using a divisor table, signed
 * division and modulo arithmetic. Both signs truncate towards zero. */
static int16_t counter(int16_t value)
{
    return (int16_t)((value + 6144) % 4096 - 2048);
}

static int16_t axis(int16_t position, uint16_t bits, uint8_t exponent)
{
    static const int16_t divisor[16] = {
        512, 256, 128, 64, 32, 16, 8, 4, 2, 1, 1024, 1024, 1024, 1024, 1024, 1024
    };
    int16_t distance = (int16_t)(bits % 1024u);
    if ((bits / 1024u) % 2u) distance = (int16_t)-distance;
    return counter((int16_t)(position + distance / divisor[exponent % 16u]));
}

static void check_word(uint16_t first, uint8_t global)
{
    uint8_t op = (uint8_t)(first / 4096u);
    uint16_t target = first % 4096u;
    uint16_t second = (uint16_t)(first * 3037u + 73u + global);
    uint8_t local = op;
    uint16_t dx = second, dy = first;
    uint8_t intensity = (uint8_t)(second / 4096u);
    restart();
    /* Load positions near opposite counter limits. */
    step(0xa801u, (uint16_t)(global * 4096u + 2046u), DVG_RUNNING, 1);
    assert(dvg.x == 2046 && dvg.y == -2047 && dvg.scale == global);
    if (op == 10u) {
        step(first, second, DVG_RUNNING, 1);
        assert(dvg.pc == 4 && dvg.x == counter(second % 4096u));
        assert(dvg.y == counter(target) && dvg.scale == intensity && !level);
    } else if (op >= 11u && op <= 14u) {
        uint8_t stop = op == 11u ? DVG_HALTED : op == 13u ? DVG_UNDERFLOW : DVG_RUNNING;
        step(first, second, stop, 0);
        assert(dvg.pc == (stop ? 3 : target));
        assert(dvg.depth == (op == 12u));
        if (dvg.depth) assert(dvg.return_to[0] == 3u);
        assert(dvg.x == 2046 && dvg.y == -2047 && dvg.scale == global);
    } else {
        if (op == 15u) {
            static const uint8_t exponents[4] = {2, 4, 3, 5};
            local = exponents[2 * ((first >> 11) & 1u) + ((first >> 3) & 1u)];
            dx = (first % 8u) * 256u;
            dy = ((first / 256u) % 8u) * 256u;
            intensity = (first / 16u) % 16u;
        }
        step(first, second, DVG_RUNNING, 1);
        assert(dvg.pc == (op == 15u ? 3u : 4u));
        assert(dvg.x == axis(2046, dx, global + local));
        assert(dvg.y == axis(-2047, dy, global + local));
        assert(level == intensity && dvg.scale == global);
    }
}

static void check_control(void)
{
    /* Read the second word of LABS across the end of display RAM. */
    restart();
    step(0xefff, 0, DVG_RUNNING, 0);
    step(0xa012, 0x3456, DVG_RUNNING, 1);
    assert(dvg.pc == 1 && dvg.x == 0x456 && dvg.y == 18 && dvg.scale == 3);
    step(0xc100, 0, DVG_RUNNING, 0);
    step(0xc7fe, 0, DVG_RUNNING, 0);
    step(0xcfff, 0, DVG_RUNNING, 0);
    step(0xc555, 0, DVG_RUNNING, 0);
    assert(dvg.depth == 4 && dvg.pc == 0x555);
    uint16_t addresses[] = {0, 0x7ff, 0x101, 2};
    for (uint8_t i = 0; i < 4; ++i) {
        step(0xd000, 0, DVG_RUNNING, 0);
        assert(dvg.pc == addresses[i] && dvg.depth == 3u - i);
    }
    step(0xd000, 0, DVG_UNDERFLOW, 0);
    step(0xa123, 0, DVG_UNDERFLOW, 0);
    assert(dvg.pc == 3);
    restart();
    for (uint8_t i = 0; i < 4; ++i) step(0xc000, 0, DVG_RUNNING, 0);
    step(0xc789, 0, DVG_OVERFLOW, 0);
    step(0xd000, 0, DVG_OVERFLOW, 0);
    assert(dvg.pc == 1 && dvg.depth == 4);
    restart();
    step(0xb000, 0, DVG_HALTED, 0);
    step(0xf11f, 0, DVG_HALTED, 0);
    assert(dvg.pc == 1);
    dvg_words[0] = 0xe123;
    dvg_words[4095] = 0x4321;
    restart();
    assert(dvg_words[0] == 0xe123 && dvg_words[4095] == 0x4321);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    trace = fopen(argv[1], "wb");
    if (!trace) return 1;
    check_control();
    /* Replay every first word on target, rotating the global scale. */
    for (uint32_t first = 0; first < 65536; ++first)
        check_word((uint16_t)first, (uint8_t)(first % 16u));
    if (ferror(trace) || fclose(trace)) return 1;
    trace = NULL;
    for (uint8_t global = 0; global < 16u; ++global)
        for (uint32_t first = 0; first < 65536; ++first)
            if (first % 16u != global) check_word((uint16_t)first, global);
    puts("1,048,576 command and scale cases plus boundary and restart checks passed");
    return 0;
}
