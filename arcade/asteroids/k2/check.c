/* Continue the existing host replay after the second credit. Let the
 * score entry time out, then wait for an unattended attract display. */
#define main host_replay
#include "../tests/game.c"
#undef main

int main(void)
{
    uint16_t frame;
    uint16_t attract = 0u;
    if (host_replay()) return 1;
    /* The tied-score table follows both turns. Spend another credit. */
    asteroid_frame(AST_COIN);
    snapshot(AST_COIN);
    asteroid_frame(AST_START);
    snapshot(AST_START);
    for (frame = 0u; frame < 10000u && attract < 768u; ++frame) {
        asteroid_frame(0u);
        snapshot(0u);
        check_board();
        if (asteroid.status == AST_ATTRACT) ++attract;
    }
    assert(attract == 768u);
    return ferror(stdout);
}
