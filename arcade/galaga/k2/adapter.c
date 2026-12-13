/* K2 cold-load adapter. The board is mounted sideways. VICKY displays
 * 288 by 224 dots centered in 320 by 240. Turn the monitor clockwise.
 * Keep the arcade core and its 16-bit tile offsets unchanged. */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw.h>

enum {
    IO_PAGE = 1, MASTER = 0xd000, LAYERS = 0xd002, COMPARE = 0xd018,
    TILE_MAP = 0xd200, TILE_SET = 0xd280, OBJECTS = 0xd900,
    PS2_INPUT = 0xd642, PS2_STATUS = 0xd644, PENDING = 0xd660, DMA = 0xdf00,
    MESSAGES = 0x6000, COLORS = 0x6300, PALETTES = 0x6400,
    CELLS = 0x6800, BLANK_ROW = 0x7000, SCREEN = 0x8000
};

#define BYTE_AT(address) (*(volatile uint8_t *)(address))
#define WORD_AT(address) (*(volatile uint16_t *)(address))

/* The map is also the game's readable tile RAM. Only the outer two rows
 * at each end have a different layout. The loader resolves it once. */
#define CELL_ADDRESS(cell) (((const uint16_t *)CELLS)[cell])
#define EB_HW_TILE_READ(cell) BYTE_AT(CELL_ADDRESS(cell))
#define EB_HW_TILE_WRITE(cell, tile) (BYTE_AT(CELL_ADDRESS(cell)) = (tile))
#define EB_HW_COLOR_WRITE(cell, ink) (BYTE_AT(CELL_ADDRESS(cell) + 1u) = ((const uint8_t *)COLORS)[(ink) & 63u])

/* Repeat one row of blank tile/ink pairs. Skip the scores and reserves
 * on each end. A CPU pass over both planes takes more than a refresh. */
static void clear_interior(void)
{
    BYTE_AT(DMA) = 3u;
    WORD_AT(DMA + 4u) = BLANK_ROW;
    BYTE_AT(DMA + 6u) = 0u;
    WORD_AT(DMA + 8u) = SCREEN + 2u * (40u + 4u);
    BYTE_AT(DMA + 10u) = 0u;
    WORD_AT(DMA + 12u) = 64u;
    WORD_AT(DMA + 14u) = 28u;
    WORD_AT(DMA + 16u) = 0u;
    WORD_AT(DMA + 18u) = 80u;
    BYTE_AT(DMA) = 0x83u;
    while (BYTE_AT(DMA + 1u) & 0x80u) {}
    BYTE_AT(DMA) = 0u;
}
#define GALAGA_CLEAR_INTERIOR() clear_interior()

#include "../galaga_arcade.c"

static void setup_display(void)
{
    uint8_t i;
    BYTE_AT(IO_PAGE) = 1u;
    /* Only 64 entries per CLUT are in use, in BGRx order. */
    i = 0u;
    do {
        BYTE_AT(0xd000u + i) = BYTE_AT(PALETTES + i);
        BYTE_AT(0xd400u + i) = BYTE_AT(PALETTES + 256u + i);
        BYTE_AT(0xd800u + i) = BYTE_AT(PALETTES + 512u + i);
        BYTE_AT(0xdc00u + i) = BYTE_AT(PALETTES + 768u + i);
        ++i;
    } while (i);
    BYTE_AT(IO_PAGE) = 0u;
    /* Eight linear sets of 128 eight-dot characters in bank one. */
    for (i = 0u; i < 32u; i += 4u) {
        BYTE_AT(TILE_SET + i + 1u) = i << 3;
        BYTE_AT(TILE_SET + i + 2u) = 1u;
    }
    WORD_AT(TILE_MAP + 1u) = SCREEN;
    BYTE_AT(TILE_MAP + 4u) = 40u;
    BYTE_AT(TILE_MAP + 6u) = 30u;
    BYTE_AT(TILE_MAP) = 0x11u;
    BYTE_AT(LAYERS) = 4u;
    BYTE_AT(MASTER) = 0x34u;
    /* Poll the line-zero event with IRQs masked. */
    BYTE_AT(COMPARE) = 1u;
}

/* The higher arcade slot wins an overlap. VICKY gives priority to the
 * lower number, so fill its records backwards. Tile pixels win over both.
 * All four reflections of a small object are packed ahead of time. */
