/* Cold-loaded Wildbits K2 adapter, using a clockwise portrait monitor.
 * VICKY draws 256 by 224 cabinet pixels inside a 320 by 240 display.
 * See graphics.py for the matching shapes, tile maps and RAM layout. */
#include <stdint.h>
#include <cc8b.h>

enum {
    IO_PAGE = 1, MASTER = 0xd000, LAYERS = 0xd002, COMPARE = 0xd018,
    TILE_MAP = 0xd200, TILE_SET = 0xd280, OBJECTS = 0xd900, DMA = 0xdf00,
    PS2_INPUT = 0xd642, PS2_STATUS = 0xd644, PENDING = 0xd660,
    SHAPES = 0x6000, SHIELD_ROWS = 0x6200, STRIPS = 0x6300, PATTERNS = 0x6400,
    ATTRACT = 0x7000, GAME_OVER = 0x9000, PLAYFIELD = 0xb000,
    SHIELD_PIXELS = 0xe000, LAST_SHIELD = 0xef00
};

#define BYTE_AT(address) (*(volatile uint8_t *)(address))
#define WORD_AT(address) (*(volatile uint16_t *)(address))

typedef struct {
    uint8_t mode, low, middle, bank;
    uint16_t left, top;
} sprite_t;

static uint8_t used, previous_count;

static void sprite(uint8_t x, uint8_t y, uint8_t shape, uint8_t width)
{
    volatile sprite_t *slot = (volatile sprite_t *)OBJECTS + used;
    uint16_t base = ((const uint16_t *)PATTERNS)[shape];
    uint8_t image = BYTE_AT(base + BYTE_AT(STRIPS + y));
    ++used;
    /* The VICKY origin is 32 dots above and left of the visible area.
     * Shape columns become reversed rows. Each is eight dots tall. */
    slot->left = 312u - y;
    slot->top = 264u - width - x;
    if (width < 8u) {
        slot->low = image << 6;
        slot->middle = 128u + (image >> 2);
        slot->bank = 1u;
        slot->mode = 0x61u;
    } else {
        slot->low = 0u;
        slot->bank = 2u;
        if (width == 16u) {
            slot->middle = image;
            slot->mode = 0x41u;
        } else {
            slot->middle = 64u + (image << 2);
            slot->mode = 1u;
        }
    }
}

/* Each shape has a unique low byte, including the saucer at $1d64.
 * Keep ordered events independent of the scanline clock. */
static void sound_event(uint8_t event, uint8_t value);
#define INV_ASSET(offset) (((const uint8_t *)SHAPES)[(offset) - 0x1c00u])
#define INV_DRAW(x,y,offset,width) sprite(x, y, (uint8_t)(offset), width)
#define INV_SOUND(event,value) sound_event(event, value)
#include "../space_invaders_arcade.c"
#include "sound.c"

static uint16_t screen, high_score;
static uint8_t wave;

static void setup_display(void)
{
    static const uint8_t palette[16] = {
        0,0,0,0, 255,255,255,0, 114,255,85,0, 80,80,255,0
    };
    uint8_t i;
    BYTE_AT(IO_PAGE) = 1u;
    for (i = 0u; i < 16u; ++i) BYTE_AT(0xd000u + i) = palette[i];
    BYTE_AT(IO_PAGE) = 0u;
    BYTE_AT(TILE_SET + 2u) = 1u;
    WORD_AT(TILE_SET + 4u) = SHIELD_PIXELS;
    BYTE_AT(TILE_MAP + 4u) = 40u;
    BYTE_AT(TILE_MAP + 6u) = 30u;
    BYTE_AT(TILE_MAP) = 0x11u;
    WORD_AT(LAYERS) = 4u;
    BYTE_AT(MASTER) = 0x34u;
    BYTE_AT(COMPARE) = 1u;
}

/* The template restores all 60 tiles and the 88 comparison words.
 * After that only a hit writes new pixels, even with all aliens active. */
static void restore_shields(void)
{
    BYTE_AT(DMA) = 1u;
    WORD_AT(DMA + 4u) = 0x4000u;
    BYTE_AT(DMA + 6u) = 1u;
    WORD_AT(DMA + 8u) = SHIELD_PIXELS;
    BYTE_AT(DMA + 10u) = 0u;
    WORD_AT(DMA + 12u) = 4016u;
    BYTE_AT(DMA + 14u) = 0u;
    BYTE_AT(DMA) = 0x81u;
    while (BYTE_AT(DMA + 1u) & 0x80u) {}
    BYTE_AT(DMA) = 0u;
}

