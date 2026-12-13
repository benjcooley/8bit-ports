/* Host checks and a deterministic trace for cc8b execution. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "../asteroids_arcade.c"

static void word(uint16_t value)
{
    putchar(value & 255u);
    putchar(value >> 8);
}

static void snapshot(uint8_t buttons)
{
    uint16_t i;
    putchar(buttons);
    word(asteroid.seed);
    word(asteroid.score);
    word(asteroid.display_end);
    /* The remaining state and the velocities are byte fields. */
    fwrite(&asteroid.credits, 1, offsetof(asteroid_t, beat_pitch) + 1u
           - offsetof(asteroid_t, credits), stdout);
    for (i = 0; i < SLOT_COUNT; ++i) word(position_x[i]);
    for (i = 0; i < SLOT_COUNT; ++i) word(position_y[i]);
    fwrite(speed_x, 1, SLOT_COUNT, stdout);
    fwrite(speed_y, 1, SLOT_COUNT, stdout);
    fwrite(kind, 1, SLOT_COUNT, stdout);
    for (i = 0; i < asteroid.display_end; ++i) word(dvg_words[i]);
}

static void check_board(void)
{
    uint8_t rocks = 0;
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        if (!kind[i]) continue;
        if (i < ROCK_COUNT) ++rocks;
        assert(position_x[i] < 8192 && position_y[i] < 6144);
    }
    assert(rocks == asteroid.rocks);
    assert(asteroid.display_end && asteroid.display_end <= 2048);
    assert(dvg_words[asteroid.display_end - 1] == 0xb000);
    dvg_reset();
    for (uint16_t i = 0; i < 16384; ++i) {
        if (dvg_step() == DVG_RUNNING) continue;
        assert(dvg.status == DVG_HALTED && !dvg.depth);
        return;
    }
    assert(0 && "display list did not halt");
}

static void input_and_timer_checks(void)
{
    asteroid_reset();
    assert(asteroid.rocks == 4 && asteroid.lives == 3 && !asteroid.score);
    asteroid_frame(AST_LEFT | AST_FIRE);
    assert(asteroid.angle == 3 && kind[31] && !kind[30]);
    asteroid_frame(AST_RIGHT | AST_FIRE);
    assert(!asteroid.angle && !kind[30]);
    asteroid_frame(0);
    asteroid_frame(AST_FIRE);
    assert(kind[30]);
    asteroid_frame(AST_HYPERSPACE);
    assert(!kind[SHIP] && asteroid.warp && asteroid.respawn == 47);
    asteroid_frame(AST_COIN);
    asteroid_frame(AST_COIN);
    assert(asteroid.credits == 1);
    asteroid.lives = 0;
    asteroid_frame(AST_START);
    assert(asteroid.lives == 3 && !asteroid.credits && !asteroid.score);
}

/* Check the byte-sized collision test against the previous full-width
 * calculation. Cover every signed displacement and all six diagonal limits. */
static void distance_checks(void)
{
    for (int offset = -8191; offset <= 8191; ++offset) {
        uint16_t left = offset < 0 ? 0 : (uint16_t)offset;
        uint16_t right = offset < 0 ? (uint16_t)-offset : 0;
        int distance = (offset < 0 ? -offset - 1 : offset) / 2;
        assert(separation(left, right) == (distance > 255 ? 255 : distance));
    }
    const uint8_t radii[] = {42, 72, 132, 70, 100, 160};
    for (unsigned i = 0; i < sizeof radii; ++i) {
        int r = radii[i];
        for (int dx = 0; dx <= 256; ++dx) {
            for (int dy = 0; dy <= 256; ++dy) {
                position_x[0] = (uint16_t)(2 * dx);
                position_y[0] = (uint16_t)(2 * dy);
                int hit = dx <= r && dy <= r && dx + dy < r + r / 2;
                assert(contact(0, 0, 0, radii[i]) == hit);
            }
        }
    }
}

