/* Isolate the practice input from game state, just as the host does. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static uint8_t practice;
#define ARCADE_INVINCIBLE practice
#include "../pacman_arcade.c"

static void contact(uint8_t pixel, uint8_t ghost, uint8_t edible,
                    uint8_t mode, uint8_t state)
{
    uint8_t i, request, accepted;
    arcade_boot();
    arcade_game.game_mode = mode;
    arcade_game.game_state = state;
    /* A returning ghost can be dangerous during another ghost's blue time. */
    arcade_game.frightened = 1u;
    for (i = 0; i < 4u; ++i) arcade_game.ghost_inactive[i] = (uint8_t)(i != ghost);
    arcade_game.ghost_frightened[ghost] = edible;
    request = pixel ? arcade_collide_pixels() : arcade_collide_tiles();
    accepted = !practice || edible || mode != 3u || state != 3u;
    assert(request == edible);
    assert(arcade_game.selected == (accepted ? ghost + 1u : 0u));
    assert(arcade_game.lethal == (accepted && !edible ? ghost + 1u : 0u));
    assert(arcade_game.combo == edible);
}

int main(void)
{
    uint8_t pixel, ghost, edible;
    unsigned frame;
    for (practice = 0; practice < 2u; ++practice)
        for (pixel = 0; pixel < 2u; ++pixel)
            for (ghost = 0; ghost < 4u; ++ghost)
                for (edible = 0; edible < 2u; ++edible) {
                    contact(pixel, ghost, edible, 3u, 3u);
                    contact(pixel, ghost, edible, 1u, 3u);
                    contact(pixel, ghost, edible, 3u, 0x10u);
                    contact(pixel, ghost, edible, 3u, 32u);
                }

    /* A non-blue Clyde must not shield an edible Blinky. */
    practice = 1u;
    for (pixel = 0; pixel < 2u; ++pixel) {
        arcade_boot();
        arcade_game.game_mode = arcade_game.game_state = 3u;
        arcade_game.frightened = arcade_game.ghost_frightened[ARCADE_BLINKY] = 1u;
        assert((pixel ? arcade_collide_pixels() : arcade_collide_tiles()) == 1u);
        assert(arcade_game.selected == 1u && arcade_game.lethal == 0u);
    }

    /* Let the ordinary movement scheduler run until an unprotected player
     * would be out of lives, then switch protection off mid-maze. */
    arcade_boot();
    arcade_start_one_player();
    for (frame = 0; frame < 5000u; ++frame) {
        arcade_frame(0xffu, 0xffu);
        assert(!arcade_game.runtime_fault && !arcade_game.lethal && arcade_game.lives == 3u);
    }
    assert(arcade_game.dots_eaten && arcade_game.game_state == 3u);
    practice = 0u;
    for (frame = 0; frame < 5000u && !arcade_game.lethal; ++frame)
        arcade_frame(0xffu, 0xffu);
    assert(arcade_game.lethal && !arcade_game.runtime_fault);
    puts("Practice passed 128 contacts, two mixed overlaps and a 5000-frame toggle test.");
    return 0;
}
