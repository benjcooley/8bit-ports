/* Exercise the same event binding and SDL callback as the cabinet. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

static void cabinet_sound(uint8_t event, uint8_t value);
#define AST_SOUND(event, value) cabinet_sound((event), (value))
#include "../asteroids_arcade.c"
#include "../preview/sound.h"

enum { SAMPLES = 90 * CABINET_FRAME };
static int16_t reference[SAMPLES], output[SAMPLES];

static void samples(int16_t *dest, int count)
{
    cabinet_samples(NULL, (Uint8 *)dest, (int)(count * sizeof *dest));
}

static int peak(int start, int end)
{
    int high = 0;
    for (int i = start; i < end; ++i) {
        int value = abs(output[i]);
        if (value > high) high = value;
    }
    return high;
}

static int rising(int start, int length)
{
    int count = 0;
    for (int i = start + 1; i < start + length; ++i)
        if (output[i - 1] <= 0 && output[i] > 0) ++count;
    return count;
}

static void quiet(void)
{
    cabinet_sound_reset();
    samples(output, 256);
    assert(!peak(128, 256));
}

static void check_heartbeat(void)
{
    for (int pitch = 1; pitch <= 2; ++pitch) {
        quiet();
        cabinet_sound(AST_SOUND_BEAT, pitch);
        samples(output, SAMPLES);
        int strength = peak(0, CABINET_FRAME);
        assert(strength > 4000 && strength <= 6000);
        for (int tick = 1; tick < 4; ++tick)
            assert(peak(tick * CABINET_FRAME, (tick + 1) * CABINET_FRAME) == strength);
        assert(!peak(4 * CABINET_FRAME + 128, SAMPLES));

        /* Both notes have five full cycles. Measure the period and
         * residual DC between rising edges after the initial attack. */
        int period = pitch == 1 ? 588 : 549;  /* 48 kHz / 81.62 or 87.49 Hz */
        int previous = 0, cycles = 0;
        for (int i = 1; i < 4 * CABINET_FRAME; ++i) {
            if (output[i - 1] > 0 || output[i] <= 0) continue;
            if (previous) {
                assert(abs(i - previous - period) <= 1);
                int sum = 0, positive = 0;
                for (int j = previous; j < i; ++j) {
                    sum += output[j];
                    positive += output[j] > 0;
                }
                /* Allow for the slightly asymmetric filtered edges. */
                assert(abs(positive - (pitch == 1 ? 232 : 283)) <= 12);
                assert(abs(sum) < 30 * (i - previous));
                ++cycles;
            }
            previous = i;
        }
        assert(cycles == 4);

        /* A ship explosion can silence the gate partway through a note. */
        cabinet_sound(AST_SOUND_BEAT, pitch);
        samples(reference, CABINET_FRAME);
        assert(!memcmp(reference, output, CABINET_FRAME * sizeof *output));
        cabinet_sound(AST_SOUND_BEAT, 0);
        samples(output, CABINET_FRAME);
        assert(peak(0, 16) > 1000 && !peak(128, CABINET_FRAME));
    }
}

static void check_saucer(void)
{
    for (int size = 1; size <= 2; ++size) {
        quiet();
        cabinet_sound_reset();
        cabinet_sound(AST_SOUND_SAUCER, size);
        samples(output, CABINET_RATE);
        assert(peak(0, CABINET_RATE) > 2000 && peak(0, CABINET_RATE) <= 3000);

        /* Count complete carrier cycles in each quarter of the sweep
         * for one second. A linear ramp averages 1/4 or 3/4 of the
         * 920 Hz excursion, with one edge of uncertainty per window. */
        int quarters = size == 1 ? 33 : 23;
        int base = size == 1 ? 750 : 500;
        int start = 0;
        for (int n = 0; n < quarters; ++n) {
            int end = (n + 1) * CABINET_RATE / quarters;
            int mean = base + (n % 4 == 0 || n % 4 == 3 ? 230 : 690);
            int count = rising(start, end - start);
            assert(abs(count * quarters - mean) <= quarters);
            start = end;
        }

        /* Repeated latch writes leave both phases running, including
         * through an interval with the amplifier switched off. */
        cabinet_sound(AST_SOUND_SAUCER, 0);
        samples(reference, 256);  /* Drain the speaker before the replay. */
        cabinet_sound_reset();
        for (int frame = 0; frame < 60; ++frame) {
            int muted = frame >= 20 && frame < 30;
            cabinet_sound(AST_SOUND_SAUCER, muted ? 0 : size);
            samples(reference + frame * CABINET_FRAME, CABINET_FRAME);
        }
        assert(!memcmp(reference, output, 20 * CABINET_FRAME * sizeof *output));
        for (int i = 20 * CABINET_FRAME + 128; i < 30 * CABINET_FRAME; ++i)
            assert(reference[i] == 0);
        for (int i = 30 * CABINET_FRAME + 128; i < CABINET_RATE; ++i)
            assert(reference[i] == output[i]);
    }
}

