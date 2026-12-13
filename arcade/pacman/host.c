/* Desktop presentation for the ROM-translated C game, not a machine emulator.
 * cc -std=c99 -O2 -I compiler/include ports/arcade/pacman/host.c -o build/arcade
 * Add -DARCADE_SDL and $(sdl2-config --cflags --libs) for interactive play.
 * Only the artwork is shared with the desktop regression fixture.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ARCADE_INCLUDE_ART
static uint8_t host_invincible;
#define ARCADE_INVINCIBLE host_invincible
#ifndef ARCADE_HOST_CORE
#define ARCADE_HOST_CORE "pacman_arcade.c"
#endif
#include ARCADE_HOST_CORE

#define ARCADE_WIDTH 224
#define ARCADE_HEIGHT 288

/* Packed image decoding follows the local Andre Weissflog reference's
 * upright 8x4 blocks. The optional art block retains its source-code notice. */
static uint8_t arcade_art_pixel(const uint8_t *block, unsigned x, unsigned y)
{
    uint8_t bits = block[7u - x];
    return (uint8_t)(((bits >> (3u - y)) & 1u) | (((bits >> (7u - y)) & 1u) << 1));
}

static uint8_t arcade_tile_pixel(unsigned image, unsigned x, unsigned y)
{
    return arcade_art_pixel(asset_tiles + image * 16u + (y < 4u ? 8u : 0u), x, y & 3u);
}

static uint8_t arcade_sprite_pixel(unsigned image, unsigned x, unsigned y)
{
    static const uint8_t offsets[4][2] = {{40, 8}, {48, 16}, {56, 24}, {32, 0}};
    return arcade_art_pixel(asset_sprites + image * 64u + offsets[y / 4u][x / 8u], x & 7u, y & 3u);
}

static uint8_t arcade_rgb(uint8_t value)
{
    return (uint8_t)(((value & 1u) ? 0x21u : 0u) +
        ((value & 2u) ? 0x47u : 0u) + ((value & 4u) ? 0x97u : 0u));
}

static void arcade_host_color(uint8_t *output, uint8_t physical)
{
    uint8_t rgb = asset_hwcolors[physical];
    output[0] = arcade_rgb(rgb & 7u);
    output[1] = arcade_rgb((rgb >> 3u) & 7u);
    output[2] = arcade_rgb((rgb >> 5u) & 6u);
    output[3] = 255u;
}

/* Original 1 KiB video addressing, transformed to upright 28x36 cells.
 * Sprite output slots correspond to hardware slots1..6. Hardware priority,
 * flips, placement correction, clipping and wrapping follow pacman_v.cpp:
 * https://github.com/mamedev/mame/blob/master/src/mame/pacman/pacman_v.cpp
 * This renderer reads fixed register outputs only; it executes no CPU/bus. */
static uint16_t arcade_host_tile_offset(unsigned row, unsigned column)
{
    unsigned physical_row = 29u - column;
    unsigned physical_column = (row - 2u) & 63u;
    return (uint16_t)((physical_column & 32u) != 0u ?
        physical_row + ((physical_column & 31u) << 5) :
        physical_column + (physical_row << 5));
}

