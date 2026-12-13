/* Exercise a direct adapter without the core's tile or sprite buffers. */
#include <assert.h>
#include <stdint.h>
#include <string.h>

static uint8_t cells[1024], sprites[96][4], ports[3];
static unsigned reads, writes, clears, samples;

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
#include "../dkong_arcade.c"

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
    tick(EB_SYSTEM_COIN2);
    tick(0u);
    ports[0] = EB_ACTION_PRIMARY | EB_ACTION_UP | EB_ACTION_RIGHT;
    ports[1] = EB_ACTION_SECOND | EB_ACTION_DOWN | EB_ACTION_LEFT;
    tick(EB_SYSTEM_COIN1);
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
    return 0;
}
