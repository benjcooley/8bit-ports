/* SDL output for the game's sound events. The fleet's four-tick gate
 * follows $1767. Frequencies, envelopes and noise filtering approximate
 * the original analog circuits. No recordings are needed. */
#ifndef INVADERS_SOUND_H
#define INVADERS_SOUND_H

#include <SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    RATE = 48000, TICK = RATE / 60,
    SHOT_TIME = 12 * TICK, HIT_TIME = 6 * TICK, BLAST_TIME = 30 * TICK,
    STEP_TIME = 4 * TICK, SAUCER_HIT_TIME = 32 * TICK, BONUS_TIME = 24 * TICK
};

static SDL_AudioDeviceID device;
static struct {
    int shot, hit, blast, beat, beat_hz, saucer, saucer_hit, bonus;
    int shot_phase, hit_phase, beat_phase, saucer_phase, sweep_phase, bonus_phase;
    int noise_level, paused;
    uint32_t noise;
} effects;
static int speaker;

/* The callback owns the sample clock. Lock the device only while the
 * game thread updates gates. Retriggering leaves oscillator phase intact. */
static void sound_event(uint8_t event, uint8_t value)
{
    static const int step_hz[] = {98, 87, 82, 73};
    if (device) SDL_LockAudioDevice(device);
    switch (event) {
    case INV_SHOT:
        effects.shot = SHOT_TIME;
        break;
    case INV_HIT:
        if (value == 2) {
            effects.saucer = 0;
            effects.saucer_hit = SAUCER_HIT_TIME;
        } else if (value) effects.hit = HIT_TIME;
        else effects.blast = BLAST_TIME;
        break;
    case INV_STEP:
        effects.beat_hz = step_hz[value & 3];
        effects.beat = STEP_TIME;
        break;
    case INV_SAUCER:
        effects.saucer = value;
        break;
    case INV_BONUS:
        effects.bonus = BONUS_TIME;
        break;
    }
    if (device) SDL_UnlockAudioDevice(device);
}

/* Integer triangle oscillator. One cycle spans RATE phase units. */
static int triangle(int *phase, int hz)
{
    *phase += hz;
    if (*phase >= RATE) *phase -= RATE;
    return (*phase < RATE / 2 ? *phase : RATE - *phase) - RATE / 4;
}

static int mix_sample(void)
{
    int mix = 0;
    effects.noise = effects.noise * 1664525u + 1013904223u;
    int noise = (int)(effects.noise >> 18) - 8192;
    effects.noise_level = (7 * effects.noise_level + noise) / 8;
    if (effects.shot) {
        int hz = 175 + effects.shot * 1250 / SHOT_TIME;
        int wave = triangle(&effects.shot_phase, hz) / 2 + noise / 3;
        mix += wave * effects.shot / SHOT_TIME;
        --effects.shot;
    }
    if (effects.hit) {
        int hz = 420 + effects.hit / 4;
        mix += triangle(&effects.hit_phase, hz) * effects.hit / (2 * HIT_TIME);
        --effects.hit;
    }
    if (effects.blast) {
        mix += 2 * effects.noise_level * effects.blast / BLAST_TIME;
        --effects.blast;
    }
    if (effects.beat) {
        mix += triangle(&effects.beat_phase, effects.beat_hz) * effects.beat / (2 * STEP_TIME);
        --effects.beat;
    }
    if (effects.saucer_hit) {
        /* A descending vibrato replaces the continuous flyby tone. */
        int hz = 190 + effects.saucer_hit / 32 + triangle(&effects.sweep_phase, 18) / 100;
        int wave = triangle(&effects.saucer_phase, hz) / 2 + noise / 4;
        mix += wave * effects.saucer_hit / SAUCER_HIT_TIME;
        --effects.saucer_hit;
    } else if (effects.saucer) {
        int hz = 520 + triangle(&effects.sweep_phase, 6) / 60;
        mix += triangle(&effects.saucer_phase, hz) / 4;
    }
    if (effects.bonus) {
        int hz = ((BONUS_TIME - effects.bonus) / (4 * TICK)) & 1 ? 1320 : 880;
        mix += triangle(&effects.bonus_phase, hz) / 4;
        --effects.bonus;
    }
    return mix;
}

static void SDLCALL samples(void *unused, Uint8 *out, int bytes)
{
    (void)unused;
    while (bytes >= 2) {
        int sample = effects.paused ? 0 : mix_sample();
        /* Smooth gate edges and fade quickly to silence during pause.
         * Pausing freezes the envelopes and noise sequence. */
        speaker = (3 * speaker + sample) / 4;
        int16_t pcm = speaker > 32767 ? 32767 : speaker < -32768 ? -32768 : (int16_t)speaker;
        memcpy(out, &pcm, sizeof pcm);
        out += 2;
        bytes -= 2;
    }
    if (bytes) *out = 0;
}

static inline void audio_reset(void)
{
    if (device) SDL_LockAudioDevice(device);
    memset(&effects, 0, sizeof effects);
    if (device) SDL_UnlockAudioDevice(device);
}

static void audio_start(void)
{
    SDL_AudioSpec spec = {0};
    if (device) return;
    spec.freq = RATE;
    spec.channels = 1;
    spec.format = AUDIO_S16SYS;
    spec.samples = 512;
    spec.callback = samples;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
        device = SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
    if (device) {
        audio_reset();
        speaker = 0;
        SDL_PauseAudioDevice(device, 0);
    } else fprintf(stderr, "Sound unavailable (%s)\n", SDL_GetError());
}

static void audio_pause(int paused)
{
    if (device) SDL_LockAudioDevice(device);
    effects.paused = paused;
    if (device) SDL_UnlockAudioDevice(device);
}

static void audio_stop(void)
{
    if (device) SDL_CloseAudioDevice(device);
    device = 0;
    audio_reset();
    speaker = 0;
}
#endif
