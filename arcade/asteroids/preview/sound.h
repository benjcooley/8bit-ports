/* Desktop sound for the playable vector slice. Include after the core.
 * The program controls discrete circuits, not a bank of recorded audio.
 * Keep the gate lengths from the supplied program. Oscillator pitches,
 * noise bandwidths, envelopes and levels are listening approximations. */
#ifndef ASTEROIDS_PREVIEW_SOUND_H
#define ASTEROIDS_PREVIEW_SOUND_H

#include <SDL.h>
#include <stdint.h>
#include <string.h>

enum {
    CABINET_RATE = 48000, CABINET_FRAME = CABINET_RATE / 60,
    BEAT_SAMPLES = 4 * CABINET_FRAME,     /* $75b2 */
    SHOT_SAMPLES = 16 * CABINET_FRAME,    /* $75d5 */
    BLAST_SAMPLES = 63 * CABINET_FRAME,   /* $6b54, $75bf */
    BONUS_SAMPLES = 88 * CABINET_FRAME    /* $73a8, $7ba9 */
};

static SDL_AudioDeviceID cabinet_device;
static struct {
    int thrust, beat, shot, enemy_shot, blast, bonus;
    int beat_centihz, beat_duty, beat_phase, beat_filtered;
    int saucer_sweep, saucer_phase, saucer_filtered;
    int shot_phase, enemy_phase, bonus_phase;
    int rumble, blast_noise, sample_period;
    uint32_t noise;
    uint8_t saucer_enabled, saucer_large;
    uint8_t paused;
} cabinet_audio;
static int speaker;

/* The SDL callback owns the sample clock. The main thread locks only
 * while changing the small set of inputs, never while drawing vectors. */
static void cabinet_sound(uint8_t event, uint8_t value)
{
    if (cabinet_device) SDL_LockAudioDevice(cabinet_device);
    switch (event) {
    case AST_SOUND_THRUST:
        cabinet_audio.thrust = value;
        break;
    case AST_SOUND_FIRE:
        cabinet_audio.shot = SHOT_SAMPLES;
        break;
    case AST_SOUND_ENEMY_FIRE:
        cabinet_audio.enemy_shot = SHOT_SAMPLES;
        break;
    case AST_SOUND_EXPLODE:
        cabinet_audio.blast = BLAST_SAMPLES;
        /* The top two bits of $3600 select the blast noise clock. */
        cabinet_audio.sample_period = value ? 8 * value : 48;
        break;
    case AST_SOUND_EXTRA:
        cabinet_audio.bonus = BONUS_SAMPLES;
        break;
    case AST_SOUND_BEAT:
        if (!value) {
            cabinet_audio.beat = 0;
            break;
        }
        /* The two latch settings change both frequency and pulse width
         * on the 555. Duty is in thousandths of a cycle. */
        cabinet_audio.beat_centihz = value == 1 ? 8162 : 8749;
        cabinet_audio.beat_duty = value == 1 ? 395 : 516;
        cabinet_audio.beat_phase = 0;
        cabinet_audio.beat = BEAT_SAMPLES;
        break;
    case AST_SOUND_SAUCER:
        /* $3c00 gates the sound independently of the size at $3c02. */
        cabinet_audio.saucer_enabled = value != 0;
        if (value) cabinet_audio.saucer_large = value == 2;
        break;
    }
    if (cabinet_device) SDL_UnlockAudioDevice(cabinet_device);
}

/* Integer triangle oscillator, one turn per 48,000 phase units. Leave
 * the phase alone on retrigger so a second shot can cut into the first. */
static int cabinet_tone(int *phase, int hz)
{
    *phase += hz;
    if (*phase >= CABINET_RATE) *phase -= CABINET_RATE;
    return (*phase < CABINET_RATE / 2 ? *phase : CABINET_RATE - *phase) - CABINET_RATE / 4;
}

/* Sustain the pulse until gate-off. Subtract its DC component before
 * applying the 3.3 kOhm / 0.1 uF filter (about 16 samples at 48 kHz).
 * Keep filtering after cutoff so an interrupted beat settles smoothly. */
static int cabinet_heartbeat(void)
{
    const int turn = 100 * CABINET_RATE;
    int level = 0;
    if (cabinet_audio.beat) {
        int duty = cabinet_audio.beat_duty;
        int pulse = cabinet_audio.beat_phase < (turn / 1000) * duty ? 1000 : 0;
        level = 9 * (pulse - duty);
        cabinet_audio.beat_phase += cabinet_audio.beat_centihz;
        if (cabinet_audio.beat_phase >= turn) cabinet_audio.beat_phase -= turn;
        --cabinet_audio.beat;
    }
    cabinet_audio.beat_filtered = (15 * cabinet_audio.beat_filtered + level) / 16;
    return cabinet_audio.beat_filtered;
}

/* The slow 555 sweeps the 566 triangle oscillator through a 920 Hz
 * range. Both phases keep advancing when the output is muted. Counting
 * quarter-Hz steps gives 5.75 Hz for large saucers and 8.25 Hz for small. */
