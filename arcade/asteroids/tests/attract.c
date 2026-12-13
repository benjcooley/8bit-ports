/* Enter the last cabinet pass after the ship fragments disappear. The
 * Python driver supplies a score and a matching table on each machine. */
#include <stdint.h>
#include "../asteroids_arcade.c"

uint8_t attract_state[5];

void attract_begin(uint16_t score, uint8_t tick)
{
    asteroid_reset_state();
    asteroid.score = score;
    asteroid.tick = tick;
    asteroid.lives = 0;
    asteroid.respawn = 128;
    asteroid.status = AST_GAME_OVER;
    kind[SHIP] = 0;
}

/* Jump to the last tick before a carry without changing the high byte. */
void attract_before_wrap(void)
{
    asteroid.tick = 255;
}

void attract_frame(uint8_t buttons)
{
    asteroid_update(buttons);
    attract_state[0] = asteroid.status;
    attract_state[1] = asteroid.tick;
    attract_state[2] = asteroid.front_clock;
    attract_state[3] = asteroid.rank;
    attract_state[4] = asteroid.letter;
}
