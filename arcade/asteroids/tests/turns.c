/* Host fixture for rev 4 turn changes. The cold replay uses the public
 * reset and update functions. The other cases start with clean fields. */
#include <stdint.h>
#include "../asteroids_arcade.c"

static void clear_turns(void)
{
    asteroid = (asteroid_t){0};
    parked = (field_t){0};
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        kind[i] = parked_kind[i] = 0;
        speed_x[i] = speed_y[i] = parked_vx[i] = parked_vy[i] = 0;
        position_x[i] = position_y[i] = parked_x[i] = parked_y[i] = 0;
    }
}

void turns_start(uint16_t seed)
{
    clear_turns();
    asteroid.seed = seed;
    asteroid.credits = 2;
    start_game(2);
}

void turns_begin(uint8_t seat, uint8_t phase, uint8_t remaining)
{
    clear_turns();
    asteroid.players = 2;
    asteroid.player = seat;
    asteroid.tick = phase;
    asteroid.lives = remaining;
    asteroid.other_lives = 1;
    asteroid.score = 0x0123;
    asteroid.other_score = 0x0990;
    asteroid.angle = 53;
    asteroid.vx_fraction = 125;
    asteroid.vy_fraction = 3;
    asteroid.seed = 0xcdef;
    asteroid.beat_gate = 2;
    asteroid.beat_timer = 31;

    /* Mark the banks with distant rocks drifting in opposite directions.
     * A live saucer on the outgoing page must be dismissed before parking. */
    center_ship();
    parked_x[SHIP] = position_x[SHIP];
    parked_y[SHIP] = position_y[SHIP];
    kind[20] = 4;
    parked_kind[20] = 12;
    speed_x[20] = 6;
    parked_vx[20] = -7;
    position_x[20] = 800;
    parked_x[20] = 7000;
    position_y[20] = parked_y[20] = 256;
    kind[SAUCER] = 2;
    speed_x[SAUCER] = 16;
    speed_y[SAUCER] = -8;
    asteroid.rocks = parked.rocks = 1;
    asteroid.wave_size = 6;
    parked.wave_size = 4;
    asteroid.beat_period = 31;
    parked.beat_period = 48;
    asteroid.respawn = 128;
    parked.respawn = 1;
    parked.intermission = 127;
    asteroid.saucer_threshold = 7;
    asteroid.saucer_interval = 122;
    asteroid.saucer_timer = 34;
    asteroid.saucer_quiet = 38;
    parked.saucer_threshold = 5;
    parked.saucer_interval = parked.saucer_timer = 146;
}

/* An already launched shot is about to hit a small rock. The last
 * ship just died, so the hit takes the score from 9,900 to 10,000. */
void turns_final_shot(void)
{
    lose_ship();
    ++asteroid.rocks;
    kind[0] = 1;
    kind[FIRST_SHOT] = 18;
    position_x[0] = position_x[FIRST_SHOT] = 2000;
    position_y[0] = position_y[FIRST_SHOT] = 1800;
}

/* Serialize semantically named fields without exposing C ABI padding.
 * On the board each object array occupies one contiguous row in RAM. */
uint8_t turns_shared[18];
uint8_t turns_status[4];
uint8_t turns_active[7 * SLOT_COUNT + 9];
uint8_t turns_parked[7 * SLOT_COUNT + 9];

static void objects(uint8_t *out, const uint8_t *state,
                    const int8_t *vx, const int8_t *vy,
                    const uint16_t *x, const uint16_t *y)
{
    for (uint8_t i = 0; i < SLOT_COUNT; ++i) {
        out[i] = state[i];
        out[SLOT_COUNT + i] = (uint8_t)vx[i];
        out[2 * SLOT_COUNT + i] = (uint8_t)vy[i];
        out[3 * SLOT_COUNT + i] = (uint8_t)(x[i] >> 8);
        out[4 * SLOT_COUNT + i] = (uint8_t)(y[i] >> 8);
        out[5 * SLOT_COUNT + i] = (uint8_t)x[i];
        out[6 * SLOT_COUNT + i] = (uint8_t)y[i];
    }
}

void turns_snapshot(void)
{
    uint8_t shared[] = {
        asteroid.player, asteroid.tick, asteroid.ready, asteroid.lives, asteroid.other_lives,
        (uint8_t)asteroid.score, (uint8_t)(asteroid.score >> 8),
        (uint8_t)asteroid.other_score, (uint8_t)(asteroid.other_score >> 8),
        asteroid.angle, asteroid.vx_fraction, asteroid.vy_fraction, asteroid.warp,
        asteroid.beat_latch, asteroid.beat_gate, asteroid.beat_timer,
        (uint8_t)asteroid.seed, (uint8_t)(asteroid.seed >> 8)
    };
    uint8_t active[] = {
        asteroid.wave_size, asteroid.rocks, asteroid.saucer_timer, asteroid.saucer_interval,
        asteroid.saucer_quiet, asteroid.respawn, asteroid.intermission,
        asteroid.beat_period, asteroid.saucer_threshold
    };
    uint8_t other[] = {
        parked.wave_size, parked.rocks, parked.saucer_timer, parked.saucer_interval,
        parked.saucer_quiet, parked.respawn, parked.intermission,
        parked.beat_period, parked.saucer_threshold
    };
    turns_status[0] = asteroid.credits;
    turns_status[1] = asteroid.players;
    turns_status[2] = asteroid.status;
    turns_status[3] = asteroid.letter;
    objects(turns_active, kind, speed_x, speed_y, position_x, position_y);
    objects(turns_parked, parked_kind, parked_vx, parked_vy, parked_x, parked_y);
    for (uint8_t i = 0; i < sizeof shared; ++i) turns_shared[i] = shared[i];
    for (uint8_t i = 0; i < sizeof active; ++i) {
        turns_active[7 * SLOT_COUNT + i] = active[i];
        turns_parked[7 * SLOT_COUNT + i] = other[i];
    }
}
