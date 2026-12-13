/* Native host oracle. Read active-low input bytes from the replay, then
 * stream one unrotated desktop frame and the voices visible on that tick.
 * No target renderer, address translation or mixer code is shared. */
#define ARCADE_HOST_NO_MAIN
#include "../host.c"

static uint8_t rgba[ARCADE_WIDTH * ARCADE_HEIGHT * 4u];
static uint8_t rgb[ARCADE_WIDTH * ARCADE_HEIGHT * 3u];

int main(void)
{
    uint8_t ports[3];
    arcade_boot();
    while (fread(ports, 1u, sizeof ports, stdin) == sizeof ports) {
        uint8_t voice;
        unsigned pixel;
        if (ports[2] & 1u) arcade_boot();
        host_invincible = ports[2] >> 1;
        arcade_frame(ports[0], ports[1]);
        if (arcade_game.runtime_fault) return 1;
        fputc(arcade_game.game_mode, stdout);
        fputc(arcade_game.current_player, stdout);
        fputc(arcade_game.two_players, stdout);
        fputc(arcade_game.game_state, stdout);
        fputc(arcade_game.lives, stdout);
        fputc(arcade_game.dots_eaten, stdout);
        for (voice = 0u; voice < 3u; ++voice) {
            uint32_t pitch = arcade_host_frequency(voice);
            fputc((uint8_t)pitch, stdout);
            fputc((uint8_t)(pitch >> 8), stdout);
            fputc((uint8_t)(pitch >> 16), stdout);
            fputc(arcade_game.audio.presented_registers[5u * voice + 5u] & 15u, stdout);
            fputc(arcade_game.audio.presented_waveform[voice] & 7u, stdout);
        }
        arcade_host_render(rgba);
        for (pixel = 0u; pixel < ARCADE_WIDTH * ARCADE_HEIGHT; ++pixel)
            memcpy(&rgb[3u * pixel], &rgba[4u * pixel], 3u);
        if (fwrite(rgb, sizeof rgb, 1u, stdout) != 1u) return 1;
    }
    return ferror(stdin) || fflush(stdout) != 0;
}
