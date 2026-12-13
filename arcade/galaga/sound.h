/* Audio adapter shared by the two presentations. Two sound updates run
 * per game tick. The loader converts the verified note tables once. */
#include <stdint.h>

enum { AUDIO_BYTES = 4608, WAVEFORMS = 256, PHASE_STEPS = 512, PSG_DIVIDERS = 1024 };

#ifndef SOUND_TABLE
static uint8_t sound_data[AUDIO_BYTES];
#define SOUND_TABLE sound_data
#endif

static uint16_t sound_word(uint16_t offset)
{
    return (uint16_t)SOUND_TABLE[offset] | ((uint16_t)SOUND_TABLE[offset + 1u] << 8);
}

/* The chip has three voices. The sound CPU updates most effects first,
 * then the music, then the credit jingle. Keep separate note cursors
 * so a masked part stays in time until its voice is available again. */
enum { MUSIC_PARTS = 3, CREDIT_PARTS = 6, SOUND_PARTS = 9 };
static uint16_t audio_cursor[SOUND_PARTS];
static uint8_t audio_wave[SOUND_PARTS], audio_attack[SOUND_PARTS], audio_decay[SOUND_PARTS];
static uint8_t audio_age[SOUND_PARTS], audio_duration[SOUND_PARTS], audio_note[SOUND_PARTS];
static uint8_t audio_cue[SOUND_PARTS];
static uint8_t audio_pulse_on, audio_end, audio_repeat, audio_credits;
static uint8_t first_place_loops;  /* $9aac counts down once per 641 sound ticks. */

/* Published chip registers and the cue that last wrote each voice. */
static uint8_t audio_instrument[3], audio_pitch[3], audio_volume[3], audio_playing[3];
/* The main CPU sends fighter loss to a separate noise circuit at $0072.
 * Both adapters approximate it with a falling burst of white noise. */
static uint8_t audio_blast;
static uint8_t beam_age, beam_gain, lift_age, lift_wave;

static void sound_reset(void)
{
    uint8_t i;
    beam_age = beam_gain = lift_age = lift_wave = 0u;
    first_place_loops = 0u;
    audio_blast = audio_end = audio_repeat = audio_pulse_on = audio_credits = 0u;
    for (i = 0u; i < SOUND_PARTS; ++i) {
        audio_cursor[i] = 0u;
        audio_cue[i] = 0u;
    }
    for (i = 0u; i < 3u; ++i)
        audio_playing[i] = audio_volume[i] = audio_pitch[i] = 0u;
}

static void sound_part(uint8_t cue, uint8_t i)
{
    uint16_t track = sound_word(cue * 6u + i * 2u);
    if (!track) return;
    if (cue == 8u) i += CREDIT_PARTS;
    else if (cue == 11u || cue == 12u || cue == 13u || cue == 14u || cue == 20u) i += MUSIC_PARTS;
    audio_wave[i] = SOUND_TABLE[track];
    audio_attack[i] = SOUND_TABLE[track + 1u];
    audio_decay[i] = SOUND_TABLE[track + 2u];
    audio_cursor[i] = track + 3u;
    audio_duration[i] = 0u;
    audio_cue[i] = cue;
}

/* The game can write several requests before the next sound interrupt. */
static void sound_request(uint8_t cue, uint8_t value)
{
    uint8_t i;
    if (cue == 25u) {
        audio_blast = value ? 81u : 0u;
        return;
    }
    if (cue == 23u) {
        if (value) sound_reset();
        return;
    }
    if (!cue) {
        audio_pulse_on = value;
        if (!value && !audio_cue[0]) audio_cursor[0] = 0u;
        return;
    }
    /* $054d..055f. Leaving the editor changes the count to one.
     * Finish the tune already in progress before the closing chord. */
    if (cue == 12u) {
        first_place_loops = value;
        if (value) return;
        for (i = MUSIC_PARTS; i < CREDIT_PARTS; ++i)
            if (audio_cue[i] == 12u) audio_cursor[i] = 0u;
        return;
    }
    /* These requests stay high while the main CPU owns the effect. */
    if (cue == 5u || cue == 6u || cue == 9u || cue == 16u || cue == 17u) {
        if (value) audio_repeat = cue;
        else if (audio_repeat == cue) {
            audio_repeat = 0u;
            for (i = 0u; i < 3u; ++i)
                if (audio_cue[i] == cue) audio_cursor[i] = 0u;
        }
    }
    if (!value || cue > 24u) return;
    /* $00d6 and $054d. Newly inserted coins queue behind the current
     * credit sound instead of restarting it. */
    if (cue == 24u || cue == 8u) {
        audio_credits += value;
        return;
    }
    for (i = 0u; i < 3u; ++i) sound_part(cue, i);
}

/* The silent demonstration shares the gameplay logic. Keep credit
 * feedback audible even when the first coin interrupts the demo. */
#define EB_HW_AUDIO_COMMAND(cue, value) do { \
    if (galaga_front.mode != GALAGA_ATTRACT || (uint8_t)(cue) == GALAGA_SOUND_COIN) \
        sound_request((cue), (value)); \
} while (0)

