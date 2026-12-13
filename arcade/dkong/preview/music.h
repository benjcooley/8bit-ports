/* Native two-voice sequencer. The adapter supplies music_data[2048]
 * with the extracted note, pitch, command and waveform tables at their
 * original offsets. No processor state or instruction stream is needed. */
#ifndef DK_MUSIC_H
#define DK_MUSIC_H

#include <stdint.h>

enum {
    MUSIC_SHORT,       /* looping notes with an eight-tick gate */
    MUSIC_GATED,       /* duet with an attack and analog release */
    MUSIC_SUSTAIN      /* duet with full-length notes */
};

typedef struct {
    uint16_t phase, step;
} music_voice_t;

typedef struct {
    music_voice_t lead, harmony;
    uint16_t cursor;
    uint8_t command, phrase, mode, duration, age;
    int tick_clock, dac_clock;  /* twelfths of a machine cycle */
    int loop_cycles;            /* time to overflow at the next DAC write */
    int level;
    double gain;
} music_state_t;

static music_state_t music_state;

static void music_reset(void)
{
    music_state = (music_state_t){0};
}

static int music_busy(void)
{
    return music_state.phrase != 0u;
}

/* Phrases are numbered by counting zero separators, including empty
 * entries. A zero byte at $300 precedes the first phrase. */
static uint16_t music_start(uint8_t phrase)
{
    uint16_t p = 0x300u;
    while (phrase && p < 0x4ccu) {
        if (!music_data[p++]) --phrase;
    }
    return p;
}

/* The note's low nibble indexes big-endian phase increments. The next
 * two bits select the octave. Each new note resets only the low phase
 * byte to four, the final value of the original octave counter. */
static void music_pitch(music_voice_t *voice, uint8_t note)
{
    uint16_t offset = 0x600u + 2u * (note & 15u);
    uint16_t step = (uint16_t)((music_data[offset] << 8) | music_data[offset + 1u]);
    voice->step = (uint16_t)(step >> (4u - ((note >> 4) & 3u)));
    voice->phase = (uint16_t)((voice->phase & 0xff00u) | 4u);
}

/* Add twice the high byte, carrying into the high byte after each
 * addition. The second addition uses the already adjusted high byte. */
static void music_slide(music_voice_t *voice)
{
    voice->step += voice->step >> 8;
    voice->step += voice->step >> 8;
}

static void music_tick(void)
{
    if (music_state.age == music_state.duration) {
        uint16_t p = music_state.cursor;
        uint8_t note;
        if (p >= 0x4ccu || !music_data[p]) {
            if (music_state.mode != MUSIC_SHORT) {
                music_reset();
                return;
            }
            p = music_start(music_state.phrase);
        }
        /* A duration below $80 applies until another one replaces it.
         * Bit 6 of a duet's first note introduces the harmony note. */
        if (p >= 0x4ccu) { music_reset(); return; }
        if (music_data[p] < 0x80u) music_state.duration = music_data[p++];
        if (p >= 0x4ccu || !music_state.duration) { music_reset(); return; }
        note = music_data[p++];
        music_pitch(&music_state.lead, note);
        if (music_state.mode != MUSIC_SHORT && (note & 0x40u) && p < 0x4ccu)
            music_pitch(&music_state.harmony, music_data[p++]);
        else
            music_state.harmony.step = 0u;
        music_state.cursor = p;
        music_state.age = 0u;
        music_state.gain = 1.0;
    }
    if (music_state.mode == MUSIC_SHORT) {
        if (music_state.age == 8u) music_state.lead.step = 0u;
        else if (music_state.age) music_slide(&music_state.lead);
    } else if (music_state.mode == MUSIC_GATED && music_state.age < 3u) {
        music_slide(&music_state.lead);
        music_slide(&music_state.harmony);
    }
    ++music_state.age;
}

static void music_phrase(uint8_t n)
{
    music_reset();
    if (!n) return;
    music_state.mode = MUSIC_GATED;
    music_state.phrase = n;
    music_state.cursor = music_start(n);
}

/* A direct phrase number loops. Playlist commands point into the
 * command page. On this set each supported list has one tonal phrase,
 * followed by a terminator or a separate sample cue (command 7). */