static int cabinet_saucer(void)
{
    const int turn = 4 * CABINET_RATE;
    int sweep = cabinet_audio.saucer_sweep;
    int large = cabinet_audio.saucer_large;
    int ramp = sweep < turn / 2 ? sweep : turn - sweep;
    int hz = (large ? 500 : 750) + (920 * ramp + turn / 4) / (turn / 2);
    int tone = cabinet_tone(&cabinet_audio.saucer_phase, hz) / 4;
    sweep += large ? 23 : 33;
    cabinet_audio.saucer_sweep = sweep >= turn ? sweep - turn : sweep;

    /* The 10 us low-pass retains about 1/8 of the previous sample. */
    if (!cabinet_audio.saucer_enabled) tone = 0;
    cabinet_audio.saucer_filtered = (cabinet_audio.saucer_filtered + 7 * tone) / 8;
    return cabinet_audio.saucer_filtered;
}

static int cabinet_mix(void)
{
    cabinet_audio.noise = cabinet_audio.noise * 1664525u + 1013904223u;
    int noise = (int)(cabinet_audio.noise >> 18) - 8192;
    int target = cabinet_audio.thrust ? noise : 0;
    cabinet_audio.rumble = (31 * cabinet_audio.rumble + target) / 32;
    int mix = cabinet_audio.rumble;
    if (cabinet_audio.blast) {
        if ((BLAST_SAMPLES - cabinet_audio.blast) % cabinet_audio.sample_period == 0)
            cabinet_audio.blast_noise = noise;
        mix += cabinet_audio.blast_noise * cabinet_audio.blast / BLAST_SAMPLES;
        --cabinet_audio.blast;
    }
    if (cabinet_audio.shot) {
        int hz = 150 + 900 * cabinet_audio.shot / SHOT_SAMPLES;
        mix += cabinet_tone(&cabinet_audio.shot_phase, hz) * cabinet_audio.shot / (2 * SHOT_SAMPLES);
        --cabinet_audio.shot;
    }
    if (cabinet_audio.enemy_shot) {
        /* Separate $3c01 gate. Approximate the lower, narrower sweep. */
        int hz = 260 + 570 * cabinet_audio.enemy_shot / SHOT_SAMPLES;
        mix += cabinet_tone(&cabinet_audio.enemy_phase, hz) * cabinet_audio.enemy_shot / (2 * SHOT_SAMPLES);
        --cabinet_audio.enemy_shot;
    }
    mix += cabinet_heartbeat();
    mix += cabinet_saucer();
    if (cabinet_audio.bonus) {
        /* $7bb4 gates the extra-ship tone with frame counter bit two.
         * The preview starts on an audible half of the pulse train. */
        if (!(((BONUS_SAMPLES - cabinet_audio.bonus) / CABINET_FRAME) & 4))
            mix += cabinet_tone(&cabinet_audio.bonus_phase, 3000) / 4;
        --cabinet_audio.bonus;
    }
    return mix;
}

static void SDLCALL cabinet_samples(void *unused, Uint8 *out, int bytes)
{
    (void)unused;
    while (bytes >= 2) {
        int mix = cabinet_audio.paused ? 0 : cabinet_mix();
        /* Smooth abrupt gates, pause and reset. Limit the final sum if
         * all seven effects coincide at their peaks. */
        speaker = (5 * speaker + mix) / 6;
        if (speaker > INT16_MAX) speaker = INT16_MAX;
        if (speaker < INT16_MIN) speaker = INT16_MIN;
        int16_t sample = (int16_t)speaker;
        memcpy(out, &sample, sizeof sample);
        out += 2;
        bytes -= 2;
    }
    if (bytes) *out = 0;
}

static inline void cabinet_sound_reset(void)
{
    if (cabinet_device) SDL_LockAudioDevice(cabinet_device);
    memset(&cabinet_audio, 0, sizeof cabinet_audio);
    if (cabinet_device) SDL_UnlockAudioDevice(cabinet_device);
}

static inline void cabinet_sound_pause(uint8_t paused)
{
    if (cabinet_device) SDL_LockAudioDevice(cabinet_device);
    cabinet_audio.paused = paused;
    if (cabinet_device) SDL_UnlockAudioDevice(cabinet_device);
}

static inline int cabinet_sound_open(void)
{
    SDL_AudioSpec spec = {0};
    spec.freq = CABINET_RATE;
    spec.format = AUDIO_S16SYS;
    spec.channels = 1;
    spec.samples = 512;
    spec.callback = cabinet_samples;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) return 0;
    cabinet_device = SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
    if (!cabinet_device) return 0;
    cabinet_sound_reset();
    SDL_PauseAudioDevice(cabinet_device, 0);
    return 1;
}

static inline void cabinet_sound_close(void)
{
    if (cabinet_device) SDL_CloseAudioDevice(cabinet_device);
    cabinet_device = 0;
}
#endif
