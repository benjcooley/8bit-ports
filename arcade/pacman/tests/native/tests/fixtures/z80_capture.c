/* Presentation only: consume native Z80 output registers, never run game logic.
 * Input: flip byte, six (image,color,row,column) records, 1024 tile bytes,
 * then 1024 color bytes. Output: one upright 224x288 binary PPM image.
 */
#include <cc8b.h>
#define ARCADE_HOST_NO_MAIN
#include "host.c"

static uint8_t capture_input[1u + 6u * 4u + 1024u * 2u];
static uint8_t capture_rgba[ARCADE_WIDTH * ARCADE_HEIGHT * 4u];
static uint8_t capture_rgb[ARCADE_WIDTH * ARCADE_HEIGHT * 3u];

int main(void)
{
    uint8_t slot;
    uint16_t offset;
    uint32_t pixel;
    if (fread(capture_input, 1u, sizeof capture_input, stdin) != sizeof capture_input) {
        fputs("expected 2073 bytes of native video output\n", stderr);
        return 1;
    }
    arcade_game.flip_screen = capture_input[0];
    for (slot = 0u; slot < 6u; ++slot) {
        offset = (uint16_t)(1u + (uint16_t)slot * 4u);
        arcade_sprite_output[slot].image = capture_input[offset];
        arcade_sprite_output[slot].color = capture_input[offset + 1u];
        arcade_sprite_output_pixel[slot].row = capture_input[offset + 2u];
        arcade_sprite_output_pixel[slot].column = capture_input[offset + 3u];
    }
    for (offset = 0u; offset < 1024u; ++offset) {
        ARCADE_VIDEO_WRITE((uint16_t)(0x4000u + offset), capture_input[25u + offset]);
        ARCADE_COLOR_WRITE((uint16_t)(0x4400u + offset), capture_input[1049u + offset]);
    }
    arcade_host_render(capture_rgba);
    for (pixel = 0UL; pixel < 224UL * 288UL; ++pixel) {
        capture_rgb[pixel * 3UL] = capture_rgba[pixel * 4UL];
        capture_rgb[pixel * 3UL + 1UL] = capture_rgba[pixel * 4UL + 1UL];
        capture_rgb[pixel * 3UL + 2UL] = capture_rgba[pixel * 4UL + 2UL];
    }
    if (fputs("P6\n224 288\n255\n", stdout) < 0 ||
        fwrite(capture_rgb, 1u, sizeof capture_rgb, stdout) != sizeof capture_rgb)
        return 2;
    return 0;
}
