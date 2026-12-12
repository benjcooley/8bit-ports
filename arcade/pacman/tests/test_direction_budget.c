/* Host regression for draws between round clears. test_frightened.c checks
 * the choices against original instructions. Run both table variants. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "../pacman_arcade.c"

enum { PREFIX = 1024, PERIOD = 8192 };
static uint16_t ordinal[PERIOD];
static uint32_t frames, trace = 2166136261u;

static void check(int ok, const char *reason)
{
    if (ok) return;
    fprintf(stderr, "%s at frame %lu, DIP %02x, mode %u, substate %u, state %u, "
            "level %u, RNG %04x\n", reason, (unsigned long)frames,
            arcade_game.dip_switches, arcade_game.game_mode, arcade_game.game_substate,
            arcade_game.game_state, arcade_game.level, arcade_game.frightened_random);
    exit(1);
}

static uint16_t draws(void)
{
    uint16_t seed = arcade_game.frightened_random;
    check(seed < PERIOD && ordinal[seed] <= PREFIX, "direction prefix exhausted");
    return ordinal[seed];
}

/* Two substeps with at most four choices each cannot jump a whole period.
 * Reset commands always run on frames without movement. */
static void frame(uint8_t input0, uint8_t input1)
{
    uint16_t before = draws(), after;
    arcade_frame(input0, input1);
    ++frames;
    check(!arcade_game.runtime_fault, "unexpected runtime fault");
    after = draws();
    if (!after && before) {
        check(arcade_game.game_substate == 29u || arcade_game.game_state == 2u ||
              arcade_game.game_state == 10u || arcade_game.game_state == 31u ||
              arcade_game.game_state == 36u, "unexpected reset");
    } else check(after >= before && after <= before + 8u, "unexpected RNG step");
    trace = (trace ^ after) * 16777619u;
}

static uint8_t popcount(uint32_t mask)
{
    uint8_t count = 0u;
    while (mask) {
        mask &= mask - 1u;
        ++count;
    }
    return count;
}

/* Active play decrements the timer on every substep that can move active
 * ghosts. Returning eyes use the home target and clear their frightened bit
 * on arrival. A ghost rotates either the frightened mask or the tunnel mask.
 * For a+b <= duration, ceil(a/32)+ceil(b/32) <= ceil(duration/32)+1.
 * Centers are eight pixels apart, including through turns. */
static uint16_t check_profiles(void)
{
    uint16_t selector, maximum = 0u, tile, energizers = 0u;
    uint8_t covered[21] = {0};
    arcade_start_one_player();
    for (tile = 0u; tile < sizeof arcade_video_tiles; ++tile)
        if (arcade_video_tiles[tile] == 0x14u) ++energizers;
    check(energizers == 4u, "energizer count");
    for (selector = 0u; selector < sizeof arcade_level_selectors; ++selector) {
        uint8_t profile = arcade_level_selectors[selector];
        uint16_t duration;
        uint32_t total = 0u;
        uint8_t ghost;
        check(profile < sizeof covered, "unexpected selector");
        covered[profile] = 1u;
        check(arcade_difficulty_setup(0u, profile) == ARCADE_SETUP_DRAW_FRUIT_ROW,
              "difficulty setup");
        duration = arcade_game.frightened_duration;
        check(duration != 0u, "zero duration would wrap to 65535");
        for (ghost = 0u; ghost < 4u; ++ghost) {
            uint8_t a = popcount(arcade_game.ghost_patterns[ghost].frightened);
            uint8_t b = popcount(arcade_game.ghost_patterns[ghost].tunnel);
            uint32_t pixels = ((duration + 31u) / 32u + 1u) * (a > b ? a : b);
            total += (pixels + 7u) / 8u;
        }
        total *= energizers;
        check(total <= PREFIX, "four energizers exceed compact table");
        if (total > maximum) maximum = (uint16_t)total;
    }
    for (selector = 0u; selector < sizeof covered; ++selector)
        check(covered[selector], "untested difficulty profile");
    return maximum;
}

/* The scripted introduction skips the ordinary frightened timer. Continue
 * through the automatic game and the next intro's setup to test both resets. */
