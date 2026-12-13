/* Each effect owns a gate so events on the same tick can overlap.
 * A new value restarts just that gate. The PSG consumes a frame at a
 * time from the corresponding envelope in audio.inc. */
#include <stdint.h>
#include <cc8b.h>

CC8B_BSS uint8_t shot_ticks, hit_ticks, loss_ticks, step_ticks;
CC8B_BSS uint8_t fleet_note, flyby, fall_ticks, bonus_ticks;

static void sound_request(uint8_t event, uint8_t value);
#define INV_SOUND(event, value) sound_request(event, value)
#include "../space_invaders_arcade.c"

static void sound_request(uint8_t event, uint8_t value)
{
    if (event == INV_SHOT) shot_ticks = 12u;
    else if (event == INV_HIT) {
        if (value == 2u) {
            flyby = 0u;
            fall_ticks = 32u;
        } else if (value) hit_ticks = 6u;
        else loss_ticks = 30u;
    } else if (event == INV_STEP) {
        fleet_note = value & 3u;
        step_ticks = 4u;
    } else if (event == INV_SAUCER) flyby = value;
    else if (event == INV_BONUS) bonus_ticks = 24u;
}
