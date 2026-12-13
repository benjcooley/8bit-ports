/* Run the saucer clock in isolation. A retained sound value models the
 * output latch, so a steady siren need not generate a new event per tick. */
#include <stdint.h>
static void capture(uint8_t event, uint8_t value);
#define AST_SOUND(event, value) capture(event, value)
#include "../asteroids_arcade.c"

static uint8_t siren, blast, extra, enemy_trigger;
uint16_t flight[11];
uint16_t impact[13];

static void capture(uint8_t event, uint8_t value)
{
    if (event == AST_SOUND_SAUCER) siren = value;
    if (event == AST_SOUND_ENEMY_FIRE) ++enemy_trigger;
    if (event == AST_SOUND_EXPLODE) blast = 1;
    if (event == AST_SOUND_EXTRA) extra = 1;
}

static void snapshot(void)
{
    flight[0] = kind[SAUCER];
    flight[1] = asteroid.saucer_timer;
    flight[2] = asteroid.saucer_interval;
    flight[3] = asteroid.saucer_threshold;
    flight[4] = asteroid.saucer_quiet;
    flight[5] = asteroid.seed;
    /* The next entry reuses the low part of Y but always overwrites X. */
    flight[6] = kind[SAUCER] ? position_x[SAUCER] : 0;
    flight[7] = position_y[SAUCER];
    flight[8] = (uint8_t)speed_x[SAUCER];
    flight[9] = (uint8_t)speed_y[SAUCER];
    flight[10] = siren;
}

void flight_begin(void)
{
    asteroid_reset_state();
    /* Isolate an active field with the board probe's seed and phase. */
    asteroid.status = AST_PLAYING;
    asteroid.players = 1u;
    asteroid.lives = 3u;
    asteroid.saucer_interval = 146u;
    asteroid.saucer_threshold = 6u;
    kind[SHIP] = 1u;
    center_ship();
    siren = 0;
}

void flight_tick(void)
{
    ++asteroid.tick;
    update_saucer();
    move_objects();
    saucer_sound();
    asteroid_random();
    snapshot();
}

/* Isolate the entry decision on a fourth tick, before the first move. */
void flight_entry(uint16_t seed, uint8_t interval, uint8_t score_high,
                  uint8_t quiet, uint8_t rocks, uint8_t ship)
{
    flight_begin();
    asteroid.tick = 4;
    asteroid.seed = seed;
    asteroid.score = (uint16_t)((uint16_t)score_high << 8);
    asteroid.saucer_interval = interval;
    asteroid.saucer_timer = 1;
    asteroid.saucer_quiet = quiet;
    asteroid.rocks = rocks;
    kind[SHIP] = ship;
    position_y[SAUCER] = 0xa5;
    update_saucer();
    saucer_sound();
    snapshot();
}

/* Place just one counterpart near a live saucer. The board subtracts
 * the moving object's coordinates, so reverse the offsets for a shot. */
void flight_contact(uint8_t size, uint8_t shot, uint8_t ship, uint8_t rock,
                    int16_t dx, int16_t dy, uint16_t score)
{
    flight_begin();
    for (uint8_t i = 0; i < ROCK_COUNT; ++i) kind[i] = 0;
    asteroid.rocks = rock != 0;
    asteroid.score = score;
    asteroid.saucer_timer = 7;
    asteroid.saucer_interval = 140;
    asteroid.saucer_quiet = 3;
    kind[SAUCER] = size;
    kind[FIRST_SHOT] = shot;
    kind[SHIP] = ship;
    kind[0] = rock;
    position_x[SAUCER] = position_y[SAUCER] = 2048;
    position_x[SHIP] = position_x[0] = (uint16_t)(2048 + dx);
    position_y[SHIP] = position_y[0] = (uint16_t)(2048 + dy);
    position_x[FIRST_SHOT] = (uint16_t)(2048 - dx);
    position_y[FIRST_SHOT] = (uint16_t)(2048 - dy);
    blast = extra = 0;
    saucer_sound();
    collisions();
    saucer_sound();
    impact[0] = kind[SAUCER];
    impact[1] = kind[FIRST_SHOT];
    impact[2] = kind[SHIP];
    impact[3] = kind[0];
    impact[4] = asteroid.score;
    impact[5] = asteroid.lives;
    impact[6] = asteroid.respawn;
    impact[7] = asteroid.rocks;
    impact[8] = asteroid.saucer_timer;
    impact[9] = asteroid.saucer_quiet;
    impact[10] = siren;
    impact[11] = blast;
    impact[12] = extra;
}

/* Give the board probe access to the heading and sound edge without
 * exposing the host ABI of asteroid_t to Python. */
uint8_t heading(uint8_t dx, uint8_t dy)
{
    return aim_angle(dx, dy);
}

uint16_t hostile[7];

void fire_probe(uint16_t seed, uint8_t score_high, uint8_t size, uint8_t occupied,
                uint16_t ship_x, uint16_t ship_y, uint16_t x, uint16_t y,
                int8_t vx, int8_t vy)
{
    flight_begin();
    asteroid.seed = seed;
    asteroid.score = (uint16_t)score_high << 8;
    asteroid.saucer_timer = 1u;
    asteroid.tick = 4u;
    kind[SAUCER] = size;
    kind[ENEMY_SHOT] = occupied & 1u;
    kind[ENEMY_SHOT + 1] = occupied & 2u;
    position_x[SHIP] = ship_x;
    position_y[SHIP] = ship_y;
    position_x[SAUCER] = x;
    position_y[SAUCER] = y;
    speed_x[SAUCER] = vx;
    speed_y[SAUCER] = vy;
    enemy_trigger = 0;
    update_saucer();
    hostile[0] = asteroid.seed;
    hostile[1] = asteroid.saucer_timer;
    hostile[2] = enemy_trigger;
}

/* A ship and a rock can both be in reach. The shot should hit the ship
 * first. A rock destroyed by the saucer must never earn points. */
void enemy_contact(uint8_t ship, uint8_t rock, int16_t dx, int16_t dy)
{
    flight_begin();
    for (uint8_t i = 0; i < ROCK_COUNT; ++i) kind[i] = 0;
    asteroid.rocks = rock != 0;
    kind[0] = rock;
    kind[SHIP] = ship;
    kind[ENEMY_SHOT] = 13;
    position_x[ENEMY_SHOT] = position_y[ENEMY_SHOT] = 2048;
    position_x[0] = position_x[SHIP] = (uint16_t)(2048 + dx);
    position_y[0] = position_y[SHIP] = (uint16_t)(2048 + dy);
    collisions();
    hostile[0] = kind[ENEMY_SHOT];
    hostile[1] = kind[SHIP];
    hostile[2] = kind[0];
    hostile[3] = asteroid.lives;
    hostile[4] = asteroid.respawn;
    hostile[5] = asteroid.rocks;
    hostile[6] = asteroid.score;
}

void move_probe(uint8_t tick)
{
    asteroid.tick = tick;
    move_objects();
}
