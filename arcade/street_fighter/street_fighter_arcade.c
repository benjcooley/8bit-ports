/* Street Fighter, SFE arcade board. Call sf_cabinet_tick once per board
 * interrupt with the cabinet inputs sampled. The adapter handles polarity,
 * device addresses and routing the two bytes of the sound latch.
 *
 * This first slice covers cabinet inputs, task wakeups and sound commands.
 * The 68000 program is only needed by the comparison tests.
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw_output.h>

enum {
    SF_PAD_COUNT = 4,
    SF_COIN_COUNT = 4,
    SF_TASK_COUNT = 16,
    SF_SOUND_SLOTS = 16,
    SF_PAD_THRESHOLD = 15,
    SF_PAD_TIMEOUT = 15,
    SF_COIN_TIMEOUT = 100,
    SF_TASK_WAITING = 8,
    SF_TASK_RESUME = 2
};

/* Store the four pressure readings in player order, first pad then second.
 * The two selector bytes are game state at $ff8728 and $ff8722. The frame
 * inhibit input is the high bit of the low status byte at $c0000c. */
typedef struct {
    uint8_t pressure[SF_PAD_COUNT];
    uint8_t selection, active_side;
    uint8_t coin_down;              /* four active-high switch bits */
    uint8_t inhibit;
} sf_cabinet_t;

typedef struct {
    uint8_t armed[SF_PAD_COUNT], measuring[SF_PAD_COUNT];
    uint8_t below_peak[SF_PAD_COUNT], age[SF_PAD_COUNT];
    uint8_t peak[SF_PAD_COUNT], strength[SF_PAD_COUNT];
} sf_pads_t;

typedef struct {
    uint8_t held[SF_COIN_COUNT], pulses[SF_COIN_COUNT];
    uint8_t coins[SF_COIN_COUNT], credits[SF_COIN_COUNT];
} sf_coins_t;

typedef struct {
    uint8_t state[SF_TASK_COUNT], delay[SF_TASK_COUNT];
} sf_tasks_t;

typedef struct {
    uint8_t interrupts, dispatch;
    uint8_t sound_read, sound_write;
} sf_clock_t;

CC8B_BSS sf_cabinet_t sf_cabinet;
CC8B_HOT sf_pads_t sf_pads;
CC8B_HOT sf_coins_t sf_coins;
CC8B_BSS sf_tasks_t sf_tasks;
CC8B_HOT sf_clock_t sf_clock;
CC8B_BSS uint16_t sf_sticks, sf_latched_sticks, sf_sound_latch, sf_ticks;
CC8B_BSS uint16_t sf_sound[SF_SOUND_SLOTS];

/* $3a7f0. The producer can lap the consumer. There is no count or
 * full-queue check. Empty slots contain $ffff, including after a read. */
void sf_queue_sound(uint16_t command)
{
    uint8_t slot = sf_clock.sound_write;
    sf_sound[slot] = command;
    sf_clock.sound_write = (slot + 1u) & 15u;
}

/* $3a030, $3a318 and $3a778. A pair of three-bit selectors sets the
 * coin ratios. Each ratio applies to both switches in the same column.
 * The adapter passes the low six DIP bits with the board's polarity. */
