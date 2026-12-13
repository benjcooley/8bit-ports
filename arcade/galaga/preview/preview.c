/* Upright SDL2 adapter. The native core owns every game update. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>
#include "../sound.h"
#include "../galaga_arcade.c"
#include "../starfield.h"

enum { WIDTH = 224, HEIGHT = 288, COLUMNS = WIDTH / 8, ROWS = HEIGHT / 8 };
static uint8_t messages[GALAGA_MESSAGE_BYTES];
static uint8_t characters[256][16], sprites[128][64];
static uint32_t tile_colors[256], object_colors[256], pixels[HEIGHT][WIDTH];
static uint8_t stars[4][55][4];

/* The RGB ladders use 1k, 470 and 220 ohms, with only the latter two
 * for blue. Both lookup PROMs reserve output 15 for transparency. */
static int load(void)
{
    static const uint8_t rgb3[] = {0, 33, 71, 104, 151, 184, 222, 255};
    static const uint8_t blue[] = {0, 81, 174, 255};
    uint8_t rgb[32], tile[256], object[256];
    uint32_t palette[32];
    if (!fread(messages, sizeof messages, 1, stdin) ||
        !fread(characters, sizeof characters, 1, stdin) ||
        !fread(sprites, sizeof sprites, 1, stdin) ||
        !fread(rgb, sizeof rgb, 1, stdin) || !fread(tile, sizeof tile, 1, stdin) ||
        !fread(object, sizeof object, 1, stdin)) return 0;
    if (!fread(stars, sizeof stars, 1, stdin)) return 0;
    if (!fread(sound_data, sizeof sound_data, 1, stdin)) return 0;
    for (unsigned i = 0; i < 32; ++i)
        palette[i] = (i & 15) == 15 ? 0 : 0xff000000u |
            ((uint32_t)rgb3[rgb[i] & 7] << 16) |
            ((uint32_t)rgb3[(rgb[i] >> 3) & 7] << 8) | blue[rgb[i] >> 6];
    for (unsigned i = 0; i < 256; ++i) {
        tile_colors[i] = palette[16 + (tile[i] & 15)];
        object_colors[i] = palette[object[i] & 15];
    }
    return 1;
}

/* In portrait orientation the middle rows run up the columns of RAM.
 * The first and last two rows run backwards in the unused edge columns. */
static unsigned cell(unsigned column, unsigned row)
{
    unsigned from_right = 29 - column;
    if (row < 2) return 0x3c0 + 32 * row + from_right;
    if (row >= 34) return 32 * (row - 34) + from_right;
    return 32 * from_right + row - 2;
}

/* Each byte holds four vertical pixels. Its upper and lower nibbles
 * carry the high and low bits of each pixel respectively. */
static unsigned pen(uint8_t data, unsigned row)
{
    data >>= 3 - (row & 3);
    return (data & 1) | ((data >> 3) & 2);
}

static void draw_tiles(void)
{
    for (unsigned row = 0; row < ROWS; ++row) {
        for (unsigned col = 0; col < COLUMNS; ++col) {
            unsigned offset = cell(col, row);
            const uint8_t *art = characters[galaga_video[offset] & 127];
            const uint32_t *colors = &tile_colors[(galaga_video[offset + 1024] & 63) * 4];
            for (unsigned y = 0; y < 8; ++y) {
                for (unsigned x = 0; x < 8; ++x) {
                    unsigned at = (y < 4 ? 8 : 0) + 7 - x;
                    uint32_t color = colors[pen(art[at], y)];
                    if (color) pixels[8 * row + y][8 * col + x] = color;
                }
            }
        }
    }
}

/* CPU 2 copies the lower 32 slots at $05C4, CPU 1 the upper at $082D.
 * Zero horizontal position hides a sprite. Bit 0 of the second attribute
 * byte carries into its vertical position, bit 1 puts it off the field.
 * The 16x16 quadrants of a large sprite are numbered from the top right. */
