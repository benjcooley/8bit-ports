/* Native SDL display and cabinet. The game only receives a vector data chip.
 * A second mode can display one complete list without starting the game. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <SDL.h>
#define VECTOR_CORNERS
#include "vector.h"
static void cabinet_sound(uint8_t event, uint8_t value);
#define AST_SOUND(event, value) cabinet_sound((event), (value))
#include "../asteroids_arcade.c"
#include "sound.h"

enum {
    INSTRUCTION_LIMIT = 16384,
    FRAME_RATE = 60,
    VECTOR_CHIP_START = 0x800,
    VECTOR_CHIP_WORDS = 0x400
};

static int read_words(uint16_t *words, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        int lo = getchar(), hi = getchar();
        if (hi == EOF) {
            fprintf(stderr, "Incomplete display memory at word %zu\n", i);
            return 0;
        }
        words[i] = (uint16_t)(lo | (hi << 8));
    }
    if (getchar() != EOF || ferror(stdin)) {
        fprintf(stderr, "Expected exactly one display memory image\n");
        return 0;
    }
    return 1;
}

static unsigned draw_list(void)
{
    vector_clear();
    dvg_reset();
    for (unsigned i = 0; i < INSTRUCTION_LIMIT; ++i) {
        uint8_t status = dvg_step();
        if (status == DVG_RUNNING) continue;
        if (status == DVG_HALTED) return i + 1;
        fprintf(stderr, "Vector stack %s at instruction %u\n",
                status == DVG_OVERFLOW ? "overflow" : "underflow", i + 1);
        return 0;
    }
    fprintf(stderr, "No halt after %u vector instructions\n", INSTRUCTION_LIMIT);
    return 0;
}

/* A stationary beam deposits its energy in one spot. Give those dots a
 * wider highlight so shots stay visible after the SDL window is scaled. */
static uint8_t light[VECTOR_HEIGHT][VECTOR_WIDTH];

static void phosphor(void)
{
    /* Weights indexed by squared distance from the beam, including the
     * outer glow two pixels away. Only visible samples need a brush. */
    static const uint8_t line[] = {23, 5, 3, 0, 1, 1, 0, 0, 0};
    static const uint8_t corner[] = {31, 10, 5, 0, 2, 1, 0, 0, 0};
    static const uint8_t spot[] = {42, 26, 13, 0, 6, 3, 0, 0, 1};
    memset(light, 0, sizeof light);
    for (int y = 0; y < VECTOR_HEIGHT; ++y) {
        for (int x = 0; x < VECTOR_WIDTH; ++x) {
            unsigned beam = vector_pixels[y][x];
            if (!beam) continue;
            int isolated = 1;
            for (int dy = -1; dy <= 1; ++dy) {
                if (y + dy < 0 || y + dy >= VECTOR_HEIGHT) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    if (x + dx < 0 || x + dx >= VECTOR_WIDTH) continue;
                    if ((dx || dy) && vector_pixels[y + dy][x + dx]) isolated = 0;
                }
            }
            int sharp = vector_corners[y][x / 8] & (1u << (x % 8));
            const uint8_t *brush = isolated ? spot : sharp ? corner : line;
            for (int dy = -2; dy <= 2; ++dy) {
                if (y + dy < 0 || y + dy >= VECTOR_HEIGHT) continue;
                for (int dx = -2; dx <= 2; ++dx) {
                    if (x + dx < 0 || x + dx >= VECTOR_WIDTH) continue;
                    uint8_t *pixel = &light[y + dy][x + dx];
                    unsigned level = *pixel + beam * brush[dx * dx + dy * dy];
                    *pixel = level > 255 ? 255 : (uint8_t)level;
                }
            }
        }
    }
}

/* Captured lists keep the linear scale. Play adds a narrow halo without
 * changing the four-bit intensities used by the tests. */
static void present_pixels(SDL_Surface *image, int play)
{
    if (play) phosphor();
    for (int row = 0; row < VECTOR_HEIGHT; ++row) {
        uint32_t *dest = (uint32_t *)((uint8_t *)image->pixels + row * image->pitch);
        for (int x = 0; x < VECTOR_WIDTH; ++x) {
            unsigned level = play ? light[row][x] : vector_pixels[row][x] * 17u;
            dest[x] = 0xff000000u | level * 0x010101u;
        }
    }
}

