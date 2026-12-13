/* Use the real SDL window, streaming texture and audio path with dummy
 * drivers. Script the event pump and clock so pause and taps are repeatable. */
#include <SDL.h>
#include <assert.h>
#include <stdint.h>

static int scripted_event(SDL_Event *event);
static uint64_t counter;
static int waiting;
#define SDL_GetPerformanceCounter() counter
#define SDL_GetPerformanceFrequency() 60000u
#define SDL_PollEvent(event) scripted_event(event)
#define main preview_main
#include "../preview/viewer.c"
#undef main

/* Compare the same raster with and without a continuous beam path.
 * A blank move back to the same vertex must still break the join. */
static int turn_light(int x, int split)
{
    int row = VECTOR_HEIGHT - 1 - 16;
    vector_clear();
    vector_move(8, 16);
    vector_draw(16, 16, 3);
    if (split == 1) vector_move(16, 16);
    if (split == 2) vector_draw(16, 16, 0);
    vector_draw(x, 24, 3);
    phosphor();
    assert(vector_pixels[row][16] == 3);
    return light[row][16];
}

static void check_corners(void)
{
    int right = turn_light(16, 0);
    assert(right > turn_light(16, 1));
    assert(right > turn_light(16, 2));
    int acute = turn_light(12, 0);
    assert(acute > turn_light(12, 1));
    int obtuse = turn_light(20, 0);
    assert(obtuse == turn_light(20, 1));

    /* A square's first corner lights up only when its last side closes
     * the path. The dot at (48, 8) keeps the wider shot highlight. */
    int row = VECTOR_HEIGHT - 1 - 8;
    vector_clear();
    vector_move(8, 8);
    vector_draw(24, 8, 3);
    vector_draw(24, 24, 3);
    vector_draw(8, 24, 3);
    phosphor();
    assert(light[row][8] == light[row - 16][8]);
    assert(light[row][8] < light[row][24]);
    vector_draw(8, 8, 3);
    vector_move(48, 8);
    vector_draw(48, 8, 3);
    phosphor();
    assert(light[row][8] == right && light[row][24] == right);
    assert(light[row][48] == 3 * 42 && light[row][49] == 3 * 26);
    assert(vector_pixels[row][48] == 3 && !vector_pixels[row][49]);
    vector_clear();
    vector_move(8, 8);
    vector_draw(24, 8, 3);
    phosphor();
    assert(light[row][8] == light[row][24] && !light[row][48]);
    assert(light[row][8] == 3 * (23 + 5 + 1));
}

static int scripted_event(SDL_Event *event)
{
    static unsigned step;
    static uint8_t consumed, paused_tick, reset_tick;
    static const SDL_Scancode script[] = {
        SDL_SCANCODE_A, SDL_SCANCODE_P, SDL_SCANCODE_H, SDL_SCANCODE_P,
        SDL_SCANCODE_R, SDL_SCANCODE_ESCAPE
    };
    if (consumed) {
        consumed = 0;
        ++step;
        return 0;
    }
    if (waiting && step < 2) {
        assert(asteroid.tick == 1);
        assert(asteroid.display_end > 1);
        counter += 1000;
        SDL_zero(*event);
        event->type = SDL_KEYDOWN;
        event->key.keysym.scancode = step ? SDL_SCANCODE_P : SDL_SCANCODE_H;
        consumed = 1;
        return 1;
    }
    if (waiting && step == 2) {
        assert(asteroid.tick == 2 && !asteroid.warp);
        counter += 1000; /* Give the next tap a full frame after resuming. */
        waiting = 0;
        step = 0;
    }
    assert(step < sizeof script / sizeof script[0]);
    if (step == 1) {
        /* The single A tap should arrive on exactly one frame. */
        assert(asteroid.previous & AST_LEFT);
        paused_tick = asteroid.tick;
    }
    if (step == 2 || step == 3) assert(asteroid.tick == paused_tick);
    if (step == 4) {
        assert(asteroid.tick == (uint8_t)(paused_tick + 1));
        assert(!asteroid.previous);
        reset_tick = asteroid.tick;
    }
    if (step == 5) assert(asteroid.tick != reset_tick);
    if (step) counter += 1000;
    SDL_zero(*event);
    event->type = SDL_KEYDOWN;
    event->key.keysym.scancode = script[step];
    event->key.keysym.sym = SDL_GetKeyFromScancode(script[step]);
    consumed = 1;
    return 1;
}

int main(int argc, char **args)
{
    check_corners();
    static const SDL_Scancode keys[] = {
        SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP,
        SDL_SCANCODE_SPACE, SDL_SCANCODE_H, SDL_SCANCODE_5, SDL_SCANCODE_1
    };
    static const uint8_t buttons[] = {
        AST_LEFT, AST_RIGHT, AST_THRUST, AST_FIRE, AST_HYPERSPACE, AST_COIN, AST_START
    };
    for (unsigned i = 0; i < sizeof buttons; ++i)
        assert(cabinet_button(keys[i]) == buttons[i]);
    assert(cabinet_button(SDL_SCANCODE_2) == AST_START_TWO);
    assert(cabinet_button(SDL_SCANCODE_RETURN) == AST_START);
    assert(cabinet_button(SDL_SCANCODE_LSHIFT) == AST_HYPERSPACE);
    assert(cabinet_button(SDL_SCANCODE_RSHIFT) == AST_HYPERSPACE);
    assert(cabinet_button(SDL_SCANCODE_D) == AST_RIGHT);
    assert(cabinet_button(SDL_SCANCODE_W) == AST_THRUST);
    assert(!cabinet_button(SDL_SCANCODE_ESCAPE));
    waiting = argc == 2 && !strcmp(args[1], "--paused");
    char *argv[] = {"viewer", waiting ? "--paused" : "--play", NULL};
    int status = preview_main(2, argv);
    if (!status) puts("Vector corners, SDL dummy video, input latch, pause, reset and quit passed");
    return status;
}
