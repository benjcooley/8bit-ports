/* Compare every PCM sample delivered by the preview with uninterrupted
 * synthesis of the same opening. Model an audio device draining 512
 * samples at a time so it regularly falls behind the 792-sample writer. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL.h>

enum { FRAMES = 465, SAMPLES = 792 };
static int16_t expected[FRAMES][SAMPLES];
static unsigned written, waits;
static Uint32 buffered, elapsed;
static SDL_AudioStatus status = SDL_AUDIO_PAUSED;

static int submit(const void *data, Uint32 bytes)
{
    assert(written < FRAMES && bytes == sizeof expected[0]);
    assert(memcmp(expected[written], data, bytes) == 0);
    ++written;
    buffered += bytes;
    return 0;
}

static void drain(Uint32 ms)
{
    assert(status == SDL_AUDIO_PLAYING && buffered >= 512u * sizeof(int16_t));
    buffered -= 512u * sizeof(int16_t);
    elapsed += ms;
    ++waits;
}

/* Exercise the production queue and reset paths without opening a device. */
#define SDL_GetTicks() elapsed
#define SDL_Delay(ms) drain(ms)
#define SDL_QueueAudio(device, samples, bytes) submit(samples, bytes)
#define SDL_GetQueuedAudioSize(device) buffered
#define SDL_ClearQueuedAudio(device) (buffered = 0)
#define SDL_PauseAudioDevice(device, paused) (status = (paused) ? SDL_AUDIO_PAUSED : SDL_AUDIO_PLAYING)
#define SDL_GetAudioDeviceStatus(device) status
#define main preview_main
#include "../preview/preview.c"
#undef main

static void opening_tick(unsigned frame)
{
    if (!frame) key_down(SDLK_5);
    if (frame == 45) key_down(SDLK_1);
    tick(0);
}

int main(void)
{
    assert(load());
    reset();
    /* Firing and explosions during the demo must leave the mixer idle. */
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_FIRE, 1u);
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_LOSS, 1u);
    EB_HW_AUDIO_COMMAND(0u, 1u);
    sound_tick();
    assert(!audio_blast && !audio_pulse_on);
    for (unsigned i = 0; i < 3; ++i) assert(!audio_volume[i]);

    for (unsigned frame = 0; frame < FRAMES; ++frame) {
        opening_tick(frame);
        render_audio(expected[frame]);
        render_audio(expected[frame] + SAMPLES / 2);
        if (frame == 0) assert(audio_playing[0] == 8u);
        if (frame == 45) assert(audio_playing[0] == GALAGA_SOUND_START);
    }

    audio_device = 1;
    reset();
    for (unsigned frame = 0; frame < FRAMES; ++frame) opening_tick(frame);
    assert(written == FRAMES && waits && status == SDL_AUDIO_PLAYING);
    reset();
    assert(!buffered && status == SDL_AUDIO_PAUSED);
    printf("Silent demo and %u uninterrupted opening samples passed\n", written * SAMPLES);
    return 0;
}
