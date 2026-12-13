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
    MESSAGES = 0x8000, COLORS = 0x8300, PALETTES = 0x8400,
    CELLS = 0x9000, BLANK_ROW = 0x8800, SCREEN = 0x9800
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

#define SOUND_TABLE ((const uint8_t *)0xa200u)
#include "../sound.h"
#include "../galaga_arcade.c"
#include "../starfield.h"
#include "../preview/finish.h"

/* Each rear layer reads one of two 320-dot strips. The strip maps
 * begin at $30000, $30800, $31000 and $31800. Scrolling to the left
 * in map coordinates moves the stars down on a clockwise monitor. */
enum { STAR_NEAR = 0xd20c, STAR_FAR = 0xd218 };

static void setup_star_layer(uint16_t layer)
{
    BYTE_AT(layer + 3u) = 3u;
    BYTE_AT(layer + 4u) = 40u;
    BYTE_AT(layer + 6u) = 15u;
    BYTE_AT(layer) = 1u;
}

static void publish_stars(void)
{
    uint8_t banks = star_banks();
    /* The opaque side margin occupies 16 dots before the first cell. */
    uint16_t offset = 624u - star_scroll;
    if (offset >= 320u) offset -= 320u;
    BYTE_AT(STAR_NEAR + 2u) = (banks & 1u) << 3;
    BYTE_AT(STAR_FAR + 2u) = 16u + ((banks & 2u) << 2);
    WORD_AT(STAR_NEAR + 8u) = offset;
    WORD_AT(STAR_FAR + 8u) = offset;
    advance_stars();
}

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
    setup_star_layer(STAR_NEAR);
    setup_star_layer(STAR_FAR);
    WORD_AT(LAYERS) = 0x0654u;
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
                record->middle = (code - 0x20u) << 2;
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
static CC8B_BSS uint8_t extended, released, held, switches_held, credits;
static uint8_t switches[16], head, queued;

/* Send both chips the same three parts. The PSG has fixed square waves,
 * so use the closest divider to each original note and a quieter setting
 * for the sustained formation tone. Muting leaves oscillator phase alone. */
enum { PSG = 0xd608, RASTER_HIGH = 0xd01b };
static uint8_t last_note[3], last_gain[3];

static void update_sound(void)
{
    static const uint8_t gain[16] = {
        15u, 14u, 13u, 12u, 11u, 10u, 9u, 9u, 8u, 7u, 7u, 6u, 6u, 5u, 5u, 5u
    };
    uint8_t i;
    sound_tick();
    /* The fourth PSG channel has three fixed white-noise rates. */
    if (audio_blast == 80u) BYTE_AT(PSG) = 0xe4u;
    if (audio_blast == 68u) BYTE_AT(PSG) = 0xe5u;
    if (audio_blast == 48u) BYTE_AT(PSG) = 0xe6u;
    if (!(audio_blast & 7u)) BYTE_AT(PSG) = 0xffu - (audio_blast >> 3);
    for (i = 0u; i < 3u; ++i) {
        uint8_t latch = 0x80u | (i << 5);
        /* A zero WSG step holds DC. PSG period zero would play a bass
         * note instead, so silence this part of the results canon. */
        uint8_t level = audio_pitch[i] ? gain[audio_volume[i]] : 15u;
        if (!i && !audio_playing[i] && level < 15u) level = 12u;
        if (level != 15u && last_note[i] != audio_pitch[i]) {
            uint16_t divider = sound_word(PSG_DIVIDERS + 2u * audio_pitch[i]);
            BYTE_AT(PSG) = latch | (divider & 15u);
            BYTE_AT(PSG) = divider >> 4;
            last_note[i] = audio_pitch[i];
        }
        if (last_gain[i] != level) {
            BYTE_AT(PSG) = latch | 0x10u | level;
            last_gain[i] = level;
        }
    }
}

static void reset_game(void)
{
    credits = queued = head = 0u;
    sound_reset();
    BYTE_AT(PSG) = 0x9fu;
    BYTE_AT(PSG) = 0xbfu;
    BYTE_AT(PSG) = 0xdfu;
    BYTE_AT(PSG) = 0xffu;
    last_gain[0] = last_gain[1] = last_gain[2] = 15u;
    reset_stars();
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
    uint8_t second_half = 0u;
    setup_display();
    reset_game();
    BYTE_AT(PENDING) = 2u;
    for (;;) {
        /* The arcade sound processor advances twice per display refresh.
         * Schedule its second pass inside the existing line-zero wait. */
        while (!(BYTE_AT(PENDING) & 2u)) {
            if (second_half && BYTE_AT(RASTER_HIGH)) {
                update_sound();
                second_half = 0u;
            }
        }
        BYTE_AT(PENDING) = 2u;
        actions = read_controls();
        publish_stars();
        publish_sprites();
        galaga_frame((const uint8_t *)MESSAGES, credits, actions);
        preview_finish();
        update_sound();
        second_half = 1u;
    }
}