static void effects(void)
{
    quiet();
    cabinet_sound(AST_SOUND_FIRE, 1);
    samples(output, SAMPLES);
    assert(rising(0, 3200) > 2 * rising(9600, 3200));
    assert(peak(0, 800) > 2000 && !peak(16 * CABINET_FRAME + 128, SAMPLES));
    quiet();
    cabinet_sound(AST_SOUND_ENEMY_FIRE, 1);
    samples(output, SAMPLES);
    assert(rising(0, 3200) > rising(9600, 3200));
    assert(peak(0, 800) > 2000 && !peak(16 * CABINET_FRAME + 128, SAMPLES));
    for (int size = 0; size <= 4; size = size ? size * 2 : 1) {
        quiet();
        cabinet_sound(AST_SOUND_EXPLODE, size);
        samples(output, SAMPLES);
        assert(peak(0, 800) > peak(60 * CABINET_FRAME, 63 * CABINET_FRAME));
        assert(!peak(63 * CABINET_FRAME + 128, SAMPLES));
    }
    quiet();
    cabinet_sound(AST_SOUND_EXTRA, 1);
    samples(output, SAMPLES);
    for (int frame = 0; frame < 90; ++frame) {
        int level = peak(frame * CABINET_FRAME + 128, (frame + 1) * CABINET_FRAME);
        if (frame < 88 && !(frame & 4)) assert(level > 500);
        else assert(level == 0);
    }
    quiet();
    cabinet_sound(AST_SOUND_THRUST, 1);
    samples(output, SAMPLES);
    assert(peak(0, 800) > 200 && peak(SAMPLES - 800, SAMPLES) > 200);
    cabinet_sound(AST_SOUND_THRUST, 0);
    samples(output, 800);
    assert(!peak(400, 800));
}

static void chord(void)
{
    quiet();
    cabinet_sound(AST_SOUND_THRUST, 1);
    cabinet_sound(AST_SOUND_FIRE, 1);
    cabinet_sound(AST_SOUND_ENEMY_FIRE, 1);
    cabinet_sound(AST_SOUND_EXPLODE, 4);
    cabinet_sound(AST_SOUND_BEAT, 1);
    cabinet_sound(AST_SOUND_EXTRA, 1);
    cabinet_sound(AST_SOUND_SAUCER, 2);
}

static void delivery(void)
{
    /* No video ticks during 1.5 seconds of sound. Buffer boundaries
     * must not affect pitch, noise, note gates or the filter tail. */
    chord();
    samples(reference, SAMPLES);
    chord();
    for (int pos = 0; pos < SAMPLES;) {
        int count = 1 + (pos * 73) % 1024;
        if (count > SAMPLES - pos) count = SAMPLES - pos;
        samples(output + pos, count);
        pos += count;
    }
    assert(!memcmp(reference, output, sizeof output));
    assert(peak(0, SAMPLES) < 32000);
    chord();
    samples(output, 512);
    int remaining = cabinet_audio.shot;
    cabinet_sound_pause(1);
    samples(output, 1024);
    assert(cabinet_audio.shot == remaining && !peak(128, 1024));
    cabinet_sound_pause(0);
    samples(output, 1024);
    assert(cabinet_audio.shot == remaining - 1024 && peak(0, 1024));
    quiet();
}

static void controls(void)
{
    quiet();
    asteroid_reset();
    asteroid_frame(AST_COIN);
    for (int i = 1; i <= 31; ++i) asteroid_frame(AST_START);
    assert(asteroid.ready == 128 && !kind[SHIP]);
    for (int i = 0; i < 128; ++i) asteroid_frame(0);
    assert(kind[SHIP] && !asteroid.ready);
    int beat = 0, thrust = 0, shot = 0;
    for (int frame = 0; frame < 90; ++frame) {
        asteroid_frame(frame < 20 ? AST_THRUST | (frame == 8 ? AST_FIRE : 0) : 0);
        beat |= cabinet_audio.beat;
        thrust |= cabinet_audio.thrust;
        shot |= cabinet_audio.shot;
        samples(output, CABINET_FRAME);
    }
    assert(beat && thrust && shot && !cabinet_audio.thrust);
    asteroid.score = 0x0990;
    kind[0] = 1;
    break_rock(0);
    assert(cabinet_audio.bonus && cabinet_audio.blast);
}

/* Never use a real output device. Check that the device thread keeps
 * consuming a shot even while the main thread does no work. */
static void dummy_device(void)
{
    assert(!SDL_setenv("SDL_AUDIODRIVER", "dummy", 1));
    assert(cabinet_sound_open());
    assert(!strcmp(SDL_GetCurrentAudioDriver(), "dummy"));
    cabinet_sound(AST_SOUND_FIRE, 1);
    Uint32 start = SDL_GetTicks();
    for (;;) {
        SDL_LockAudioDevice(cabinet_device);
        int done = !cabinet_audio.shot;
        SDL_UnlockAudioDevice(cabinet_device);
        if (done) break;
        assert(SDL_GetTicks() - start < 3000);
        SDL_Delay(10);
    }
    cabinet_sound_close();
    SDL_Quit();
}

int main(void)
{
    for (int i = 0x800; i < 0xc00; ++i) {
        int lo = getchar(), hi = getchar();
        assert(hi != EOF);
        dvg_words[i] = (uint16_t)(lo | (hi << 8));
    }
    check_heartbeat();
    check_saucer();
    effects();
    delivery();
    controls();
    dummy_device();
    puts("Seven sound events, both saucer sweeps, gate timing, callback boundaries, pause, reset and SDL dummy playback passed");
    return 0;
}