void arcade_host_render(uint8_t *rgba)
{
    unsigned row, column, x, y;
    int slot;
    for (row = 0; row < 36u; ++row) for (column = 0; column < 28u; ++column) {
        uint16_t offset = arcade_host_tile_offset(row, column);
        uint8_t image = ARCADE_VIDEO_READ((uint16_t)(0x4000u + offset));
        uint8_t color = ARCADE_COLOR_READ((uint16_t)(0x4400u + offset)) & 31u;
        for (y = 0; y < 8u; ++y) for (x = 0; x < 8u; ++x) {
            uint8_t pixel = arcade_tile_pixel(image, x, y);
            uint8_t physical = asset_palette[color * 4u + pixel] & 15u;
            unsigned px = column * 8u + x, py = row * 8u + y;
            /* $5003 flips the background tilemap. Original $141F has already
             * transformed sprite registers for the cocktail player's view. */
            if ((arcade_game.flip_screen & 1u) != 0u) {
                px = ARCADE_WIDTH - 1u - px;
                py = ARCADE_HEIGHT - 1u - py;
            }
            arcade_host_color(rgba + (py * ARCADE_WIDTH + px) * 4u, physical);
        }
    }
    for (slot = 5; slot >= 0; --slot) {
        uint8_t image = arcade_sprite_output[slot].image;
        uint8_t color = arcade_sprite_output[slot].color & 31u;
        int left = (slot < 2 ? 238 : 239) - arcade_sprite_output_pixel[slot].row;
        int top = 272 - arcade_sprite_output_pixel[slot].column;
        int wrap;
        for (wrap = 0; wrap < 2; ++wrap) for (y = 0; y < 16u; ++y) for (x = 0; x < 16u; ++x) {
            int px = left + (int)x, py = top + (int)y - 256 * wrap;
            unsigned sx = (image & 2u) != 0u ? 15u - x : x;
            unsigned sy = (image & 1u) != 0u ? 15u - y : y;
            uint8_t pixel, physical;
            if (px < 0 || px >= ARCADE_WIDTH || py < 16 || py >= ARCADE_HEIGHT - 16) continue;
            pixel = arcade_sprite_pixel(image >> 2, sx, sy);
            physical = asset_palette[color * 4u + pixel] & 15u;
            if (physical != 0u)
                arcade_host_color(rgba + ((unsigned)py * ARCADE_WIDTH + (unsigned)px) * 4u, physical);
        }
    }
}

/* Platform oscillator state. Original translated sound logic supplies the
 * presented nibble registers; this adapter does no tune/effect selection.
 * Namco's96kHz phase clock is18.432MHz/6/32 (MAME pacman.cpp). Two oscillator
 * samples per48kHz output give792 mono samples per2000/33Hz game frame. */
#ifdef ARCADE_HAS_SOUND
enum { ARCADE_AUDIO_SAMPLES = 792 };
static uint32_t arcade_host_phase[3];
static uint32_t arcade_host_frequency(uint8_t voice)
{
    const uint8_t *registers = arcade_game.audio.presented_registers;
    uint8_t offset = voice == 0u ? 0u : (voice == 1u ? 5u : 10u);
    uint8_t nibble;
    uint32_t frequency = voice == 0u ? (uint32_t)(registers[0] & 15u) : 0u;
    for (nibble = 1u; nibble < 5u; ++nibble)
        frequency |= (uint32_t)(registers[offset + nibble] & 15u) << (nibble * 4u);
    return frequency;
}
void arcade_host_pcm(int16_t output[ARCADE_AUDIO_SAMPLES])
{
    uint32_t frequency[3];
    uint8_t volume[3], wave[3], voice;
    unsigned sample;
    for (voice = 0u; voice < 3u; ++voice) {
        frequency[voice] = arcade_host_frequency(voice);
        volume[voice] = arcade_game.audio.presented_registers[voice * 5u + 5u] & 15u;
        wave[voice] = arcade_game.audio.presented_waveform[voice] & 7u;
    }
    for (sample = 0u; sample < ARCADE_AUDIO_SAMPLES; ++sample) {
        int32_t mixed = 0;
        uint8_t sub;
        for (sub = 0u; sub < 2u; ++sub) for (voice = 0u; voice < 3u; ++voice) {
            unsigned index;
            arcade_host_phase[voice] = (arcade_host_phase[voice] + frequency[voice]) & 0xfffffu;
            index = (unsigned)wave[voice] * 32u + (unsigned)(arcade_host_phase[voice] >> 15);
            mixed += ((int32_t)(arcade_sound_wavetable[index] & 15u) - 8) * volume[voice];
        }
        output[sample] = (int16_t)(mixed * 32);
    }
}
#endif

