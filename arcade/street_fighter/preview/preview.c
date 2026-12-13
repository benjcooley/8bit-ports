/* SDL2 cabinet test. Uses the local character chip for the 8x8 text
 * layer. The scrolling map and the subsequent fight are still pending. */
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../street_fighter_arcade.c"
#include "screen.h"

enum { WIDTH = 384, HEIGHT = 224 };
static uint8_t text[SF_TEXT_BYTES], characters[1024][16], palette[128];
static uint32_t pixels[HEIGHT][WIDTH], colors[64];
static uint8_t coins, starts, pressure;

static int load(void)
{
    if (fread(text, sizeof text, 1, stdin) != 1 ||
        fread(characters, sizeof characters, 1, stdin) != 1 ||
        fread(palette, sizeof palette, 1, stdin) != 1) return 0;
    for (unsigned i = 0; i < 64; ++i) {
        unsigned color = menu_word(palette + i * 2);
        colors[i] = 0xff000000u | ((color & 0xf00u) << 8) * 17u |
                    ((color & 0xf0u) << 4) * 17u | (color & 15u) * 17u;
    }
    return 1;
}

static void draw(void)
{
    sf_draw_menu(text);
    /* Hold the title from $3bd64 during the missing attract animation. */
    if (sf_front.phase == SF_INSERT_COIN) menu_text(text, 0x1477c, 1);
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            unsigned tile = sf_screen[(2 + y / 8) * 64 + 8 + x / 8];
            unsigned packed = characters[tile & 1023][2 * (y & 7) + ((x >> 2) & 1)];
            packed >>= 3 - (x & 3);
            unsigned ink = (packed & 1) | ((packed >> 3) & 2);
            pixels[y][x] = ink == 3 ? 0xff000000u : colors[(tile >> 12) * 4 + ink];
        }
    }
}

static void reset(void)
{
    coins = starts = pressure = 0;
    sf_front_reset(63);
}

static void press(SDL_Keycode key)
{
    if (key == SDLK_5) coins |= 1;
    if (key == SDLK_6) coins |= 2;
    if (key == SDLK_1) starts |= 1;
    if (key == SDLK_2) starts |= 2;
    if (key == SDLK_SPACE) pressure = 192;
    if (key == SDLK_r) reset();
}

static void step(const uint8_t *keys)
{
    if (sf_front.phase != SF_COUNTRY_CHOSEN) {
        unsigned moves = (keys[SDL_SCANCODE_UP] ? 8 : 0) | (keys[SDL_SCANCODE_DOWN] ? 4 : 0)
                       | (keys[SDL_SCANCODE_LEFT] ? 2 : 0) | (keys[SDL_SCANCODE_RIGHT] ? 1 : 0);
        sf_sticks = (uint16_t)~moves;
        sf_cabinet.coin_down = coins;
        sf_cabinet.pressure[0] = pressure;
        sf_front_tick(starts);
        coins = starts = pressure = 0;
        /* Leave the last visible selector on screen after confirmation. */
        if (sf_front.phase != SF_COUNTRY_CHOSEN) draw();
    }
}

static void capture(const char *filename)
{
    unsigned lit = 0;
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) lit += pixels[y][x] != 0xff000000u;
    assert(lit > 100);
    SDL_Surface *image = SDL_CreateRGBSurfaceWithFormatFrom(
        pixels, WIDTH, HEIGHT, 32, WIDTH * 4, SDL_PIXELFORMAT_ARGB8888);
    assert(image && !SDL_SaveBMP(image, filename));
    SDL_FreeSurface(image);
}

static void check(void)
{
    uint8_t keys[SDL_NUM_SCANCODES] = {0};
    for (int players = 1; players <= 2; ++players) {
        press(SDLK_r);
        step(keys);
        capture("insert.bmp");
        press(SDLK_5);
        if (players == 2) press(SDLK_6);
        for (int tick = 0; tick < 10; ++tick) step(keys);
        assert(sf_front.phase == SF_PUSH_START && sf_credit.credits == players);
        capture(players == 1 ? "single.bmp" : "versus.bmp");
        if (players == 1) {
            press(SDLK_2);
            step(keys);
            assert(sf_front.phase == SF_PUSH_START && sf_credit.credits == 1);
        }
        press(players == 1 ? SDLK_1 : SDLK_2);
        for (int tick = 0; tick < 4; ++tick) step(keys);
        assert(sf_front.phase == SF_COUNTRY_SELECT && !sf_credit.credits);
        keys[SDL_SCANCODE_RIGHT] = 1;
        step(keys);
        keys[SDL_SCANCODE_RIGHT] = 0;
        assert(sf_front.country == 2);
        capture("country.bmp");
        press(SDLK_SPACE);
        for (int tick = 0; tick < 4; ++tick) step(keys);
        assert(sf_front.phase == SF_COUNTRY_CHOSEN);
    }
    puts("SDL menu passed both starts, insufficient credit, selection, confirmation and reset.");
}

static int play(void)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return 1;
    SDL_Window *window = SDL_CreateWindow("Street Fighter", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, WIDTH * 3, HEIGHT * 3, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    SDL_Texture *screen = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT) : NULL;
    if (!screen) return 1;
    SDL_RenderSetLogicalSize(renderer, WIDTH, HEIGHT);
    uint8_t shown = 255;
    Uint32 epoch = SDL_GetTicks();
    unsigned frame = 0;
    reset();
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) goto exit;
            if (event.type != SDL_KEYDOWN || event.key.repeat) continue;
            if (event.key.keysym.sym == SDLK_ESCAPE) goto exit;
            press(event.key.keysym.sym);
        }
        step(SDL_GetKeyboardState(NULL));
        if (shown != sf_front.phase) {
            shown = sf_front.phase;
            SDL_SetWindowTitle(window, shown == SF_COUNTRY_CHOSEN
                ? "Street Fighter  |  End of menu test  |  R reset   Esc exit"
                : shown >= SF_COUNTRY_INTRO
                ? "Street Fighter  |  Arrows select   Space confirm   R reset   Esc exit"
                : "Street Fighter  |  5 / 6 coin   1 / 2 start   R reset   Esc exit");
        }
        SDL_UpdateTexture(screen, NULL, pixels, WIDTH * 4);
        SDL_RenderClear(renderer);
        SDL_RenderCopy(renderer, screen, NULL, NULL);
        SDL_RenderPresent(renderer);
        Uint32 due = epoch + ++frame * 1000u / 60u;
        Sint32 wait = (Sint32)(due - SDL_GetTicks());
        if (wait > 0) SDL_Delay((Uint32)wait);
        if (wait < -100) { epoch = SDL_GetTicks(); frame = 0; }
    }
exit:
    SDL_DestroyTexture(screen);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    return 0;
}

int main(int argc, char **argv)
{
    if (!load()) return 1;
    if (argc == 2 && !strcmp(argv[1], "--check")) { check(); return 0; }
    int failed = play();
    if (failed) fprintf(stderr, "%s\n", SDL_GetError());
    SDL_Quit();
    return failed;
}
