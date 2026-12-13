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
    fwrite(&asteroid.other_lives, 1, 4, stdout);
    for (i = 0; i < SLOT_COUNT; ++i) word(position_x[i]);
    for (i = 0; i < SLOT_COUNT; ++i) word(position_y[i]);
    fwrite(speed_x, 1, SLOT_COUNT, stdout);
    fwrite(speed_y, 1, SLOT_COUNT, stdout);
    fwrite(kind, 1, SLOT_COUNT, stdout);
    for (i = 0; i < SCORE_COUNT; ++i) word(high_scores[i]);
    fwrite(initials, 1, 30, stdout);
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
    assert(asteroid.angle == 3 && kind[SLOT_COUNT-1] && !kind[SLOT_COUNT-2]);
    asteroid_frame(AST_RIGHT | AST_FIRE);
    assert(!asteroid.angle && !kind[SLOT_COUNT-2]);
    asteroid_frame(0);
    asteroid_frame(AST_FIRE);
    assert(kind[SLOT_COUNT-2]);
    asteroid_frame(AST_HYPERSPACE);
    assert(!kind[SHIP] && asteroid.warp && asteroid.respawn == 47);
    asteroid_frame(AST_COIN);
    asteroid_frame(AST_COIN);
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
    asteroid_reset();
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
    assert(tick == 1088 && asteroid.score == 0x0208 && asteroid.lives == 3);
    assert(asteroid.wave_size == 6 && asteroid.rocks == 6);
}

/* A shot in flight can rescue a player who has just lost the last
 * ship. Exercise the wait, a miss and a 10,000-point hit separately. */
static void last_shot_checks(void)
{
    for (int hit = 0; hit <= 1; ++hit) {
        asteroid_reset();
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

/* Inputs only. Fail two hyperspace jumps, then fly straight into a rock.
 * Wait beyond the explosion, add a credit with Start held, then press
 * Start again. No injected state or shortcut through the reset command. */
static void play_to_end(void)
{
    asteroid_reset();
    snapshot(255);
    for (uint16_t frame = 1; frame <= 1200; ++frame) {
        uint8_t buttons = 0;
        if (frame == 3 || frame == 373) buttons = AST_HYPERSPACE;
        if (frame >= 741 && frame <= 908) buttons = AST_THRUST;
        if (frame == 920) buttons = AST_START;
        /* Three deliberate confirmations, with time to release the switch. */
        if ((frame >= 1104 && frame <= 1106) || (frame >= 1112 && frame <= 1114) ||
            (frame >= 1120 && frame <= 1122)) buttons = AST_HYPERSPACE;
        if (frame == 1197 || frame == 1200) buttons = AST_START;
        if (frame == 1198) buttons = AST_COIN | AST_START;
        asteroid_frame(buttons);
        snapshot(buttons);
        check_board();
        if (frame == 1200) {
            assert(asteroid.lives == 3 && !asteroid.score && !asteroid.credits);
            assert(asteroid.status == AST_PLAYING && kind[SHIP] == 1 && asteroid.rocks == 4);
            assert(high_scores[0] == 2 && initials[0] == 1 && initials[1] == 1 && initials[2] == 1);
            continue;
        }
        assert(asteroid.lives == (frame < 50 ? 3 : frame < 420 ? 2 : frame < 908 ? 1 : 0));
        assert(asteroid.status == (frame < 909 ? AST_PLAYING :
                                   frame < 1101 ? AST_GAME_OVER :
                                   frame == 1101 ? AST_WAITING :
                                   frame < 1122 ? AST_INITIALS : AST_SCORES));
        if (frame >= 908) assert(asteroid.score == 2);
        if (frame == 1100) assert(asteroid.respawn == 128 && !kind[SHIP]);
        if (frame >= 1101) {
            assert(asteroid.respawn == 16 && !kind[SHIP] && high_scores[0] == 2);
            assert(asteroid.credits == (frame >= 1198));
        }
    }
    fprintf(stderr, "Three deaths, 00020, GAME OVER, initials, high scores, credit and restart passed\n");
}

/* Inject a surviving player with a bonus ship after the other seat
 * has been eliminated. The cabinet still presents the full turn delay. */
static void bonus_turn(void)
{
    asteroid_reset();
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
    asteroid_reset();
    snapshot(255);
    for (unsigned i = 1; i <= 3258; ++i) {
        uint8_t buttons = 0;
        uint8_t seat = asteroid.player;
        if (i == 1 || i == 4) buttons = AST_COIN;
        if (i == 2 || i == 6) buttons = AST_START_TWO;
        if (i > 6 && asteroid.status == AST_PLAYING)
            buttons = !asteroid.score && kind[SHIP] == 1 ? aim() : AST_HYPERSPACE;
        if (asteroid.status == AST_INITIALS) {
            if (i % 8 < 3) buttons = AST_HYPERSPACE;
            if (seat == 1) buttons |= AST_LEFT;
        }
        asteroid_frame(buttons);
        check_board();
        snapshot(buttons);
        if (i == 2) assert(asteroid.credits == 1 && !asteroid.players);
        if (i < 6) continue;
        assert(asteroid.players == 2 && !asteroid.credits);
        if (asteroid.ready) assert(!kind[SHIP]);
        if (seat != asteroid.player && asteroid.status == AST_PLAYING) {
            ++switches;
            assert(asteroid.lives && asteroid.ready == 128);
            assert(asteroid.rocks == (switches == 1 ? 4 : 6));
            assert(asteroid.other_score == 4 && asteroid.score == (switches == 1 ? 0 : 4));
        }
    }
    assert(switches == 5 && !asteroid.lives && !asteroid.other_lives);
    assert(asteroid.status == AST_SCORES && high_scores[0] == 4 && high_scores[1] == 4);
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
    play_to_end();
    play_two();
    return ferror(stdout);
}