static void draw_objects(void)
{
    for (unsigned i = 0; i < 128; i += 2) {
        if (!galaga_prompt.position[i]) continue;
        unsigned flags = galaga_prompt.attributes[i];
        int width = flags & 8 ? 32 : 16;
        int height = flags & 4 ? 32 : 16;
        /* Horizontal position is biased by 16, with one scanline of
         * delay. The rotated hardware wraps the far edge at 256. */
        int left = galaga_prompt.position[i] - 17;
        if (left + width > 256) left -= 256;
        int top = galaga_prompt.position[i + 1] + 256 * (galaga_prompt.attributes[i + 1] & 3) - 40;
        unsigned code = galaga_prompt.code_color[i];
        const uint32_t *colors = &object_colors[(galaga_prompt.code_color[i + 1] & 63) * 4];
        for (int y = 0; y < height; ++y) {
            if (top + y < 0 || top + y >= HEIGHT) continue;
            int v = flags & 1 ? height - 1 - y : y;
            for (int x = 0; x < width; ++x) {
                if (left + x < 0 || left + x >= WIDTH) continue;
                int u = flags & 2 ? x : width - 1 - x;
                unsigned part = code + 2 * (u / 16) + v / 16;
                unsigned at = (u & 7) + ((u & 8) << 2) + ((v & 12) << 1);
                uint32_t color = colors[pen(sprites[part & 127][at], v)];
                if (color) pixels[top + y][left + x] = color;
            }
        }
    }
}

/* Dot positions come from the adapter's star generator. Only two of
 * its four banks are visible at once. Draw the nearer one last. */
static void draw_star_bank(unsigned bank)
{
    for (unsigned i = 0; i < 55; ++i) {
        const uint8_t *dot = stars[bank][i];
        unsigned y = (dot[1] + 256u * dot[2] + star_scroll) % 320u;
        if (dot[0] >= WIDTH || y >= HEIGHT) continue;
        unsigned ink = dot[3];
        pixels[y][dot[0]] = 0xff000000u | ((ink & 3u) * 85u << 16) |
            (((ink >> 2) & 3u) * 85u << 8) | (ink >> 4) * 85u;
    }
}

static void draw_sprite_layer(void)
{
    for (unsigned y = 0; y < HEIGHT; ++y)
        for (unsigned x = 0; x < WIDTH; ++x) pixels[y][x] = 0xff000000u;
    draw_star_bank(2u + (star_banks() >> 1));
    draw_star_bank(star_banks() & 1u);
    draw_objects();
}

/* Model the controller's packed credit output. Consume one switch edge
 * per tick so two rapid taps (including coin immediately followed by
 * Start) cannot collapse into an unchanged credit total. */
enum { COIN = 5, SOLO = 1, PAIR = 2 };
static uint8_t credits, switches[16], queued;
static uint8_t pad[SDL_CONTROLLER_BUTTON_MAX], fire_tap;

/* At 48 kHz there are 396 samples per sound interrupt. Sum all three
 * 32-sample PROM waveforms, averaging two 96 kHz steps per output sample.
 * Phase is continuous across note changes. A DC blocker removes offsets
 * in the PROM values without a discontinuity between adjacent buffers. */
enum { SOUND_RATE = 48000, SOUND_SAMPLES = 396 };
static SDL_AudioDeviceID audio_device;
static int16_t audio_block[SOUND_SAMPLES];
static size_t audio_offset = sizeof audio_block;
static uint16_t oscillator[3];
static int32_t dc;
static uint16_t noise;

static void render_audio(int16_t *samples)
{
    uint16_t step[3];
    sound_tick();
    for (unsigned i = 0; i < 3; ++i)
        step[i] = sound_word(PHASE_STEPS + 2u * audio_pitch[i]);
    for (unsigned at = 0; at < SOUND_SAMPLES; ++at) {
        int mix = 0;
        for (unsigned i = 0; i < 3; ++i) {
            if (!audio_volume[i] || !step[i]) continue;
            const uint8_t *wave = sound_data + WAVEFORMS + audio_instrument[i] * 32;
            oscillator[i] += step[i];
            int dots = wave[oscillator[i] >> 11];
            oscillator[i] += step[i];
            dots += wave[oscillator[i] >> 11];
            mix += (dots - 16) * audio_volume[i] * 30;
        }
        if (audio_blast) {
            /* Shift more slowly as the explosion decays. This source
             * has no connection to the flight or starfield patterns. */
            unsigned period = audio_blast > 68 ? 7 : audio_blast > 48 ? 14 : 28;
            if (!(at % period))
                noise = (noise >> 1) | (((noise ^ (noise >> 1)) & 1u) << 14);
            mix += (noise & 1 ? 100 : -100) * audio_blast;
        }
        dc += mix - dc / 512;
        samples[at] = (int16_t)(mix - dc / 512);
    }
}

/* The device owns the sound clock. A 60 Hz renderer would supply only
 * 47,520 of the required 48,000 samples per second. Keep unused bytes
 * across callbacks so the device buffer size never changes note timing.
 * No allocations, locks, device calls or video work on the audio thread. */
