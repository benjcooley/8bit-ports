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
    /* Encode the parked score explicitly so host byte order cannot leak. */
    fwrite(&asteroid.credits, 1, offsetof(asteroid_t, players) + 1u
           - offsetof(asteroid_t, credits), stdout);
    word(asteroid.other_score);
    fwrite(&asteroid.other_lives, 1, 7, stdout);
    for (i = 0; i < SLOT_COUNT; ++i) word(position_x[i]);
    for (i = 0; i < SLOT_COUNT; ++i) word(position_y[i]);
    fwrite(speed_x, 1, SLOT_COUNT, stdout);
    fwrite(speed_y, 1, SLOT_COUNT, stdout);
    fwrite(kind, 1, SLOT_COUNT, stdout);
    for (i = 0; i < SCORE_COUNT; ++i) word(high_scores[i]);
    fwrite(initials, 1, 30, stdout);
    putchar(debris_count);
    for (i = 0; i < DEBRIS_PIECES; ++i) word(debris_x[i]);
    for (i = 0; i < DEBRIS_PIECES; ++i) word(debris_y[i]);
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

static void step(uint8_t buttons, uint8_t record)
{
    asteroid_frame(buttons);
    if (record) snapshot(buttons);
    check_board();
}

/* Replay a real cold cabinet, including the price line, coin validation,
 * rejected starts and the 128-tick first-player prompt. Coin 2 arriving
 * early pays coin 1 immediately on acceptance. */
static void paid_start(uint8_t seats, uint8_t record)
{
    asteroid_reset();
    if (record) snapshot(255);
    assert(!asteroid.players && !asteroid.credits && !asteroid.lives);
    assert(asteroid.status == AST_ATTRACT && !kind[SHIP] && asteroid.rocks == 4);
    for (unsigned i = 1; i <= 93; ++i) {
        uint8_t buttons = 0;
        if (i == 1 || (i == 6 && seats == 2)) buttons = AST_COIN;
        if (i == 8) buttons = AST_START_TWO;
        if (i == 93) buttons = seats == 1 ? AST_START : AST_START_TWO;
        step(buttons, record);
        if (i < 93) {
            assert(asteroid.status == AST_ATTRACT && !asteroid.players);
            assert(asteroid.credits == (seats == 1 ? (i >= 32) : (i >= 7) + (i >= 37)));
        }
    }
    assert(asteroid.players == seats && !asteroid.credits && !asteroid.banner);
    assert(asteroid.ready == 128 && asteroid.intermission == 127 && !asteroid.rocks);
    for (unsigned i = 1; i <= 128; ++i) {
        step(0, record);
        assert(asteroid.banner && asteroid.ready == 128-i);
        if (i < 128) assert(!kind[SHIP] && !asteroid.rocks);
    }
    assert(asteroid.tick == 221 && asteroid.lives == 3 && asteroid.rocks == 4 && kind[SHIP]);
}

static void input_and_timer_checks(void)
{
    paid_start(1, 0);
    assert(asteroid.rocks == 4 && asteroid.lives == 3 && !asteroid.score);
    asteroid_frame(AST_LEFT | AST_FIRE);
    assert(asteroid.angle == 3 && kind[SLOT_COUNT-1] && !kind[SLOT_COUNT-2]);
    asteroid_frame(AST_RIGHT | AST_FIRE);
    assert(!asteroid.angle && !kind[SLOT_COUNT-2]);
    asteroid_frame(0);
    asteroid_frame(AST_FIRE);
    assert(kind[SLOT_COUNT-2]);
    asteroid_frame(AST_HYPERSPACE);
    assert(!kind[SHIP] && asteroid.warp && asteroid.respawn == 47);
    for (unsigned i = 0; i < 32; ++i) asteroid_frame(AST_COIN);
    assert(asteroid.credits == 1);
    asteroid_frame(AST_START);
    assert(asteroid.credits == 1 && asteroid.status == AST_PLAYING);
}