static void collision_checks(void)
{
    asteroid_reset();
    /* Inject known coordinates to cover the edge of a small rock. */
    kind[0] = 1;
    position_x[0] = 85;
    position_y[0] = 0;
    assert(contact(0, 0, 0, rock_radius[1]));
    position_x[0] = 86;
    assert(!contact(0, 0, 0, rock_radius[1]));
    position_x[0] = 64;
    position_y[0] = 62;
    assert(!contact(0, 0, 0, rock_radius[1]));
    position_y[0] = 60;
    assert(contact(0, 0, 0, rock_radius[1]));
    kind[0] = 0;
    asteroid.score = 0x0998;
    break_rock(26);
    assert(asteroid.score == 0x1000 && asteroid.lives == 4);
    assert(asteroid.rocks == 6 && kind[26] == 0xa0);
    assert((kind[22] & 7u) == 2 && (kind[21] & 7u) == 2);
    /* Finish a wave with just one fragment in its last tick. */
    for (uint8_t i = 0; i < ROCK_COUNT; ++i) kind[i] = 0;
    asteroid.rocks = 1;
    kind[0] = 0xff;
    asteroid_frame(0);
    assert(!asteroid.rocks && asteroid.intermission == 127);
    for (uint8_t i = 0; i < 126; ++i) asteroid_frame(0);
    assert(!asteroid.rocks && asteroid.intermission == 1);
    asteroid_frame(0);
    assert(asteroid.rocks == 6 && !asteroid.intermission);
    check_board();
    lose_ship();
    assert(!speed_x[SHIP] && !speed_y[SHIP] && kind[SHIP] == 0xa0);
    for (uint16_t i = 0; i < 1000 && kind[SHIP] != 1; ++i) asteroid_frame(0);
    assert(kind[SHIP] == 1);
}

/* Turn continuously and fire when a straight shot should intercept
 * a moving rock. No writes to game state or calls to the hit test. */
static uint8_t aim(void)
{
    if (kind[SHIP] != 1 || (asteroid.previous & AST_FIRE)) return AST_LEFT;
    int dx = asteroid_sine((uint8_t)(asteroid.angle + 64)) / 2;
    int dy = asteroid_sine(asteroid.angle) / 2;
    for (unsigned i = 0; i < ROCK_COUNT; ++i) {
        if (!kind[i] || kind[i] >= 128) continue;
        int radius = kind[i] & 4 ? 170 : kind[i] & 2 ? 95 : 58;
        for (int t = 1; t <= 68; ++t) {
            int x = position_x[SHIP] - position_x[i] + dx * (t + 1) - t * speed_x[i];
            int y = position_y[SHIP] - position_y[i] + dy * (t + 1) - t * speed_y[i];
            if (x * x + y * y <= radius * radius) return AST_LEFT | AST_FIRE;
        }
    }
    return AST_LEFT;
}

static void clear_wave(void)
{
    asteroid_reset();
    snapshot(255);
    unsigned tick = 0;
    while (tick < 10000 && asteroid.lives && asteroid.wave_size == 4) {
        uint8_t buttons = aim();
        asteroid_frame(buttons);
        snapshot(buttons);
        check_board();
        ++tick;
    }
    fprintf(stderr, "Clear replay: %u ticks, %u ships, %u rocks, %04X0 points\n",
            tick, asteroid.lives, asteroid.rocks, asteroid.score);
    assert(tick == 855 && asteroid.score == 0x0208 && asteroid.lives == 3);
    assert(asteroid.wave_size == 6 && asteroid.rocks == 6);
}

int main(void)
{
    for (uint16_t i = 0; i < 1024; ++i) {
        int lo = getchar(), hi = getchar();
        assert(lo != EOF && hi != EOF);
        dvg_words[2048 + i] = (uint16_t)(lo | (hi << 8));
    }
    input_and_timer_checks();
    distance_checks();
    collision_checks();
    /* Start from a warm reset. No state injection during replay. */
    asteroid_reset();
    snapshot(0);
    for (uint16_t i = 0; i < 1024; ++i) {
        uint8_t buttons = 0;
        if (i % 160 < 100) buttons |= AST_LEFT;
        else if (i % 160 < 130) buttons |= AST_RIGHT;
        if (i % 211 < 40) buttons |= AST_THRUST;
        if (i % 11 == 0) buttons |= AST_FIRE;
        if (i == 501) buttons |= AST_HYPERSPACE;
        asteroid_frame(buttons);
        check_board();
        snapshot(buttons);
    }
    fprintf(stderr, "1,024 frames passed, final score %04X0 with %u lives\n",
            (unsigned)asteroid.score, (unsigned)asteroid.lives);
    clear_wave();
    return ferror(stdout);
}