static void SDLCALL fill_audio(void *unused, Uint8 *out, int bytes)
{
    (void)unused;
    while (bytes > 0) {
        if (audio_offset == sizeof audio_block) {
            render_audio(audio_block);
            audio_offset = 0;
        }
        size_t count = sizeof audio_block - audio_offset;
        if (count > (size_t)bytes) count = (size_t)bytes;
        memcpy(out, (const Uint8 *)audio_block + audio_offset, count);
        audio_offset += count;
        out += count;
        bytes -= (int)count;
    }
}

static SDL_AudioSpec audio_spec(void)
{
    SDL_AudioSpec output = {0};
    output.freq = SOUND_RATE;
    output.format = AUDIO_S16SYS;
    output.channels = 1;
    output.samples = 512;
    output.callback = fill_audio;
    return output;
}

static void reset(void)
{
    credits = queued = fire_tap = 0;
    reset_stars();
    if (audio_device) SDL_LockAudioDevice(audio_device);
    sound_reset();
    audio_offset = sizeof audio_block;
    memset(oscillator, 0, sizeof oscillator);
    noise = 0x4000;
    dc = 0;
    galaga_reset();
    if (audio_device) SDL_UnlockAudioDevice(audio_device);
}

static void key_down(SDL_Keycode key)
{
    if (key == SDLK_r) reset();
    if (key == SDLK_SPACE) fire_tap = EB_ACTION_PRIMARY;
    if (queued == sizeof switches) return;
    if (key == SDLK_5 || key == SDLK_c) switches[queued++] = COIN;
    if (key == SDLK_1 || key == SDLK_RETURN) switches[queued++] = SOLO;
    if (key == SDLK_2) switches[queued++] = PAIR;
}

/* The top face button starts a pair, matching the other upright port.
 * A fire tap between ticks survives a press and release in one poll. */
static void pad_button(unsigned button, int down)
{
    if (button >= SDL_CONTROLLER_BUTTON_MAX) return;
    pad[button] = down;
    if (!down) return;
    switch (button) {
    case SDL_CONTROLLER_BUTTON_BACK: key_down(SDLK_5); break;
    case SDL_CONTROLLER_BUTTON_START: key_down(SDLK_1); break;
    case SDL_CONTROLLER_BUTTON_Y: key_down(SDLK_2); break;
    case SDL_CONTROLLER_BUTTON_A:
    case SDL_CONTROLLER_BUTTON_B:
    case SDL_CONTROLLER_BUTTON_X: key_down(SDLK_SPACE); break;
    }
}

static uint8_t actions(const uint8_t *keys)
{
    uint8_t held = fire_tap;
    fire_tap = 0;
    if (keys[SDL_SCANCODE_LEFT] || pad[SDL_CONTROLLER_BUTTON_DPAD_LEFT]) held |= EB_ACTION_LEFT;
    if (keys[SDL_SCANCODE_RIGHT] || pad[SDL_CONTROLLER_BUTTON_DPAD_RIGHT]) held |= EB_ACTION_RIGHT;
    if (keys[SDL_SCANCODE_SPACE] || pad[SDL_CONTROLLER_BUTTON_A] ||
        pad[SDL_CONTROLLER_BUTTON_B] || pad[SDL_CONTROLLER_BUTTON_X]) held |= EB_ACTION_PRIMARY;
    return held;
}

static void tick(uint8_t held)
{
    advance_stars();
    if (queued) {
        uint8_t button = switches[0];
        memmove(switches, switches + 1, --queued);
        if (button == COIN) {
            if (credits < 99) ++credits;
        } else if (galaga_front.mode == GALAGA_WAIT_START && button <= credits) {
            credits -= button;
        }
    }
    /* A tick can write several ordered voice commands. Serialize only
     * the core update with the mixer, never rendering or waiting for SDL. */
    if (audio_device) SDL_LockAudioDevice(audio_device);
    galaga_frame(messages, (uint8_t)((credits / 10) * 16 + credits % 10), held);
    if (audio_device) SDL_UnlockAudioDevice(audio_device);
}

/* Both CPUs copy their sprite slots before movement. Render them into
 * the framebuffer now, then overlay the updated foreground. The live
 * display needs no second set of object planes. */
static void render_frame(uint8_t held)
{
    draw_sprite_layer();
    tick(held);
    draw_tiles();
}

/* Observe the quiet interval after every explosion and points image
 * has disappeared, before the next stage heading replaces them. */
