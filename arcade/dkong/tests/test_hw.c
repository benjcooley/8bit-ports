/* Exercise a direct adapter without the core's tile or sprite buffers. */
#include <assert.h>
#include <stdint.h>
#include <string.h>

static uint8_t cells[1024], sprites[96][4], ports[3];
static unsigned reads, writes, clears, samples;
static unsigned commands;
static void audio_command(uint8_t command, uint8_t value);

static uint8_t sample(unsigned port)
{
    assert(port == samples && port < 3u);
    ++samples;
    return ports[port];
}

static void sprite(unsigned slot, uint8_t x, uint8_t y, uint8_t image, uint8_t palette)
{
    assert(slot < 96u);
    sprites[slot][0] = x;
    sprites[slot][1] = image;
    sprites[slot][2] = palette;
    sprites[slot][3] = y;
}

#define EB_HW_TILE_READ(cell) (++reads, cells[(cell)])
#define EB_HW_TILE_WRITE(cell, value) (++writes, cells[(cell)] = (value))
#define EB_HW_SPRITE_WRITE(slot, x, y, image, palette) sprite(slot, x, y, image, palette)
#define EB_HW_SPRITES_CLEAR() (++clears, memset(sprites, 0, sizeof sprites))
#define EB_HW_ACTIONS(player) sample(player)
#define EB_HW_SYSTEM() sample(2u)
#define EB_HW_AUDIO_COMMAND audio_command
#include "../dkong_arcade.c"

/* Two coins, climb, landing and five bounces, end of intro, height screen
 * and the first board. Check timer values at the trigger itself. The coin
 * counter may already have decremented by the end of the same tick. */
static const uint8_t opening[][2] = {
    {DK_AUDIO_COIN, 3u}, {DK_AUDIO_COIN, 3u}, {DK_AUDIO_TUNE, 1u},
    {DK_AUDIO_IMPACT, 3u}, {DK_AUDIO_IMPACT, 3u}, {DK_AUDIO_IMPACT, 3u},
    {DK_AUDIO_IMPACT, 3u}, {DK_AUDIO_IMPACT, 3u}, {DK_AUDIO_IMPACT, 3u},
    {DK_AUDIO_TUNE, 15u}, {DK_AUDIO_TUNE, 2u}, {DK_AUDIO_MUSIC, 8u}
};
enum { OPENING_COMMANDS = sizeof opening / sizeof opening[0] };

static void audio_command(uint8_t command, uint8_t value)
{
    if (commands < OPENING_COMMANDS) {
        assert(command == opening[commands][0] && value == opening[commands][1]);
    } else if (commands < OPENING_COMMANDS + 2u || commands == OPENING_COMMANDS + 3u) {
        assert(command == DK_AUDIO_MUSIC && value == 3u);
    } else {
        assert(commands == OPENING_COMMANDS + 2u);
        assert(command == DK_AUDIO_JUMP && value == 3u);
    }
    switch (command) {
    case DK_AUDIO_COIN: assert(dk_game.coin_sound == 3u); break;
    case DK_AUDIO_IMPACT: assert(dk_game.impact == 3u); break;
    case DK_AUDIO_TUNE: assert(dk_game.tune == value && dk_game.tune_ticks == 3u); break;
    case DK_AUDIO_JUMP: assert(dk_game.jump_sound == value); break;
    case DK_AUDIO_MUSIC: assert(dk_game.music == value); break;
    default: assert(0);
    }
    ++commands;
}

static void tick(uint8_t system)
{
    ports[2] = system;
    samples = 0u;
    dk_hw_frame(0u);
    assert(samples == 3u);
    while (dk_run_task() != 0u) {}
    dk_idle();
    assert(sizeof dk_pose == 48u && memcmp(sprites, dk_pose, 48u) == 0);
}

int main(void)
{
    unsigned i;
    memset(sprites, 0xff, sizeof sprites);
    dk_reset();
    assert(writes == 1024u && clears == 1u);
    for (i = 0u; i < 1024u; ++i) assert(cells[i] == 0x10u);
    assert(sprites[95][3] == 0u);
    tick(0u);
    assert(commands == 0u);
    tick(EB_SYSTEM_COIN2);
    assert(commands == 1u);
    tick(EB_SYSTEM_COIN2);
    assert(commands == 1u && dk_game.credits == 1u);
    tick(0u);
    ports[0] = EB_ACTION_PRIMARY | EB_ACTION_UP | EB_ACTION_RIGHT;
    ports[1] = EB_ACTION_SECOND | EB_ACTION_DOWN | EB_ACTION_LEFT;
    tick(EB_SYSTEM_COIN1);
    assert(commands == 2u && dk_game.coin_sound == 2u);
    assert(dk_game.credits == 2u && dk_game.input == (DK_JUMP_EDGE | DK_UP | DK_RIGHT));
    dk_game.turn = 1u;
    tick(EB_SYSTEM_START2);
    assert(dk_game.input == (DK_DOWN | DK_LEFT));
    assert(dk_game.mode == DK_PLAYING && dk_game.two_player == 1u);
    ports[0] = ports[1] = 0u;
    for (i = 0u; i < 1200u && dk_game.phase != 12u; ++i) tick(0u);
    assert(dk_game.phase == 12u && reads == 42u);
    assert(sprites[19][0] == 0x3fu && sprites[19][1] == 0x80u);
    assert(sprites[19][2] == 2u && sprites[19][3] == 0xf0u);
    assert(commands == OPENING_COMMANDS);
    tick(EB_SYSTEM_COIN1);
    assert(commands == OPENING_COMMANDS && dk_game.credits == 1u);

    /* Two queued countdown tasks can request the same music in one tick.
     * Each request belongs to task execution, never to enqueue or polling. */
    dk_game.bonus = 0x10u;
    dk_enqueue(DK_BONUS, 1u);
    dk_enqueue(DK_BONUS, 1u);
    assert(commands == OPENING_COMMANDS);
    assert(dk_run_task() != 0u && commands == OPENING_COMMANDS + 1u);
    assert(dk_run_task() != 0u && commands == OPENING_COMMANDS + 2u);
    assert(dk_run_task() == 0u && commands == OPENING_COMMANDS + 2u);
    assert(dk_game.bonus == 0x08u);
    /* Takeoff changes the player pose on the next display update. The
     * held button must not retrigger the sound or start a second jump. */
    ports[0] = EB_ACTION_PRIMARY | EB_ACTION_RIGHT;
    tick(0u);
    assert(commands == OPENING_COMMANDS + 4u && dk_stage.motion.airborne);
    assert(sprites[19][1] == 0x80u && sprites[19][3] == 0xf0u);
    assert(sprites[32][0] == 0x1eu && sprites[32][3] == 0x4eu);
    assert(sprites[32][1] == 0x19u && sprites[32][2] == 0x0cu);
    tick(0u);
    assert(sprites[19][1] == 0x8eu && sprites[19][3] < 0xf0u);
    assert(dk_game.jump_sound == 2u);

    /* A direct adapter has no sprite RAM to read back. A prompt clear
     * must hide the flame even if its animation timer keeps running. */
    dk_stage.ignite = 3u;
    dk_stage.oil_delay = 1u;
    --dk_game.frame;
    dk_foreground();
    assert(sprites[74][0] == 0x27u && (sprites[74][1] & 0xfeu) == 0x42u);
    dk_clear_field();
    for (i = 0u; i < 8u; ++i) {
        --dk_game.frame;
        dk_foreground();
        assert(sprites[74][0] == 0u);
    }
    dk_reset();
    assert(commands == OPENING_COMMANDS + 4u);
    return 0;
}