/* Sound CPU $0581..$06aa. Note lengths already include the tempo
 * multiplier. Count from one, then apply the attack and release curves. */
static void sound_voice(uint8_t i, uint8_t voice)
{
    uint8_t level = 10u;
    uint16_t at = audio_cursor[i];
    if (!at) return;
    if (!audio_duration[i]) {
        audio_duration[i] = SOUND_TABLE[at];
        if (!audio_duration[i]) {
            if (audio_cue[i] == 5u || audio_cue[i] == 6u || audio_cue[i] == 9u ||
                audio_cue[i] == 13u || audio_cue[i] == 14u ||
                audio_cue[i] == 16u || audio_cue[i] == 17u || audio_cue[i] == 20u)
                audio_end = audio_cue[i];
            /* A terminator writes silence for this tick. Lower priority
             * parts can use the voice again on the next interrupt. */
            audio_cursor[i] = 0u;
            audio_cue[i] = 0u;
            audio_volume[voice] = audio_pitch[voice] = audio_playing[voice] = 0u;
            return;
        }
        audio_note[i] = SOUND_TABLE[at + 1u];
        audio_cursor[i] = at + 2u;
        audio_age[i] = 0u;
    }
    --audio_duration[i];
    ++audio_age[i];
    if (!audio_note[i]) level = 0u;
    else if (audio_attack[i] && audio_age[i] < 6u)
        level = audio_attack[i] == 1u ? audio_age[i] * 2u : 15u - audio_age[i];
    else if (audio_decay[i] && audio_age[i] >= audio_decay[i]) {
        uint8_t elapsed = audio_age[i] - audio_decay[i];
        level = elapsed >= 10u ? 0u : 10u - elapsed;
    }
    if (audio_cue[i] == 14u && voice) level = voice == 1u ? 9u : 6u;
    audio_volume[voice] = level;
    audio_instrument[voice] = audio_wave[i];
    audio_pitch[voice] = audio_note[i];
    audio_playing[voice] = audio_cue[i];
}

static void sound_tick(void)
{
    uint8_t i;
    if (audio_blast) --audio_blast;
    if (audio_end) {
        /* $051c. A chord ends when any part reaches its terminator.
         * The perfect-score fanfare then triggers the falling glissando. */
        for (i = 0u; i < CREDIT_PARTS; ++i) {
            if (audio_cue[i] == audio_end) audio_cursor[i] = 0u;
        }
        if (audio_end == 20u) sound_part(19u, 0u);
        if (audio_end == audio_repeat) sound_request(audio_repeat, 1u);
        audio_end = 0u;
    }
    if (audio_pulse_on && (!audio_cursor[0] ||
        (!audio_cue[0] && !SOUND_TABLE[audio_cursor[0]]))) sound_part(0u, 0u);

    /* Sound CPU $0320..033b and $054f. Cue 22 starts in the same
     * interrupt as the terminator of every other pass and the last pass.
     * It masks the next phrase without pausing that phrase's clock. */
    if (first_place_loops) {
        uint16_t at = audio_cursor[MUSIC_PARTS];
        if (!at || audio_cue[MUSIC_PARTS] != 12u) {
            for (i = 0u; i < 3u; ++i) sound_part(12u, i);
        } else if (!audio_duration[MUSIC_PARTS] && !SOUND_TABLE[at]) {
            --first_place_loops;
            if (!first_place_loops || (first_place_loops & 1u))
                for (i = 0u; i < 3u; ++i) sound_part(22u, i);
        }
    }
    if (audio_credits && !audio_cursor[CREDIT_PARTS]) {
        for (i = 0u; i < 3u; ++i) sound_part(8u, i);
    }
    for (i = 0u; i < 3u; ++i) {
        audio_volume[i] = audio_pitch[i] = audio_playing[i] = 0u;
        /* $02af..$030c. The badge and extra fighter are above the
         * challenge tunes, but below the opening chord. */
        if (audio_cue[i] == 22u || audio_cue[i] == 16u ||
            ((audio_cue[i] == 21u || audio_cue[i] == 10u) && audio_cue[MUSIC_PARTS + i] != 11u)) {
            sound_voice(MUSIC_PARTS + i, i);
            sound_voice(i, i);
        } else {
            sound_voice(i, i);
            sound_voice(MUSIC_PARTS + i, i);
        }
        if (audio_credits) sound_voice(CREDIT_PARTS + i, i);
    }
    /* $0216 and $024b. The opening beam sweeps the third gain
     * register, then the pull cycles the first waveform selector.
     * The board masks the instrument number to three bits. */
    if (audio_repeat == 5u) {
        if (++beam_age == 6u) {
            beam_age = 0u;
            beam_gain = beam_gain < 4u ? 12u : beam_gain - 1u;
        }
        if (!audio_credits) audio_volume[2] = beam_gain;
    }
    if (audio_repeat == 6u) {
        if (++lift_age == 28u) {
            lift_age = 0u;
            lift_wave = (lift_wave + 1u) & 7u;
        }
        if (audio_playing[0] == 6u) audio_instrument[0] = lift_wave;
    }
    if (audio_credits && !audio_cursor[CREDIT_PARTS]) --audio_credits;
}
