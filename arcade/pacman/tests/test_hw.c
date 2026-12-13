/* Exercise the same logical interface as a direct device adapter. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static uint8_t actions[2], switches, samples;
static uint8_t next_sprite, next_voice, commits;
static uint8_t player_order[6];
static uint32_t pitch[3];
static uint8_t volume[3], waveform[3];

static uint8_t sample(uint8_t port)
{
    assert(port == samples++);
    return port == 2u ? switches : actions[port];
}

static void place(uint8_t slot, uint8_t x, uint8_t y, uint8_t image, uint8_t palette)
{
    assert(slot == next_sprite++);
    assert(x == image + 20u && y == image + 40u && palette == image + 60u);
    player_order[slot] = image;
}

static void record_voice(uint8_t channel, uint8_t wave, uint32_t step, uint8_t level)
{
    assert(channel == next_voice++);
    pitch[channel] = step;
    volume[channel] = level;
    waveform[channel] = wave;
}

#define EB_HW_ACTIONS sample
#define EB_HW_SYSTEM() sample(2u)
#define EB_HW_SPRITE_WRITE place
static void publish_audio(void)
{
    assert(next_voice == 3u);
    ++commits;
}

#define EB_HW_AUDIO_COMMIT publish_audio
#define EB_HW_VOICE_WRITE record_voice
#define EB_HW_TILE_BASE 0x8000u
#define EB_HW_COLOR_BASE 0x8800u
#include "../pacman_arcade.c"

int main(void)
{
    unsigned i, chosen, frightened;
    /* Writes outside the board windows must not escape the adapter. */
    for (i = 0; i < 65536u; ++i) eightbit_memory[i] = 0x5au;
    for (i = 0u; i < 65536u; ++i) {
        uint16_t address = (uint16_t)i;
        ARCADE_VIDEO_WRITE(address, (uint8_t)i);
        ARCADE_COLOR_WRITE(address, (uint8_t)~i);
        assert(ARCADE_VIDEO_READ(address) ==
               (i >= 0x4000u && i < 0x4400u ? (uint8_t)i : 0u));
        assert(ARCADE_COLOR_READ(address) ==
               (i >= 0x4400u && i < 0x4800u ? (uint8_t)~i : 0u));
    }
    for (i = 0; i < 65536u; ++i) {
        uint8_t expected = 0x5au;
        if (i >= 0x8000u && i < 0x8400u) expected = (uint8_t)i;
        if (i >= 0x8800u && i < 0x8c00u) expected = (uint8_t)~i;
        assert(eightbit_memory[i] == expected);
    }
    for (i = 0; i < 6u; ++i) {
        arcade_game.sprite_pixel[i].row = (uint8_t)(20u + i);
        arcade_game.sprite_pixel[i].column = (uint8_t)(40u + i);
        arcade_game.sprites[i].image = (uint8_t)i;
        arcade_game.sprites[i].color = (uint8_t)(60u + i);
    }
    for (chosen = 0; chosen <= 4u; ++chosen) {
        for (frightened = 0; frightened <= 1u; ++frightened) {
            uint8_t expected[6] = {0,1,2,3,4,5};
            if (chosen != 0u) {
                expected[1] = (uint8_t)(chosen - 1u);
                expected[chosen - 1u] = 1u;
            }
            if (frightened) {
                expected[4] = expected[0];
                expected[0] = 4u;
            }
            arcade_game.eaten_phase = chosen != 0u;
            arcade_game.selected = (uint8_t)chosen;
            arcade_game.frightened = (uint8_t)frightened;
            next_sprite = 0u;
            arcade_sprite_stage();
            assert(next_sprite == 6u);
            for (i = 0; i < 6u; ++i) assert(player_order[i] == expected[i]);
        }
    }
    for (i = 0u; i < 16u; ++i) arcade_game.audio.registers[i] = (uint8_t)(0xa0u + i);
    arcade_game.audio.registers[0] = 0xabu; /* Only voice zero has a fifth pitch digit. */
    arcade_game.audio.song_commands[1] = 1u;
    arcade_game.audio.songs[1].waveform = 14u;
    arcade_game.audio.effects[0].waveform = 9u;
    arcade_game.audio.effects[2].waveform = 3u;
    arcade_sound_stage();
    assert(next_voice == 3u && commits == 1u);
    assert(pitch[0] == 0x4321bu && pitch[1] == 0x98760u && pitch[2] == 0xedcb0u);
    assert(volume[0] == 5u && volume[1] == 10u && volume[2] == 15u);
    assert(waveform[0] == 1u && waveform[1] == 6u && waveform[2] == 3u);

    /* Stopped frames still latch the controls, without rendering. */
    arcade_game.game_over = 1u;
    for (i = 0u; i < 16384u; ++i) {
        uint8_t pins[2];
        unsigned player;
        actions[0] = (uint8_t)(i & 15u);
        actions[1] = (uint8_t)((i >> 4) & 15u);
        switches = (uint8_t)((i >> 8) & 31u);
        samples = 0u;
        arcade_hw_frame((uint8_t)(i >> 13));
        assert(samples == 3u);
        for (player = 0; player < 2u; ++player) {
            uint8_t a = actions[player];
            pins[player] = (uint8_t)~((a & 3u) | ((a & 4u) << 1) | ((a & 8u) >> 1));
        }
        pins[0] &= (uint8_t)~((switches & 28u) << 3);
        pins[1] &= (uint8_t)~(((switches & 3u) << 5) | ((i >> 13) << 7));
        assert(arcade_game.input0 == pins[0] && arcade_game.input1 == pins[1]);
    }
    puts("Hardware adapter passed video, sprite, voice and input checks");
    return 0;
}
