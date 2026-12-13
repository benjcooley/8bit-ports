/* The adapter observes original slot priority and sparse tile offsets. */
#include <assert.h>
#include <stdint.h>

static uint8_t cells[1024];
static uint8_t next_half;
static uint8_t expected_pose, expected_x, expected_y;
static uint8_t inputs[3], reads;

static uint8_t sample(uint8_t port)
{
    assert(port == reads && reads < 3u);
    ++reads;
    return inputs[port];
}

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
    assert(y == expected_y && color == 7u);
    ++next_half;
}

#define EB_HW_TILE_WRITE draw
#define EB_HW_TILE_READ(index) cells[(index)]
#define EB_HW_SPRITE_WRITE place
#define EB_HW_ACTIONS(player) sample(player)
#define EB_HW_SYSTEM() sample(2u)
#include "../dkongjr_arcade.c"

static void frame(void)
{
    reads = 0u;
    dkjr_hw_frame();
    assert(reads == 3u);
}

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
    expected_y = dkjr_player.y = 71u;
    for (i = 0; i < 256u; ++i) {
        expected_pose = dkjr_player.pose = (uint8_t)i;
        for (j = 0; j < 256u; ++j) {
            expected_x = dkjr_player.x = (uint8_t)j;
            next_half = 0u;
            dkjr_player_sprites();
            assert(next_half == 2u);
        }
    }
    /* Player two has a separate stick on a table cabinet. Changing
     * cabinets switches the stick, while held jump remains latched. */
    dkjr_reset_queue();
    dkjr_game.phase = DKJR_SPAWN;
    dkjr_game.wait = 8u;
    dkjr_game.turn = 1u;
    dkjr_game.coins_needed = 1u;
    dkjr_game.credits_given = 4u;
    dkjr_game.credits = 0x89u;
    inputs[0] = EB_ACTION_RIGHT | EB_ACTION_UP | EB_ACTION_PRIMARY;
    inputs[1] = EB_ACTION_LEFT | EB_ACTION_DOWN | EB_ACTION_PRIMARY;
    frame();
    assert(dkjr_game.input == 0x8au);
    dkjr_game.upright = 1u;
    inputs[2] = EB_SYSTEM_COIN2;
    frame();
    assert(dkjr_game.input == 5u && dkjr_game.credits == 0x93u);
    assert(dkjr_run_task() == 0x0400u);
    inputs[0] = 0u;
    inputs[2] = EB_SYSTEM_COIN1;
    frame();
    assert(!dkjr_game.coin_armed && !dkjr_game.input);
    inputs[0] = EB_ACTION_PRIMARY;
    inputs[2] = 0u;
    frame();
    assert(dkjr_game.coin_armed && dkjr_game.input == 0x80u);
    inputs[2] = EB_SYSTEM_COIN1;
    frame();
    assert(dkjr_game.credits == 0x93u && dkjr_game.write_offset == 2u);
    /* Start the same prepared turn twice, preserving credits across the
     * driver's round reset. Verify the pair on movement and pose ticks.
     * Takeoff updates the logical player but leaves both sprites staged. */
    for (i = 0; i < 2u; ++i) {
        dkjr_player_t fresh = {0};
        dkjr_player = fresh;
        dkjr_reset_queue();
        dkjr_game.stage = 1u;
        dkjr_game.phase = DKJR_SPAWN;
        dkjr_game.wait = 1u;
        inputs[0] = inputs[2] = 0u;
        next_half = 0u;
        expected_pose = 5u;
        expected_x = 24u;
        expected_y = 224u;
        frame();
        assert(next_half == 2u && dkjr_game.credits == 0x93u);
        inputs[0] = EB_ACTION_RIGHT;
        expected_x = 25u;
        next_half = 0u;
        frame();
        assert(next_half == 2u && !dkjr_player.timer);
        next_half = 0u;
        expected_pose = 0x82u;
        frame();
        assert(next_half == 2u && dkjr_player.timer == 3u);
        next_half = 0u;
        inputs[0] |= EB_ACTION_PRIMARY;
        frame();
        assert(!next_half && dkjr_player.airborne && dkjr_player.pose == 0x8eu);
        assert(dkjr_player.horizontal.fraction == 0x80u);

        /* A real tile reader supplies a fixed floor under the launch.
         * Check both halves every tick, including the landing pose. */
        for (j = 0; j < 32u; ++j) cells[j * 32u + 29u] = 0xd0u;
        inputs[0] = 0u;
        for (j = 1u; j <= 42u; ++j) {
            next_half = 0u;
            expected_x = 25u + j / 2u;
            expected_y = (uint8_t)((224u * 256u + 8u * j * j - 328u * j) >> 8);
            expected_pose = 0x8eu;
            if (j == 42u) {
                expected_pose = 0x8fu;
                expected_y = 224u;
            }
            frame();
            assert(next_half == 2u);
        }
        assert(!dkjr_player.airborne && dkjr_player.recovery_ticks == 4u);
        assert(dkjr_game.effect_ticks[2] == 3u && !dkjr_game.music);
        expected_pose = 0x80u;
        for (j = 1u; j <= 4u; ++j) {
            next_half = 0u;
            frame();
            assert(next_half == (j == 4u ? 2u : 0u));
        }
        assert(!dkjr_player.recovery_ticks);
    }
    return 0;
}