static void music_select(uint8_t id)
{
    uint8_t command;
    if (music_busy() && music_state.command == id && id) return;
    music_reset();
    switch (id) {
    case 1: case 2: case 5: case 7: case 12: case 14:
        command = music_data[0x500u + id];
        music_phrase(music_data[0x500u + command]);
        if (command & 0x20u) music_state.mode = MUSIC_SUSTAIN;
        break;
    case 3: case 4: case 8: case 9: case 11:
        music_phrase(music_data[0x500u + id]);
        music_state.mode = MUSIC_SHORT;
        break;
    default:
        return;
    }
    music_state.command = id;
}

/* The triangle has 64 samples spanning 0..96. In the looping tunes
 * a zero step holds the last voltage. The output filter removes its
 * steady component, but the next attack depends on that voltage. */
static int music_voice(music_voice_t *voice)
{
    if (!voice->step && music_state.mode != MUSIC_SHORT) return 0;
    voice->phase += voice->step;
    return (int)music_data[0x6c0u + (voice->phase >> 10)] - 48;
}

/* $0540, $0575, $067B. Count the time between oscillator blocks.
 * Even one extra DAC write changes the phase held during a rest. */
static void music_loop_block(void)
{
    uint16_t position = music_state.cursor;
    int previous_pitch_high = music_state.lead.step >> 8;
    int starting = !music_state.duration;
    int hold = 68;  /* command poll and pitch slide, in machine cycles */
    music_tick();
    if (!music_busy()) return;
    if (music_state.age == 1u) {
        uint8_t note = music_data[music_state.cursor - 1u];
        if (starting || music_state.cursor <= position) {
            /* Phrase scan takes 18 cycles per byte plus two per separator.
             * Entering from the previous loop adds 13 cycles. */
            hold = 255 + (music_state.cursor - 0x303) * 18
                 + (music_state.phrase - 1) * 2 + (starting ? 0 : 13);
        } else {
            hold = 178 + (music_data[position] < 0x80u ? 19 : 0);
        }
        hold -= 13 * ((note >> 4) & 3);
    } else if (music_state.age == 9u) {
        hold += 10;  /* freeze the phase and start the rest counter */
    } else {
        hold += (music_state.lead.step >> 8) - previous_pitch_high; /* slide carry */
    }
    music_state.dac_clock += hold * 12;
    /* The timer counts 128 steps of 32 cycles. Reload starts 34 cycles
     * before the next DAC write, two cycles earlier modulo 32. A timer
     * increment during the three-cycle reload gets overwritten. */
    music_state.loop_cycles += 4096 - hold - (starting ? 0 : 34);
    if (((unsigned)(-music_state.loop_cycles - 2) & 31u) >= 29u)
        music_state.loop_cycles += 32;
}

static int music_loop_sample(void)
{
    if (!music_state.duration) music_loop_block();
    if (music_state.dac_clock <= 0) {
        music_state.level = music_voice(&music_state.lead);
        music_state.dac_clock += 34 * 12;
        /* The timer is tested two cycles after the DAC write. */
        if (music_state.loop_cycles <= 2) music_loop_block();
        else music_state.loop_cycles -= 34;
    }
    music_state.dac_clock -= 100;
    return (int)(music_state.level * (8000.0 / 96.0));
}

static int music_sample(void)
{
    if (!music_busy()) return 0;
    if (music_state.mode == MUSIC_SHORT) return music_loop_sample();
    /* 6 MHz / 15 = 400 kHz. A timer tick takes 128 * 32 machine
     * cycles. The DAC loop takes 34. Twelve units per cycle gives
     * exactly 100 units per 48 kHz output sample, without drift. */
    if (music_state.tick_clock <= 0) {
        int hold = 0;
        /* At block boundaries the DAC holds while the sequencer works.
         * Approximate the extra cycles spent retuning two voices
         * during attack or sustaining a duet. */
        if (music_state.duration) {
            if (music_state.mode == MUSIC_GATED && music_state.age < 3u) hold = 38;
            else hold = 16;
        }
        music_tick();
        if (!music_busy()) return 0;
        music_state.dac_clock += hold * 12;
        music_state.tick_clock += 4096 * 12;
    }
    music_state.tick_clock -= 100;
    if (music_state.dac_clock <= 0) {
        music_state.level = music_voice(&music_state.lead)
                          + music_voice(&music_state.harmony);
        music_state.dac_clock += 34 * 12;
    }
    music_state.dac_clock -= 100;
    /* Q7 opens after seven ticks. R20/C32 give a 100 ms decay. */
    if (music_state.mode == MUSIC_GATED && music_state.age > 7u)
        music_state.gain *= 0.99979168836655; /* exp(-1 / 4800) */
    return (int)(music_state.level * music_state.gain * (8000.0 / 96.0));
}

#endif
