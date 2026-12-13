/* Host audio adapter. Consume the portable core's ordered sound writes on
 * the game thread. The SDL device only sees finished mono PCM buffers. */
#ifndef DK_PREVIEW_AUDIO_H
#define DK_PREVIEW_AUDIO_H

enum { AUDIO_RATE = 48000, AUDIO_FRAME = AUDIO_RATE / HZ };
static uint8_t music_data[2048], sample_data[2048];
#include "music.h"
#include "sampled.h"
#include "footsteps.h"

/* The sound board has a DAC and three independent analog effects.
 * Time in the DAC routines uses 12 units per 400 kHz machine cycle,
 * so one output sample advances exactly 100 units. */
enum { TICK_UNITS = 4096 * 12, DAC_UNITS = 34 * 12 };
typedef struct {
    uint16_t step[256], phase;
    unsigned count, next;
    int tick, clock, level;
    uint8_t tail;
} sweep_t;

static sweep_t sweep;
static struct {
    uint8_t song, sample_cursor;
    int delay, reward_left;
    double x1, x2, y1, y2;
    uint32_t noise;
    unsigned divider, counter, jump, stomp;
    double jump_phase, jump_filter, stomp_filter;
    double bass;
} mixer;

static void audio_reset(void)
{
    memset(&mixer, 0, sizeof mixer);
    memset(&sweep, 0, sizeof sweep);
    memset(&walk, 0, sizeof walk);
    music_reset();
    sampled_reset();
}

/* $0115, $0131. A pitch is held for a small integer number of timer
 * ticks. Store just the phase increments and use the same DAC clock
 * as the two-voice music routine. */
static void hold_pitch(unsigned word, unsigned ticks)
{
    while (ticks-- && sweep.count < sizeof sweep.step / sizeof sweep.step[0])
        sweep.step[sweep.count++] = (uint16_t)word;
}

/* $00A8, $00C6, $05BA, interrupt $0003. Keep the integer recurrences
 * and byte wrap that give each transition its pitch and duration. */
static void start_sweep(uint8_t command)
{
    unsigned pitch;
    memset(&sweep, 0, sizeof sweep);
    switch (command) {
    case DK_AUDIO_COIN:
        pitch = 32;
        for (unsigned pass = 0; pass < 2; ++pass) {
            do {
                hold_pitch(pitch << 5, 1);
                pitch += pitch >> 2;
            } while (pitch < 256);
            pitch &= 255;
        }
        break;
    case DK_AUDIO_TUNE: /* hammer strike */
        for (pitch = 8; ; pitch += pitch >> 2) {
            hold_pitch(pitch << 6, 2);
            unsigned fifth = pitch + (pitch >> 1);
            if (fifth >= 256) break;
            hold_pitch(fifth << 6, 3);
            hold_pitch(pitch << 6, 2);
        }
        break;
    case DK_AUDIO_FALL:
        pitch = 240;
        for (;;) {
            unsigned change = (pitch >> 2) & 3;
            pitch -= change ? change : 1;
            if (pitch < 32) break;
            hold_pitch(pitch << 5, 1);
        }
        break;
    case DK_AUDIO_DEATH:
        pitch = 64;
        for (unsigned i = 0; i < 2; ++i) {
            pitch += pitch >> 2;
            hold_pitch(pitch << 6, 3);
            hold_pitch(0, 3);
            hold_pitch((pitch + (pitch >> 1)) << 6, 3);
            hold_pitch(0, 3);
        }
        for (;;) {
            pitch -= (pitch >> 4) + 1;
            if (pitch < 40) break;
            hold_pitch(pitch << 6, 3);
            hold_pitch(0, 3);
            hold_pitch((pitch + (pitch >> 1)) << 6, 3);
            hold_pitch(0, 3);
        }
        sweep.tail = 9;
        break;
    }
}

static int sweep_sample(void)
{
    if (sweep.tick <= 0) {
        if (sweep.next == sweep.count) {
            sweep.count = 0;
            if (sweep.tail) {
                music_phrase(sweep.tail);
                music_state.mode = MUSIC_SUSTAIN;
            }
            return 0;
        }
        ++sweep.next;
        sweep.tick += TICK_UNITS;
    }
    sweep.tick -= 100;
    if (sweep.clock <= 0) {
        uint16_t step = sweep.step[sweep.next - 1];
        sweep.phase += step;
        sweep.level = step ? ((int)music_data[0x6c0 + (sweep.phase >> 10)] - 48) * 112 : 0;
        sweep.clock += DAC_UNITS;
    }
    sweep.clock -= 100;
    return sweep.level;
}

