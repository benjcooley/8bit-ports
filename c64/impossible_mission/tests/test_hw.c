/* Exercise the compile-time <cc8b_hw.h> platform-independent hardware, sprite,
 * dirty tile/color staging, latched overlap, speech, voice/gate, and action bindings
 * of impossible_mission_c64.c. Build with -fsanitize=address,undefined as well. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static uint8_t hw_frame_enabled;
#define EB_HW_DISPLAY_VBLANK(enabled) (hw_frame_enabled = (enabled))
#include <cc8b_hw.h>

enum { HW_PITCH = EB_HW_TILE_STRIDE(40u), HW_CELLS = 25u * HW_PITCH };

static uint8_t hw_actions;
static uint8_t hw_samples;
static uint8_t hw_overlap_val;
static uint8_t hw_overlap_reads;
static uint16_t hw_tile_writes;
static uint16_t hw_color_writes;
static uint8_t hw_tiles[HW_CELLS];
static uint8_t hw_colors[HW_CELLS];
static uint8_t hw_spr_count;
static uint8_t hw_spr_flags_count;
static uint8_t hw_spr_cleared;
static uint16_t hw_spr_x[8];
static uint8_t hw_spr_y[8], hw_spr_img[8], hw_spr_pal[8], hw_spr_flags[8];
static uint8_t hw_voice_count;
static uint8_t hw_voice_wave[3], hw_voice_vol[3];
static uint16_t hw_voice_step[3];
static uint16_t hw_voice_pw[3];
static uint8_t hw_voice_ad[3], hw_voice_sr[3];
static uint8_t hw_gate_log_len;
static uint8_t hw_gate_log_ch[16];
static uint8_t hw_gate_log_on[16];
static uint8_t hw_speech_log[8]; /* 0xff = stop, 0..7 = ESS phrase */
static uint8_t hw_speech_count;
static uint8_t hw_commit_count;
static uint8_t hw_committed_gates;
static uint8_t hw_committed_voices;

static uint8_t sample_actions(uint8_t player)
{
    assert(player == 0u);
    ++hw_samples;
    return hw_actions;
}

static uint8_t sample_overlap(uint8_t group)
{
    assert(group == 0u);
    ++hw_overlap_reads;
    return hw_overlap_val;
}

static void write_tile(uint16_t cell, uint8_t code)
{
    assert(cell < HW_CELLS && cell % HW_PITCH < 40u);
    hw_tiles[cell] = code;
    ++hw_tile_writes;
}

static void write_color(uint16_t cell, uint8_t col)
{
    assert(cell < HW_CELLS && cell % HW_PITCH < 40u);
    hw_colors[cell] = col;
    ++hw_color_writes;
}

static void write_sprite(uint8_t slot, uint16_t x, uint8_t y, uint8_t image, uint8_t pal)
{
    assert(slot < 8u);
    assert(pal < 16u); /* Palette alone: never packs X MSB or attribute flags. */
    hw_spr_x[slot] = x;
    hw_spr_y[slot] = y;
    hw_spr_img[slot] = image;
    hw_spr_pal[slot] = pal;
    ++hw_spr_count;
}