static void update_shields(void)
{
    uint8_t i;
    for (i = 0u; i < 88u; ++i) {
        uint16_t bits = shield[i];
        if (((uint16_t *)LAST_SHIELD)[i] != bits) {
            uint16_t start = ((const uint16_t *)SHIELD_ROWS)[i];
            uint8_t j = 8u;
            ((uint16_t *)LAST_SHIELD)[i] = bits;
            do {
                --j;
                BYTE_AT(start + 64u + j) = (bits & 1u) << 1;
                BYTE_AT(start + j) = (bits >> 7) & 2u;
                bits >>= 1;
            } while (j);
        }
    }
}

/* Going one character to the right on the portrait monitor advances
 * one row upwards in the 40-column map. Digits occupy tiles 1..10. */
#define CELL(x,y) ((28u - (x)) * 80u + (35u - (y)) * 2u)
static void number(uint16_t cell, uint16_t value, uint8_t digits)
{
    static const uint16_t place[4] = {1, 10, 100, 1000};
    do {
        uint8_t glyph = 1u;
        uint16_t step = place[--digits];
        while (value >= step) {
            value -= step;
            ++glyph;
        }
        BYTE_AT(screen + cell) = glyph;
        cell -= 80u;
    } while (digits);
}

static void display(void)
{
    uint8_t i;
    uint16_t cell = CELL(2u,1u);
    if (invaders.mode == INV_PLAYING) {
        if (screen != PLAYFIELD || wave != invaders.wave) {
            restore_shields();
            wave = invaders.wave;
        }
        screen = PLAYFIELD;
        update_shields();
    } else {
        screen = invaders.mode == INV_OVER ? GAME_OVER : ATTRACT;
        if (invaders.credits) screen += 4096u;
    }
    for (i = used; i < previous_count; ++i)
        BYTE_AT(OBJECTS + ((uint16_t)i << 3)) = 0u;
    previous_count = used;
    if (invaders.score > high_score) high_score = invaders.score;
    number(CELL(2u,29u), invaders.score, 4u);
    number(CELL(12u,29u), high_score, 4u);
    number(CELL(0u,1u), invaders.lives, 1u);
    number(CELL(24u,1u), invaders.credits, 2u);
    for (i = 1u; i < 4u; ++i) {
        BYTE_AT(screen + cell) = i < invaders.lives ? 11u : 0u;
        BYTE_AT(screen + cell - 80u) = i < invaders.lives ? 12u : 0u;
        cell -= 160u;
    }
    WORD_AT(TILE_MAP + 1u) = screen;
}

/* PS/2 prefixes can cross refreshes. Keep alternate controls independent
 * and latch short taps even when a break arrives during the same poll. */
static uint8_t extended, released, held, alternate, paused, restart, switches;

static uint8_t controls(void)
{
    uint8_t taps = 0u;
    while (!(BYTE_AT(PS2_STATUS) & 1u)) {
        uint8_t key = BYTE_AT(PS2_INPUT);
        uint8_t action = 0u;
        uint8_t second = 0u;
        if (key == 0xe0u) { extended = 1u; continue; }
        if (key == 0xf0u) { released = 1u; continue; }
        if (extended) {
            if (key == 0x6bu) action = INV_LEFT;
            if (key == 0x74u) action = INV_RIGHT;
        } else if (key == 0x29u) action = INV_FIRE;
        else if (key == 0x2eu) action = INV_COIN;
        else if (key == 0x16u) action = INV_START;
        else if (key == 0x1cu) second = INV_LEFT;
        else if (key == 0x23u) second = INV_RIGHT;
        else if (key == 0x5au) second = INV_START;
        else if (key == 0x4du || key == 0x2du) {
            uint8_t bit = key == 0x4du ? 1u : 2u;
            if (released) switches &= (uint8_t)~bit;
            else if (!(switches & bit)) {
                switches |= bit;
                if (bit == 1u) paused ^= 1u;
                else restart = 1u;
            }
        }
        if (released) {
            held &= (uint8_t)~action;
            alternate &= (uint8_t)~second;
        } else {
            held |= action;
            alternate |= second;
            taps |= action | second;
        }
        extended = released = 0u;
    }
    return held | alternate | taps;
}

static void reset_game(void)
{
    paused = restart = used = 0u;
    high_score = 0u;
    invaders_reset();
    sound_reset();
    display();
}

void k2_game(void)
{
    setup_display();
    setup_sound();
    reset_game();
    WORD_AT(BIAS) = 240u;
    BYTE_AT(PENDING) = 2u;
    for (;;) {
        uint8_t buttons;
        while (!(BYTE_AT(PENDING) & 2u)) {}
        BYTE_AT(PENDING) = 2u;
        buttons = controls();
        BYTE_AT(HOLD) = paused;
        if (restart) reset_game();
        else if (!paused) {
            used = 0u;
            invaders_frame(buttons);
            display();
        }
    }
}
