/* Build-time rendering only. Reuse the desktop sound circuit models,
 * note tables and sample decoder. No executable chip bytes are loaded. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../dkong_arcade.c"
enum { HZ = 60 };
#include "../preview/audio.h"

static int16_t recording[7 * AUDIO_RATE];

static unsigned loop_length(uint8_t command)
{
    /* The oscillator resets its note cursor at each loop, independently
     * of the video clock. Count DAC samples up to that first wrap. */
    uint16_t last;
    unsigned i;
    audio_reset();
    music_select(command);
    last = music_state.cursor;
    for (i = 0; i < 7 * AUDIO_RATE; ++i) {
        music_sample();
        if (music_state.cursor < last) return i;
        last = music_state.cursor;
    }
    return 0;
}

static unsigned render(uint8_t cue)
{
    unsigned n = 0, limit = 0;
    if (cue == 3 || cue == 4 || cue == 8 || cue == 9 || cue == 11) {
        limit = loop_length(cue);
        if (!limit) return 0;
    }
    audio_reset();
    if (cue >= 21) {
        /* The step oscillator runs continuously. Preserve the four
         * distinct attacks captured on a held-right walk. */
        for (int i = -8; i < 12 * (cue - 21); ++i) {
            walk.gate = i >= 0 && i % 12 < 3;
            audio_render(recording);
        }
        limit = 10 * AUDIO_FRAME;
    } else if (cue == 20) {
        audio_command(DK_AUDIO_IMPACT, 3);
        limit = 22 * AUDIO_FRAME;
    } else if (cue == 19) {
        audio_command(DK_AUDIO_JUMP, 3);
        limit = 23 * AUDIO_FRAME;
    } else if (cue == 18) audio_command(DK_AUDIO_DEATH, 3);
    else if (cue == 17) audio_command(DK_AUDIO_FALL, 3);
    else if (cue == 16) audio_command(DK_AUDIO_COIN, 3);
    else if (cue == 13) {
        /* The silent elevator voice clocks the prize oscillator. */
        audio_command(DK_AUDIO_MUSIC, 10);
        audio_command(DK_AUDIO_REWARD, 3);
        limit = 38 * AUDIO_FRAME;
    } else if (limit) audio_command(DK_AUDIO_MUSIC, cue);
    else audio_command(DK_AUDIO_TUNE, cue);
    do {
        if (n >= sizeof recording / sizeof *recording) return 0;
        if (cue >= 21) walk.gate = n < 3 * AUDIO_FRAME;
        audio_render(recording + n);
        n += AUDIO_FRAME;
        if (limit && n >= limit) return limit;
    } while (limit || mixer.sample_cursor || music_busy() || sweep.count);
    return n;
}

int main(void)
{
    if (fread(music_data, 1, 2048, stdin) != 2048 ||
        fread(sample_data, 1, 2048, stdin) != 2048) return 1;
    for (uint8_t cue = 1; cue <= 24; ++cue) {
        if (cue == 10) continue; /* Elevator backing is silent. */
        unsigned n = render(cue);
        if (!n || printf("%u %u\n", cue, n) < 0 ||
            fwrite(recording, sizeof *recording, n, stdout) != n) return 1;
    }
    return 0;
}
