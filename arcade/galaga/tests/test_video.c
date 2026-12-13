/* A recording adapter exposes repeated writes that a final RAM image hides. */
#include <assert.h>
#include <stdint.h>

typedef struct {
    uint16_t cell;
    uint8_t color_plane;
    uint8_t value;
} write_t;

static write_t writes[2048];  /* Clear plus score and start-prompt writes. */
static uint16_t count;
static uint8_t tile_ram[1024];

static void record(uint8_t color_plane, uint16_t cell, uint8_t value)
{
    assert(cell < 0x400u);
    assert(count < sizeof writes / sizeof writes[0]);
    if (!color_plane) tile_ram[cell] = value;
    writes[count++] = (write_t){cell, color_plane, value};
}

static unsigned sprites, clears;
static void illustration(uint8_t slot, uint8_t x, uint8_t y, uint8_t image, uint8_t color)
{
    assert(slot == sprites && x == 25u && y == 172u + slot * 24u);
    assert(image == 6u && color == 9u);
    ++sprites;
}

static uint8_t command_id[32], command_value[32], commands;
static uint16_t writes_at_command[32];
static void record_command(uint8_t id, uint8_t value)
{
    assert(commands < 32u);
    writes_at_command[commands] = count;
    command_id[commands] = id;
    command_value[commands++] = value;
}

#define EB_HW_AUDIO_COMMAND record_command
#define EB_HW_SPRITE_WRITE illustration
#define EB_HW_SPRITES_CLEAR() (++clears)
#define EB_HW_TILE_READ(cell) tile_ram[(cell)]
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
    /* Walk through offset zero. The terminator still returns the next
     * board address, even if it is outside the plane. An additional
     * character must fail before it can write to either plane. */
    table[62] = 7u;
    table[63] = 0x41u;
    table[64] = 0x30u;
    table[65] = 0x2fu;
    count = 0u;
    assert(galaga_draw_message(table, 1u, 0x8020u) == 0x7fe0u);
    assert(count == 4u);
    expect(0u, 0u, 0x20u, 10u);
    expect(1u, 1u, 0x20u, 7u);
    expect(2u, 0u, 0u, 0u);
    expect(3u, 1u, 0u, 7u);
    count = 0u;
    assert(galaga_draw_message(table, 1u, 0x8000u) == 0u);
    assert(count == 2u);
    table[63] = 0x2fu;
    count = 0u;
    galaga_start_prompt(table, 2u, 3u);
    assert(sprites == 3u && clears == 0u);
    count = 0u;
    commands = 0u;
    galaga_front.mode = GALAGA_WAIT_START;
    assert(galaga_begin_game(table, 2u) == 0u && clears == 0u);
    assert(commands == 0u);
    galaga_front.mode = GALAGA_PLAYING;
    galaga_begin_game(table, 2u);
    assert(clears == 1u);
    assert(commands == 3u);
    assert(command_id[0] == 23u && command_value[0] == GALAGA_PLAYING);
    assert(command_id[1] == 23u && command_value[1] == 0u);
    assert(command_id[2] == 11u && command_value[2] == 1u);

    count = 0u;
    commands = 0u;
    galaga_front.mode = GALAGA_ATTRACT;
    galaga_front.last_credits = 0u;
    galaga_credit_task(1u);
    assert(commands == 24u);
    for (i = 0u; i < 23u; ++i) {
        assert(command_id[i] == (i < 8u ? i : i + 1u));
        assert(command_value[i] == 0u);
    }
    assert(command_id[23] == GALAGA_SOUND_COIN && command_value[23] == 1u);

    /* A single letter stands in for either stage heading at $8100.
     * Digits follow the regular heading with the current color intact. */
    table[63] = 'A';
    table[64] = '/';
    count = 0u;
    commands = 0u;
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = 99u;
    galaga_announce_stage(table);
    assert(count == 5u && commands == 0u);
    expect(0u, 0u, 0x100u, 10u);
    expect(1u, 1u, 0x100u, 7u);
    expect(2u, 0u, 0xe0u, 1u);
    expect(3u, 0u, 0xc0u, 0u);
    expect(4u, 0u, 0xa0u, 0u);
    /* A challenge retriggers the sound even with a pending request. */
    galaga_front.requests[GALAGA_SOUND_CHALLENGE] = 1u;
    for (i = 0u; i < 2u; ++i) {
        count = 0u;
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = 2u + 4u * i;
        galaga_announce_stage(table);
        assert(count == 2u && commands == i + 1u);
        assert(command_id[i] == 13u && command_value[i] == 1u);
        assert(writes_at_command[i] == count);
    }
    count = 0u;
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = 255u;
    galaga_announce_stage(table);
    assert(count == 3u && commands == 2u);
    expect(2u, 0u, 0xe0u, 0u);
    /* A malformed heading must not put a digit outside the plane. */
    count = 0u;
    table[61] = 0x80u;
    galaga_announce_stage(table);
    assert(count == 2u && commands == 2u);

    /* An unterminated string at the table boundary may write its one
     * character, then must stop without reading beyond the last byte. */
    count = 0u;
    table[0] = 0x0au;
    table[1] = 0x16u;
    table[GALAGA_MESSAGE_BYTES - 2u] = 3u;
    table[GALAGA_MESSAGE_BYTES - 1u] = 'B';
    assert(galaga_draw_message(table, 1u, 0x8200u) == 0u);
    assert(count == 2u);
    expect(0u, 0u, 0x200u, 11u);
    expect(1u, 1u, 0x200u, 3u);
    return 0;
}
