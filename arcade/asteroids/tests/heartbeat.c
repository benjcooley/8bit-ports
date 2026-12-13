/* Exercise the portable clock and sound hook without motion or collisions. */
#include <stdint.h>
static void capture(uint8_t event, uint8_t value);
#define AST_SOUND(event, value) capture(event, value)
#include "../asteroids_arcade.c"

/* Expose the latch, gate, gap and period, then the event count and value. */
uint8_t beat_state[6];

static void capture(uint8_t event, uint8_t value)
{
    if (event == AST_SOUND_BEAT) {
        ++beat_state[4];
        beat_state[5] = value;
    }
}

void beat_begin(void)
{
    asteroid_reset_state();
    asteroid.beat_latch = 4u;
    asteroid.beat_timer = 48u;
}

void beat_frame(uint8_t ship, uint8_t warp, uint8_t rocks)
{
    beat_state[4] = 0;
    beat_state[5] = 0;
    if (asteroid.rocks == 0 && rocks != 0) launch_wave();
    kind[SHIP] = ship;
    asteroid.warp = warp;
    asteroid.rocks = rocks;
    ++asteroid.tick;
    accelerate_beat();
    heartbeat();
    beat_state[0] = asteroid.beat_latch;
    beat_state[1] = asteroid.beat_gate;
    beat_state[2] = asteroid.beat_timer;
    beat_state[3] = asteroid.beat_period;
}
