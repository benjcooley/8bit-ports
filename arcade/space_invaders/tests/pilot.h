/* Aim for a low, nearby alien and allow for the number of formation
 * sweeps while a shot travels upward. Evade a bomb near the cannon.
 * Tests supply these input bits to the game without changing its state.
 * Include <stdlib.h> for abs(), then the game, then this file. */
static uint8_t pilot(void)
{
    int x = invaders.player_x;
    int target = x;
    int best = 4096;
    for (unsigned i = 0; i < ALIEN_COUNT; ++i) {
        int y = alien_y[i];
        if (!y) continue;
        int flight = (y - CANNON_Y - 8) / 4;
        int sweeps = (flight + invaders.alive / 2) / invaders.alive;
        int predicted = alien_x[i] + invaders.advance * sweeps;
        if (predicted > 200) predicted = 400 - predicted;
        if (predicted < 8) predicted = 16 - predicted;
        int cost = abs(predicted - x) + y / 2;
        if (cost < best) {
            best = cost;
            target = predicted;
        }
    }
    uint8_t move = target > x ? INV_RIGHT : target < x ? INV_LEFT : 0;
    uint8_t fire = !invaders.shot_y && !invaders.blast_timer && abs(target - x) <= 1;
    for (unsigned i = 0; i < 3; ++i) {
        if (!bomb_y[i] || bomb_y[i] >= 45 || abs(x + 8 - bomb_x[i]) >= 10) continue;
        move = x + 8 < bomb_x[i] ? INV_LEFT : INV_RIGHT;
        if (x < 25) move = INV_RIGHT;
        if (x > 174) move = INV_LEFT;
    }
    return move | (fire ? INV_FIRE : 0);
}
