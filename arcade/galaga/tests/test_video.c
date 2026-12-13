/* A write-only adapter exposes repeated writes that a final RAM image hides. */
#include <assert.h>
#include <stdint.h>

typedef struct {
    uint16_t cell;
    uint8_t color_plane;
    uint8_t value;
} write_t;

static write_t writes[2048];  /* Clear plus score and start-prompt writes. */
static uint16_t count;

static void record(uint8_t color_plane, uint16_t cell, uint8_t value)
{
    assert(cell < 0x400u);
    assert(count < sizeof writes / sizeof writes[0]);
    writes[count++] = (write_t){cell, color_plane, value};
}

static unsigned sprites, clears;
static void illustration(uint8_t slot, uint8_t x, uint8_t y, uint8_t image, uint8_t color)
{
    assert(slot == sprites && x == 25u && y == 172u + slot * 24u);
    assert(image == 6u && color == 9u);
    ++sprites;
}

#define EB_HW_SPRITE_WRITE illustration
#define EB_HW_SPRITES_CLEAR() (++clears)
#define EB_HW_TILE_WRITE(cell, value) record(0u, (cell), (value))
#define EB_HW_COLOR_WRITE(cell, value) record(1u, (cell), (value))
#include "../galaga_arcade.c"

static void expect(uint16_t event, uint8_t color_plane, uint16_t cell, uint8_t value)
{
    assert(event < count);
    assert(writes[event].color_plane == color_plane);
    assert(writes[event].cell == cell);
    assert(writes[event].value == value);
}

int main(void)
{
    uint16_t i;
    galaga_clear_screen();
    assert(count == 2 * 0x380 + 64);
    for (i = 0u; i < 0x380u; ++i) {
        expect(i, 0u, 0x40u + i, 0x24u);
        expect(0x380u + i, 1u, 0x40u + i, 0u);
    }
    /* The first band overwrites the last color cell of the previous fill. */
    for (i = 0u; i < 64u; ++i)
        expect(0x700u + i, 1u, 0x3bfu + i, i < 32u ? 4u : 0x4eu);

    count = 0u;
    galaga_credit_task(0x08u);
    assert(count == 8u);
    expect(6u, 0u, 0x35u, 8u);
    expect(7u, 0u, 0x34u, 0x24u);

    count = 0u;
    galaga_credit_task(0x42u);
    assert(count == 9u);
    expect(6u, 0u, 0x35u, 4u);
    expect(7u, 0u, 0x34u, 2u);
    expect(8u, 0u, 0x33u, 0x24u);
    /* Three empty captions use the same valid table pointer. */
    uint8_t table[GALAGA_MESSAGE_BYTES] = {0};
    for (i = 0u; i < 30u; ++i) {
        table[2u * i] = 0x2fu;
        table[2u * i + 1u] = 0x14u;
    }
    table[61] = 0x81u;
    table[63] = 0x2fu;
    count = 0u;
    galaga_start_prompt(table, 2u, 3u);
    assert(sprites == 3u && clears == 0u);
    count = 0u;
    galaga_front.mode = GALAGA_WAIT_START;
    assert(galaga_begin_game(table, 2u) == 0u && clears == 0u);
    galaga_front.mode = GALAGA_PLAYING;
    galaga_begin_game(table, 2u);
    assert(clears == 1u);
    return 0;
}