static uint8_t test_contact(uint8_t target, uint16_t x, uint16_t y, uint8_t radius)
{
    contact_x = x;
    contact_y = y;
    return contact(target, radius);
}

/* Compare the two inlined axes with signed, full-width arithmetic.
 * Cover all displacements and the diagonal cut for every hit radius. */
static void distance_checks(void)
{
    const uint8_t radii[] = {42, 72, 132, 70, 100, 160, 61, 91, 151, 79, 109, 169};
    for (unsigned i = 0; i < sizeof radii; ++i) {
        int r = radii[i];
        for (int offset = -8191; offset <= 8191; ++offset) {
            uint16_t left = offset < 0 ? 0 : (uint16_t)offset;
            uint16_t right = offset < 0 ? (uint16_t)-offset : 0;
            int distance = (offset < 0 ? -offset - 1 : offset) / 2;
            position_x[0] = left;
            position_y[0] = left;
            assert(test_contact(0, right, left, radii[i]) == (distance <= r));
            assert(test_contact(0, left, right, radii[i]) == (distance <= r));
        }
        for (int dx = 0; dx <= 256; ++dx) {
            for (int dy = 0; dy <= 256; ++dy) {
                position_x[0] = (uint16_t)(2 * dx);
                position_y[0] = (uint16_t)(2 * dy);
                int hit = dx <= r && dy <= r && dx + dy < r + r / 2;
                assert(test_contact(0, 0, 0, radii[i]) == hit);
            }
        }
    }
}

static void collision_checks(void)
{
    paid_start(1, 0);
    /* Inject known coordinates to cover the edge of a small rock. */
    kind[0] = 1;
    position_x[0] = 85;
    position_y[0] = 0;
    assert(test_contact(0, 0, 0, rock_radius[1]));
    position_x[0] = 86;
    assert(!test_contact(0, 0, 0, rock_radius[1]));
    position_x[0] = 64;
    position_y[0] = 62;
    assert(!test_contact(0, 0, 0, rock_radius[1]));
    position_y[0] = 60;
    assert(test_contact(0, 0, 0, rock_radius[1]));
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
    assert(!asteroid.rocks && asteroid.intermission == 126);
    for (uint8_t i = 0; i < 126; ++i) asteroid_frame(0);
    assert(!asteroid.rocks && asteroid.intermission == 0);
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
    paid_start(1, 1);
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
    assert(tick == 1158 && asteroid.score == 0x0208 && asteroid.lives == 3);
    assert(asteroid.wave_size == 6 && asteroid.rocks == 6);
}

/* A shot in flight can rescue a player who has just lost the last
 * ship. Exercise the wait, a miss and a 10,000-point hit separately. */
static void last_shot_checks(void)
{
    for (int hit = 0; hit <= 1; ++hit) {
        paid_start(1, 0);
        asteroid.score = 0x0998;
        asteroid.lives = 1;
        lose_ship();
        kind[FIRST_SHOT] = 2;
        position_x[FIRST_SHOT] = 2000;
        position_y[FIRST_SHOT] = 2000;
        asteroid_frame(0);
        assert(asteroid.status == AST_PLAYING && !asteroid.lives);
        if (hit) {
            position_x[26] = 2000;
            position_y[26] = 2000;
        }
        for (int tick = 0; tick < 8; ++tick) asteroid_frame(0);
        assert(!kind[FIRST_SHOT]);
        assert(asteroid.status == (hit ? AST_PLAYING : AST_GAME_OVER));
        assert(asteroid.lives == hit);
        if (hit) assert(asteroid.score == 0x1000);
    }
}

/* Aim until a hit, then try repeated hyperspace jumps. Between turns
 * use distinct initial letters, releasing for five ticks after each tap. */
static uint8_t finish_buttons(unsigned frame)
{
    if (asteroid.status == AST_PLAYING) return asteroid.score ? AST_HYPERSPACE : aim();
    if (asteroid.status != AST_INITIALS) return 0;
    uint8_t buttons = frame % 8 < 3 ? AST_HYPERSPACE : 0;
    if (asteroid.player) buttons |= AST_LEFT;
    return buttons;
}

