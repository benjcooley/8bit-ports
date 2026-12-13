/* Bare-metal Wildbits K2. Center the arcade's 288 x 224 scanout in a
 * 320 x 240 tilemap. Mount the display clockwise for upright controls. */
#include <stdint.h>
#include <cc8b.h>

/* Keep the full board index and ink including the sixteen hidden cells.
 * The low five ink bits are already the combined tile set and CLUT. */
#define EB_HW_TILE_ADDR(cell) (CELLS + ((cell) << 1))
#define EB_HW_TILE_READ_AT(addr) BYTE_AT(addr)
#define EB_HW_TILE_WRITE_AT(addr, tile) (BYTE_AT(addr) = (tile))
#define EB_HW_COLOR_ADDR(cell) (CELLS + 1u + ((cell) << 1))
#define EB_HW_COLOR_READ_AT(addr) BYTE_AT(addr)
#define EB_HW_COLOR_WRITE_AT(addr, ink) (BYTE_AT(addr) = (ink))

#include <cc8b_hw.h>

enum {
    IO_PAGE = 1, MASTER = 0xd000, LAYERS = 0xd002, LINE_COMPARE = 0xd018,
    MAP = 0xd200, TILE_SET = 0xd280, SPRITES = 0xd900, DMA = 0xdf00,
    PS2_INPUT = 0xd642, PS2_STATUS = 0xd644, PENDING = 0xd660,
    TIMER = 0xd650, IRQ_MASK = 0xd66c, PSG = 0xd608, STEREO = 0xd6a1,
    COLORS = 0x8800, SPRITE_BANK = 0x8c00, SPRITE_MODE = 0x8c20,
    CELLS = 0x9000, BACKGROUND = 0x9800, MAZE = 0xa000, FRAME = 0xb000,
    /* The mixer interrupt has its own direct page space below cc8b. */
    STAGED = 0x20, PUBLISH = 0x2c,
    PITCH = 2 * EB_HW_TILE_STRIDE(40u)
};
#define BYTE_AT(address) (*(volatile uint8_t *)(address))
#define WORD_AT(address) (*(volatile uint16_t *)(address))

/* A one-byte-wide DMA rectangle fills one half of the interleaved map
 * without disturbing the other. Stride two advances to the next pair. */
static void fill_plane(uint16_t address, uint16_t count, uint8_t value)
{
    BYTE_AT(DMA) = 7u;
    BYTE_AT(DMA + 1u) = value;
    WORD_AT(DMA + 8u) = address;
    WORD_AT(DMA + 12u) = 1u;
    WORD_AT(DMA + 14u) = count;
    WORD_AT(DMA + 18u) = 2u;
    BYTE_AT(DMA) = 0x87u;
    while (BYTE_AT(DMA + 1u) & 0x80u) {}
    BYTE_AT(DMA) = 0u;
}
#define ARCADE_TILE_FILL(cell, n, tile) fill_plane(EB_HW_TILE_ADDR(cell), n, tile)
#define ARCADE_COLOR_FILL(cell, n, ink) fill_plane(EB_HW_COLOR_ADDR(cell), n, ink)

/* Command 2 always follows a full clear and the initial maze palette.
 * Restore both planes with one copy. The packer verifies neither this
 * background nor the blank interior contains a pellet to erase. */
static void restore_background(void)
{
    BYTE_AT(DMA) = 1u;
    WORD_AT(DMA + 4u) = BACKGROUND;
    WORD_AT(DMA + 8u) = CELLS + 128u;
    WORD_AT(DMA + 12u) = 1792u;
    BYTE_AT(DMA + 14u) = 0u;
    BYTE_AT(DMA) = 0x81u;
    while (BYTE_AT(DMA + 1u) & 0x80u) {}
    BYTE_AT(DMA) = 0u;
}

static void restore_dots(const uint8_t *saved, const uint8_t *energizers)
{
    uint8_t bits;
#include "dots.h"
    EB_HW_TILE_WRITE(0x064u, energizers[0]);
    EB_HW_TILE_WRITE(0x078u, energizers[1]);
    EB_HW_TILE_WRITE(0x384u, energizers[2]);
    EB_HW_TILE_WRITE(0x398u, energizers[3]);
}

#define ARCADE_RESTORE_MAZE() restore_background()
#define ARCADE_RESTORE_DOTS() restore_dots(arcade_game.pellet_bits, arcade_game.energizer_tiles)
#define ARCADE_ERASE_DOTS() ((void)0)

