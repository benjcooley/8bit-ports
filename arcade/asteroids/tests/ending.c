/* Model the moment after a ship dies, with up to four player shots
 * still in flight. There is no fresh movement input or further contact. */
#include <stdint.h>
#include "../asteroids_arcade.c"

void ending_begin(uint8_t lives, uint8_t tick, uint8_t shots, uint8_t lifetime)
{
    asteroid_reset_state();
    asteroid.status = AST_PLAYING;
    asteroid.players = 1u;
    center_ship();
    for (uint8_t slot = 0; slot < ROCK_COUNT; ++slot) kind[slot] = 0;
    /* An inert distant rock prevents the next wave from starting. */
    asteroid.rocks = 1;
    kind[0] = 4;
    position_x[0] = 1024;
    asteroid.tick = tick;
    asteroid.lives = (uint8_t)(lives + 1u);
    lose_ship();
    for (uint8_t i = 0; i < 4; ++i)
        kind[FIRST_SHOT + i] = (shots & (1u << i)) ? lifetime : 0;
}

/* Keep the packed C layout private to this driver. */
uint8_t ending_state[8];

uint16_t ending_frame(void)
{
    asteroid_frame(0);
    ending_state[0] = (uint8_t)(asteroid.status != AST_PLAYING);
    ending_state[1] = (uint8_t)(asteroid.status == AST_WAITING);
    ending_state[2] = asteroid.respawn;
    ending_state[3] = kind[SHIP];
    for (uint8_t i = 0; i < 4; ++i)
        ending_state[4 + i] = kind[FIRST_SHOT + i];
    return asteroid.display_end;
}