static void write_sprite_flags(uint8_t slot, uint8_t flags)
{
    assert(slot < 8u);
    hw_spr_flags[slot] = flags;
    ++hw_spr_flags_count;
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

static void write_voice_pulse(uint8_t ch, uint16_t width)
{
    assert(ch < 3u);
    hw_voice_pw[ch] = width;
}

static void write_voice_env(uint8_t ch, uint8_t a, uint8_t d, uint8_t s, uint8_t r)
{
    assert(ch < 3u);
    hw_voice_ad[ch] = (uint8_t)(((a & 0x0fu) << 4) | (d & 0x0fu));
    hw_voice_sr[ch] = (uint8_t)(((s & 0x0fu) << 4) | (r & 0x0fu));
}

static void write_voice_gate(uint8_t ch, uint8_t on)
{
    assert(ch < 3u && (on == 0u || on == 1u));
    if (hw_gate_log_len < 16u) {
        hw_gate_log_ch[hw_gate_log_len] = ch;
        hw_gate_log_on[hw_gate_log_len] = on;
        ++hw_gate_log_len;
    }
}

static void play_speech(uint8_t lane, uint8_t cue, uint8_t flags);
static void stop_speech(uint8_t lane);
static void commit_audio(void)
{
    ++hw_commit_count;
    hw_committed_gates = hw_gate_log_len;
    hw_committed_voices = hw_voice_count;
}

#define EB_HW_ACTIONS sample_actions
#define EB_HW_SPRITE_OVERLAP sample_overlap
#define EB_HW_TILE_WRITE write_tile
#define EB_HW_COLOR_WRITE write_color
#define EB_HW_SPRITE_WRITE write_sprite
#define EB_HW_SPRITE_FLAGS write_sprite_flags
#define EB_HW_SPRITES_CLEAR clear_sprites
#define EB_HW_VOICE_WRITE write_voice
#define EB_HW_VOICE_PULSE write_voice_pulse
#define EB_HW_VOICE_ENVELOPE write_voice_env
#define EB_HW_VOICE_GATE write_voice_gate
#define EB_HW_AUDIO_PLAY play_speech
#define EB_HW_AUDIO_STOP stop_speech
#define EB_HW_AUDIO_COMMIT commit_audio
#include "../impossible_mission_c64.c"

static void play_speech(uint8_t lane, uint8_t cue, uint8_t flags)
{
    assert(lane == IM_SPEECH_LANE && flags == EB_AUDIO_ONCE);
    assert(cue < 8u && hw_speech_count < sizeof(hw_speech_log));
    hw_speech_log[hw_speech_count++] = cue;
}

static void stop_speech(uint8_t lane)
{
    assert(lane == IM_SPEECH_LANE && hw_speech_count < sizeof(hw_speech_log));
    hw_speech_log[hw_speech_count++] = 0xffu;
}

/* Motor takes priority over in-room robot hum/turn, and plasma over footsteps.
 * Changing shape on a sounding voice must not retrigger its gate. */
static void check_voice_changes(void)
{
    uint8_t ch;
    hw_voice_count = hw_gate_log_len = hw_commit_count = 0u;
    im_state.lfsr_a = 0x83u;
    im_state.lfsr_b = 0x42u;
    im_state.frame = 0x60u;
    im_state.in_room = 1u;
    im_state.jump_state = 0xffu;
    im_state.robot_list_end = 0x00u;
    im_state.terminal_req = 0u;
    im_state.elev_dir = 0x80u;
    im_state.elev_pitch_a = 0x18u;
    im_state.elev_pitch_b = 0x37u;
    im_state.elev_motor_on = im_state.robot_plasma = 1u;
    im_state.footstep_sfx = im_state.robot_turn_sfx = 1u;
    im_hw_stage_audio();
    assert(hw_voice_wave[0] == EB_WAVE_SAW && hw_voice_step[0] == 0x3880u);
    assert(hw_voice_wave[1] == EB_WAVE_NOISE && hw_voice_step[1] == 0x1780u);
    assert(hw_voice_wave[2] == EB_WAVE_PULSE && hw_voice_step[2] == 0x0404u);
    assert(hw_voice_pw[2] == 0x0600u && hw_voice_sr[2] == 0xc0u);
    assert(hw_voice_vol[2] == 15u && hw_committed_gates == 3u);
    for (ch = 0u; ch < 3u; ++ch)
        assert(hw_gate_log_ch[ch] == ch && hw_gate_log_on[ch] == 1u);

    /* Switching from elevator motor + plasma to in-room robot hum/turn + footsteps
     * keeps all 3 gates open without retriggering. */
    im_state.elev_motor_on = im_state.robot_plasma = 0u;
    im_hw_stage_audio();
    assert(hw_voice_wave[0] == EB_WAVE_PULSE && hw_voice_step[0] == 0x2100u && hw_voice_pw[0] == 0x0800u);
    assert(hw_voice_wave[1] == EB_WAVE_TRIANGLE && hw_voice_step[1] == 0x2600u);
    assert(hw_voice_wave[2] == EB_WAVE_NOISE && hw_voice_step[2] == 0x861eu);
    assert(hw_voice_ad[2] == 0x05u && hw_voice_sr[2] == 0x39u && hw_voice_vol[2] == 10u);
    assert(hw_committed_gates == 3u);

    /* Silence robot turn only -> gate 1 closes, voices 0 & 2 stay gated on. */
    im_state.robot_turn_sfx = 0u;
    im_state.elev_dir = 0x01u;
    im_hw_stage_audio();
    assert(hw_voice_wave[1] == EB_WAVE_NONE && hw_voice_step[1] == 0u);
    assert(hw_voice_wave[2] == EB_WAVE_NOISE && hw_voice_step[2] == 0xc8f3u);
    assert(hw_committed_gates == 4u && hw_gate_log_ch[3] == 1u && hw_gate_log_on[3] == 0u);

    /* Silence room hum + footsteps -> gates 0 & 2 close. */
    im_state.in_room = 0u;
    im_state.footstep_sfx = 0u;
    im_hw_stage_audio();
    assert(hw_commit_count == 4u && hw_committed_voices == 12u && hw_committed_gates == 6u);
    assert(hw_gate_log_ch[4] == 0u && hw_gate_log_on[4] == 0u);
    assert(hw_gate_log_ch[5] == 2u && hw_gate_log_on[5] == 0u);
    for (ch = 0u; ch < 3u; ++ch)
        assert(hw_voice_wave[ch] == EB_WAVE_NONE && hw_voice_step[ch] == 0u && hw_voice_vol[ch] == 0u);

    /* Restart between frames while all three voices are active. */
    im_state.elev_motor_on = im_state.footstep_sfx = 1u;
    im_hw_stage_audio();
    assert(hw_gate_log_len == 9u);
    im_boot();
    assert(hw_gate_log_len == 12u);
    for (ch = 0u; ch < 3u; ++ch)
        assert(hw_gate_log_ch[9u + ch] == ch && hw_gate_log_on[9u + ch] == 0u);
    im_hw_stage_audio();
    assert(hw_committed_gates == 12u);
}

/* A test terminal spans cells 254..257, across the low-byte carry. The
 * search probe uses the packed row width even on a padded output map. */
static void check_furniture_offsets(void)
{
    static const uint8_t terminal[] = { 254u, 0u, 1u, 1u, 0xffu, 0u, 0xffu };
    uint16_t i;
    for (i = 0u; i < sizeof(terminal); ++i) im_room_furn[i] = terminal[i];
    im_state.room_furn_len = 6u;
    im_state.search_idx = 0xffu;
    im_state.agent_pose = 14u;
    im_state.elev_dir = 0x80u;
    /* In the standing pose the probe is 11 pixels right and 25 down. */
    im_sprites.y[1] = 50u + 6u * 8u - 25u;
    for (i = 253u; i <= 258u; ++i) {
        uint8_t expected = (uint8_t)(i >= 254u && i <= 257u);
        im_screen[i] = 0u;
        im_state.terminal_req = 0u;
        im_spr_set_x(1u, (uint16_t)(24u + (i % IM_SCREEN_COLS) * 8u - 11u));
        assert(im_search_step(IM_JOY_UP) == expected);
        assert(im_state.terminal_req == expected);
    }
}

int main(void)
{
    uint16_t i;
    uint8_t y;

    /* 1. Verify im_tile_solid bounds across row 25 (Y = 250..255) & edge X. */
    im_input.raster = 0x37u;
    im_boot();
    assert(hw_frame_enabled == 1u);
    assert(hw_speech_count == 1u && hw_speech_log[0] == 0xffu);
    for (y = 248u; ; ++y) {
        for (i = 0u; i <= 360u; i = (uint16_t)(i + 8u)) {
            uint8_t tile = 0xeeu;
            uint16_t off = 0xeeeu;
            uint8_t s = im_tile_solid(i, y, &tile, &off);
            if (y >= 250u) {
                assert(s == 0u);
            }
        }
        if (y == 255u) break;
    }

    /* 2. First staged frame flushes all 1000 tiles + 1000 colors; subsequent
     * unchanged frame skips all 2000 writes (dirty-cell staging). */
    hw_actions = 0u;
    hw_overlap_val = 0u;
    hw_samples = 0u;
    hw_overlap_reads = 0u;
    hw_tile_writes = 0u;
    hw_color_writes = 0u;
    hw_spr_count = 0u;
    hw_spr_flags_count = 0u;
    hw_voice_count = 0u;
    hw_gate_log_len = 0u;

    for (i = 0u; i < HW_CELLS; ++i) {
        hw_tiles[i] = 0xadu;
        hw_colors[i] = 0xbcu;
    }
    im_hw_frame(); /* odd frame: full initial sync */
    assert(hw_samples == 1u && hw_overlap_reads == 1u);
    assert(hw_tile_writes == IM_SCREEN_BYTES);
    assert(hw_color_writes == IM_SCREEN_BYTES);
    for (i = 0u; i < HW_CELLS; ++i) {
        uint16_t column = i % HW_PITCH;
        if (column < IM_SCREEN_COLS) {
            uint16_t packed = (uint16_t)((i / HW_PITCH) * IM_SCREEN_COLS + column);
            assert(hw_tiles[i] == im_screen[packed]);
            assert(hw_colors[i] == im_color[packed]);
        } else {
            assert(hw_tiles[i] == 0xadu && hw_colors[i] == 0xbcu);
        }
    }

    hw_tile_writes = 0u;
    hw_color_writes = 0u;
    im_hw_frame(); /* even idle frame: 0 tile/color writes */
    assert(hw_tile_writes == 0u && hw_color_writes == 0u);

    /* Mutate 1 tile and 1 color -> exactly 1 tile write and 1 color write. */
    im_screen[42] ^= 0x01u;
    im_color[84] ^= 0x01u;
    im_hw_stage_screen();
    assert(hw_tile_writes == 1u && hw_color_writes == 1u);
    assert(hw_tiles[HW_PITCH + 2u] == im_screen[42]);
    assert(hw_colors[2u * HW_PITCH + 4u] == im_color[84]);

    /* 3. Press DOWN to start elevator motor: verify voice & gate-on transitions. */
    hw_actions = EB_ACTION_DOWN;
    hw_gate_log_len = 0u;
    im_hw_frame(); /* odd */
    im_hw_frame(); /* even: starts elevator motor */
    assert(im_state.elev_motor_on == 1u);
    assert(hw_voice_wave[0] == EB_WAVE_SAW && hw_voice_vol[0] == 15u);
    assert(hw_voice_wave[1] == EB_WAVE_NOISE && hw_voice_vol[1] == 15u);
    assert(hw_gate_log_len == 2u);
    assert(hw_gate_log_ch[0] == 0u && hw_gate_log_on[0] == 1u);
    assert(hw_gate_log_ch[1] == 1u && hw_gate_log_on[1] == 1u);
    assert(hw_commit_count == 4u && hw_committed_voices == 12u);
    assert(hw_committed_gates == 2u);

    /* 4. Exercise full 9-bit sprite X (255 and 256), clean palette, independent
     * double-X / double-Y / flip-X / multicolor flags, and hidden slots. */
    im_sprites.enabled = 0x3fu;    /* slots 0..5 visible; slots 6..7 hidden */
    im_sprites.flip_x = 0x04u;     /* slot 2 flipped horizontally */
    im_sprites.expand_x = 0x09u;   /* slots 0 and 3 double X */
    im_sprites.expand_y = 0x0au;   /* slots 1 and 3 double Y */
    im_sprites.multicolor = 0x10u; /* slot 4 multicolor */
    im_spr_set_x(0u, 255u);
    im_spr_set_x(1u, 256u);
    im_spr_set_x(2u, 320u);
    im_spr_set_x(3u, 100u);
    im_spr_set_x(4u, 40u);
    im_spr_set_x(5u, 0u);
    im_sprites.color[0] = 0x0eu;
    im_sprites.color[1] = 0x05u;
    im_sprites.color[2] = 0x01u;
    im_sprites.color[3] = 0x0au;
    im_sprites.color[4] = 0x07u;
    im_sprites.color[5] = 0x00u;
    im_sprites.image[4] = 0xc0u;
    im_hw_stage_sprites();

    assert(hw_spr_x[0] == 255u && hw_spr_pal[0] == 0x0eu);
    assert(hw_spr_flags[0] == (EB_SPRITE_VISIBLE | EB_SPRITE_DOUBLE_X));

    assert(hw_spr_x[1] == 256u && hw_spr_pal[1] == 0x05u);
    assert(hw_spr_flags[1] == (EB_SPRITE_VISIBLE | EB_SPRITE_DOUBLE_Y));

    assert(hw_spr_x[2] == 320u && hw_spr_pal[2] == 0x01u);
    assert(hw_spr_flags[2] == (EB_SPRITE_VISIBLE | EB_SPRITE_FLIP_X));

    assert(hw_spr_x[3] == 100u && hw_spr_pal[3] == 0x0au);
    assert(hw_spr_flags[3] == (EB_SPRITE_VISIBLE | EB_SPRITE_DOUBLE_X | EB_SPRITE_DOUBLE_Y));

    assert(hw_spr_x[4] == 40u && hw_spr_pal[4] == 0x07u);
    assert(hw_spr_img[4] == 0xc0u);
    assert(hw_spr_flags[4] == (EB_SPRITE_VISIBLE | EB_SPRITE_MULTICOLOR));

    assert(hw_spr_x[5] == 0u && hw_spr_pal[5] == 0x00u);
    assert(hw_spr_flags[5] == EB_SPRITE_VISIBLE);

    /* Hidden slots 6..7 emit flags == 0 and zeroed write. */
    assert(hw_spr_flags[6] == 0u && hw_spr_x[6] == 0u && hw_spr_img[6] == 0u);
    assert(hw_spr_flags[7] == 0u && hw_spr_x[7] == 0u && hw_spr_img[7] == 0u);

    /* 5. Verify latched overlap binding triggers room collision cleanly. */
    im_build_room(0u, 0u);
    im_room_curtain_finish();
    im_state.jump_state = 0xffu;
    im_state.invuln = 0u;
    im_state.timeout = 0u;
    hw_overlap_val = 0x12u; /* Robot 4 + agent 1 overlap */
    hw_actions = 0u;
    im_hw_frame();
    assert(im_state.timeout == 0x01u);

    /* 6. Verify EB_HW_SPRITES_CLEAR triggers when all sprites disabled. */
    im_sprites.enabled = 0u;
    hw_spr_cleared = 0u;
    im_hw_stage_sprites();
    assert(hw_spr_cleared == 1u);

    /* 7. Enter an ordinary room after an hour, fall twice and win.
     * The ESS cue is zero-based. The polled request byte reserves 0 for idle. */
    im_state.in_room = 0u;
    im_state.elev_dir = 0u;
    im_state.hours_elapsed = 1u;
    im_room_grid[im_room_grid_index() + 1u] = 0u;
    im_spr_set_x(1u, 356u);
    assert(im_check_doorways(im_input.raster) == 1u);
    assert(hw_speech_count == 2u && hw_speech_log[1] == 1u && im_state.speech_req == 2u);
    im_state.timeout = IM_DEATH_FALL;
    im_agent_respawn();
    im_state.timeout = IM_DEATH_FALL;
    im_agent_respawn();
    assert(hw_speech_count == 4u && hw_speech_log[2] == 7u && hw_speech_log[3] == 7u);
    assert(im_state.speech_req == 8u);
    for (i = 0u; i < 9u; ++i) im_pocket_screen[0x014au + i] = 0u;
    assert(im_check_control_room() == 1u);
    assert(hw_speech_count == 5u && hw_speech_log[4] == 4u && im_state.speech_req == 5u);
    im_hw_stage_audio();
    assert(hw_speech_count == 5u); /* Staging the bank must not replay the last request. */

    /* 8. Warm restart stops speech and resets the dirty-screen shadow. */
    im_boot();
    assert(hw_speech_count == 6u && hw_speech_log[5] == 0xffu && im_state.speech_req == 0u);
    hw_tile_writes = 0u;
    hw_color_writes = 0u;
    im_hw_stage_screen();
    assert(hw_tile_writes == IM_SCREEN_BYTES && hw_color_writes == IM_SCREEN_BYTES);

    check_voice_changes();
    check_furniture_offsets();
    puts("Impossible Mission <cc8b_hw.h> review checks passed (bounds, dirty staging, X=255/256, flags, overlap, gates, speech)");
    return 0;
}