static uint8_t cabinet_button(SDL_Scancode key)
{
    switch (key) {
    case SDL_SCANCODE_LEFT: case SDL_SCANCODE_A: return AST_LEFT;
    case SDL_SCANCODE_RIGHT: case SDL_SCANCODE_D: return AST_RIGHT;
    case SDL_SCANCODE_UP: case SDL_SCANCODE_W: return AST_THRUST;
    case SDL_SCANCODE_SPACE: return AST_FIRE;
    case SDL_SCANCODE_H: case SDL_SCANCODE_LSHIFT: case SDL_SCANCODE_RSHIFT:
        return AST_HYPERSPACE;
    case SDL_SCANCODE_2: return AST_START_TWO;
    case SDL_SCANCODE_5: return AST_COIN;
    case SDL_SCANCODE_1: case SDL_SCANCODE_RETURN: return AST_START;
    default: return 0;
    }
}

/* Read held keys at the frame boundary. Keep taps shorter than a single
 * frame in the event latch. Two keys may operate the same switch. */
static uint8_t cabinet_buttons(uint8_t taps)
{
    int count;
    const uint8_t *held = SDL_GetKeyboardState(&count);
    for (int i = 0; i < count; ++i)
        if (held[i]) taps |= cabinet_button((SDL_Scancode)i);
    return taps;
}

static void update_title(SDL_Window *window, int paused)
{
    char title[192];
    snprintf(title, sizeof title,
             "Asteroids  |  %s%04X0    Ships %u    Credits %u  |  5 Coin   1/2 Start   Arrows Turn/Thrust   Space Fire   H Jump   P Pause   R Reset   Esc Quit",
             paused ? "Paused   " : "", (unsigned)asteroid.score,
             (unsigned)asteroid.lives, (unsigned)asteroid.credits);
    SDL_SetWindowTitle(window, title);
}

static int show(SDL_Surface *image, int play, int paused)
{
    if (SDL_Init(SDL_INIT_VIDEO) < 0) return 0;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    SDL_Window *window = SDL_CreateWindow("Vector display   |   Esc to close",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, VECTOR_WIDTH, VECTOR_HEIGHT,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    SDL_Texture *screen = renderer ? SDL_CreateTexture(renderer,
        SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, VECTOR_WIDTH, VECTOR_HEIGHT) : NULL;
    int ok = 0, dirty = 1;
    uint8_t taps = 0;
    uint64_t frequency = SDL_GetPerformanceFrequency();
    uint64_t last, elapsed = frequency;
    if (!screen || SDL_RenderSetLogicalSize(renderer, VECTOR_WIDTH, VECTOR_HEIGHT) < 0)
        goto done;
    if (play) {
        update_title(window, paused);
        if (!cabinet_sound_open()) fprintf(stderr, "Sound unavailable: %s\n", SDL_GetError());
        if (paused) {
            cabinet_sound_pause(1u);
            elapsed = 0;
        }
    }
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
            if (!play || event.type != SDL_KEYDOWN || event.key.repeat) continue;
            SDL_Scancode key = event.key.keysym.scancode;
            if (key == SDL_SCANCODE_R || key == SDL_SCANCODE_P) {
                if (key == SDL_SCANCODE_R) {
                    asteroid_reset();
                    cabinet_sound_reset();
                    paused = 0;
                    elapsed = frequency;
                    last = SDL_GetPerformanceCounter();
                } else {
                    paused = !paused;
                    cabinet_sound_pause((uint8_t)paused);
                }
                taps = 0;
                update_title(window, paused);
            } else if (!paused) taps |= cabinet_button(key);
        }
        /* Keep a rational remainder rather than rounding to 16 or 17 ms.
         * Bound catch-up after a window drag or a sleeping laptop. */
        uint64_t now = SDL_GetPerformanceCounter();
        if (play && !paused) {
            elapsed += (now - last) * FRAME_RATE;
            if (elapsed > 4 * frequency) elapsed = 4 * frequency;
            while (elapsed >= frequency) {
                unsigned score = asteroid.score, ships = asteroid.lives, credits = asteroid.credits;
                asteroid_frame(cabinet_buttons(taps));
                taps = 0;
                if (!draw_list()) goto done;
                if (score != asteroid.score || ships != asteroid.lives || credits != asteroid.credits)
                    update_title(window, paused);
                dirty = 1;
                elapsed -= frequency;
            }
        }
        last = now;
        if (dirty) {
            present_pixels(image, play);
            if (SDL_UpdateTexture(screen, NULL, image->pixels, image->pitch) < 0 ||
                SDL_RenderClear(renderer) < 0 ||
                SDL_RenderCopy(renderer, screen, NULL, NULL) < 0) goto done;
            SDL_RenderPresent(renderer);
            dirty = 0;
        }
        SDL_Delay(play && !paused ? 1 : 15);
    }
