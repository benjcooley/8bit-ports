/* Identical self-test for a host C compiler and both cc8b machine targets. */
#include "../dkong_arcade.c"

void dk_test_frame(uint8_t in0, uint8_t in1, uint8_t switches, uint8_t dip)
{
    dk_frame(in0, in1, switches, dip);
    while (dk_run_task() != 0u) {}
    dk_idle();
}

static void tick(uint8_t controls, uint8_t switches, uint8_t dip)
{
    dk_test_frame(controls, 0u, switches, dip);
}

uint8_t dk_selftest(void)
{
    uint8_t i;
    dk_reset();
    tick(0u, 0u, 0x82u); /* upright, five lives, 7000 points */
    if (dk_game.mode != DK_ATTRACT || dk_game.frame != 0xffu) return 1u;
    if (dk_game.random != 0xffu || dk_game.initial_lives != 5u) return 2u;
    tick(DK_JUMP, DK_COIN, 0u);
    tick(DK_JUMP, DK_COIN, 0u);
    if (dk_game.credits != 1u || dk_game.mode != DK_WAIT_START) return 3u;
    tick(DK_JUMP | DK_LEFT, DK_START_TWO, 0u);
    if (dk_game.input != (DK_JUMP_EDGE | DK_LEFT)) return 4u;
    if (dk_game.mode != DK_WAIT_START) return 5u;
    tick(DK_JUMP, DK_COIN, 0u);
    if (dk_game.input != 0u || dk_game.credits != 2u) return 6u;
    tick(0u, DK_START_ONE | DK_START_TWO, 0u);
    if (dk_game.mode != DK_WAIT_START) return 7u;
    tick(0u, DK_START_TWO, 0u);
    if (dk_game.mode != DK_PLAYING || dk_game.credits != 0u) return 8u;
    if (dk_game.score[0] != 0u || dk_game.score[1] != 0u) return 9u;
    if (dk_game.saved[1].lives != 5u || dk_game.two_player != 1u) return 10u;
    for (i = 0u; i < 124u; ++i) tick(0u, 0u, 0u);
    if (dk_game.phase != 7u || dk_game.active.lives != 5u) return 11u;
    /* Cover every intro state without an archive. The ROM test also
     * checks every tile and sprite against the original after each tick. */
    {
        uint16_t limit = 800u;
        while (dk_game.phase == 7u && --limit != 0u) tick(0u, 0u, 0u);
        if (dk_game.phase != 8u || dk_game.intro != 0u) return 18u;
        if (dk_game.jumps != 0u || dk_game.ladder_row != 10u) return 19u;
        tick(0u, 0u, 0u);
        if (dk_game.phase != 10u || dk_game.wait_high != 160u) return 20u;
        if (dk_tiles[0x1bc] != 0x50u || dk_tiles[0x0be] != 0xfbu) return 21u;
        for (i = 0u; i < 160u; ++i) tick(0u, 0u, 0u);
        if (dk_game.phase != 11u || dk_game.wait_high != 64u) return 22u;
        if (dk_game.bonus != 0x50u || dk_game.music != 8u) return 23u;
        if (dk_stage.ladder_x[0] != 0xcbu || dk_stage.ladder_x[16] != 0x63u) return 24u;
        if (dk_sprites[0x118] != 0x24u || dk_sprites[0x11f] != 0xc0u) return 25u;
        for (i = 0u; i < 64u; ++i) tick(0u, 0u, 0u);
        if (dk_game.phase != 12u || dk_game.wait_high != 0u) return 26u;
        if (dk_stage.player.active != 1u || dk_sprites[0x4f] != 0xf0u) return 27u;
    }
    /* A held jump only fires once. Releasing the direction after
     * takeoff leaves the airborne velocity unchanged. */
    tick(DK_RIGHT | DK_JUMP, 0u, 0u);
    if (!dk_stage.motion.airborne || dk_game.jump_sound != 3u) return 31u;
    for (i = 0u; i < 48u; ++i) tick(DK_JUMP, 0u, 0u);
    if (dk_stage.motion.airborne || dk_stage.motion.landing) return 32u;
    if (dk_stage.player.x != 0x54u || dk_stage.player.y != 0xf0u) return 33u;
    if (dk_stage.barrel[0].active != 1u || !dk_stage.barrel[0].blue) return 34u;
    if (dk_game.phase != 12u || dk_game.bonus != 0x48u) return 35u;

    dk_game.active.level = 22u;
    dk_game.wait_high = 1u;
    dk_first_board();
    while (dk_run_task() != 0u) {}
    if (dk_stage.time_limit != 4u || dk_game.bonus != 0xa1u) return 28u;
    dk_show_bonus();
    if (dk_game.bonus != 0x40u) return 29u;
    for (i = 0u; i < 41u; ++i) dk_show_bonus();
    if (dk_game.timeout != 1u || dk_game.bonus != 0u) return 30u;
    dk_game.bonus = 0x69u;
    dk_enqueue(DK_BONUS, 0u);
    dk_enqueue(DK_SCORE, 1u);
    while (dk_run_task() != 0u) {}
    dk_idle();
    dk_idle();
    if (dk_game.score[0] != 0x007000u || dk_game.active.lives != 6u) return 12u;
    dk_add_score(8u);
    if (dk_game.high_score != 0x007800u) return 13u;
    dk_game.score[0] = 0x999900u;
    dk_add_score(1u);
    if (dk_game.score[0] != 0u || dk_game.high_score != 0x007800u) return 14u;
    dk_frame(DK_RESET, 0u, 0u, 0u);
    if (dk_game.mode != DK_STARTUP || dk_game.high_score != 0u) return 15u;
    tick(0u, 0u, 0x70u); /* five coins per credit */
    for (i = 0u; i < 5u; ++i) {
        tick(0u, DK_COIN, 0u);
        tick(0u, 0u, 0u);
    }
    if (dk_game.credits != 1u || dk_game.two_price != 10u) return 16u;
    tick(0u, DK_START_ONE, 0u);
    if (dk_game.mode != DK_PLAYING || dk_game.two_player != 0u) return 17u;
    return 0u;
}

#ifndef __EIGHTBIT__
int main(void)
{
    return dk_selftest();
}
#endif
