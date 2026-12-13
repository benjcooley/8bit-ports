/* Exercise the SDL callback against the same opening synthesized
 * synchronously at two sound interrupts per arcade video frame. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define main preview_main
#include "../preview/preview.c"
#undef main

enum { START = 45, FRAMES = 465, PER_FRAME = SOUND_SAMPLES * 2 };
static int16_t expected[FRAMES][PER_FRAME];

static void opening_tick(unsigned frame)
{
    if (!frame) key_down(SDLK_5);
    if (frame == START) key_down(SDLK_1);
    tick(0);
}

static void reference(void)
{
    reset();
    for (unsigned frame = 0; frame < FRAMES; ++frame) {
        opening_tick(frame);
        render_audio(expected[frame]);
        render_audio(expected[frame] + SOUND_SAMPLES);
        if (!frame) assert(audio_playing[0] == 8u);
        if (frame == START) assert(audio_playing[0] == GALAGA_SOUND_START);
    }
}

/* Vary the buffer size across interrupt boundaries. After Start, let
 * the entire intro play while the video thread makes no progress. */
static void interrupted_video(void)
{
    static const unsigned requests[] = {512, 127, 396, 1, 2048, 1024, 255};
    int16_t output[2048];
    SDL_AudioSpec spec = audio_spec();
    assert(spec.freq == 48000 && spec.channels == 1 && spec.format == AUDIO_S16SYS);
    reset();
    unsigned n = 0;
    for (unsigned frame = 0; frame <= START; ++frame) {
        opening_tick(frame);
        size_t left = frame == START ? sizeof expected - START * sizeof expected[0]
                                     : sizeof expected[0];
        size_t offset = frame * sizeof expected[0];
        while (left) {
            size_t bytes = requests[n++ % (sizeof requests / sizeof requests[0])] * sizeof(int16_t);
            if (bytes > left) bytes = left;
            spec.callback(NULL, (Uint8 *)output, (int)bytes);
            assert(!memcmp(output, (const Uint8 *)expected + offset, bytes));
            offset += bytes;
            left -= bytes;
        }
    }
    /* Discard a partially delivered non-silent block on a warm reset. */
    reset();
    opening_tick(0);
    spec.callback(NULL, (Uint8 *)output, 32);
    assert(!memcmp(output, expected[0], 32));
    assert(audio_offset == 32);
    key_down(SDLK_r);
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_FIRE, 1u);
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_LOSS, 1u);
    EB_HW_AUDIO_COMMAND(0u, 1u);
    spec.callback(NULL, (Uint8 *)output, sizeof output);
    for (unsigned i = 0; i < sizeof output / sizeof output[0]; ++i) assert(!output[i]);
    assert(!audio_blast && !audio_pulse_on);
    printf("Silent reset and %u opening samples matched across varying callback sizes and a video stall\n",
           FRAMES * PER_FRAME);
}

/* Optional hardware test. Tap only this program's output before SDL's
 * channel conversion and send silence to the device. No input is opened.
 * The callback and the count are protected by SDL's device lock. */
static Uint8 captured[(FRAMES - START) * PER_FRAME * sizeof(int16_t)];
static size_t received;

static void SDLCALL observe(void *unused, Uint8 *out, int bytes)
{
    fill_audio(unused, out, bytes);
    size_t count = sizeof captured - received;
    if (count > (size_t)bytes) count = (size_t)bytes;
    memcpy(captured + received, out, count);
    received += count;
    memset(out, 0, (size_t)bytes);
}

static void live_device(void)
{
    assert(!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_TIMER));
    SDL_AudioSpec spec = audio_spec();
    spec.callback = observe;
    audio_device = SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
    if (!audio_device) fprintf(stderr, "Audio device unavailable: %s\n", SDL_GetError());
    assert(audio_device);
    reset();
    /* Prime the coin cue and press Start at the reference sample. */
    for (unsigned i = 0; i < START; ++i) {
        int16_t discard[PER_FRAME];
        opening_tick(i);
        fill_audio(NULL, (Uint8 *)discard, sizeof discard);
    }
    opening_tick(START);
    SDL_PauseAudioDevice(audio_device, 0);
    Uint32 start = SDL_GetTicks();
    for (unsigned frame = 1; ; ++frame) {
        SDL_LockAudioDevice(audio_device);
        int done = received == sizeof captured;
        SDL_UnlockAudioDevice(audio_device);
        if (done) break;
        assert(SDL_GetTicks() - start < 12000u);
        /* Limit video to 60 Hz and block presentation twice. */
        if (frame == 75 || frame == 255) SDL_Delay(110);
        Uint32 elapsed = SDL_GetTicks() - start;
        Uint32 due = frame * 1000u / 60u;
        if (elapsed < due) SDL_Delay(due - elapsed);
        render_frame(0);
    }
    SDL_CloseAudioDevice(audio_device);
    audio_device = 0;
    assert(!memcmp(captured, (const Uint8 *)expected + START * sizeof expected[0], sizeof captured));
    printf("%s delivered %zu matching intro samples during two 110 ms video stalls (muted)\n",
           SDL_GetCurrentAudioDriver(), received / sizeof(int16_t));
    SDL_Quit();
}

int main(int argc, char **argv)
{
    assert(load());
    reference();
    interrupted_video();
    if (argc == 2 && !strcmp(argv[1], "--device")) live_device();
    return 0;
}
