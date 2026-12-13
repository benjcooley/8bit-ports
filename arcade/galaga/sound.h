/* Audio adapter shared by the two presentations. Two sound updates run
 * per game tick. The loader converts the verified note tables once. */
#include <stdint.h>

enum { AUDIO_BYTES = 4352, WAVEFORMS = 256, PHASE_STEPS = 512, PSG_DIVIDERS = 1024 };

#ifndef SOUND_TABLE
static uint8_t sound_data[AUDIO_BYTES];
#define SOUND_TABLE sound_data
#endif

static uint16_t sound_word(uint16_t offset)
{
    return (uint16_t)SOUND_TABLE[offset] | ((uint16_t)SOUND_TABLE[offset + 1u] << 8);
}

/* Each cue has up to three parts. Voice one handles enemy contacts,
 * voice two plays fire and voice zero carries the formation sweep.
 * An offset of zero denotes an unused part. */
static uint16_t audio_cursor[3];
static uint8_t audio_instrument[3], audio_attack[3], audio_decay[3];
static uint8_t audio_age[3], audio_duration[3], audio_pitch[3];
static uint8_t audio_volume[3], audio_playing[3], audio_pulse_on;
static uint8_t audio_end, audio_repeat;
/* The main CPU sends fighter loss to a separate noise circuit at $0072.
 * Both adapters approximate it with a falling burst of white noise. */
static uint8_t audio_blast;

static void sound_reset(void)
{
    uint8_t i;
    audio_blast = audio_end = audio_repeat = audio_pulse_on = 0u;
    for (i = 0u; i < 3u; ++i) {
        audio_cursor[i] = 0u;
        audio_playing[i] = audio_volume[i] = audio_pitch[i] = audio_duration[i] = 0u;
    }
}

static void sound_part(uint8_t cue, uint8_t i)
{
    uint16_t track = sound_word(cue * 6u + i * 2u);
    if (!track) return;
    audio_instrument[i] = SOUND_TABLE[track];
    audio_attack[i] = SOUND_TABLE[track + 1u];
    audio_decay[i] = SOUND_TABLE[track + 2u];
    audio_cursor[i] = track + 3u;
    audio_duration[i] = 0u;
    audio_playing[i] = cue;
}

/* Honor each write, even if the same cue fired last frame. The opening
 * chord has priority over the badge blip while both need voice zero. */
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
        if (!value && !audio_playing[0]) audio_cursor[0] = 0u;
        return;
    }
    if (cue == 17u) audio_repeat = value;
    if (!value || cue > 24u) return;
    if (cue == 24u) cue = 8u;
    if (cue == 21u && audio_playing[0] == 11u) return;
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
static void sound_tick(void)
{
    uint8_t i;
    if (audio_blast) --audio_blast;
    if (audio_end) {
        /* $051c. A chord ends when any part reaches its terminator.
         * The perfect-score fanfare then triggers the falling glissando. */
        for (i = 0u; i < 3u; ++i) {
            if (audio_playing[i] == audio_end) audio_cursor[i] = 0u;
        }
        if (audio_end == 20u) sound_part(19u, 0u);
        if (audio_end == 17u && audio_repeat) sound_request(17u, 1u);
        audio_end = 0u;
    }
    for (i = 0u; i < 3u; ++i) {
        uint8_t level = 10u;
        uint16_t at = audio_cursor[i];
        if (i == 0u && audio_pulse_on &&
            (!at || (!audio_playing[0] && !SOUND_TABLE[at]))) {
            sound_part(0u, 0u);
            at = audio_cursor[0];
        }
        if (!at) {
            audio_volume[i] = audio_pitch[i] = audio_playing[i] = 0u;
            continue;
        }
        if (!audio_duration[i]) {
            audio_duration[i] = SOUND_TABLE[at];
            if (!audio_duration[i]) {
                if (audio_playing[i] == 13u || audio_playing[i] == 14u ||
                    audio_playing[i] == 17u || audio_playing[i] == 20u)
                    audio_end = audio_playing[i];
                audio_cursor[i] = 0u;
                audio_volume[i] = audio_pitch[i] = audio_playing[i] = 0u;
                continue;
            }
            audio_pitch[i] = SOUND_TABLE[at + 1u];
            audio_cursor[i] = at + 2u;
            audio_age[i] = 0u;
        }
        --audio_duration[i];
        ++audio_age[i];
        if (!audio_pitch[i]) level = 0u;
        else if (audio_attack[i] && audio_age[i] < 6u)
            level = audio_attack[i] == 1u ? audio_age[i] * 2u : 15u - audio_age[i];
        else if (audio_decay[i] && audio_age[i] >= audio_decay[i]) {
            uint8_t elapsed = audio_age[i] - audio_decay[i];
            level = elapsed >= 10u ? 0u : 10u - elapsed;
        }
        if (audio_playing[i] == 14u && i) level = i == 1u ? 9u : 6u;
        audio_volume[i] = level;
    }
}