done:
    if (play) cabinet_sound_close();
    if (screen) SDL_DestroyTexture(screen);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    return ok;
}

/* Scripted native play for a reproducible offscreen check. */
static int exercise_game(void)
{
    unsigned peak = 0, frames = 0;
    uint32_t digest = 2166136261u;
    unsigned snapshots = 0;
    for (unsigned i = 0; i < 300; ++i) {
        uint8_t keys = 0;
        if (i == 1) keys |= cabinet_button(SDL_SCANCODE_5);
        if (i == 42) keys |= cabinet_button(SDL_SCANCODE_1);
        if (i >= 171 && i < 203) keys |= cabinet_button(SDL_SCANCODE_LEFT);
        if (i >= 209 && i < 249) keys |= cabinet_button(SDL_SCANCODE_UP);
        if (i >= 251 && i < 279) keys |= cabinet_button(SDL_SCANCODE_RIGHT);
        if (i >= 171 && i % 10 == 7) keys |= cabinet_button(SDL_SCANCODE_SPACE);
        if (i == 280) keys |= cabinet_button(SDL_SCANCODE_H);
        asteroid_frame(keys);
        /* Require a real paid start, including the ship and a visible
         * player shot. An attract-only trace can also light every frame. */
        if (i == 32 && (asteroid.credits != 1 || asteroid.status != AST_ATTRACT)) return 0;
        if (i == 42 && (asteroid.credits || asteroid.ready != 128)) return 0;
        if (i == 170 && (!kind[SHIP] || asteroid.rocks != 4)) return 0;
        if (i == 177 && (!kind[SLOT_COUNT - 1] || !asteroid.angle)) return 0;
        unsigned cost = draw_list();
        if (!cost) return 0;
        if (cost > peak) peak = cost;
        if (cost > 1) ++frames;
        if (i % 30 == 29) {
            unsigned lit = 0;
            for (int y = 0; y < VECTOR_HEIGHT; ++y) {
                for (int x = 0; x < VECTOR_WIDTH; ++x) {
                    uint8_t intensity = vector_pixels[y][x];
                    if (intensity) ++lit;
                    digest = (digest ^ intensity) * 16777619u;
                }
            }
            if (lit) ++snapshots;
        }
    }
    printf("%u active lists in 300 frames, peak %u instructions, score %04X0, ships %u, "
           "%u visible snapshots, digest %08lX\n", frames, peak, (unsigned)asteroid.score,
           (unsigned)asteroid.lives, snapshots, (unsigned long)digest);
    return frames && snapshots == 10;
}

int main(int argc, char **argv)
{
    int paused = argc >= 2 && !strcmp(argv[1], "--paused");
    int play = paused || (argc >= 2 && !strcmp(argv[1], "--play"));
    int check = argc >= 2 && !strcmp(argv[1], "--check");
    if (argc < 2 || argc > 3 || (!play && !check && strcmp(argv[1], "--list")))
        return EXIT_FAILURE;
    if (play || check) {
        if (!read_words(dvg_words + VECTOR_CHIP_START, VECTOR_CHIP_WORDS)) return EXIT_FAILURE;
        asteroid_reset();
        if (check && !exercise_game()) return EXIT_FAILURE;
        if (check && argc == 2) return EXIT_SUCCESS;
        if (play && (paused || argc == 3)) {
            asteroid_frame(0);
            if (!draw_list()) return EXIT_FAILURE;
        }
    } else {
        if (!read_words(dvg_words, sizeof dvg_words / sizeof dvg_words[0])) return EXIT_FAILURE;
        unsigned cost = draw_list();
        if (!cost) return EXIT_FAILURE;
        printf("Display halted after %u instructions\n", cost);
    }
    SDL_Surface *image = SDL_CreateRGBSurfaceWithFormat(
        0, VECTOR_WIDTH, VECTOR_HEIGHT, 32, SDL_PIXELFORMAT_ARGB8888);
    int ok = 0;
    if (image && argc == 3) {
        present_pixels(image, play || check);
        ok = SDL_SaveBMP(image, argv[2]) == 0;
    } else if (image) ok = show(image, play, paused);
    if (!ok) fprintf(stderr, "SDL display error: %s\n", SDL_GetError());
    if (image) SDL_FreeSurface(image);
    SDL_Quit();
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