static void check_attract(uint8_t dip)
{
    uint16_t n;
    uint8_t intro = 0u, demo = 0u;
    arcade_boot();
    arcade_game.dip_switches = dip;
    for (n = 0u; n < 6500u; ++n) {
        frame(0xffu, 0xffu);
        if (arcade_game.game_mode == 2u) {
            check((dip & 3u) == 0u && !draws(), "unexpected free play");
            return;
        }
        if (arcade_game.game_substate == 29u && demo) {
            check(!draws(), "next attract setup did not reset");
            return;
        }
        if (arcade_game.game_substate != 35u) continue;
        if (arcade_game.game_state == 0u) {
            check(draws() == 24u, "scripted introduction");
            intro = 1u;
        }
        if (arcade_game.game_state == 10u) check(!draws(), "demo setup");
        if (arcade_game.game_state == 7u) {
            check(intro && draws() == ((dip & 0x40u) ? 245u : 210u), "automatic game");
            demo = 1u;
        }
    }
    check(0, "attract sequence stalled");
}

/* Interrupt the script after some draws using active-low service credits. */
static void check_credit(uint8_t players)
{
    uint16_t n;
    uint8_t credit, start = players == 1u ? 0xdfu : 0xbfu;
    arcade_boot();
    for (n = 0u; n < 1500u && draws() < 8u; ++n) frame(0xffu, 0xffu);
    check(draws() >= 8u, "missed introduction");
    for (credit = 0u; credit < players; ++credit) {
        frame(0x7fu, 0xffu);
        frame(0x7fu, 0xffu);
        frame(0xffu, 0xffu);
        frame(0xffu, 0xffu);
    }
    for (n = 0u; n < 500u && arcade_game.game_mode != 3u; ++n) frame(0xffu, start);
    check(arcade_game.game_mode == 3u && arcade_game.two_players == players - 1u,
          "paid start");
    frame(0xffu, 0xffu);
    frame(0xffu, 0xffu);
    check(arcade_game.game_state == 2u && !draws(), "paid READY reset");
}

/* Force the board-complete condition after direct READY. All setup,
 * cinematic movement, timed callbacks and new-board work use arcade_frame.
 * Levels 20 and higher share the no-intermission path. */
static void check_board(uint8_t level)
{
    uint16_t n;
    uint8_t entered = 0u, finished = 0u;
    arcade_start_one_player();
    for (n = 0u; n < 200u && arcade_game.game_state != 3u; ++n) frame(0xffu, 0xffu);
    check(arcade_game.game_state == 3u && !draws(), "direct READY");
    arcade_game.level = level;
    arcade_game.difficulty_index = level;
    arcade_game.dots_eaten = 244u;
    (void)arcade_frightened_random_direction(); /* make the state-30 clear observable */
    for (n = 0u; n < 2000u; ++n) {
        frame(0xffu, 0xffu);
        if (arcade_game.game_state == 31u) {
            check(!draws(), "cinematic setup");
            entered = 1u;
        }
        if (arcade_game.game_state == 35u) {
            check(entered && draws() == (level == 1u ? 26u : 0u), "cinematic draws");
            finished = 1u;
        }
        if (arcade_game.game_state == 36u) {
            check(finished && !draws() && arcade_game.level == level + 1u, "new board");
            return;
        }
    }
    check(0, "board transition stalled");
}

int main(void)
{
    uint16_t i, seed = 0u, maximum;
    for (i = 1u; i < PERIOD; ++i) {
        seed = (uint16_t)((seed * 5u + 1u) & 0x1fffu);
        check(seed && !ordinal[seed], "unexpected RNG period");
        ordinal[seed] = i;
    }
    maximum = check_profiles();
    for (i = 0u; i < 256u; ++i) check_attract((uint8_t)i);
    check_credit(1u);
    check_credit(2u);
    for (i = 0u; i <= 20u; ++i) check_board((uint8_t)i);
    printf("active bound %u/%u, intro 24, demos 245/210, cinematics 26/0/0, "
           "%lu frames, draw trace %08lx\n", maximum, PREFIX,
           (unsigned long)frames, (unsigned long)trace);
    return 0;
}
