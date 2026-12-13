/* Desktop scrolling layers. The local archive supplies the maps, paired
 * graphics chips and ten RGB444 palettes in ascending palette order.
 * Keep the board's column-major layout out of the portable game. */
static uint8_t layer_maps[2][2][65536];
static uint8_t layer_tiles[6][2][131072];
static uint32_t layer_colors[10][256];

static int load_layers(FILE *stream)
{
    uint8_t rgb[2];
    if (fread(layer_maps, sizeof layer_maps, 1, stream) != 1 ||
        fread(layer_tiles, sizeof layer_tiles, 1, stream) != 1) return 0;
    for (unsigned bank = 0; bank < 10; ++bank) {
        for (unsigned pen = 0; pen < 256; ++pen) {
            if (fread(rgb, 2, 1, stream) != 1) return 0;
            layer_colors[bank][pen] = 0xff000000u |
                (((uint32_t)rgb[0] & 15u) << 16) * 17u |
                (((uint32_t)rgb[1] & 240u) << 4) * 17u | (rgb[1] & 15u) * 17u;
        }
    }
    return 1;
}

/* Each chip stores two color planes. Tiles have two 8x16 halves with
 * two bytes per scanline. The separate map chips pair color with the
 * low tile byte, and axis flips with the high tile byte. */
static unsigned layer_pen(unsigned layer, unsigned x, unsigned y)
{
    unsigned cell = (((x >> 4) & 2047u) * 16 + (y >> 4)) * 2;
    const uint8_t *low = &layer_maps[layer][0][cell];
    const uint8_t *high = &layer_maps[layer][1][cell];
    unsigned tile = low[1] | ((unsigned)high[1] << 8);
    unsigned bank = (layer ? 4u : 0u) + (tile >> 11);
    if (bank >= (layer ? 6u : 4u) || low[0] >= 16u) return 15;
    if (high[0] & 1u) x ^= 15;
    if (high[0] & 2u) y ^= 15;
    unsigned at = (tile & 2047u) * 64 + (x & 8u) * 4 + (y & 15u) * 2 + ((x >> 2) & 1u);
    unsigned shift = 3u - (x & 3u);
    unsigned a = layer_tiles[bank][0][at] >> shift;
    unsigned b = layer_tiles[bank][1][at] >> shift;
    return low[0] * 16u + (a & 1u) * 8u + (a & 16u) / 4u + (b & 1u) * 2u + (b >> 4 & 1u);
}

static uint32_t layer_draw(unsigned x, unsigned y, unsigned scroll_a, unsigned scroll_b,
                           unsigned mask, unsigned palette_a, unsigned palette_b)
{
    /* Visible rectangle in the 512x256 logical display. A's pen 15
     * reveals the distant layer. The HUD is composited by the caller. */
    x += 64;
    y += 16;
    if ((mask & 0x40u) && palette_a < 10) {
        unsigned ink = layer_pen(0, x + scroll_a, y);
        if ((ink & 15u) != 15u) return layer_colors[palette_a][ink];
    }
    if ((mask & 0x20u) && palette_b < 10)
        return layer_colors[palette_b][layer_pen(1, x + scroll_b, y)];
    return 0xff000000u;
}
