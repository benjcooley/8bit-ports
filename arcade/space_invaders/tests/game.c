/* Host checks with the same two pages of graphics and patterns used by
 * the 8-bit builds. No display, CPU interpreter or SDL device is needed. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned sounds[6][4];
static void sound(uint8_t event, uint8_t value)
{
    assert(event > 0 && event < 6 && value < 4);
    ++sounds[event][value];
}

static void draw(int x, int y, unsigned offset, unsigned width)
{
    assert(x >= 0 && x + (int)width <= 224);
    assert(y >= 16 && y + 8 <= 224);
    assert(offset >= 0x1c00 && offset + width <= 0x1e00);
}

#define INV_DRAW(x, y, offset, width) draw((x), (y), (offset), (width))
#define INV_PIXEL(x, y) assert((x) >= 32 && (x) < 189 && (y) >= 48 && (y) < 64)
#define INV_SOUND(event, value) sound((event), (value))
#include "../space_invaders_arcade.c"
#include "pilot.h"

static void start(void)
{
    invaders_reset();
    invaders_frame(INV_START);
    assert(invaders.mode == INV_ATTRACT);
    invaders_frame(INV_COIN);
    invaders_frame(INV_COIN);
    assert(invaders.credits == 1);
    invaders_frame(INV_START);
    assert(invaders.mode == INV_PLAYING && !invaders.credits);
    assert(invaders.lives == 3 && invaders.alive == ALIEN_COUNT && !invaders.score);
}

static void controls(void)
{
    start();
    for (unsigned i = 0; i < 180; ++i) invader_move(INV_RIGHT | INV_LEFT);
    assert(invaders.player_x == 185);
    for (unsigned i = 0; i < 180; ++i) invader_move(INV_LEFT);
    assert(invaders.player_x == 16);
    invaders_frame(INV_FIRE);
    assert(invaders.shot_y == 40 && invaders.shot_x == 24);
    invaders_frame(INV_RIGHT | INV_FIRE);
    assert(invaders.player_x == 17 && invaders.shot_x == 24 && invaders.shot_y == 44);
    unsigned shots = sounds[INV_SHOT][1];
    for (unsigned i = 0; i < 60; ++i) invaders_frame(INV_FIRE);
    assert(!invaders.shot_y && sounds[INV_SHOT][1] == shots);
    invaders_frame(0);
    invaders_frame(INV_FIRE);
    assert(sounds[INV_SHOT][1] == shots + 1);
}

static void damage(void)
{
    start();
    uint16_t copy[88];
    memcpy(copy, shield, sizeof copy);
    for (unsigned i = 0; i < 4; ++i) {
        unsigned x = 32 + 45 * i;
        assert(!invader_shield(x - 1, 48));
        assert(!invader_shield(x + 22, 48));
        assert(invader_shield(x, 48));
        assert(!invader_shield(x, 48));
        assert(shield[22 * i + 21] == copy[22 * i + 21]);
    }
    assert(memcmp(copy, shield, sizeof copy));
    memcpy(copy, shield, sizeof copy);
    for (unsigned remaining = 3; remaining; --remaining) {
        invaders.attack_slot = 0;
        bomb_x[0] = invaders.player_x + 8;
        bomb_y[0] = 40;
        invader_bombs();
        assert(invaders.death_timer && !bomb_y[0]);
        for (unsigned i = 0; i < 90; ++i) invaders_frame(0);
        assert(invaders.lives == remaining - 1);
        assert(!memcmp(copy, shield, sizeof copy));
    }
    assert(invaders.mode == INV_OVER && sounds[INV_HIT][0] >= 3);
    for (unsigned i = 0; i < 180; ++i) invaders_frame(0);
    assert(invaders.mode == INV_ATTRACT);
}

static void awards(void)
{
    start();
    invaders.saucer_timer = 1;
    invader_saucer();
    assert(invaders.saucer_step && sounds[INV_SAUCER][1]);
    invaders.shot_x = invaders.saucer_x + 8;
    invaders.shot_y = SAUCER_Y - 4;
    invader_shot(0);
    assert(!invaders.saucer_step && !invaders.shot_y && sounds[INV_HIT][2]);
    assert(invaders.score == 100);
    invader_award(1390);
    assert(invaders.lives == 3);
    invader_award(10);
    assert(invaders.lives == 4 && sounds[INV_BONUS][1] == 1);
    invader_award(8500);
    assert(!invaders.score && invaders.lives == 4);
}

/* A complete wave without poking scores, hits, timers or lives. */
static void campaign(void)
{
    start();
    memset(sounds, 0, sizeof sounds);
    unsigned frames = 0;
    while (invaders.wave == 1 && frames < 5000) {
        invaders_frame(pilot());
        assert(invaders.mode == INV_PLAYING);
        ++frames;
    }
    assert(invaders.wave == 2 && invaders.alive == 55 && invaders.rack_y == 96);
    assert(sounds[INV_HIT][1] == 55 && invaders.score >= 990);
    for (unsigned i = 0; i < 4; ++i) assert(sounds[INV_STEP][i]);
    printf("Cleared wave one with controls in %u frames, score %u, %u ships\n",
           frames, (unsigned)invaders.score, (unsigned)invaders.lives);
}

static void endurance(void)
{
    uint32_t seed = 37;
    unsigned games = 0;
    for (unsigned frame = 0; frame < 60000; ++frame) {
        uint8_t input = 0;
        if (invaders.mode != INV_PLAYING) {
            input = invaders.credits ? INV_START : INV_COIN;
            if (input == INV_START) ++games;
        } else {
            seed = 1664525u * seed + 1013904223u;
            input = (uint8_t)(seed >> 29);
        }
        invaders_frame(input);
        if (invaders.mode != INV_PLAYING) continue;
        assert(invaders.player_x >= 16 && invaders.player_x <= 185);
        unsigned count = 0;
        for (unsigned i = 0; i < ALIEN_COUNT; ++i) {
            if (!alien_y[i]) continue;
            assert(alien_x[i] >= 8 && alien_x[i] <= 200);
            assert(alien_y[i] >= 40 && alien_y[i] <= 184);
            assert(alien_image[i] <= 80 && !(alien_image[i] & 15));
            ++count;
        }
        assert(count == invaders.alive);
    }
    assert(games > 1);
    printf("60,000 more frames with %u restarts passed\n", games);
}

int main(void)
{
    assert(fread(invader_assets, 1, sizeof invader_assets, stdin) == sizeof invader_assets);
    controls();
    damage();
    awards();
    campaign();
    endurance();
    return 0;
}