#ifndef ARCADE_HOST_NO_MAIN
#ifdef ARCADE_SDL
#include <SDL.h>
#endif
static uint8_t arcade_host_rgba[ARCADE_WIDTH * ARCADE_HEIGHT * 4];
#ifdef ARCADE_HAS_SOUND
static int16_t arcade_host_samples[ARCADE_AUDIO_SAMPLES];
static uint32_t arcade_host_wave_bytes;
static void arcade_host_le(FILE *file, uint32_t value, unsigned bytes)
{
    while (bytes-- != 0u) { fputc((int)(value & 255u), file); value >>= 8; }
}
static int arcade_host_wave_header(FILE *file)
{
    if (fseek(file, 0, SEEK_SET) != 0) return 0;
    fwrite("RIFF", 1u, 4u, file); arcade_host_le(file, arcade_host_wave_bytes + 36u, 4u);
    fwrite("WAVEfmt ", 1u, 8u, file); arcade_host_le(file, 16u, 4u);
    arcade_host_le(file, 1u, 2u); arcade_host_le(file, 1u, 2u);
    arcade_host_le(file, 48000u, 4u); arcade_host_le(file, 96000u, 4u);
    arcade_host_le(file, 2u, 2u); arcade_host_le(file, 16u, 2u);
    fwrite("data", 1u, 4u, file); arcade_host_le(file, arcade_host_wave_bytes, 4u);
    return !ferror(file);
}
#endif
static int arcade_host_step(uint8_t input0, uint8_t input1, FILE *wave)
{
    arcade_frame(input0, input1);
#ifdef ARCADE_HAS_SOUND
    arcade_host_pcm(arcade_host_samples);
    if (wave != NULL) {
        unsigned sample;
        if (arcade_host_wave_bytes > UINT32_MAX - 36u - 2u * ARCADE_AUDIO_SAMPLES) return 0;
        for (sample = 0u; sample < ARCADE_AUDIO_SAMPLES; ++sample)
            arcade_host_le(wave, (uint16_t)arcade_host_samples[sample], 2u);
        arcade_host_wave_bytes += 2u * ARCADE_AUDIO_SAMPLES;
        if (ferror(wave)) return 0;
    }
#else
    (void)wave;
#endif
    return 1;
}

static int arcade_host_capture(const char *path)
{
    FILE *output = fopen(path, "wb");
    size_t i;
    if (output == NULL) return 0;
    fprintf(output, "P6\n%d %d\n255\n", ARCADE_WIDTH, ARCADE_HEIGHT);
    for (i = 0u; i < ARCADE_WIDTH * ARCADE_HEIGHT; ++i)
        if (fwrite(arcade_host_rgba + i * 4u, 1u, 3u, output) != 3u) { fclose(output); return 0; }
    return fclose(output) == 0;
}

/* Optional exact port playback for headless front-end captures. Each line is
 * an absolute decimal frame followed by two hexadecimal active-low bytes.
 * A value remains held until the next line; coin debounce remains game logic. */
typedef struct {
    FILE *file;
    unsigned next_frame, previous_frame;
    uint8_t port0, port1, available, have_previous;
} arcade_host_events_t;
static int arcade_host_next_event(arcade_host_events_t *events)
{
    char line[256];
    while (fgets(line, sizeof line, events->file) != NULL) {
        unsigned frame, port0, port1;
        char extra;
        const char *start = line;
        while (*start == ' ' || *start == '\t') ++start;
        if (*start == '#' || *start == '\n' || *start == '\0') continue;
        if (sscanf(start, "%u %x %x %c", &frame, &port0, &port1, &extra) != 3 ||
            port0 > 255u || port1 > 255u ||
            (events->have_previous && frame <= events->previous_frame)) return 0;
        events->next_frame = frame;
        events->previous_frame = frame;
        events->port0 = (uint8_t)port0; events->port1 = (uint8_t)port1;
        events->available = 1u; events->have_previous = 1u;
        return 1;
    }
    events->available = 0u;
    return !ferror(events->file);
}
static int arcade_host_event_frame(arcade_host_events_t *events, unsigned frame,
                                    uint8_t *port0, uint8_t *port1)
{
    if (events->available && frame == events->next_frame) {
        *port0 = events->port0; *port1 = events->port1;
        return arcade_host_next_event(events);
    }
    return 1;
}
static void arcade_host_boot(uint8_t direct)
{
    if (direct) arcade_start_one_player();
    else arcade_boot();
}

