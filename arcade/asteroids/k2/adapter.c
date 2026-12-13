/* Wildbits K2 cold-load game. Reuse the X16 event latches and sine
 * lookup, with VICKY and the two K2 PSGs as the output devices. */
#include "../x16/binding.h"
#include "patterns.h"
#include "../asteroids_arcade.c"

enum {
    IO_PAGE = 1, MASTER = 0xd000, COMPARE = 0xd018, RASTER_HIGH = 0xd01b,
    PS2_INPUT = 0xd642, PS2_STATUS = 0xd644, PENDING = 0xd660, OBJECTS = 0xd900
};
#define BYTE_AT(address) (*(volatile uint8_t *)(address))
#define WORD_AT(address) (*(volatile uint16_t *)(address))

#include "sound.c"

typedef struct {
    uint8_t mode, low, middle, bank;
    uint16_t left, top;
} k2_sprite_t;

static uint8_t used, previous_count;

static void setup_display(void)
{
    uint8_t i;
    uint8_t level = 0u;
    BYTE_AT(IO_PAGE) = 1u;
    /* Sixteen shades of white. Transparent index zero leaves a black sky. */
    for (i = 0u; i < 64u; i += 4u) {
        BYTE_AT(0xd000u + i) = level;
        BYTE_AT(0xd001u + i) = level;
        BYTE_AT(0xd002u + i) = level;
        level += 17u;
    }
    BYTE_AT(IO_PAGE) = 0u;
    BYTE_AT(MASTER) = 0x24u;
    BYTE_AT(COMPARE) = 1u;
}

/* All objects have page-aligned patterns. The cold loader zeros the low
 * address byte. VICKY's origin is 32 dots above and left of the screen. */
static void sprite(uint8_t id, uint16_t x, uint16_t y)
{
    volatile k2_sprite_t *record = (volatile k2_sprite_t *)OBJECTS + used;
    ++used;
    if (id < 192u) {
        record->middle = id;
        record->bank = 1u;
        record->left = x + 24u;
        record->top = (uint16_t)y + 24u;
        record->mode = 0x41u;
    } else {
        record->middle = (uint8_t)(id << 2);
        record->bank = 2u;
        record->left = x + 16u;
        record->top = (uint16_t)y + 16u;
        record->mode = 1u;
    }
}

/* Convert eighths of a vector unit to dots in 320 by 240. The largest
 * product is 8191 * 5, so the entire calculation fits in one word. */
static uint16_t dot(uint16_t value)
{
    return (uint16_t)((value + (value << 2)) >> 7);
}

/* Apply 5/16 to a signed offset without a signed shift. Biasing the
 * input by 128 vector units moves the scaled result by exactly 40 dots. */
static uint16_t fragment_offset(uint16_t offset)
{
    uint16_t biased = (uint8_t)((offset >> 8) + 128u);
    return (uint16_t)(((biased + (biased << 2)) >> 4) - 40u);
}

static void fragments(void)
{
    uint8_t piece = debris_count;
    uint16_t x = dot(position_x[SHIP]);
    uint16_t y = 239u - dot(position_y[SHIP]);
    while (piece) {
        --piece;
        sprite(shard_id[piece], x + fragment_offset(debris_x[piece]),
               y - fragment_offset(debris_y[piece]));
    }
}

static void objects(void)
{
    uint8_t slot;
    for (slot = 0u; slot < SLOT_COUNT; ++slot) {
        uint8_t state = kind[slot];
        uint8_t id;
        if (!state) continue;
        if (slot == SHIP && debris_count) {
            fragments();
            continue;
        }
        if ((state & 128u) && slot != SHIP) id = blast_id[(state - 160u) >> 2];
        else if (slot < ROCK_COUNT) id = rock_id[state];
        else if (slot == SHIP) {
            if (asteroid.tick & asteroid.previous & AST_THRUST) id = thrust_id[asteroid.angle];
            else id = ship_id[asteroid.angle];
        } else if (slot == SAUCER) id = saucer_id[state - 1u];
        else id = shot_id[0];
        sprite(id, dot(position_x[slot]), (uint8_t)(239u - dot(position_y[slot])));
    }
}

static void digits(uint16_t score, uint8_t x, uint8_t y)
{
    uint8_t i;
    for (i = 0u; i < 4u; ++i) {
        sprite(digit_id[score >> 12], x, y);
        x += 8u;
        score <<= 4;
    }
    sprite(digit_id[0], x, y);
}

static void notice(uint8_t first, uint8_t x, uint8_t y)
{
    sprite(notice_id[first], x, y);
    sprite(notice_id[first + 1u], x + 30u, y);
    sprite(notice_id[first + 2u], x + 60u, y);
}

static void prompt(void)
{
    /* The COIN and PLAY pieces share the vector display's font.
     * Numerals are based at the origin, four dots lower. */
    sprite(digit_id[1], 113u, 208u);
    sprite(notice_id[3], 142u, 204u);
    sprite(digit_id[1], 166u, 208u);
    sprite(notice_id[4], 194u, 204u);
    if (asteroid.credits && !(asteroid.tick & 32u)) notice(6u, 137u, 18u);
}

