/* Feed both runs only ordinary user actions. First record the pilot's
 * controls and audio cues. Then stream independent desktop pixels. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DATA_START = 0x1a93, DATA_END = 0x2000, PAUSE = 32, RESET = 64 };
static uint8_t graphics[DATA_END - DATA_START], cues;
static void plot(int x, int y);
static void stamp(int x, int y, unsigned offset, unsigned width);
static void sound(uint8_t event, uint8_t value);
#define INV_ASSET(offset) graphics[(offset) - DATA_START]
#define INV_PIXEL(x,y) plot(x, y)
#define INV_DRAW(x,y,offset,width) stamp(x, y, offset, width)
#define INV_SOUND(event,value) sound(event, value)
#include "../space_invaders_arcade.c"
#include "../preview/display.h"
#include "../tests/pilot.h"

static int record, paused;

static void sound(uint8_t event, uint8_t value)
{
    if (event == INV_SHOT) cues |= 1;
    if (event == INV_STEP) cues |= 2;
    if (event == INV_HIT) cues |= value == 0 ? 4 : 8;
    if (event == INV_SAUCER && value) cues |= 16;
    if (event == INV_BONUS) cues |= 32;
}

static void tick(uint8_t action)
{
    cues = 0;
    if (action == PAUSE) paused ^= 1;
    if (action == RESET) {
        paused = 0;
        invaders_reset();
        high_score = 0;
        memset(frame, 0, sizeof frame);
        compose();
    } else if (!paused) step(action & 31);
    if (record) {
        putchar(action);
        putchar(cues);
    } else {
        uint8_t pixels[ROWS][COLUMNS][3];
        for (int y = 0; y < ROWS; ++y)
            for (int x = 0; x < COLUMNS; ++x) {
                uint32_t dot = frame[y][x];
                pixels[y][x][0] = (uint8_t)(dot >> 16);
                pixels[y][x][1] = (uint8_t)(dot >> 8);
                pixels[y][x][2] = (uint8_t)dot;
            }
        assert(fwrite(pixels, sizeof pixels, 1, stdout) == 1);
    }
}

int main(int argc, char **argv)
{
    record = argc == 2 && !strcmp(argv[1], "--controls");
    assert(fread(graphics, sizeof graphics, 1, stdin) == 1);
    invaders_reset();
    tick(0);
    tick(INV_START);
    tick(INV_COIN);
    tick(INV_START);
    tick(INV_RIGHT | INV_FIRE);
    for (int i = 0; i < 12; ++i) tick(INV_LEFT | INV_RIGHT);
    tick(INV_FIRE);
    tick(PAUSE);
    for (int i = 0; i < 40; ++i) tick(INV_LEFT);
    tick(PAUSE);
    for (int i = 0; i < 30; ++i) tick(INV_LEFT);
    for (int run = 0; run < 2; ++run) {
        tick(RESET);
        tick(INV_COIN);
        tick(INV_START);
        int over = 0;
        for (int i = 2; i < 4096; ++i) {
            tick(!run && invaders.mode == INV_PLAYING ? pilot() : 0);
            if (invaders.mode == INV_OVER) over = 1;
        }
        if (run) assert(over && invaders.mode == INV_ATTRACT && !invaders.lives);
        else assert(invaders.wave == 2 && invaders.score == 1330);
    }
    tick(INV_COIN);
    tick(INV_START);
    assert(invaders.mode == INV_PLAYING && invaders.alive == 55);
    return ferror(stdout);
}
