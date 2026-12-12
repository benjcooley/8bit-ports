/* Focused integration invariants for the direct one-player entry.
 * Individual routines have original-instruction differential tests. This file
 * checks their schedule, persistent state and physical tile interactions; it
 * is not a second native-backend replay or a whole-frame bus oracle. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../pacman_arcade.c"
#include "playable_reference.h"

static uint32_t checks, frames;
static uint8_t initial_tiles[1024];

static void check(uint8_t condition, const char *message)
{
    ++checks;
    if (condition == 0u) {
        fprintf(stderr, "playable invariant: %s; frame%lu state%u life%u dots%u frightened%u eyes%u\n",
                message, (unsigned long)frames, arcade_game.game_state,
                arcade_game.lives, arcade_game.dots_eaten, arcade_game.frightened_remaining,
                arcade_game.ghost_pixel[ARCADE_INKY].row);
        exit(1);
    }
}

static void frame(void)
{
    arcade_frame(0xffu, 0xffu);
    ++frames;
    check((uint8_t)(arcade_game.runtime_fault == 0u), "no runtime fault");
}

static uint32_t decimal_score(const uint8_t digits[3])
{
    uint8_t i;
    uint32_t result = 0u, power = 1u;
    for (i = 0u; i < 3u; ++i) {
        check((uint8_t)((digits[i] & 15u) <= 9u && (digits[i] >> 4) <= 9u),
              "score remains packed decimal");
        result += power * ((uint32_t)(digits[i] & 15u) + 10u * (digits[i] >> 4));
        power *= 100u;
    }
    return result;
}

static uint16_t pellet_count(void)
{
    uint16_t address, count = 0u;
    for (address = 0u; address < 1024u; ++address)
        if (arcade_video_tiles[address] == 0x10u) ++count;
    return count;
}

static void start_ready(void)
{
    uint16_t tick;
    arcade_start_one_player();
    frames = 0u;
    check((uint8_t)(arcade_game.game_state == 0u && arcade_game.lives == 3u &&
                    arcade_game.displayed_lives == 2u), "one-player initial state");
    check((uint8_t)(pellet_count() == 240u), "physical maze begins with 240 dots");
    memcpy(initial_tiles, arcade_video_tiles, sizeof initial_tiles);
    for (tick = 1u; tick < ORIGINAL_READY_FRAMES; ++tick) {
        frame();
        check((uint8_t)(arcade_game.game_state == (tick == 1u ? 1u : 2u)),
              "READY has not expired early");
        check((uint8_t)(arcade_game.clock.forward == (uint8_t)tick),
              "clock runs during READY");
        check((uint8_t)(arcade_game.clock.cadence ==
            (tick % 60u == 0u ? 3u : tick % ORIGINAL_CADENCE_RADIX == 0u ? 2u : 1u)),
            "original packed-clock cadence");
        if (tick >= 2u) {
            uint8_t expected = (uint8_t)(ORIGINAL_READY_COUNTDOWN -
                                         tick / ORIGINAL_CADENCE_RADIX);
            check((uint8_t)(arcade_game.timers[0].countdown == expected &&
                arcade_game.timers[1].countdown == expected), "both READY timers follow cadence");
            check((uint8_t)(arcade_game.timers[0].command == 0u &&
                arcade_game.timers[1].command == 6u), "state and READY erase callback order");
        }
        check((uint8_t)(arcade_game.dots_eaten == 0u &&
            decimal_score(arcade_game.scores[0].digits) == 0u), "READY cannot eat or score");
    }
    frame();
    check((uint8_t)(arcade_game.game_state == 3u &&
        arcade_game.timers[0].countdown == 0u && arcade_game.timers[1].countdown == 0u),
        "twentieth cadence event enters active state in the same frame");
    check((uint8_t)(arcade_game.animation_clock == 1u &&
        arcade_game.scatter_elapsed == 1u), "first active post-sequence runs immediately");
}

static void pellet_and_death_progression(void)
{
    uint16_t tick, address;
    uint8_t previous[1024], saved[1024], saved_bits[30], saved_energizers[4];
    uint8_t saved_dots = 0u, saved_valid = 0u, restarts = 0u, losses = 0u;
    uint32_t saved_score = 0u, ready_started = 0u;
    start_ready();
    for (tick = 0u; tick < 4000u && arcade_game.game_over == 0u; ++tick) {
        uint8_t old_state = arcade_game.game_state;
        uint8_t old_lives = arcade_game.lives;
        uint8_t old_dots = arcade_game.dots_eaten;
        uint32_t old_score = decimal_score(arcade_game.scores[0].digits);
        memcpy(previous, arcade_video_tiles, sizeof previous);
        frame();
        if (arcade_game.dots_eaten != old_dots) {
            uint16_t removed = 0u;
            for (address = 0u; address < 1024u; ++address) {
                if (previous[address] == 0x10u && arcade_video_tiles[address] == 0x40u)
                    ++removed;
            }
            check((uint8_t)(removed == (uint8_t)(arcade_game.dots_eaten - old_dots)),
                  "dot counter tracks actual tile writes");
            check((uint8_t)(decimal_score(arcade_game.scores[0].digits) ==
                           old_score + 10u * removed), "each ordinary pellet awards 10 points");
        }
        if (arcade_game.lives != old_lives) {
            ++losses;
            /* $08EB/$08EE still make the second call when the first changes
             * state. The final counter can therefore be 440 or 441. */
            check((uint8_t)(old_lives == arcade_game.lives + 1u &&
                arcade_game.death_elapsed >= 440u &&
                arcade_game.death_elapsed < 440u + ORIGINAL_ACTIVE_SUBSTEPS &&
                arcade_game.game_state == 4u),
                "death removes exactly one life at substep 440");
        }
        if (old_state == 4u) {
            memcpy(saved, arcade_video_tiles, sizeof saved);
            memcpy(saved_bits, arcade_game.pellet_bits, sizeof saved_bits);
            memcpy(saved_energizers, arcade_game.energizer_tiles, sizeof saved_energizers);
            saved_dots = arcade_game.dots_eaten;
            saved_score = decimal_score(arcade_game.scores[0].digits);
            saved_valid = 1u;
            check((uint8_t)(arcade_game.game_state == 6u && arcade_game.release_mode == 1u),
                  "death saves pellets and enters one-player continuation");
        }
        if (old_state == 9u) {
            ++restarts;
            ready_started = frames;
            check(saved_valid, "restart follows saved maze");
            check((uint8_t)(arcade_game.game_state == 10u &&
                arcade_game.dots_eaten == saved_dots &&
                decimal_score(arcade_game.scores[0].digits) == saved_score),
                "restart preserves eaten count and score");
            check((uint8_t)(memcmp(saved_bits, arcade_game.pellet_bits, sizeof saved_bits) == 0 &&
                memcmp(saved_energizers, arcade_game.energizer_tiles, sizeof saved_energizers) == 0),
                "saved pellet data survives round clear");
            for (address = 0u; address < 1024u; ++address) {
                if (initial_tiles[address] == 0x10u || initial_tiles[address] == 0x14u)
                    check((uint8_t)(arcade_video_tiles[address] == saved[address]),
                          "redrawn maze preserves every consumed pellet");
            }
        }
        if (old_state == 10u) {
            uint32_t elapsed = frames - ready_started;
            uint32_t expected = ORIGINAL_READY_FRAMES -
                ready_started % ORIGINAL_CADENCE_RADIX;
            check((uint8_t)(arcade_game.game_state == (elapsed < expected ? 10u : 3u)),
                  "restart READY expiry retains the running clock's phase");
            check((uint8_t)(arcade_game.dots_eaten == saved_dots &&
                decimal_score(arcade_game.scores[0].digits) == saved_score),
                "restart READY cannot consume preserved pellets");
        }
    }
    check((uint8_t)(arcade_game.game_over != 0u && losses == 3u && restarts == 2u &&
        arcade_game.lives == 0u && arcade_game.dots_eaten == 7u), "three lives reach GAME OVER");
    check((uint8_t)(decimal_score(arcade_game.scores[0].digits) == 70u &&
        decimal_score(arcade_game.high_score) == 70u), "seven physical pellets total 70 points");
    {
        uint8_t high[3];
        memcpy(high, arcade_game.high_score, sizeof high);
        arcade_start_one_player();
        check((uint8_t)(memcmp(high, arcade_game.high_score, sizeof high) == 0 &&
            decimal_score(arcade_game.scores[0].digits) == 0u &&
            arcade_game.game_over == 0u && arcade_game.lives == 3u),
            "manual restart preserves high score only");
    }
}

