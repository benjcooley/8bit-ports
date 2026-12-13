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

/* Isolate the two-score partial ordering and player-to-row mapping.
 * Inject either player as the last one to lose a ship. */
uint8_t player_rows[2];

void rank_pair(uint16_t first, uint16_t second, uint8_t last)
{
    asteroid.players = 2;
    asteroid.player = last;
    asteroid.score = last ? second : first;
    asteroid.other_score = last ? first : second;
    rank_score();
    player_rows[asteroid.player] = asteroid.rank;
    player_rows[asteroid.player ^ 1] = asteroid.next_rank;
}

/* Isolate the handoff with an extra ship and an eliminated opponent. */
uint8_t turn_state[4];

void turn_begin(uint8_t seat)
{
    asteroid_reset_state();
    asteroid.status = AST_PLAYING;
    asteroid.players = 2;
    asteroid.player = seat;
    asteroid.lives = 1;
    kind[SHIP] = 0;
    asteroid.respawn = 128;
}

void turn_tick(void)
{
    asteroid_update(0);
    turn_state[0] = asteroid.player;
    turn_state[1] = asteroid.ready;
    turn_state[2] = asteroid.respawn;
    turn_state[3] = asteroid.beat_period;
}
