/* Run identical inputs on the host and the bare K2. A host build writes the
 * reference stream. The K2 build reads that stream from the upper half of
 * bank zero and reports the first mismatch on the emulator's text page. */
#include "../pacman_arcade.c"

#ifdef __EIGHTBIT__
static uint16_t trace_offset;
static uint16_t first_error;
static void sample(uint8_t value)
{
    if (value != *(const uint8_t *)(0x8000u + trace_offset) && first_error == 0u)
        first_error = (uint16_t)(trace_offset + 1u);
    ++trace_offset;
}
#else
#include <stdio.h>
static void sample(uint8_t value)
{
    putchar(value);
}
#endif

static void replay_game(void)
{
    uint16_t tick;
    uint8_t actor;
    uint8_t input = 0xfdu; /* active-low left */
    arcade_start_one_player();
    for (tick = 0u; tick < 720u; ++tick) {
        if (tick == 192u) input = 0xfeu; /* up */
        if (tick == 278u) input = 0xfbu; /* right */
        if (tick == 368u) input = 0xf7u; /* down */
        if (tick == 489u) input = 0xfdu;
        if (tick == 580u) input = 0xfeu;
        arcade_frame(input, 0xffu);
        sample(arcade_game.runtime_fault);
        sample(arcade_game.game_state);
        sample(arcade_game.lives);
        sample(arcade_game.dots_eaten);
        sample(arcade_game.player_pixel.row);
        sample(arcade_game.player_pixel.column);
        sample(arcade_game.player_direction);
        sample(arcade_game.scores[0].digits[0]);
        sample(arcade_game.scores[0].digits[1]);
        sample(arcade_game.scores[0].digits[2]);
        sample(arcade_game.audio.registers[15]);
        for (actor = 0u; actor < 4u; ++actor) {
            sample(arcade_game.ghost_pixel[actor].row);
            sample(arcade_game.ghost_pixel[actor].column);
        }
    }
    for (tick = 0u; tick < 1024u; ++tick) {
        sample(arcade_video_tiles[tick]);
        sample(arcade_video_colors[tick]);
    }
}

#ifdef __EIGHTBIT__
void k2_check(void)
{
    uint8_t i;
    replay_game();
    *(volatile uint8_t *)1u = 2u; /* K2 text page */
    if (first_error == 0u && trace_offset == 720u * 19u + 2048u) {
        *(volatile uint8_t *)0xc000u = 'O';
        *(volatile uint8_t *)0xc001u = 'K';
    } else {
        /* One-based byte offset in the host trace, in hexadecimal. */
        *(volatile uint8_t *)0xc000u = 'X';
        for (i = 4u; i != 0u; --i) {
            uint8_t digit = (uint8_t)(first_error & 15u);
            *(volatile uint8_t *)(0xc000u + i) =
                (uint8_t)(digit < 10u ? '0' + digit : 'A' + digit - 10u);
            first_error >>= 4;
        }
    }
}
#else
int main(void)
{
    replay_game();
    return ferror(stdout) != 0;
}
#endif