void sf_cabinet_reset(uint8_t switches)
{
    static const uint8_t coins[8]   = {1,1,1,1,1,2,3,4};
    static const uint8_t credits[8] = {1,2,3,4,6,1,1,1};
    uint8_t i;
    sf_clock.interrupts = sf_clock.dispatch = 0u;
    sf_clock.sound_read = sf_clock.sound_write = 0u;
    sf_ticks = sf_latched_sticks = 0u;
    sf_sound_latch = 0xffffu;
    for (i = 0u; i < SF_COIN_COUNT; ++i) {
        uint8_t ratio = switches;
        if (i & 1u) ratio >>= 3;
        ratio = (ratio ^ 7u) & 7u;
        /*@ prove(ratio < 8u); @*/
        sf_coins.coins[i] = coins[ratio];
        sf_coins.credits[i] = credits[ratio];
        sf_coins.held[i] = sf_coins.pulses[i] = 0u;
    }
    for (i = 0u; i < SF_PAD_COUNT; ++i) {
        sf_pads.armed[i] = sf_pads.measuring[i] = 0u;
        sf_pads.below_peak[i] = sf_pads.age[i] = 0u;
        sf_pads.peak[i] = sf_pads.strength[i] = 0u;
    }
    for (i = 0u; i < SF_TASK_COUNT; ++i) {
        sf_tasks.state[i] = sf_tasks.delay[i] = 0u;
    }
    for (i = 0u; i < SF_SOUND_SLOTS; ++i) sf_sound[i] = 0xffffu;
    sf_queue_sound(0x27u);
    sf_queue_sound(0x3fu);
    sf_queue_sound(0x80u);
}

/* $3a3c4..3a50e. Pressure must fall strictly below 15 to arm and rise
 * strictly above 15 to start a hit. Two consecutive samples below the
 * peak finish it on the following poll. Long presses leave the previous
 * strength intact. As on the board, age wraps after 255 samples. */
static void sf_sample_pad(uint8_t pad)
{
    uint8_t value = sf_cabinet.pressure[pad];
    if (!sf_pads.armed[pad]) {
        if (value < SF_PAD_THRESHOLD) sf_pads.armed[pad] = 0xffu;
        return;
    }
    if (!sf_pads.measuring[pad]) {
        if (value <= SF_PAD_THRESHOLD) return;
        sf_pads.measuring[pad] = 0xffu;
        ++sf_pads.age[pad];
        sf_pads.peak[pad] = value;
        return;
    }
    if (sf_pads.below_peak[pad] == 2u) {
        if (sf_pads.age[pad] < SF_PAD_TIMEOUT)
            sf_pads.strength[pad] = sf_pads.peak[pad];
        sf_pads.peak[pad] = sf_pads.age[pad] = sf_pads.below_peak[pad] = 0u;
        sf_pads.armed[pad] = sf_pads.measuring[pad] = 0u;
        return;
    }
    ++sf_pads.age[pad];
    if (value < sf_pads.peak[pad]) ++sf_pads.below_peak[pad];
    else {
        sf_pads.peak[pad] = value;
        sf_pads.below_peak[pad] = 0u;
    }
}

/* $3a080. The selected side determines which histories advance. Inputs
 * are already in player order, independent of the board's byte lanes. */
static void sf_sample_pads(void)
{
    uint8_t sides = sf_cabinet.selection;
    if (sides == 0x80u || sides == 0xc0u) {
        if (sf_cabinet.active_side == 1u) sides = 3u;
        else if (sf_cabinet.active_side == 2u) sides = 2u;
        else if (sf_cabinet.active_side == 4u) sides = 1u;
        else return;
    } else if (sides != 1u && sides != 2u) return;
    if (sides & 2u) {
        sf_sample_pad(0u);
        sf_sample_pad(1u);
    }
    if (sides & 1u) {
        sf_sample_pad(2u);
        sf_sample_pad(3u);
    }
}

/* $3a0f2 and $3a330. The switch counter saturates at 100. A release
 * counts only a nonempty pulse shorter than that limit. The original
 * word comparison includes the pending byte and always passes for a
 * reachable hold count from 1 to 99. */
static void sf_sample_coins(void)
{
    uint8_t i, down = sf_cabinet.coin_down;
    for (i = 0u; i < SF_COIN_COUNT; ++i) {
        uint8_t duration = sf_coins.held[i];
        if (down & 1u) {
            if (duration < SF_COIN_TIMEOUT) ++sf_coins.held[i];
        } else if (duration) {
            if (duration != SF_COIN_TIMEOUT) ++sf_coins.pulses[i];
            sf_coins.held[i] = 0u;
        }
        down >>= 1;
    }
}

