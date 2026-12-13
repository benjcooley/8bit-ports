/* Native two-voice sequencer. The adapter supplies music_data[2048]
 * with the extracted note, pitch, command and waveform tables at their
 * original offsets. No processor state or instruction stream is needed. */
#ifndef DK_MUSIC_H
#define DK_MUSIC_H

#include <stdint.h>
#include <string.h>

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
    int level, running;
    double gain;
} music_state_t;

static music_state_t music_state;

/* $0074. A rivet command and the separate prize switch share one
 * voice. The song continues on the other oscillator. */
static struct {
    music_voice_t voice;
    uint16_t cursor;
    uint8_t duration, age, frames, paused, release;
    uint8_t pending, rivet;
    double gain;
} chime;

static void music_reset(void)
{
    music_state = (music_state_t){0};
    memset(&chime, 0, sizeof chime);
}

static int music_busy(void)
{
    /* On the elevators the silent oscillator still clocks rewards. */
    return music_state.phrase || music_state.command == 10 || chime.cursor || chime.frames;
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
static int music_slide(music_voice_t *voice)
{
    int high = voice->step >> 8;
    voice->step += voice->step >> 8;
    voice->step += voice->step >> 8;
    return (voice->step >> 8) - high; /* extra cycles for carries */
}

static int music_tick(void)
{
    int carries = 0;
    if (music_state.age == music_state.duration) {
        uint16_t p = music_state.cursor;
        uint8_t note;
        if (p >= 0x4ccu || !music_data[p]) {
            if (music_state.mode != MUSIC_SHORT) {
                music_reset();
                return 0;
            }
            p = music_start(music_state.phrase);
        }
        /* A duration below $80 applies until another one replaces it.
         * Bit 6 of a duet's first note introduces the harmony note. */
        if (p >= 0x4ccu) { music_reset(); return 0; }
        if (music_data[p] < 0x80u) music_state.duration = music_data[p++];
        if (p >= 0x4ccu || !music_state.duration) { music_reset(); return 0; }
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
        else if (music_state.age) carries = music_slide(&music_state.lead);
    } else if (music_state.mode == MUSIC_GATED && music_state.age < 3u) {
        carries += music_slide(&music_state.lead);
        carries += music_slide(&music_state.harmony);
    }
    ++music_state.age;
    return carries;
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
    switch (id) {
    case 1: case 2: case 5: case 7: case 12: case 14:
        command = music_data[0x500u + id];
        music_phrase(music_data[0x500u + command]);
        if (command & 0x20u) music_state.mode = MUSIC_SUSTAIN;
        break;
    case 3: case 4: case 8: case 9: case 10: case 11:
        /* A hammer or bonus change can retune the backing voice
         * while a prize is still sounding. */
        if (!chime.cursor && !chime.frames && !chime.pending) music_reset();
        music_state.mode = MUSIC_SHORT;
        music_state.phrase = music_data[0x500u + id];
        music_state.cursor = music_start(music_state.phrase);
        music_state.duration = music_state.age = 0;
        break;
    default:
        music_reset();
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
static int music_backing_tick(void)
{
    /* The elevator song has a zero phrase at $50A. The idle loop's
     * first poll includes 41 cycles of setup. */
    if (!music_state.phrase) return music_state.running ? 52 : 93;
    uint16_t position = music_state.cursor;
    int starting = !music_state.duration;
    int hold = 68;  /* command poll and pitch slide, in machine cycles */
    int carries = music_tick();
    if (!music_busy()) return 0;
    if (music_state.age == 1u) {
        uint8_t note = music_data[music_state.cursor - 1u];
        if (starting || music_state.cursor <= position) {
            /* Restarting the song opens the shared volume gate. */
            chime.release = 0;
            chime.gain = 1.0;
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
        hold += carries;
    }
    return hold;
}

/* $0086..00A6. Return the cycles to the next song poll at $0538.
 * Phrase 8 has one voice, a three-tick slide and a seven-tick gate.
 * A held pickup can repeat it, but another pulse cannot interrupt it. */
static int music_chime_tick(void)
{
    int poll = 14;
    if (chime.age == chime.duration) {
        if (chime.cursor && !music_data[chime.cursor]) {
            chime.cursor = 0;
            chime.voice.step = 0;
            chime.release = 0;
            chime.gain = 1.0;
            return 54; /* return to the regular song poll */
        }
        if (!chime.cursor) {
            if (!chime.frames) return 30;
            chime.cursor = music_start(8);
            chime.paused = chime.rivet;
            /* $058C takes a second poll after scanning for phrase 8. */
            poll = chime.rivet ? 1153 : 1115;
        } else {
            poll = 95 + (music_data[chime.cursor] < 0x80u ? 19 : 0);
        }
        if (music_data[chime.cursor] < 0x80u)
            chime.duration = music_data[chime.cursor++];
        music_pitch(&chime.voice, music_data[chime.cursor++]);
        chime.age = chime.release = 0;
        chime.gain = 1.0;
    } else if (chime.age < 3) poll = 26;
    else if (chime.age == 3) poll = 16;
    else if (chime.age == 7) {
        chime.release = 1;
        poll = 22;
    }
    if (chime.age < 3) poll += music_slide(&chime.voice);
    ++chime.age;
    return poll;
}

/* The timer counts down independently while notes are decoded. */
static void music_schedule(int hold)
{
    int starting = !music_state.running;
    music_state.running = 1;
    music_state.dac_clock += hold * 12;
    /* Reload starts 34 cycles before a regular write, 36 before a
     * mixed write. A timer increment during reload gets overwritten. */
    music_state.loop_cycles += 4096 - hold - (starting ? 0 : 34);
    int offset = chime.cursor ? 4 : 2;
    if (((unsigned)(-music_state.loop_cycles - offset) & 31u) >= 29u)
        music_state.loop_cycles += 32;
}

static void music_loop_block(void)
{
    int poll = music_chime_tick();
    int hold;
    if (chime.paused && chime.frames) {
        /* Command 13 holds the backing phase until the board song
         * returns to the latch. Its first note then starts anew. */
        music_state.lead.step = 0;
        hold = poll + 29 + (music_state.running ? 0 : 42);
    } else {
        if (chime.paused) {
            /* Returning to the silent latch bypasses one poll cycle. */
            if (!music_state.phrase) --poll;
            chime.paused = 0;
            music_state.cursor = music_start(music_state.phrase);
            music_state.age = music_state.duration = 0;
        }
        int restart = !music_state.duration;
        hold = music_backing_tick();
        /* The mixed oscillator loop starts two cycles later. A fresh
         * song enters at the phrase scan instead of the idle loop. */
        if (chime.cursor) hold += poll - (restart && music_state.phrase ? 70 : 28);
        else hold += poll - 30;
    }
    music_schedule(hold);
}

/* $014A..017F. The heart melody uses eight two-voice attacks.
 * Leave the final write on the DAC for the playlist handoff. */
static void music_heart_block(void)
{
    int age = music_state.age;
    int new_note = age == music_state.duration;
    uint8_t token = music_data[music_state.cursor];
    if (new_note && !token) {
        music_state.phrase = 0;
        return;
    }
    int hold = music_tick();
    if (!music_state.running) {
        /* Scanning to phrase 20 crosses the first timer wrap. */
        music_state.loop_cycles = 8192;
        hold += 8156;
    } else if (new_note) {
        hold += 196 + (token < 0x80u ? 21 : 0);
    } else if (age < 3) hold += 36;
    else if (age == 3) hold += 14;
    else if (age == 7) hold += 20;
    else hold += 12;
    music_schedule(hold);
}

/* Both paths write the DAC every 34 cycles. Only the work between
 * oscillator blocks and the choice of the second voice differ. */
static void music_next_block(void)
{
    if (music_state.mode == MUSIC_SHORT) music_loop_block();
    else music_heart_block();
}

static int music_timed_sample(void)
{
    if (!music_state.running) music_next_block();
    if (music_state.dac_clock <= 0) {
        music_state.level = music_voice(&music_state.lead);
        if (music_state.mode == MUSIC_SHORT) {
            /* $0240 uses the taller triangle at $02C0 for the chime.
             * On return its phase holds on the regular triangle table. */
            chime.voice.phase += chime.voice.step;
            unsigned wave = chime.cursor ? 0x2c0u : 0x6c0u;
            music_state.level += music_data[wave + (chime.voice.phase >> 10)];
        } else {
            music_state.level += music_voice(&music_state.harmony);
        }
        music_state.dac_clock += 34 * 12;
        /* The timer is tested two cycles after the DAC write. */
        if (music_state.loop_cycles <= 2) music_next_block();
        else music_state.loop_cycles -= 34;
    }
    music_state.dac_clock -= 100;
    if (chime.release) chime.gain *= 0.99979168836655;
    if (music_state.mode == MUSIC_GATED && music_state.age > 7u)
        music_state.gain *= 0.99979168836655;
    double gain = chime.cursor ? chime.gain : music_state.gain;
    return (int)(music_state.level * gain * (8000.0 / 96.0));
}

static int music_sample(void)
{
    if (!music_busy()) return 0;
    if (music_state.mode == MUSIC_SHORT || music_state.command == 7)
        return music_timed_sample();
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