static void map_setup(uint8_t layer, uint16_t base)
{
    WORD_AT(MAP + layer + 1u) = base;
    BYTE_AT(MAP + layer + 4u) = PITCH / 2u;
    BYTE_AT(MAP + layer + 6u) = 30u;
    BYTE_AT(MAP + layer) = 0x11u;
}

static void display_setup(void)
{
    uint8_t i = 0u;
    BYTE_AT(IO_PAGE) = 1u;
    do {
        BYTE_AT(0xd000u + i) = BYTE_AT(COLORS + i);
        BYTE_AT(0xd400u + i) = BYTE_AT(COLORS + 256u + i);
        BYTE_AT(0xd800u + i) = BYTE_AT(COLORS + 512u + i);
        BYTE_AT(0xdc00u + i) = BYTE_AT(COLORS + 768u + i);
        ++i;
    } while (i != 0u);
    BYTE_AT(IO_PAGE) = 0u;
    /* Eight linear 16 KiB character sets in banks one and two. */
    for (i = 0u; i < 32u; i += 4u) {
        BYTE_AT(TILE_SET + i + 1u) = i << 4;
        BYTE_AT(TILE_SET + i + 2u) = 1u + (i >> 4);
    }
    map_setup(0u, FRAME);
    map_setup(12u, MAZE);
    WORD_AT(LAYERS) = 0x54u;
    BYTE_AT(MASTER) = 0x34u;
    BYTE_AT(LINE_COMPARE) = 1u;
}

static void copy_rows(uint16_t cell, uint16_t target)
{
    WORD_AT(DMA + 4u) = EB_HW_TILE_ADDR(cell);
    WORD_AT(DMA + 8u) = target;
    BYTE_AT(DMA) = 0x83u;
    while (BYTE_AT(DMA + 1u) & 0x80u) {}
    BYTE_AT(DMA) = 3u;
}

/* Transpose the four edge rows into columns in front of the sprites.
 * They also clip wrapped sprites. The maze itself sits behind the actors. */
static void display_commit(void)
{
    BYTE_AT(DMA) = 3u;
    WORD_AT(DMA + 12u) = 64u;
    WORD_AT(DMA + 14u) = 28u;
    WORD_AT(DMA + 16u) = 64u;
    WORD_AT(DMA + 18u) = PITCH;
    copy_rows(64u, MAZE + PITCH + 8u);
    WORD_AT(DMA + 12u) = 2u;
    WORD_AT(DMA + 16u) = 2u;
    copy_rows(962u, FRAME + PITCH + 4u);
    copy_rows(994u, FRAME + PITCH + 6u);
    copy_rows(2u, FRAME + PITCH + 72u);
    copy_rows(34u, FRAME + PITCH + 74u);
    BYTE_AT(DMA) = 0u;
}

/* Six independent records. Smaller slot numbers win on both machines.
 * Each page holds a 16 x 16 image with both reflection bits applied. */
static void sprite_write(uint8_t slot, uint8_t row, uint8_t column, uint8_t pose, uint8_t ink)
{
    uint16_t address = SPRITES + ((uint16_t)slot << 3);
    ink &= 31u;
    BYTE_AT(address + 2u) = pose;
    BYTE_AT(address + 3u) = BYTE_AT(SPRITE_BANK + ink);
    WORD_AT(address + 4u) = 320u - column;
    WORD_AT(address + 6u) = (slot < 2u ? 10u : 9u) + (uint16_t)row;
    BYTE_AT(address) = BYTE_AT(SPRITE_MODE + ink);
    /* A copy 256 dots earlier covers the board's vertical wrap. */
    address += 48u;
    if (column < 16u) {
        BYTE_AT(address + 2u) = pose;
        BYTE_AT(address + 3u) = BYTE_AT(SPRITE_BANK + ink);
        WORD_AT(address + 4u) = 64u - column;
        WORD_AT(address + 6u) = (slot < 2u ? 10u : 9u) + (uint16_t)row;
        BYTE_AT(address) = BYTE_AT(SPRITE_MODE + ink);
    } else BYTE_AT(address) = 0u;
}
#define EB_HW_SPRITE_WRITE sprite_write

/* 96 kHz, 20-bit board phases become 10.5 kHz, 24-bit phases.
 * Multiply the original step by 1024/7 using two base-256 divisions.
 * Only the low 24 bits of the result advance our phase. */