int main(int argc, char **argv)
{
    unsigned frames = 600u, frame;
    const char *capture = "arcade.ppm", *wave_path = NULL, *event_path = NULL;
    arcade_host_events_t events = {0};
    FILE *wave = NULL;
    uint8_t input0 = 0xffu, input1 = 0xffu, direct = 0u;
    int arg;
    for (arg = 1; arg < argc; ++arg) {
        if (strcmp(argv[arg], "--direct") == 0) direct = 1u;
        else if (strcmp(argv[arg], "--invincible") == 0) host_invincible = 1u;
        else if (strcmp(argv[arg], "--frames") == 0 && arg + 1 < argc) frames = (unsigned)strtoul(argv[++arg], NULL, 10);
        else if (strcmp(argv[arg], "--capture") == 0 && arg + 1 < argc) capture = argv[++arg];
        else if (strcmp(argv[arg], "--wav") == 0 && arg + 1 < argc) wave_path = argv[++arg];
        else if (strcmp(argv[arg], "--events") == 0 && arg + 1 < argc) event_path = argv[++arg];
        else if (strcmp(argv[arg], "--input") == 0 && arg + 1 < argc) input0 = (uint8_t)strtoul(argv[++arg], NULL, 0);
        else if (strcmp(argv[arg], "--input1") == 0 && arg + 1 < argc) input1 = (uint8_t)strtoul(argv[++arg], NULL, 0);
        else { fprintf(stderr, "usage: %s [--direct] [--invincible] [--frames N] [--capture path.ppm] [--wav path.wav] [--input port0] [--input1 port1] [--events path]\n", argv[0]); return 2; }
    }
    if (wave_path != NULL) {
#ifdef ARCADE_HAS_SOUND
        wave = fopen(wave_path, "wb");
        if (wave == NULL || !arcade_host_wave_header(wave)) { fprintf(stderr, "cannot write WAV: %s\n", wave_path); return 1; }
#else
        fprintf(stderr, "this build has no sound adapter\n"); return 1;
#endif
    }
    if (event_path != NULL) {
        events.file = fopen(event_path, "r");
        if (events.file == NULL || !arcade_host_next_event(&events)) {
            fprintf(stderr, "invalid input events: %s\n", event_path); return 2;
        }
    }
    arcade_host_boot(direct);
#ifdef ARCADE_SDL
    {
        SDL_Window *window;
        SDL_Renderer *renderer;
        SDL_Texture *texture;
        int running = 1;
        uint32_t begun;
        uint8_t keyboard_base0 = input0, keyboard_base1 = input1;
#ifdef ARCADE_HAS_SOUND
        SDL_AudioDeviceID device;
        SDL_AudioSpec desired;
#endif
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_TIMER | SDL_INIT_AUDIO) != 0) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
        const char *titles[2] = { "Pac-Man — I for practice", "Pac-Man — INVINCIBLE (I)" };
        window = SDL_CreateWindow(titles[host_invincible], SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
            ARCADE_WIDTH * 3, ARCADE_HEIGHT * 3, SDL_WINDOW_SHOWN);
        renderer = window != NULL ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED) : NULL;
        if (renderer == NULL && window != NULL) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        texture = renderer != NULL ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, ARCADE_WIDTH, ARCADE_HEIGHT) : NULL;
        if (texture == NULL) { fprintf(stderr, "%s\n", SDL_GetError()); SDL_Quit(); return 1; }
        SDL_RenderSetLogicalSize(renderer, ARCADE_WIDTH, ARCADE_HEIGHT);
