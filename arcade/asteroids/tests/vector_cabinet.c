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
    static const SDL_Scancode keys[] = {
        SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP,
        SDL_SCANCODE_SPACE, SDL_SCANCODE_H, SDL_SCANCODE_5, SDL_SCANCODE_1
    };
    static const uint8_t buttons[] = {
        AST_LEFT, AST_RIGHT, AST_THRUST, AST_FIRE, AST_HYPERSPACE, AST_COIN, AST_START
    };
    for (unsigned i = 0; i < sizeof buttons; ++i)
        assert(cabinet_button(keys[i]) == buttons[i]);
    assert(cabinet_button(SDL_SCANCODE_RETURN) == AST_START);
    assert(cabinet_button(SDL_SCANCODE_LSHIFT) == AST_HYPERSPACE);
    assert(cabinet_button(SDL_SCANCODE_RSHIFT) == AST_HYPERSPACE);
    assert(cabinet_button(SDL_SCANCODE_D) == AST_RIGHT);
    assert(cabinet_button(SDL_SCANCODE_W) == AST_THRUST);
    assert(!cabinet_button(SDL_SCANCODE_ESCAPE));
    waiting = argc == 2 && !strcmp(args[1], "--paused");
    char *argv[] = {"viewer", waiting ? "--paused" : "--play", NULL};
    int status = preview_main(2, argv);
    if (!status) puts("SDL dummy video, input latch, pause, reset and quit passed");
    return status;
}
