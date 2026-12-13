/* Exercise the packaged program from a dirty reset, including the
 * decompressor, game input, sound envelopes and 65C02 rendering time. */
#include "../../../shared/x16/replay.h"
#include <stddef.h>
#include "adapter.c"
#include "../tests/pilot.h"

static void check_state(void)
{
    /* Exclude tail padding that some host compilers add to the record. */
    assert(!memcmp(ram + at_invaders, &invaders, offsetof(invaders_t, saucer_step) + 1));
    COMPARE(alien_x);
    COMPARE(alien_y);
    COMPARE(alien_image);
    COMPARE(bomb_x);
    COMPARE(bomb_y);
    COMPARE(bomb_pose);
    for (unsigned i = 0; i < 88; ++i) {
        uint8_t *p = ram + at_shield + 2*i;
        assert(shield[i] == p[0] + 256u*p[1]);
    }
}

static unsigned seen;

static void check_audio(void)
{
    /* At a quarter of full scale the last half-step of the 32-tick
     * noise tail rounds to zero (511 / 256 < half the first gain). */
    unsigned active[] = {shot_ticks, shot_ticks, hit_ticks, loss_ticks,
                         step_ticks, flyby || fall_ticks, fall_ticks > 1, bonus_ticks};
    for (unsigned i = 0; i < 16; ++i) {
        int audible = i < 8 && active[i];
        uint8_t *channel = psg + i*4;
        assert(!!(channel[2] & 63u) == audible);
        if (audible) {
            assert(channel[0] || channel[1]);
            assert((channel[2] & 192u) == 192u);
            seen |= 1u << i;
        }
    }
    if (step_ticks) {
        static const unsigned hz[] = {98, 87, 82, 73};
        unsigned step = psg[16] + 256u*psg[17];
        assert(step == (unsigned)(hz[fleet_note]*131072.0*512/25000000 + .5));
    }
    if (shot_ticks) --shot_ticks;
    if (hit_ticks) --hit_ticks;
    if (loss_ticks) --loss_ticks;
    if (step_ticks) --step_ticks;
    if (fall_ticks) --fall_ticks;
    if (bonus_ticks) --bonus_ticks;
    COMPARE(shot_ticks);
    COMPARE(hit_ticks);
    COMPARE(loss_ticks);
    COMPARE(step_ticks);
    COMPARE(fleet_note);
    COMPARE(flyby);
    COMPARE(fall_ticks);
    COMPARE(bonus_ticks);
}

static void tap(uint8_t code)
{
    keys[0] = code;
    keys[1] = code | 128;
    assert(run_frame() < 134400);
}

static void sound_reset_fixture(void)
{
    shot_ticks = hit_ticks = loss_ticks = step_ticks = fleet_note = 0;
    sound_request(INV_HIT, 2);
    sound_request(INV_BONUS, 1);
    ram[at_fall_ticks] = fall_ticks;
    ram[at_bonus_ticks] = bonus_ticks;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    int steer = !strcmp(argv[2], "pilot");
    uint8_t assets[0x2000 - 0x1a93];
    assert(fread(assets, sizeof assets, 1, stdin) == 1);
    memcpy(invader_assets, assets + (0x1c00 - 0x1a93), sizeof invader_assets);
    load_prg(argv[1]);
    invaders_reset();
    COMPARE(invader_assets);
    check_state();
    check_audio();
    unsigned peak = 0, previous = 0, over = 0;
    for (tick = 0; tick < 4096; ++tick) {
        uint8_t action = tick == 0 ? INV_COIN : tick == 1 ? INV_START :
                         steer && invaders.mode == INV_PLAYING ? pilot() : 0;
        if (steer) {
            /* Use real key transitions, including combined movement and fire. */
            static const uint8_t codes[] = {79, 89, 61, 6, 2};
            unsigned n = 0;
            for (unsigned i = 0; i < 5; ++i) {
                if ((action ^ previous) & (1u << i)) {
                    assert(n < sizeof keys);
                    keys[n++] = codes[i] | (action & (1u << i) ? 0 : 128);
                }
            }
        } else {
            /* Exercise Select and Start on an otherwise idle SNES pad. */
            pad_first = tick == 0 ? 0xdf : tick == 1 ? 0xef : 0xff;
        }
        previous = action;
        invaders_frame(action);
        unsigned elapsed = run_frame();
        if (elapsed > peak) peak = elapsed;
        assert(ram[at_buttons] == action && ram[0] == 0);
        check_state();
        check_audio();
        if (invaders.mode == INV_OVER) ++over;
    }
    if (steer) {
        assert(invaders.wave == 2 && invaders.score == 1330);
        assert((seen & 0x17) == 0x17);
    } else {
        assert(over && !invaders.lives && invaders.mode == INV_ATTRACT && (seen & 8));
    }
    assert(peak < 134400 && !ram[at_overruns] && !ram[at_overruns + 1]);
    tap(26);  /* Pause, including all PSG voices. */
    assert(ram[at_paused] == 1);
    for (int i = 0; i < 16; ++i) assert(!psg[i*4 + 2]);
    check_state();
    tap(20);  /* Warm restart while paused. */
    assert(!ram[at_paused] && !ram[at_invaders+4] && !ram[at_invaders+7]);
    /* The two normal routes miss the saucer hit and bonus. Trigger
     * them together on an otherwise silent title and check every gate
     * down to the first frame of silence. */
    sound_reset_fixture();
    for (unsigned i = 0; i < 34; ++i) {
        assert(run_frame() < 134400);
        assert(update_count == 1);
        check_audio();
    }
    assert((seen & 0xe0) == 0xe0);
    tap(48);
    tap(43);
    assert(ram[at_invaders+7] == INV_PLAYING && ram[at_invaders+5] == 3);
    printf("%s: %u matching ticks, %u peak clocks, PSG channels $%02x\n",
           argv[2], tick, peak, seen);
}
