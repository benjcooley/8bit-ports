#ifndef DK_SAMPLED_H
#define DK_SAMPLED_H

#include <stdint.h>

/* Native delta decoder for the 2 KiB sample bank pointed to by sample_data.
 * The selectors are the music sequencer's operands, not cabinet commands.
 * Time is measured in thirds of a 400 kHz clock. One 48 kHz output sample
 * consumes exactly 25 such units, so no fractional pitch error accumulates. */
static struct {
    int32_t mean;
    int delay;
    uint16_t address;
    uint8_t mask, previous, step, level, repeats, active;
} sampled = { .level = 128u };

static void sampled_reset(void)
{
    sampled.active = 0u;
    sampled.delay = 0;
    sampled.mean = 128L * 256;
    sampled.level = 128u;
    sampled.mask = 1u;
    sampled.previous = sampled.step = sampled.repeats = 0u;
    sampled.address = 0u;
}

static uint8_t sampled_busy(void)
{
    return sampled.active;
}

static void sampled_start(uint8_t id)
{
    /* Reset once at the start of the playlist. Later sample cues in
     * that playlist inherit the previous final DAC level. */
    uint8_t level = sampled.level;
    sampled_reset();
    sampled.level = level;
    sampled.mean = (int32_t)level * 256;
    switch (id) {
    case 0xfau: sampled.address = 0x7ffu; break;
    case 0xfcu: sampled.address = 0x5ffu; break;
    case 0xfeu: sampled.address = 0x2ffu; sampled.repeats = 2u; break;
    default: return;
    }
    sampled.active = 1u;
    sampled.delay = 3 * (sampled.repeats ? 51 : 48);
}

/* The page selector changes after the fetch at offset 1, so offset
 * zero comes from the next lower page, followed by its offset 255. */
static uint8_t sampled_byte(uint16_t address)
{
    if (!(address & 255u)) address -= 256u;
    return sample_data[address];
}

/* $724..7BD. Read bytes backwards and bits low to high. Repeated signs
 * increase the delta, and each reversal takes one step down the table.
 * The DAC saturates at both rails. */
static void sampled_delta(void)
{
    static const uint8_t delta[5] = {2, 4, 6, 12, 20};
    uint8_t byte = sampled_byte(sampled.address);
    uint8_t up = (byte & sampled.mask) != 0u;
    int level = sampled.level;
    if (up == sampled.previous) {
        if (sampled.step < 4u) ++sampled.step;
    } else if (sampled.step) {
        --sampled.step;
    }
    sampled.previous = up;
    level += up ? delta[sampled.step] : -delta[sampled.step];
    sampled.level = (uint8_t)(level < 0 ? 0 : level > 255 ? 255 : level);

    /* A double zero ends a block after the first bit of the first zero.
     * Page zero stops before byte 1. $FE follows the first block with
     * two passes through page zero, retaining the DAC level across both. */
    if ((!byte && !sampled_byte((uint16_t)(sampled.address - 1u))) ||
        (sampled.mask == 128u && sampled.address == 2u)) {
        if (sampled.repeats) {
            --sampled.repeats;
            sampled.delay += 3 * (sampled.address == 2u ? 68 : 62);
            sampled.address = 0xffu;
            sampled.mask = 1u;
            sampled.previous = sampled.step = 0u;
        } else {
            sampled.delay += 3 * (sampled.address == 2u ? 26 : 16);
            sampled.address = 0u;
        }
        return;
    }
    sampled.delay += 3 * 34;
    if (sampled.mask == 128u) {
        sampled.mask = 1u;
        --sampled.address;
        if ((sampled.address & 255u) == 1u) sampled.delay += 3 * 10;
    } else {
        sampled.mask <<= 1;
        if (!byte) sampled.delay += 3 * 2;
    }
}

/* Hold each DAC level between writes. A one-pole DC blocker models AC
 * coupling for the host mixer. The brief gate pulses between blocks do
 * not apply a sustained volume fade to the sample. */
static int sampled_sample(void)
{
    int32_t signal;
    if (!sampled.active) return 0;
    if (sampled.delay <= 0) sampled_delta();
    sampled.delay -= 25;
    if (!sampled.address && sampled.delay <= 0) sampled.active = 0u;
    signal = (int32_t)sampled.level * 256 - sampled.mean;
    sampled.mean += signal / 256;
    signal /= 4;
    return signal < -7000 ? -7000 : signal > 7000 ? 7000 : signal;
}

#endif
