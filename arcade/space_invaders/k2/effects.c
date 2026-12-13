/* Render the desktop sound model into short mono effects at build time.
 * The game still chooses when to start, retrigger and stop each voice. */
#include <stdint.h>
#include <stdio.h>
#include "../space_invaders_arcade.c"
#include "../preview/sound.h"

static void render(uint8_t event, uint8_t value, unsigned length)
{
    int16_t pcm[RATE];
    audio_reset();
    speaker = 0;
    sound_event(event, value);
    samples(NULL, (uint8_t *)pcm, (int)(length * sizeof *pcm));
    fwrite(pcm, sizeof *pcm, length, stdout);
}

int main(void)
{
    render(INV_SHOT, 1, SHOT_TIME);
    render(INV_HIT, 1, HIT_TIME);
    render(INV_HIT, 0, BLAST_TIME);
    for (uint8_t i = 0; i < 4; ++i) render(INV_STEP, i, STEP_TIME);
    render(INV_SAUCER, 1, RATE);
    render(INV_HIT, 2, SAUCER_HIT_TIME);
    render(INV_BONUS, 1, BONUS_TIME);
    return ferror(stdout);
}
