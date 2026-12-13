/* SDL cabinet for the portable game. The launcher supplies labels, shapes
 * and data tables at their original offsets. The 8080 program stays out. */
#include <SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DATA_START = 0x1a93, DATA_END = 0x2000 };
static uint8_t graphics[DATA_END - DATA_START];
static void plot(int x, int y);
static void stamp(int x, int y, unsigned offset, unsigned width);
static void sound_event(uint8_t event, uint8_t value);
#define INV_ASSET(offset) graphics[(offset) - DATA_START]
#define INV_PIXEL(x, y) plot((x), (y))
#define INV_DRAW(x, y, offset, width) stamp((x), (y), (offset), (width))
#define INV_SOUND(event, value) sound_event((event), (value))
#include "../space_invaders_arcade.c"
#include "display.h"
#include "sound.h"

static uint8_t button(SDL_Scancode key)
{
    switch (key) {
    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: return INV_LEFT;
    case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: return INV_RIGHT;
    case SDL_SCANCODE_SPACE: return INV_FIRE;
    case SDL_SCANCODE_5: return INV_COIN;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_1: return INV_START;
    default: return 0;
    }
}

static uint8_t controls(uint8_t taps)
{
    int count;
    const Uint8 *keys = SDL_GetKeyboardState(&count);
    for (int i = 0; i < count; ++i)
        if (keys[i]) taps |= button((SDL_Scancode)i);
    return taps;
}

static void title(SDL_Window *window, int paused)
{
    SDL_SetWindowTitle(window, paused
        ? "Space Invaders   |   Paused   |   P Resume   Esc Quit"
        : "Space Invaders   |   5 Coin   1 Start   Arrows Move   Space Fire   P Pause   Esc Quit");
}

static int play(void)
{
    if (SDL_Init(SDL_INIT_VIDEO) < 0) return 0;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    SDL_Window *window = SDL_CreateWindow("Space Invaders", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, COLUMNS * 3, ROWS * 3,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    SDL_Texture *screen = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STREAMING, COLUMNS, ROWS) : NULL;
    int ok = 0, paused = 0, dirty = 1;
    uint8_t taps = 0;
    uint64_t second = SDL_GetPerformanceFrequency(), elapsed = second, last;
    if (!screen || SDL_RenderSetLogicalSize(renderer, COLUMNS, ROWS) < 0) goto done;
    title(window, paused);
    audio_start();
    last = SDL_GetPerformanceCounter();
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT ||
                (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) {
                ok = 1;
                goto done;
            }
            if (event.type == SDL_WINDOWEVENT) dirty = 1;
            if (event.type != SDL_KEYDOWN || event.key.repeat) continue;
            SDL_Scancode key = event.key.keysym.scancode;
            if (key == SDL_SCANCODE_P) {
                paused = !paused;
                taps = 0;
                title(window, paused);
                audio_pause(paused);
            } else if (!paused) taps |= button(key);
        }
        /* Keep fractional ticks, but bound recovery after system sleep. */
        uint64_t now = SDL_GetPerformanceCounter();
        if (!paused) {
            elapsed += (now - last) * 60;
            if (elapsed > 4 * second) elapsed = 4 * second;
            while (elapsed >= second) {
                step(controls(taps));
                taps = 0;
                elapsed -= second;
                dirty = 1;
            }
        }
        last = now;
        if (dirty) {
            if (SDL_UpdateTexture(screen, NULL, frame, sizeof frame[0]) < 0 ||
                SDL_RenderClear(renderer) < 0 ||
                SDL_RenderCopy(renderer, screen, NULL, NULL) < 0) goto done;
            SDL_RenderPresent(renderer);
            dirty = 0;
        }
        SDL_Delay(paused ? 15 : 1);
    }
done:
    audio_stop();
    if (screen) SDL_DestroyTexture(screen);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    return ok;
}

static int exercise(void)
{
    uint32_t digest = 2166136261u;
    unsigned snapshots = 0;
    for (unsigned tick = 0; tick < 600; ++tick) {
        uint8_t keys = 0;
        if (tick == 1) keys |= button(SDL_SCANCODE_5);
        if (tick == 5) keys |= button(SDL_SCANCODE_1);
        if (tick > 12) {
            keys |= button((tick / 140) % 2 ? SDL_SCANCODE_LEFT : SDL_SCANCODE_RIGHT);
            if (tick % 10 == 0) keys |= button(SDL_SCANCODE_SPACE);
        }
        step(keys);
        if (tick == 0 && invaders.mode != INV_ATTRACT) return 0;
        if (tick == 4 && !invaders.credits) return 0;
        if (tick == 10 && invaders.mode != INV_PLAYING) return 0;
        if (tick % 30 == 29) {
            ++snapshots;
            for (int row = 0; row < ROWS; ++row)
                for (int x = 0; x < COLUMNS; ++x)
                    digest = (digest ^ frame[row][x]) * 16777619u;
        }
    }
    printf("600 frames, %u snapshots, score %u, lives %u, wave %u, digest %08lX\n",
           snapshots, (unsigned)invaders.score, (unsigned)invaders.lives,
           (unsigned)invaders.wave, (unsigned long)digest);
    return 1;
}

static int capture(const char *path)
{
    SDL_Surface *image = SDL_CreateRGBSurfaceWithFormatFrom(frame, COLUMNS, ROWS,
        32, sizeof frame[0], SDL_PIXELFORMAT_ARGB8888);
    int ok = image && !SDL_SaveBMP(image, path);
    if (image) SDL_FreeSurface(image);
    return ok;
}

int main(int argc, char **argv)
{
    int check = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--mono")) monochrome = 1;
        else if (!strcmp(argv[i], "--check")) check = 1;
        else if (!strcmp(argv[i], "--bmp") && i + 1 < argc) path = argv[++i];
        else return EXIT_FAILURE;
    }
    if (fread(graphics, 1, sizeof graphics, stdin) != sizeof graphics ||
        getchar() != EOF || ferror(stdin)) {
        fprintf(stderr, "Expected exactly %zu bytes of display and table data\n", sizeof graphics);
        return EXIT_FAILURE;
    }
    invaders_reset();
    if (check && !exercise()) {
        fprintf(stderr, "Coin or start sequence failed\n");
        return EXIT_FAILURE;
    }
    if (!check && path) step(0);
    int ok = path ? capture(path) : check || play();
    if (!ok) fprintf(stderr, "SDL error: %s\n", SDL_GetError());
    SDL_Quit();
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
