/* The adapter observes original slot priority and sparse tile offsets. */
#include <assert.h>
#include <stdint.h>

static uint8_t cells[1024];
static uint8_t next_half;
static uint8_t expected_pose, expected_x;

static void draw(uint16_t cell, uint8_t value)
{
    assert(cell < sizeof cells);
    cells[cell] = value;
}

static void place(uint8_t slot, uint8_t x, uint8_t y, uint8_t image, uint8_t color)
{
    uint8_t partner = (uint8_t)(((expected_pose & 127u) + 100u) | (expected_pose & 128u));
    int delta = partner >= 128u ? -8 : 8;
    assert(next_half < 2u);
    assert(slot == (next_half == 0u ? 19u : 21u));
    assert(image == (next_half == 0u ? expected_pose : partner));
    assert(x == (uint8_t)(expected_x + (next_half == 0u ? delta : -delta)));
    assert(y == 71u && color == 7u);
    ++next_half;
}

#define EB_HW_TILE_WRITE draw
#define EB_HW_SPRITE_WRITE place
#include "../dkongjr_arcade.c"

int main(void)
{
    static const uint16_t start[3] = { 0x381u, 0x121u, 0x241u };
    unsigned i, j;
    for (i = 0; i < 3u; ++i) {
        dkjr_game.scores[3u*i] = 0x56u;
        dkjr_game.scores[3u*i + 1u] = 0x34u;
        dkjr_game.scores[3u*i + 2u] = 0x12u;
        dkjr_draw_score((uint8_t)(3u*i));
        for (j = 0; j < 6u; ++j) assert(cells[start[i] - 32u*j] == j + 1u);
    }
    dkjr_game.lives = 7u;
    dkjr_show_lives(0u);
    for (i = 0; i < 7u; ++i) assert(cells[0xe2u - 32u*i] == 0xffu);
    dkjr_game.two_player = 1u;
    dkjr_game.frame = 16u;
    dkjr_labels();
    assert(cells[0x340u] == 0x10u && cells[0x300u] == 0x10u);
    assert(cells[0xe0u] == 2u && cells[0xc0u] == 0x25u && cells[0xa0u] == 0x20u);
    dkjr_game.player.y = 71u;
    for (i = 0; i < 256u; ++i) {
        expected_pose = dkjr_game.player.pose = (uint8_t)i;
        for (j = 0; j < 256u; ++j) {
            expected_x = dkjr_game.player.x = (uint8_t)j;
            next_half = 0u;
            dkjr_player_sprites();
            assert(next_half == 2u);
        }
    }
    return 0;
}