#ifdef ARCADE_HAS_SOUND
        SDL_zero(desired); desired.freq = 48000; desired.format = AUDIO_S16SYS;
        desired.channels = 1; desired.samples = 1024;
        device = SDL_OpenAudioDevice(NULL, 0, &desired, NULL, 0);
        if (device == 0u) fprintf(stderr, "audio device unavailable: %s\n", SDL_GetError());
        else SDL_PauseAudioDevice(device, 0);
#endif
        begun = SDL_GetTicks();
        for (frame = 0u; running && (frames == 0u || frame < frames); ++frame) {
            uint32_t target, elapsed;
            const uint8_t *keys;
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT) running = 0;
                if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_i && !event.key.repeat) {
                    host_invincible ^= 1u;
                    SDL_SetWindowTitle(window, titles[host_invincible]);
                }
                if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_r && event.key.repeat == 0) arcade_host_boot(direct);
            }
            keys = SDL_GetKeyboardState(NULL);
            if (events.file == NULL) {
                uint8_t joystick = 0xffu;
                if (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W]) joystick &= (uint8_t)~1u;
                if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A]) joystick &= (uint8_t)~2u;
                if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) joystick &= (uint8_t)~4u;
                if (keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S]) joystick &= (uint8_t)~8u;
                input0 = (uint8_t)(keyboard_base0 & joystick);
                input1 = (uint8_t)(keyboard_base1 & joystick);
                if (keys[SDL_SCANCODE_5]) input0 &= (uint8_t)~0x20u;
                if (keys[SDL_SCANCODE_1]) input1 &= (uint8_t)~0x20u;
                if (keys[SDL_SCANCODE_2]) input1 &= (uint8_t)~0x40u;
            }
            if (keys[SDL_SCANCODE_ESCAPE]) running = 0;
            if (!arcade_host_event_frame(&events, frame, &input0, &input1)) { fputs("invalid input events\n",stderr); return 2; }
            if (!arcade_host_step(input0, input1, wave)) { fprintf(stderr, "WAV output failed\n"); return 1; }
#ifdef ARCADE_HAS_SOUND
            if (device != 0u && SDL_QueueAudio(device, arcade_host_samples, sizeof arcade_host_samples) != 0) {
                fprintf(stderr, "audio queue failed: %s\n", SDL_GetError()); return 1;
            }
#endif
            arcade_host_render(arcade_host_rgba);
            SDL_UpdateTexture(texture, NULL, arcade_host_rgba, ARCADE_WIDTH * 4);
            SDL_RenderClear(renderer); SDL_RenderCopy(renderer, texture, NULL, NULL); SDL_RenderPresent(renderer);
            /* Original 2000/33 Hz: alternate16/17ms, without vsync drift. */
            target = (uint32_t)(((uint64_t)frame + 1u) * 33u / 2u);
            elapsed = SDL_GetTicks() - begun;
            if (target > elapsed) SDL_Delay(target - elapsed);
        }
#ifdef ARCADE_HAS_SOUND
        if (device != 0u) SDL_CloseAudioDevice(device);
#endif
        SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window); SDL_Quit();
    }
#else
    for (frame = 0u; frame < frames; ++frame) {
        if (!arcade_host_event_frame(&events, frame, &input0, &input1)) { fputs("invalid input events\n",stderr); return 2; }
        if (!arcade_host_step(input0, input1, wave)) { fprintf(stderr, "WAV output failed\n"); return 1; }
    }
    arcade_host_render(arcade_host_rgba);
#endif
#ifdef ARCADE_HAS_SOUND
    if (wave != NULL) {
        int valid = arcade_host_wave_header(wave);
        if (fclose(wave) != 0 || !valid) { fprintf(stderr, "WAV finalization failed\n"); return 1; }
    }
#endif
    if (events.file != NULL) fclose(events.file);
    if (!arcade_host_capture(capture)) { fprintf(stderr, "capture failed: %s\n", capture); return 1; }
    printf("frames=%u capture=%s\n", frame, capture);
    return 0;
}
#endif
