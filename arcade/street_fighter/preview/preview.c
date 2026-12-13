/* SDL2 preview through first round setup. The text and both scrolling
 * tile maps use the supplied chips. Fighters and combat still follow. */
#include <SDL.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../street_fighter_arcade.c"
#include "screen.h"
#include "layers.h"

enum { WIDTH = 384, HEIGHT = 224 };
static uint8_t text[SF_TEXT_BYTES], characters[1024][16], palette[128];
static uint32_t pixels[HEIGHT][WIDTH], colors[64];
static uint8_t coins, starts, pressure;

static int load(void)
{
    if (fread(text, sizeof text, 1, stdin) != 1 ||
        fread(characters, sizeof characters, 1, stdin) != 1 ||
        fread(palette, sizeof palette, 1, stdin) != 1 || !load_layers(stdin)) return 0;
    for (unsigned i = 0; i < 64; ++i) {
        unsigned color = menu_word(palette + i * 2);
        colors[i] = 0xff000000u | ((color & 0xf00u) << 8) * 17u |
                    ((color & 0xf0u) << 4) * 17u | (color & 15u) * 17u;
    }
    return 1;
}

static void draw(void)
{
    static const unsigned art[4] = {0, 2, 1, 3};
    unsigned layers = sf_scene_mask();
    unsigned map = sf_scroll.backdrop;
    unsigned palette_a = art[sf_front.country];
    unsigned palette_b = palette_a + 6;
    if (sf_round.step == SF_INTRO_NONE) {
        map = 0x4380;
        palette_a = 1;
    }
    if (sf_scroll.foreground == 0x780) palette_b = 5;
    sf_draw_game(text);
    /* Hold the title from $3bd64 during the missing attract animation. */
    if (sf_front.phase == SF_INSERT_COIN) menu_text(text, 0x1477c, 1);
    for (unsigned y = 0; y < HEIGHT; ++y) {
        for (unsigned x = 0; x < WIDTH; ++x) {
            unsigned tile = sf_screen[(2 + y / 8) * 64 + 8 + x / 8];
            unsigned packed = characters[tile & 1023][2 * (y & 7) + ((x >> 2) & 1)];
            packed >>= 3 - (x & 3);
            unsigned ink = (packed & 1) | ((packed >> 3) & 2);
            pixels[y][x] = (layers & 8) && ink != 3 ? colors[(tile >> 12) * 4 + ink]
                : layer_draw(x, y, map, sf_scroll.foreground, layers, palette_a, palette_b);
        }
    }
}

static void reset(void)
{
    coins = starts = pressure = 0;
    sf_game_reset(63);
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
    if (sf_round.step != SF_ROUND_READY) {
        unsigned moves = (keys[SDL_SCANCODE_UP] ? 8 : 0) | (keys[SDL_SCANCODE_DOWN] ? 4 : 0)
                       | (keys[SDL_SCANCODE_LEFT] ? 2 : 0) | (keys[SDL_SCANCODE_RIGHT] ? 1 : 0);
        sf_sticks = (uint16_t)~moves;
        sf_cabinet.coin_down = coins;
        sf_cabinet.pressure[0] = pressure;
        sf_game_tick(starts);
        coins = starts = pressure = 0;
        draw();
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

/* Regression fingerprints from a separate plane decoder. Cover the
 * selector, individual flags, five matchups and four layered arenas.
 * The hash uses whole ARGB words, independent of host byte order. */
static void check_layers(void)
{
    static const struct {
        unsigned a, b, palette_a, palette_b;
        uint32_t expected;
    } cases[] = {
        {0x4380, 0, 1, 0, 0x8b9c52a6u},
        {0x1b00, 0, 0, 0, 0xf4df86fdu}, {0x2a00, 0, 2, 0, 0xe542e7c5u},
        {0x2280, 0, 1, 0, 0x45dc1099u}, {0x3180, 0, 3, 0, 0xb37fa592u},
        {0, 0x1500, 0, 6, 0x6a4a3b15u}, {0, 0x3b00, 0, 8, 0x1305c71du},
        {0, 0x2800, 0, 7, 0x13420df4u}, {0, 0x4e00, 0, 9, 0xe05286e7u},
        {0, 0x0780, 0, 5, 0x8a60891fu},
        {0x1d40, 0x1800, 0, 6, 0x69dbec75u}, {0x2c40, 0x3e00, 2, 8, 0xe27d6996u},
        {0x24c0, 0x2b00, 1, 7, 0x29336468u}, {0x33c0, 0x5100, 3, 9, 0xf7e298aau},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        uint32_t hash = 2166136261u;
        unsigned mask = (cases[i].a ? 0x40u : 0u) | (cases[i].b ? 0x20u : 0u);
        for (unsigned y = 0; y < HEIGHT; ++y)
            for (unsigned x = 0; x < WIDTH; ++x) {
                uint32_t pixel = layer_draw(x, y, cases[i].a, cases[i].b, mask,
                                            cases[i].palette_a, cases[i].palette_b);
                hash = (hash ^ pixel) * 16777619u;
            }
        assert(hash == cases[i].expected);
    }
}

static void check(void)
{
    check_layers();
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
        assert(sf_round.step == SF_COUNTRY_BEGIN);
        for (int tick = 1; tick <= 414; ++tick) {
            step(keys);
            if (tick == 2) capture("announcement.bmp");
            if (tick == 98) capture(players == 1 ? "solo-match.bmp" : "versus-match.bmp");
            if (tick == 251) capture("round.bmp");
            if (tick != 414) assert(sf_round.step != SF_ROUND_READY);
        }
        assert(sf_round.step == SF_ROUND_READY);
        assert(sf_round.right == (players == 1 ? SF_COMPUTER : SF_SECOND_PLAYER));
        capture(players == 1 ? "solo-stage.bmp" : "versus-stage.bmp");
    }
    puts("SDL passed both starts, insufficient credit, selection, round intro, stage and reset.");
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
        uint8_t title = sf_round.step == SF_ROUND_READY ? 255 : sf_front.phase;
        if (shown != title) {
            shown = title;
            SDL_SetWindowTitle(window, shown == 255
                ? "Street Fighter  |  End of round setup test  |  R reset   Esc exit"
                : shown == SF_COUNTRY_CHOSEN
                ? "Street Fighter  |  First round introduction  |  R reset   Esc exit"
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
