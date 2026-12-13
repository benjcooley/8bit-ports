/* Emit two independent streams. The instruction cases start at chosen
 * machine states. The game replay receives only ordinary cabinet inputs. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../space_invaders_arcade.c"
#include "pilot.h"

static void word(uint16_t value)
{
    putchar(value & 255u);
    putchar(value >> 8);
}

static void snapshot(uint8_t buttons)
{
    putchar(buttons);
    word(invaders.score);
    word(invaders.saucer_timer);
    /* The remaining fields are bytes. Exclude host tail padding. */
    fwrite(&invaders.credits, 1, offsetof(invaders_t, saucer_step) + 1u
           - offsetof(invaders_t, credits), stdout);
    fwrite(alien_x, 1, ALIEN_COUNT, stdout);
    fwrite(alien_y, 1, ALIEN_COUNT, stdout);
    fwrite(alien_image, 1, ALIEN_COUNT, stdout);
    for (unsigned i = 0; i < SHIELD_COUNT * SHIELD_WIDTH; ++i) word(shield[i]);
    fwrite(bomb_x, 1, 3, stdout);
    fwrite(bomb_y, 1, 3, stdout);
    fwrite(bomb_pose, 1, 3, stdout);
}

static void instruction_cases(void)
{
    for (unsigned x = 16; x <= 185; ++x) {
        for (unsigned input = 0; input < 4; ++input) {
            invaders.player_x = (uint8_t)x;
            invader_move((input & 1 ? INV_LEFT : 0) | (input & 2 ? INV_RIGHT : 0));
            putchar(invaders.player_x);
        }
    }
    for (unsigned x = 0; x <= 48; ++x) {
        for (unsigned y = 48; y <= 160; y += 8) {
            invaders.rack_x = (uint8_t)x;
            invaders.rack_y = (uint8_t)y;
            for (unsigned i = 0; i < ALIEN_COUNT; ++i) {
                invader_place((uint8_t)i);
                putchar(alien_x[i]);
                putchar(alien_y[i]);
                putchar(alien_image[i]);
            }
        }
    }
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--original")) {
        instruction_cases();
        return ferror(stdout);
    }
    if (fread(invader_assets, 1, sizeof invader_assets, stdin) != sizeof invader_assets)
        return 1;
    for (unsigned run = 0; run < 2; ++run) {
        invaders_reset();
        snapshot(255u);
        for (unsigned frame = 0; frame < 4096; ++frame) {
            uint8_t keys = 0;
            if (!frame) keys = INV_COIN;
            else if (frame == 1) keys = INV_START;
            else if (!run && invaders.mode == INV_PLAYING) keys = pilot();
            invaders_frame(keys);
            snapshot(keys);
        }
        if (!run && invaders.wave < 2u) return 2;
        fprintf(stderr, "Replay %u ended on wave %u with %u points and %u lives\n",
                run, invaders.wave, invaders.score, invaders.lives);
    }
    return ferror(stdout);
}
