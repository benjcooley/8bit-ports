/* Exercise SDL rendering without a physical display. A scripted event pump
 * provides taps shorter than one frame and fully controlled clock steps. */
#include <assert.h>
#include <SDL.h>
#include <stdint.h>

static int scripted_event(SDL_Event *event);
static uint64_t clock_ticks;
#define SDL_GetPerformanceCounter() clock_ticks
#define SDL_GetPerformanceFrequency() 60000u
#define SDL_PollEvent(event) scripted_event(event)
#define main preview_main
#include "../preview/preview.c"
#undef main

static int scripted_event(SDL_Event *event)
{
    static unsigned tick;
    static int consumed;
    static uint8_t start_x;
    static const SDL_Scancode keys[] = {
        SDL_SCANCODE_5, SDL_SCANCODE_1, SDL_SCANCODE_P, SDL_SCANCODE_D,
        SDL_SCANCODE_P, SDL_SCANCODE_D, SDL_SCANCODE_SPACE, SDL_SCANCODE_ESCAPE
    };
    if (consumed) {
        ++tick;
        consumed = 0;
        return 0;
    }
    assert(tick < sizeof keys / sizeof keys[0]);
    if (tick == 1) assert(invaders.credits == 1);
    if (tick == 2) {
        assert(invaders.mode == INV_PLAYING);
        start_x = invaders.player_x;
    }
    if (tick == 5) assert(invaders.player_x == start_x);
    if (tick == 6) assert(invaders.player_x == start_x + 1);
    if (tick == 7) assert(invaders.shot_y);
    if (tick) clock_ticks += 1000;
    SDL_zero(*event);
    event->type = SDL_KEYDOWN;
    event->key.keysym.scancode = keys[tick];
    event->key.keysym.sym = SDL_GetKeyFromScancode(keys[tick]);
    consumed = 1;
    return 1;
}

static unsigned lit(int x, int y)
{
    return !!(frame[ROWS - 1 - y][x] & 0xffffffu);
}

static void check_columns(void)
{
    uint8_t saved = graphics[0];
    for (unsigned pattern = 0; pattern < 256; ++pattern) {
        graphics[0] = (uint8_t)pattern;
        for (int y = -8; y <= ROWS; ++y) {
            stamp(7, y, DATA_START, 1);
            for (int bit = 0; bit < 8; ++bit) {
                if (y + bit < 0 || y + bit >= ROWS) continue;
                assert(lit(7, y + bit) == ((pattern >> bit) & 1));
                frame[ROWS - 1 - y - bit][7] = 0;
            }
        }
    }
    stamp(-1, 64, DATA_START, 2);
    stamp(COLUMNS - 1, 64, DATA_START, 2);
    assert(lit(COLUMNS - 1, 64));
    graphics[0] = saved;
    memset(frame, 0, sizeof frame);
    stamp(6, 8, DATA_END - 1, 2);
    stamp(6, 8, DATA_START - 1, 3);
    assert(!lit(6, 8));
}

static void check_cabinet(void)
{
    invaders_reset();
    step(0);
    assert(invaders.mode == INV_ATTRACT && !invaders.credits);
    step(INV_COIN);
    step(INV_COIN);
    assert(invaders.credits == 1);
    step(0);
    step(INV_START);
    assert(invaders.mode == INV_PLAYING && !invaders.credits);
    assert(invaders.lives == 3 && invaders.alive == 55);
    for (int n = 0; n < 4; ++n) {
        for (int col = 0; col < 22; ++col) {
            unsigned shape = INV_ASSET(0x1d20 + 2 * col) | (INV_ASSET(0x1d21 + 2 * col) << 8);
            for (int bit = 0; bit < 16; ++bit)
                assert(lit(32 + 45 * n + col, 48 + bit) == ((shape >> bit) & 1));
        }
    }
    for (int x = 0; x < COLUMNS; ++x) assert(lit(x, 16));
    invaders.score = 4321;
    compose();
    invaders_reset();
    step(0);
    assert(high_score == 4321);
    for (int col = 0; col < 8; ++col)
        for (int bit = 0; bit < 8; ++bit)
            assert(lit(96 + col, 232 + bit) == ((INV_ASSET(DIGITS + 4 * 8 + col) >> bit) & 1));
    assert(button(SDL_SCANCODE_RETURN) == INV_START);
    assert(button(SDL_SCANCODE_A) == INV_LEFT);
    assert(button(SDL_SCANCODE_D) == INV_RIGHT);
    assert(!button(SDL_SCANCODE_ESCAPE));
}

int main(void)
{
    assert(fread(graphics, 1, sizeof graphics, stdin) == sizeof graphics);
    check_columns();
    check_cabinet();
    invaders_reset();
    assert(play());
    SDL_Quit();
    puts("67,840 column cases, clipping, four shields, HUD, SDL input and pause passed");
    return 0;
}
