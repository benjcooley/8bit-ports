/* Host build step. Cache the exact background produced by commands
 * 0/1/2 and the addresses scattered by the original packed pellet map. */
#include <stdio.h>
#include "../pacman_arcade.c"

int main(void)
{
    uint16_t cell;
    arcade_screen_clear(1u);
    arcade_maze_colors(1u);
    arcade_maze_draw();
    for (cell = 64u; cell < 960u; ++cell) {
        uint8_t tile = arcade_video_tiles[cell];
        /* The erase command can only follow this background or a blank
         * screen. Guard that optimization if the source maze ever changes. */
        if (tile == 0x10u || tile == 0x12u || tile == 0x14u) return 1;
        putchar(tile);
        putchar(arcade_video_colors[cell]);
    }
    if (fwrite(arcade_pellet_deltas, 1u, 240u, stdout) != 240u) return 1;
    return fflush(stdout) != 0;
}