/* $3a078..3a1cc. Run the cabinet part of an interrupt. The early exit
 * still samples pads and coin switches. On an active tick the adapter
 * publishes the sound latch even for an empty queue. */
uint8_t sf_cabinet_tick(void)
{
    uint8_t i, slot;
    ++sf_clock.interrupts;
    sf_sample_pads();
    sf_sample_coins();
    if (sf_cabinet.inhibit) return 0u;
    sf_latched_sticks = sf_sticks;
    slot = sf_clock.sound_read;
    sf_sound_latch = sf_sound[slot];
    if (sf_sound_latch != 0xffffu) {
        sf_sound[slot] = 0xffffu;
        sf_clock.sound_read = (slot + 1u) & 15u;
    }
    sf_clock.dispatch = 0x88u;
    ++sf_ticks;
    for (i = 0u; i < SF_TASK_COUNT; ++i) {
        if (sf_tasks.state[i] != SF_TASK_WAITING) continue;
        if (!--sf_tasks.delay[i]) sf_tasks.state[i] = SF_TASK_RESUME;
    }
    return 1u;
}

/* Music CPU $0070..010d. The adapter handles device readiness and
 * timing. The order of these FM commands matters on a warm reset. */
enum {
    SF_MUSIC_KEY = 0x08, SF_MUSIC_LEVEL = 0x60,
    SF_MUSIC_TIMER_A_HIGH = 0x10, SF_MUSIC_TIMER_A_LOW = 0x11,
    SF_MUSIC_TIMER_B = 0x12, SF_MUSIC_TIMER_CONTROL = 0x14
};
static CC8B_BSS uint8_t sf_music_previous; /* $c001, last accepted latch value */

void sf_music_reset(void)
{
    uint8_t voice = 8u;
    sf_music_previous = 0u;
    /* Silence all four operators of each voice before releasing any
     * key. The operators for a voice are eight registers apart. */
    do {
        --voice;
        EB_HW_AUDIO_COMMAND(SF_MUSIC_LEVEL + voice, 127u);
        EB_HW_AUDIO_COMMAND(SF_MUSIC_LEVEL + 8u + voice, 127u);
        EB_HW_AUDIO_COMMAND(SF_MUSIC_LEVEL + 16u + voice, 127u);
        EB_HW_AUDIO_COMMAND(SF_MUSIC_LEVEL + 24u + voice, 127u);
    } while (voice);
    voice = 8u;
    do {
        --voice;
        EB_HW_AUDIO_COMMAND(SF_MUSIC_KEY, voice);
    } while (voice);

    /* Stop both timers. Start and acknowledge A, then B. The board's
     * delay loop between the two starts belongs in a timed adapter. */
    EB_HW_AUDIO_COMMAND(SF_MUSIC_TIMER_CONTROL, 0u);
    EB_HW_AUDIO_COMMAND(SF_MUSIC_TIMER_A_HIGH, 0xd6u);
    EB_HW_AUDIO_COMMAND(SF_MUSIC_TIMER_A_LOW, 0u);
    EB_HW_AUDIO_COMMAND(SF_MUSIC_TIMER_CONTROL, 0x1fu);
    EB_HW_AUDIO_COMMAND(SF_MUSIC_TIMER_B, 0xf2u);
    EB_HW_AUDIO_COMMAND(SF_MUSIC_TIMER_CONTROL, 0x2fu);
}

/* Music CPU $019d..01b3. Poll the current low byte on timer B. Return
 * one only on the path into the cue table at $01b4. A held latch does
 * not retrigger. $ff rearms the last cue, while $80..fe leave it held. */
uint8_t sf_music_poll(uint8_t command)
{
    if (command == sf_music_previous) return 0u;
    if (command < 0x80u) {
        sf_music_previous = command;
        return 1u;
    }
    if (command == 0xffu) sf_music_previous = command;
    return 0u;
}