static void play_to_end(void)
{
    paid_start(1, 1);
    for (unsigned frame = 222; frame <= 1564; ++frame) {
        uint8_t buttons = finish_buttons(frame);
        if (frame == 1533) buttons = AST_COIN;
        if (frame >= 1534) buttons = AST_START;
        step(buttons, 1);
        if (frame == 1564) {
            /* A held Start takes effect on the tick the coin pays. */
            assert(asteroid.lives == 3 && !asteroid.score && !asteroid.credits);
            assert(asteroid.status == AST_PLAYING && asteroid.ready == 128);
            assert(!kind[SHIP] && !asteroid.rocks);
            assert(high_scores[0] == 0x06 && initials[0] == 1 && initials[1] == 1 && initials[2] == 1);
            continue;
        }
        assert(asteroid.lives == (frame < 453 ? 3 : frame < 804 ? 2 : frame < 1316 ? 1 : 0));
        assert(asteroid.status == (frame < 1317 ? AST_PLAYING :
                                   frame < 1509 ? AST_GAME_OVER :
                                   frame == 1509 ? AST_WAITING :
                                   frame < 1530 ? AST_INITIALS : AST_SCORES));
        if (frame >= 1316) assert(asteroid.score == 0x06);
        if (frame == 1508) assert(asteroid.respawn == 128 && !kind[SHIP]);
        if (frame >= 1509) assert(asteroid.respawn == 16 && !kind[SHIP] && high_scores[0] == 0x06);
    }
    fprintf(stderr, "Three deaths, 00060, GAME OVER, initials, high scores, credit and held Start passed\n");
}

/* Inject a surviving player with a bonus ship after the other seat
 * has been eliminated. The cabinet still presents the full turn delay. */
static void bonus_turn(void)
{
    paid_start(1, 0);
    asteroid.players = 2;
    asteroid.player = 1;
    asteroid.lives = 1;
    asteroid.respawn = 128;
    kind[SHIP] = 0;
    for (unsigned tick = 0; tick < 128; ++tick) {
        asteroid_frame(AST_THRUST | AST_FIRE);
        assert(asteroid.player == 1 && asteroid.lives == 1);
        assert(asteroid.ready == 128 - tick && asteroid.respawn == 16);
        assert(!kind[SHIP] && !kind[SLOT_COUNT - 1]);
    }
    asteroid_frame(0);
    assert(!asteroid.ready && asteroid.respawn == 15 && asteroid.beat_period == 48);
}

/* Start with one insufficient credit. Each player scores before taking
 * repeated warp risks. The tied scores exercise P2-first initials entry. */
static void play_two(void)
{
    unsigned switches = 0;
    paid_start(2, 1);
    for (unsigned i = 222; i <= 3634; ++i) {
        uint8_t seat = asteroid.player;
        step(finish_buttons(i), 1);
        assert(asteroid.players == 2 && !asteroid.credits);
        if (asteroid.ready) assert(!kind[SHIP]);
        if (seat != asteroid.player && asteroid.status == AST_PLAYING) {
            ++switches;
            assert(asteroid.lives && asteroid.ready == 128);
            assert(asteroid.rocks == (switches == 1 ? 4 : 7));
            assert(asteroid.other_score == 6 && asteroid.score == (switches == 1 ? 0 : 6));
        }
    }
    assert(switches == 5 && !asteroid.lives && !asteroid.other_lives);
    assert(asteroid.status == AST_SCORES && high_scores[0] == 6 && high_scores[1] == 6);
    assert(initials[0] > 1 && initials[3] == 1);
    fprintf(stderr, "Two credits, six turns, tied scores and both initials passed\n");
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
    last_shot_checks();
    bonus_turn();
    /* Start from a warm reset. No state injection during replay. */
    paid_start(1, 1);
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
    play_to_end();
    play_two();
    return ferror(stdout);
}