static void name_row(uint8_t row, uint8_t x, uint8_t y)
{
    uint8_t i;
    uint8_t base = row + row + row;
    for (i = 0u; i < 3u; ++i) {
        uint8_t code = initials[base + i];
        if (asteroid.status == AST_INITIALS && asteroid.letter == i && (asteroid.tick & 16u))
            code = 0u;
        if (code) sprite(letter_id[code - 1u], x, y);
        x += 8u;
    }
}

static void edit_name(void)
{
    /* LEFT RIGHT / H TO ENTER, using the core's 1-based alphabet. */
    static const uint8_t hints[20] = {
        12,5,6,20,0,18,9,7,8,20, 8,0,20,15,0,5,14,20,5,18
    };
    uint8_t i;
    uint8_t x = 124u;
    uint8_t y = 140u;
    name_row(asteroid.rank, 152u, 93u);
    digits(asteroid.score, 31u, 13u);
    for (i = 0u; i < 20u; ++i) {
        if (i == 10u) {
            x = 124u;
            y = 160u;
        }
        if (hints[i]) sprite(letter_id[hints[i] - 1u], x, y);
        x += 8u;
    }
}

static void score_table(void)
{
    uint8_t row = 0u;
    uint8_t y = 59u;
    if (high_scores[5]) {
        uint8_t page = asteroid.tick >> 7;
        sprite(digit_id[page + 1u], 223u, 38u);
        if (page) row = 5u;
    }
    while (y < 189u && high_scores[row]) {
        digits(high_scores[row], 115u, y);
        name_row(row, 185u, y - 4u);
        ++row;
        y += 26u;
    }
    prompt();
}

static void display(void)
{
    uint8_t i;
    used = 0u;
    if (asteroid.status == AST_INITIALS || asteroid.status == AST_SCORES) {
        notice(9u, 132u, 34u);
        if (asteroid.status == AST_INITIALS) edit_name();
        else score_table();
    } else {
        if (asteroid.status != AST_WAITING) objects();
        digits(asteroid.score, 31u, 13u);
        if (asteroid.status == AST_PLAYING) {
            for (i = 0u; i < asteroid.lives && i < 11u; ++i)
                sprite(life_id[0], 50u + 6u * i, 26u);
        } else if (asteroid.status == AST_ATTRACT) prompt();
        else notice(0u, 138u, 39u);
    }
    /* The score and ships always belong to the marked seat. */
    if (asteroid.players == 2u && asteroid.status < AST_SCORES) {
        sprite(letter_id[15], 10u, 13u);
        sprite(digit_id[asteroid.player + 1u], 18u, 13u);
    }
    if (asteroid.banner) {
        sprite(notice_id[4], 143u, 48u);
        sprite(notice_id[5], 173u, 48u);
        sprite(digit_id[asteroid.player + 1u], 185u, 52u);
    }
    /* Six flying pieces replace one hull. The turn banner and explosion
     * never coincide, keeping the total below 64 hardware sprites. */
    for (i = used; i < previous_count; ++i)
        BYTE_AT(OBJECTS + ((uint16_t)i << 3)) = 0u;
    previous_count = used;
}

/* Preserve PS/2 prefixes across frames. Separate alternate key holds so
 * releasing the arrow does not cancel a simultaneous letter key. */
static uint8_t extended, released, held, alternate, paused, restart, switches;

static uint8_t controls(void)
{
    uint8_t tap = 0u;
    while (!(BYTE_AT(PS2_STATUS) & 1u)) {
        uint8_t key = BYTE_AT(PS2_INPUT);
        uint8_t action = 0u;
        uint8_t second = 0u;
        if (key == 0xe0u) { extended = 1u; continue; }
        if (key == 0xf0u) { released = 1u; continue; }
        if (extended) {
            if (key == 0x6bu) action = AST_LEFT;
            if (key == 0x74u) action = AST_RIGHT;
            if (key == 0x75u) action = AST_THRUST;
        } else if (key == 0x29u) action = AST_FIRE;
        else if (key == 0x33u) action = AST_HYPERSPACE;
        else if (key == 0x2eu) action = AST_COIN;
        else if (key == 0x16u) action = AST_START;
        else if (key == 0x1eu) action = AST_START_TWO;
        else if (key == 0x1cu) second = AST_LEFT;
        else if (key == 0x23u) second = AST_RIGHT;
        else if (key == 0x1du) second = AST_THRUST;
        else if (key == 0x12u || key == 0x59u) second = AST_HYPERSPACE;
        else if (key == 0x5au) second = AST_START;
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
            tap |= action | second;
        }
        extended = released = 0u;
    }
    return held | alternate | tap;
}

static void reset_game(void)
{
    paused = restart = 0u;
    asteroid_reset_state();
    k2_sound_reset();
    display();
}

void k2_game(void)
{
    uint8_t buttons;
    uint8_t second_half = 0u;
    setup_display();
    reset_game();
    BYTE_AT(PENDING) = 2u;
    for (;;) {
        /* Poll line zero once per game tick. The PSG envelope also
         * advances midway through the wait, with no interrupt handler. */
        while (!(BYTE_AT(PENDING) & 2u)) {
            if (second_half && BYTE_AT(RASTER_HIGH)) {
                k2_sound_half();
                second_half = 0u;
            }
        }
        BYTE_AT(PENDING) = 2u;
        buttons = controls();
        if (restart) reset_game();
        else if (paused) k2_sound_mute();
        else {
            asteroid_update(buttons);
            k2_sound_tick();
            second_half = 1u;
            display();
        }
    }
}
