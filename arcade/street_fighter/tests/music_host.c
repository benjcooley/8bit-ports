/* Export observed writes and (dispatch, remembered byte) pairs. The
 * verifier derives expected values by executing the supplied Z80 chip. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>

static unsigned commands;

static void record_command(uint8_t reg, uint8_t value)
{
    putchar(reg);
    putchar(value);
    ++commands;
}

#define EB_HW_AUDIO_COMMAND(reg, value) record_command((reg), (value))
#include "../street_fighter_arcade.c"

/* Sample the low latch after each active screen interrupt. The real
 * timers run independently. These polls test only the handoff between
 * the two translated routines, including a held command and a repeat. */
static void cabinet_handoff(void)
{
    sf_cabinet_reset(0x3fu);
    assert(sf_cabinet_tick() && sf_sound_latch == 0x27u);
    assert(sf_music_poll((uint8_t)sf_sound_latch));
    assert(!sf_music_poll((uint8_t)sf_sound_latch));
    assert(sf_cabinet_tick() && sf_sound_latch == 0x3fu);
    assert(sf_music_poll((uint8_t)sf_sound_latch));
    assert(sf_cabinet_tick() && sf_sound_latch == 0x80u);
    assert(!sf_music_poll((uint8_t)sf_sound_latch) && sf_music_previous == 0x3fu);
    assert(sf_cabinet_tick() && sf_sound_latch == 0xffffu);
    assert(!sf_music_poll((uint8_t)sf_sound_latch) && sf_music_previous == 0xffu);
    sf_queue_sound(0x3fu);
    assert(sf_cabinet_tick() && sf_music_poll((uint8_t)sf_sound_latch));
}

int main(void)
{
    for (unsigned pass = 0; pass < 2; ++pass) {
        sf_music_previous = pass ? 0xa5u : 0u;
        commands = 0;
        sf_music_reset();
        assert(!sf_music_previous && commands == 46);
        cabinet_handoff();
    }
    for (unsigned previous = 0; previous < 256; ++previous) {
        for (unsigned latch = 0; latch < 256; ++latch) {
            sf_music_previous = (uint8_t)previous;
            putchar(sf_music_poll((uint8_t)latch));
            putchar(sf_music_previous);
        }
    }
    assert(commands == 46);
    return fflush(stdout) != 0;
}