typedef struct {
    uint8_t mode, low, middle, bank;
    uint16_t left, top;
} k2_sprite_t;

static void publish_sprites(void)
{
    volatile k2_sprite_t *record = (volatile k2_sprite_t *)OBJECTS + 64u;
    uint8_t slot = 0u;
    do {
        uint8_t x = galaga_prompt.position[slot];
        --record;
        if (!x) record->mode = 0u;
        else {
            uint8_t next = slot + 1u;
            uint8_t flags = galaga_prompt.attributes[slot];
            uint8_t code = galaga_prompt.code_color[slot] & 127u;
            uint8_t group = galaga_prompt.code_color[next] & 15u;
            uint8_t mode = 9u | ((group & 3u) << 1);
            uint16_t y = (uint16_t)galaga_prompt.position[next]
                       + ((uint16_t)(galaga_prompt.attributes[next] & 3u) << 8);
            /* Positions include the K2's 32-dot origin, centering and
             * the arcade's -17/-40 biases. Rotation exchanges the axes. */
            record->left = y + 8u;
            if (flags & 8u) {
                /* Blast and points images are wide. The shorter points
                 * graphics are padded on the right of the rotated square. */
                record->top = x > 241u ? 505u - x : 249u - x;
                record->middle = (code - 0x38u) << 2;
                record->bank = 16u + (group >> 2);
            } else {
                record->top = 265u - x;
                record->middle = code | (flags << 7);
                record->bank = 8u + ((group & 12u) >> 1) + ((flags & 2u) >> 1);
                mode |= 0x40u;
            }
            record->mode = mode;
        }
        slot += 2u;
    } while (slot != 128u);
}

/* Latch set-2 make/break sequences across polls. A fast Space tap still
 * requests a shot. Do not spend a coin on the tick which inserted it. */
static CC8B_HOT uint8_t extended, released, held, switches_held, credits;
static uint8_t switches[16], head, queued;

static void reset_game(void)
{
    credits = queued = head = 0u;
    galaga_reset();
}

static void cabinet_key(uint8_t bit, uint8_t cost)
{
    if (released) switches_held &= (uint8_t)~bit;
    else if (!(switches_held & bit)) {
        switches_held |= bit;
        if (queued < 16u) {
            switches[(head + queued) & 15u] = cost;
            ++queued;
        }
    }
}

static uint8_t read_controls(void)
{
    uint8_t tap = 0u;
    while (!(BYTE_AT(PS2_STATUS) & 1u)) {
        uint8_t key = BYTE_AT(PS2_INPUT);
        uint8_t action = 0u;
        if (key == 0xe0u) { extended = 1u; continue; }
        if (key == 0xf0u) { released = 1u; continue; }
        if (extended) {
            if (key == 0x6bu) action = EB_ACTION_LEFT;
            if (key == 0x74u) action = EB_ACTION_RIGHT;
        } else if (key == 0x29u) {
            action = EB_ACTION_PRIMARY;
            if (!released) tap = action;
        } else if (key == 0x2eu) cabinet_key(1u, 0u);
        else if (key == 0x16u) cabinet_key(2u, 1u);
        else if (key == 0x1eu) cabinet_key(4u, 2u);
        else if (key == 0x2du && !released) reset_game();
        if (released) held &= (uint8_t)~action;
        else held |= action;
        extended = released = 0u;
    }
    if (queued) {
        uint8_t cost = switches[head];
        head = (head + 1u) & 15u;
        --queued;
        if (!cost) {
            if (credits < 0x99u) credits = eb_bcd_add8(credits, 1u);
        } else if (galaga_front.mode == GALAGA_WAIT_START && cost <= credits) {
            if ((credits & 15u) < cost) credits -= 6u;
            credits -= cost;
        }
    }
    return held | tap;
}

void k2_game(void)
{
    uint8_t actions;
    setup_display();
    reset_game();
    BYTE_AT(PENDING) = 2u;
    for (;;) {
        while (!(BYTE_AT(PENDING) & 2u)) {}
        BYTE_AT(PENDING) = 2u;
        actions = read_controls();
        publish_sprites();
        galaga_frame((const uint8_t *)MESSAGES, credits, actions);
    }
}
