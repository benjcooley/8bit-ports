/* Exercise the compile-time <cc8b_hw.h> platform-independent hardware, sprite,
 * tile/color window, voice, and action bindings of impossible_mission_c64.c. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

volatile uint8_t eightbit_memory[65536UL];

static uint8_t hw_actions;
static uint8_t hw_samples;
static uint8_t hw_spr_count;
static uint8_t hw_spr_cleared;
static uint8_t hw_spr_x[8], hw_spr_y[8], hw_spr_img[8], hw_spr_pal[8];
static uint8_t hw_voice_count;
static uint8_t hw_voice_wave[3], hw_voice_vol[3];
static uint16_t hw_voice_step[3];

static uint8_t sample_actions(uint8_t player)
{
    assert(player == 0u);
    ++hw_samples;
    return hw_actions;
}

static void write_sprite(uint8_t slot, uint8_t x, uint8_t y, uint8_t image, uint8_t pal)
{
    assert(slot < 8u);
    hw_spr_x[slot] = x;
    hw_spr_y[slot] = y;
    hw_spr_img[slot] = image;
    hw_spr_pal[slot] = pal;
    ++hw_spr_count;
}

static void clear_sprites(void)
{
    hw_spr_cleared = 1u;
}

static void write_voice(uint8_t ch, uint8_t wave, uint16_t step, uint8_t vol)
{
    assert(ch < 3u);
    hw_voice_wave[ch] = wave;
    hw_voice_step[ch] = step;
    hw_voice_vol[ch] = vol;
    ++hw_voice_count;
}

#define EB_HW_ACTIONS sample_actions
#define EB_HW_SPRITE_WRITE write_sprite
#define EB_HW_SPRITES_CLEAR clear_sprites
#define EB_HW_VOICE_WRITE write_voice
#define EB_HW_TILE_BASE 0x4000u
#define EB_HW_COLOR_BASE 0xd800u
#include "../impossible_mission_c64.c"

int main(void)
{
    unsigned i;
    /* Guard memory outside the tile ($4000..$43E7) & color ($D800..$DBE7) windows. */
    for (i = 0u; i < 65536u; ++i) {
        eightbit_memory[i] = 0x5au;
    }

    im_input.raster = 0x37u;
    im_boot();

    /* Step with EB_ACTION_DOWN to start elevator motor & verify all HW channels. */
    hw_actions = EB_ACTION_DOWN;
    hw_samples = 0u;
    hw_spr_count = 0u;
    hw_voice_count = 0u;
    im_hw_frame(); /* odd frame */
    im_hw_frame(); /* even frame: runs elevator_step + stages screen/sprites/voices */
    assert(hw_samples == 2u);
    assert(hw_spr_count == 16u);
    assert(hw_voice_count == 6u);

    /* Verify active elevator motor voices were emitted (sawtooth + noise). */
    assert(im_state.elev_motor_on == 1u);
    assert(hw_voice_wave[0] == 0x21u && hw_voice_vol[0] == 15u);
    assert(hw_voice_wave[1] == 0x81u && hw_voice_vol[1] == 15u);

    /* Verify tile/color windows received exact im_screen/im_color & no escape writes. */
    for (i = 0u; i < 65536u; ++i) {
        uint8_t expected = 0x5au;
        if (i >= 0x4000u && i < 0x4000u + IM_SCREEN_BYTES) {
            expected = im_screen[i - 0x4000u];
        } else if (i >= 0xd800u && i < 0xd800u + IM_SCREEN_BYTES) {
            expected = im_color[i - 0xd800u];
        }
        assert(eightbit_memory[i] == expected);
    }

    /* Verify agent & elevator sprites were staged through EB_HW_SPRITE_WRITE. */
    assert(hw_spr_img[0] == 0x12u); /* elevator cab */
    assert(hw_spr_img[7] == 0x11u); /* cable hook */
    assert(hw_spr_img[6] == 0x36u); /* minimap cursor */
    assert(hw_spr_x[1] == im_sprites.x_lo[1]);
    assert(hw_spr_y[1] == im_sprites.y[1]);

    /* Verify EB_HW_SPRITES_CLEAR triggers when all sprites disabled. */
    im_sprites.enabled = 0u;
    hw_spr_cleared = 0u;
    im_hw_stage_sprites();
    assert(hw_spr_cleared == 1u);

    puts("Impossible Mission <cc8b_hw.h> adapter test passed (tiles, colors, sprites, voices, actions)");
    return 0;
}