static void audio_command(uint8_t command, uint8_t value)
{
    switch (command) {
    case DK_AUDIO_STEP: walk.pending = value; break;
    case DK_AUDIO_JUMP: mixer.jump = 1; break;
    case DK_AUDIO_IMPACT: mixer.stomp = 1; break;
    case DK_AUDIO_COIN: start_sweep(command); break;
    case DK_AUDIO_FALL:
        if (!sweep.count) start_sweep(command);
        break;
    case DK_AUDIO_REWARD:
        mixer.reward_left = value * AUDIO_FRAME;
        music_phrase(8);
        break;
    case DK_AUDIO_DEATH:
        audio_reset();
        start_sweep(command);
        break;
    case DK_AUDIO_TUNE:
        /* A board exit clears the music latch before issuing its tune.
         * Remove the old loop here so the tick cannot cancel the new cue. */
        if (!dk_game.music) mixer.song = 0;
        if (value == 13) {
            sampled_start(music_data[0x50d]);
        } else if (value == 6) {
            start_sweep(command);
        } else if (value == 15) {
            music_reset();
            sampled_reset();
            mixer.delay = 0;
            mixer.sample_cursor = music_data[0x50f];
        } else {
            music_select(value);
        }
        break;
    case DK_AUDIO_MUSIC:
        /* Practice can outlast the countdown indefinitely. Restore the
         * board loop at zero, including after a hammer restores the
         * saved warning. Leave the game's music latch untouched. */
        if (value == 3 && DK_INVINCIBLE && dk_game.timeout)
            value = dk_game.screen == 4 ? 11 : 8;
        /* The hammer writes the same music latch every frame. */
        if (mixer.song != value) {
            mixer.song = value;
            if (music_state.phrase != 8) music_select(value);
        }
        break;
    }
}

/* $0595. The laugh alternates compressed bursts with waits of four
 * timer ticks per unit. Its first byte is selected by the tune table. */
static int digital_sample(void)
{
    if (sweep.count) return sweep_sample();
    if (sampled_busy()) return sampled_sample();
    if (mixer.delay > 0) {
        mixer.delay -= 100;
        return 0;
    }
    if (mixer.sample_cursor) {
        uint8_t op = music_data[0x500 + mixer.sample_cursor++];
        if (!op) mixer.sample_cursor = 0;
        else if (op & 0x40) {
            sampled_start(op);
            return sampled_sample();
        } else {
            mixer.delay += (op & 0x3f) * 4 * TICK_UNITS - 100;
            return 0;
        }
    }
    if (!music_busy()) {
        if (mixer.reward_left) music_phrase(8);
        else if (mixer.song) music_select(mixer.song);
    }
    return music_sample();
}

/* Approximate the two voltage-controlled oscillators and their RC
 * envelopes. These effects run alongside the DAC, including music. */
static double pulse(double *phase, double hz)
{
    *phase += hz / AUDIO_RATE;
    if (*phase >= 1.0) *phase -= 1.0;
    return *phase < 0.5 ? 1.0 : -1.0;
}

static double analog_sample(void)
{
    double jump = 0, stomp = 0;
    if (mixer.jump) {
        double t = (double)mixer.jump / 16800;
        double gain = (1 - t) * (1 - t);
        jump = 5900 * gain * pulse(&mixer.jump_phase, 260 + 940 * t * (2 - t));
        if (++mixer.jump > 16800) mixer.jump = 0;
    }
    /* Clock the 24-bit noise register at 4 kHz. The stomp signal
     * toggles after four rising edges of the feedback output. */
    if (++mixer.divider == 12) {
        mixer.divider = 0;
        unsigned bit = ((mixer.noise >> 10) ^ (mixer.noise >> 23)) & 1;
        if (bit && (mixer.noise & 1)) ++mixer.counter;
        mixer.noise = ((mixer.noise << 1) | (bit ^ 1)) & 0xffffff;
    }
    if (mixer.stomp) {
        double t = (double)mixer.stomp / 15840;
        stomp = (mixer.counter & 4 ? 8200 : -8200) * (1 - t) * (1 - t);
        if (++mixer.stomp > 15840) mixer.stomp = 0;
    }
    mixer.jump_filter += 0.12 * (jump - mixer.jump_filter);
    mixer.stomp_filter += 0.035 * (stomp - mixer.stomp_filter);
    return walk_sample() + mixer.jump_filter + mixer.stomp_filter;
}

static void audio_render(int16_t out[AUDIO_FRAME])
{
    for (int i = 0; i < AUDIO_FRAME; ++i) {
        /* Second-order DAC low-pass at 1916 Hz, Q = 0.74, followed by
         * the analog mix and a DC blocker at the output. */
        double x = digital_sample();
        if (mixer.reward_left) --mixer.reward_left;
        double y = 0.01339685 * (x + 2 * mixer.x1 + mixer.x2)
                 + 1.65919448 * mixer.y1 - 0.71278187 * mixer.y2;
        mixer.x2 = mixer.x1;
        mixer.x1 = x;
        mixer.y2 = mixer.y1;
        mixer.y1 = y;
        double mix = y + analog_sample();
        mixer.bass += 0.003 * (mix - mixer.bass);
        mix -= mixer.bass;
        out[i] = (int16_t)(mix > 32767 ? 32767 : mix < -32768 ? -32768 : mix);
    }
    /* $00F5 drives the switch before movement can request a new step.
     * The next frame is the first one to hear the countdown at $6080. */
    if (walk.gate) --walk.gate;
    if (walk.pending) {
        walk.gate = walk.pending;
        walk.pending = 0;
    }
}

#endif