static void voice_write(uint8_t channel, uint8_t wave, uint32_t step, uint8_t volume)
{
    static const uint16_t fraction[7] = {0u, 146u, 293u, 439u, 585u, 731u, 878u};
    uint8_t address = STAGED + (channel << 2);
    uint8_t high, low, remainder;
    WORD_AT(0xde04u) = 7u;
    WORD_AT(0xde06u) = (uint16_t)(step >> 8);
    high = BYTE_AT(0xde14u);
    remainder = BYTE_AT(0xde16u);
    BYTE_AT(0xde07u) = remainder;
    BYTE_AT(0xde06u) = (uint8_t)step;
    low = BYTE_AT(0xde14u);
    remainder = BYTE_AT(0xde16u);
    WORD_AT(address) = ((uint16_t)low << 10) | fraction[remainder];
    BYTE_AT(address + 2u) = (high << 2) | (low >> 6);
    BYTE_AT(address + 3u) = (wave << 4) | volume;
}
#define EB_HW_VOICE_WRITE voice_write
#define EB_HW_AUDIO_COMMIT() (BYTE_AT(PUBLISH) = 1u)

static void sound_setup(void)
{
    BYTE_AT(STEREO) &= 0xfbu;
    BYTE_AT(PSG) = 0x9fu;
    BYTE_AT(PSG) = 0xbfu;
    BYTE_AT(PSG) = 0xdfu;
    BYTE_AT(PSG) = 0xffu;
    BYTE_AT(TIMER) = 2u;
    WORD_AT(TIMER + 5u) = 2400u; /* 25.2 MHz / 2400, three scanlines */
    BYTE_AT(TIMER + 7u) = 0u;
    BYTE_AT(TIMER + 4u) = 1u;
    BYTE_AT(PENDING) = 0x10u;
    BYTE_AT(IRQ_MASK) = 0xefu;
    BYTE_AT(TIMER) = 9u;
}

static CC8B_BSS uint8_t arrows, letters, cabinet_keys, practice;
#define ARCADE_INVINCIBLE practice
#define EB_HW_ACTIONS(player) (arrows | letters)
#define EB_HW_SYSTEM() cabinet_keys
#include "../pacman_arcade.c"

/* Set-2 make/break codes can straddle polls. Keep directions separate so
 * releasing a letter does not release an arrow held by the other hand. */
static void read_controls(void)
{
    static uint8_t extended, released, reboot_key, practice_key;
    while (!(BYTE_AT(PS2_STATUS) & 1u)) {
        uint8_t key = BYTE_AT(PS2_INPUT);
        uint8_t action = 0u;
        uint8_t button = 0u;
        if (key == 0xe0u) { extended = 1u; continue; }
        if (key == 0xf0u) { released = 1u; continue; }
        if (extended) {
            if (key == 0x75u) action = EB_ACTION_UP;
            if (key == 0x6bu) action = EB_ACTION_LEFT;
            if (key == 0x74u) action = EB_ACTION_RIGHT;
            if (key == 0x72u) action = EB_ACTION_DOWN;
            if (released) arrows &= (uint8_t)~action;
            else arrows |= action;
        } else {
            if (key == 0x1du) action = EB_ACTION_UP;
            if (key == 0x1cu) action = EB_ACTION_LEFT;
            if (key == 0x23u) action = EB_ACTION_RIGHT;
            if (key == 0x1bu) action = EB_ACTION_DOWN;
            if (key == 0x2eu) button = EB_SYSTEM_COIN1;
            if (key == 0x16u) button = EB_SYSTEM_START1;
            if (key == 0x1eu) button = EB_SYSTEM_START2;
            if (key == 0x2du) {
                if (!reboot_key && !released) arcade_boot();
                reboot_key = !released;
            }
            if (key == 0x43u) {
                if (!practice_key && !released) practice ^= 1u;
                practice_key = !released;
            }
            if (released) {
                letters &= (uint8_t)~action;
                cabinet_keys &= (uint8_t)~button;
            } else {
                letters |= action;
                cabinet_keys |= button;
            }
        }
        extended = released = 0u;
    }
}

void k2_game(void)
{
    display_setup();
    arcade_boot();
    sound_setup();
    BYTE_AT(PENDING) = 2u;
    for (;;) {
        while (!(BYTE_AT(PENDING) & 2u)) {}
        BYTE_AT(PENDING) = 2u;
        read_controls();
        arcade_hw_frame(0u);
        display_commit();
    }
}