static void pause_and_resume(void)
{
    arcade_coord_t player;
    uint8_t animation;
    start_ready();
    memset(arcade_game.timers, 0, sizeof arcade_game.timers);
    arcade_game.frightened = 1u;
    arcade_game.frightened_remaining = 333u;
    arcade_game.ghost_frightened[ARCADE_BLINKY] = 1u;
    arcade_game.ghost_frightened[ARCADE_PINKY] = 1u;
    arcade_game.ghost_frightened[ARCADE_INKY] = 1u;
    arcade_game.ghost_frightened[ARCADE_CLYDE] = 1u;
    arcade_game.selected = 1u;
    arcade_game.eaten_phase = 1u;
    arcade_game.ghost_inactive[ARCADE_INKY] = 2u;
    arcade_game.ghost_state[ARCADE_INKY] = 1u;
    arcade_game.ghost_pixel[ARCADE_INKY].row = 0x64u;
    arcade_game.ghost_pixel[ARCADE_INKY].column = 0x80u;
    player = arcade_game.player_pixel;
    animation = arcade_game.animation_clock;
    frame();
    check((uint8_t)(arcade_game.player_pixel.row == player.row &&
        arcade_game.player_pixel.column == player.column &&
        arcade_game.frightened_remaining == 333u), "selected ghost pauses player and frightened timer");
    check((uint8_t)(arcade_game.ghost_pixel[ARCADE_INKY].row ==
        0x64u + ORIGINAL_ACTIVE_SUBSTEPS), "returning eyes still execute both substeps");
    check((uint8_t)(arcade_game.animation_clock == (uint8_t)(animation + 1u)),
          "active post-sequence continues during eaten pause");
    arcade_game.timers[0].countdown = 1u;
    arcade_game.timers[0].command = 3u;
    frame();
    check((uint8_t)(arcade_game.timers[0].countdown == 0u &&
        arcade_game.selected == 0u && arcade_game.eaten_phase == 0u &&
        arcade_game.eaten_pending == 0u && arcade_game.ghost_inactive[ARCADE_BLINKY] == 1u),
        "timed callback runs before first substep, handoff in second");
    check((uint8_t)(arcade_game.frightened_remaining == 332u &&
        arcade_game.ghost_pixel[ARCADE_INKY].row == 0x68u),
        "normal frightened countdown resumes only in second substep");
}