static int wave_cleared(void)
{
    if (galaga_session.phase != GALAGA_STAGE_CLEAR || galaga_swarm.alive ||
        !galaga_start.player_one[GALAGA_FORMED]) return 0;
    for (unsigned slot = 8; slot < 96; slot += 2)
        if (galaga_prompt.position[slot]) return 0;
    return 1;
}

/* Reference captures inspect the current core state without ticking it. */
static int capture(const char *name)
{
    draw_sprite_layer();
    draw_tiles();
    SDL_Surface *image = SDL_CreateRGBSurfaceWithFormatFrom(
        pixels, WIDTH, HEIGHT, 32, sizeof pixels[0], SDL_PIXELFORMAT_ARGB8888);
    if (!image) return 0;
    int ok = SDL_SaveBMP(image, name) == 0;
    SDL_FreeSurface(image);
    return ok;
}

#include "check.h"

static int play(void)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0) return 0;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    const char *title = "Galaga   |   5 coin   1 / 2 start   R reset   Esc exit";
    const char *cleared = "Galaga   |   Next stage   R reset   Esc exit";
    int showing_clear = 0;
    SDL_Window *window = SDL_CreateWindow(title,
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIDTH * 3, HEIGHT * 3,
        SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, -1, 0) : NULL;
    SDL_Texture *texture = renderer ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
        SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT) : NULL;
    SDL_GameController *controller = NULL;
    SDL_JoystickID device = -1;
    int ok = 0;
    if (!texture || SDL_RenderSetLogicalSize(renderer, WIDTH, HEIGHT) < 0) goto done;
    SDL_SetWindowMinimumSize(window, WIDTH, HEIGHT);
    SDL_RenderSetIntegerScale(renderer, SDL_TRUE);
    /* SDL sends a device-added event for every already attached pad. */
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    SDL_AudioSpec output = audio_spec();
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        audio_device = SDL_OpenAudioDevice(NULL, 0, &output, NULL, 0);
    if (!audio_device) fprintf(stderr, "Sound unavailable: %s\n", SDL_GetError());
    reset();
    if (audio_device) SDL_PauseAudioDevice(audio_device, 0);

    /* One update per 384 × 264 clocks at 6.144 MHz. Limit backlog after
     * the window is dragged or the machine resumes from sleep. */
    uint64_t period = SDL_GetPerformanceFrequency() * 33 / 2000;
    uint64_t due = SDL_GetPerformanceCounter();
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) { ok = 1; goto done; }
            if (event.type == SDL_CONTROLLERDEVICEADDED && !controller) {
                controller = SDL_GameControllerOpen(event.cdevice.which);
                if (controller) device = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller));
            }
            if (event.type == SDL_CONTROLLERDEVICEREMOVED && event.cdevice.which == device) {
                SDL_GameControllerClose(controller);
                controller = NULL;
                device = -1;
                memset(pad, 0, sizeof pad);
            }
            if ((event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP) &&
                event.cbutton.which == device)
                pad_button(event.cbutton.button, event.type == SDL_CONTROLLERBUTTONDOWN);
            if (event.type != SDL_KEYDOWN || event.key.repeat) continue;
            SDL_Keycode key = event.key.keysym.sym;
            if (key == SDLK_ESCAPE) { ok = 1; goto done; }
            key_down(key);
        }
        uint64_t now = SDL_GetPerformanceCounter();
        if (now < due) { SDL_Delay(1); continue; }
        due = (now - due > 4 * period ? now : due) + period;
        int clear = wave_cleared();
        if (clear != showing_clear) {
            SDL_SetWindowTitle(window, clear ? cleared : title);
            showing_clear = clear;
        }
        render_frame(actions(SDL_GetKeyboardState(NULL)));
        if (SDL_UpdateTexture(texture, NULL, pixels, sizeof pixels[0]) < 0 ||
            SDL_RenderClear(renderer) < 0 ||
            SDL_RenderCopy(renderer, texture, NULL, NULL) < 0) goto done;
        SDL_RenderPresent(renderer);
    }
done:
    if (audio_device) SDL_CloseAudioDevice(audio_device);
    if (controller) SDL_GameControllerClose(controller);
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    return ok;
}

int main(int argc, char **argv)
{
    if (!load()) {
        fprintf(stderr, "Use preview/run.py to supply the graphics and messages.\n");
        return 1;
    }
    int ok = argc == 2 && !strcmp(argv[1], "--check") ? check() : play();
    if (!ok && *SDL_GetError()) fprintf(stderr, "%s\n", SDL_GetError());
    SDL_Quit();
    return !ok;
}