static void level_progression(void)
{
    uint16_t limit;
    uint8_t seen_clear = 0u, seen_pause = 0u, seen_setup = 0u;
    uint32_t score, pause_started = 0u;
    start_ready();
    (void)arcade_score(0u);
    score = decimal_score(arcade_game.scores[0].digits);
    arcade_game.dots_eaten = 244u;
    frame();
    check((uint8_t)(arcade_game.game_state == 12u), "last dot enters original completion state");
    for (limit = 0u; limit < 1000u; ++limit) {
        uint8_t old_state = arcade_game.game_state;
        frame();
        if (arcade_game.game_state == 31u && old_state != 31u) {
            seen_clear = 1u;
            pause_started = frames;
            check((uint8_t)(old_state == 29u && arcade_game.timers[0].countdown == 0x43u),
                  "timer advances state before original pre-level clear and pause");
        }
        if (arcade_game.game_state == 31u) seen_pause = 1u;
        if (old_state == 31u && arcade_game.game_state == 34u)
            check((uint8_t)(frames - pause_started == 3u * ORIGINAL_CADENCE_RADIX),
                  "three-cadence inter-level pause lasts 18 frames");
        if (old_state == 35u) {
            seen_setup = 1u;
            check((uint8_t)(arcade_game.game_state == 36u && arcade_game.level == 1u &&
                arcade_game.difficulty_index == 1u && arcade_game.dots_eaten == 0u &&
                pellet_count() == 240u), "next level restores maze and advances difficulty");
        }
        check((uint8_t)(arcade_game.lives == 3u &&
            decimal_score(arcade_game.scores[0].digits) == score), "level transition preserves score/lives");
        if (seen_setup != 0u && arcade_game.game_state == 3u) break;
    }
    check((uint8_t)(limit < 1000u && seen_clear != 0u && seen_pause != 0u && seen_setup != 0u),
          "next level returns through original READY path");
}

int main(void)
{
    pellet_and_death_progression();
    pause_and_resume();
    level_progression();
    printf("Playable integration: %lu invariants passed\n", (unsigned long)checks);
    return 0;
}
