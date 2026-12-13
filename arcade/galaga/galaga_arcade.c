/*
 * Galaga display, controls, flight and combat, translated from the supplied
 * main and motion processor programs. Each interrupt becomes a frame step.
 * Addresses are Z80 board addresses. The two video planes are contiguous.
 * The caller supplies the message table so no ROM assets are compiled in.
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw.h>

enum {
    GALAGA_TILES = 0x8000,
    GALAGA_COLORS = 0x8400,
    GALAGA_MESSAGE_TABLE = 0x13f1,
    GALAGA_MESSAGE_BYTES = 0x160c - GALAGA_MESSAGE_TABLE
};

/* Each device operation addresses a cell within its own 1 KiB plane.
 * Keep the contiguous board layout for any writes handled in RAM. */
#if !defined(EB_HW_TILE_WRITE) || !defined(EB_HW_COLOR_WRITE)
uint8_t galaga_video[0x800];
#endif
#if defined(EB_HW_TILE_WRITE) && !defined(EB_HW_TILE_READ)
#error Badge and reserve drawing require tile readback
#endif
#ifndef EB_HW_TILE_WRITE
#define EB_HW_TILE_READ(index) (galaga_video[(index)])
#define EB_HW_TILE_WRITE(index, value) (galaga_video[(index)] = (value))
#endif
#ifndef EB_HW_COLOR_WRITE
#define EB_HW_COLOR_WRITE(index, value) (galaga_video[(index) + 0x400u] = (value))
#endif

#if defined(EB_HW_SPRITE_WRITE) != defined(EB_HW_SPRITES_CLEAR)
#error Provide both sprite write and clear operations
#endif
#include <cc8b_hw_output.h>

/* RST $20. Text advances by one column in the rotated tile map. */
uint16_t galaga_step_screen(uint16_t address)
{
    return (uint16_t)(address - 0x20u);
}

/* An adapter with a block transfer can clear the 28 by 32 interior in
 * one operation. Keep the four edge rows and their score cells intact. */
#ifndef GALAGA_CLEAR_INTERIOR
static void galaga_clear_interior(void)
{
    uint16_t i;
    for (i = 0x40u; i < 0x3c0u; ++i) EB_HW_TILE_WRITE(i, 0x24u);
    for (i = 0x40u; i < 0x3c0u; ++i) EB_HW_COLOR_WRITE(i, 0u);
}
#define GALAGA_CLEAR_INTERIOR() galaga_clear_interior()
#endif

/* $0160..0184. Each overlapping LDIR propagates the initial byte through
 * 0x380 cells. HL ends on the last copied byte, so the first RST $18 fill
 * overwrites color $87bf. The final cell at $87ff stays untouched. */
void galaga_clear_screen(void)
{
    uint16_t i;
    GALAGA_CLEAR_INTERIOR();
    for (i = 0x3bfu; i < 0x3dfu; ++i) EB_HW_COLOR_WRITE(i, 4u);
    for (i = 0x3dfu; i < 0x3ffu; ++i) EB_HW_COLOR_WRITE(i, 0x4eu);
}

static uint16_t galaga_word(const uint8_t *bytes)
{
    return (uint16_t)(bytes[0] | ((uint16_t)bytes[1] << 8));
}

/* $0030 and $13b5..13f0. Table points at the color byte of each message.
 * A zero destination requests the default word preceding that color.
 * Return the next tile address (HL), or zero for invalid input. */
uint16_t galaga_draw_message(const uint8_t *table, uint8_t id, uint16_t address)
{
    uint16_t cursor;
    uint16_t cell;
    uint8_t color;
    const uint8_t *message;
    const uint8_t *end;
    if (id == 0u || id > 30u) return 0u;
    cursor = galaga_word(table + (uint16_t)(id - 1u) * 2u);
    if (cursor < 0x142fu || cursor >= 0x160cu) return 0u;
    cursor = (uint16_t)(cursor - GALAGA_MESSAGE_TABLE);
    message = table + cursor;
    if (address == 0u) address = galaga_word(message - 2u);
    /* Convert the board address once. Both planes use the same rotated
     * offset. Only the caller needs the next address in board units. */
    cell = (uint16_t)(address - GALAGA_TILES);
    end = table + GALAGA_MESSAGE_BYTES;
    color = *message++;
    while (message != end) {
        uint8_t ch = *message++;
        uint8_t tile;
        if (ch == 0x2fu) return (uint16_t)(GALAGA_TILES + cell);
        if (cell >= GALAGA_COLORS - GALAGA_TILES) return 0u;
        if (ch < 0x30u) tile = 0x24u;
        else if (ch < 0x41u) tile = (uint8_t)(ch - 0x30u);
        else tile = (uint8_t)(ch - 0x37u);
        EB_HW_TILE_WRITE(cell, tile);
        EB_HW_COLOR_WRITE(cell, color);
        cell = galaga_step_screen(cell);
    }
    return 0u;
}

/* Shared foreground and interrupt state. The credit input is the packed
 * byte already supplied by the board I/O controller, not a switch level. */
enum {
    GALAGA_ATTRACT = 1,
    GALAGA_WAIT_START = 2,
    GALAGA_PLAYING = 3
};

typedef struct {
    uint8_t mode;             /* $9201 */
    uint8_t last_credits;     /* $99b8, $a0 selects FREE PLAY */
    uint8_t two_player;       /* $99b3, amount spent minus one */
    uint8_t active_player;    /* $9840, low bit selects the blinking label */
    uint8_t coin_sound;       /* $9a79, packed decimal credit increase */
    uint8_t reserves[2];      /* $9820 and $9860 */
    uint8_t clock[4];         /* $99e6..e9, packed seconds then 00..59 ticks */
    uint8_t requests[24];     /* $9aa0..b7, sound request block */
} galaga_front_t;

galaga_front_t galaga_front;

/* The sequencer sees individual writes, including a start pulse that is
 * cleared again before this update returns. Keep shared state available
 * to the other processors regardless of how sound is rendered. */
enum {
    GALAGA_SOUND_START = 11,
    GALAGA_SOUND_CHALLENGE = 13,
    GALAGA_SOUND_BADGE = 21,
    GALAGA_SOUND_MODE = 23,
    GALAGA_SOUND_COIN = 24,
    GALAGA_SOUND_LOSS = 25  /* $9ab9, separate noise generator */
};

/* $0466..0494. Score digits live in tile RAM. Both fields have two
 * initial zero digits unless the second player is inactive. */
void galaga_init_scores(uint8_t reserves)
{
    uint8_t i;
    galaga_front.reserves[0] = reserves;
    galaga_front.reserves[1] = reserves;
    for (i = 0u; i < 7u; ++i) {
        uint8_t tile = i < 2u ? 0u : 0x24u;
        EB_HW_TILE_WRITE(0x3f8u + i, tile);
        EB_HW_TILE_WRITE(0x3e3u + i, galaga_front.two_player != 0u ? tile : 0x24u);
    }
    /* Both passes in the original clear these four cells. */
    for (i = 0u; i < 4u; ++i) EB_HW_TILE_WRITE(0x3c3u + i, 0x24u);
}

/* $0935..0976. Bit 4 of the frame counter blanks the active 1UP/2UP
 * label for 16 frames. The other player's label remains lit. */
void galaga_flash_players(uint8_t frame)
{
    uint8_t blink = frame & 0x10u;
    uint8_t second = galaga_front.active_player & 1u;
    if (galaga_front.mode != GALAGA_PLAYING) return;
    if (blink && !second) {
        EB_HW_TILE_WRITE(0x3d9u, 0x24u);
        EB_HW_TILE_WRITE(0x3dau, 0x24u);
        EB_HW_TILE_WRITE(0x3dbu, 0x24u);
    } else {
        EB_HW_TILE_WRITE(0x3d9u, 0x19u);
        EB_HW_TILE_WRITE(0x3dau, 0x1eu);
        EB_HW_TILE_WRITE(0x3dbu, 1u);
    }
    if (galaga_front.two_player == 0u) return;
    if (blink && second) {
        EB_HW_TILE_WRITE(0x3c4u, 0x24u);
        EB_HW_TILE_WRITE(0x3c5u, 0x24u);
        EB_HW_TILE_WRITE(0x3c6u, 0x24u);
    } else {
        EB_HW_TILE_WRITE(0x3c4u, 0x19u);
        EB_HW_TILE_WRITE(0x3c5u, 0x1eu);
        EB_HW_TILE_WRITE(0x3c6u, 2u);
    }
}

/* $0986..099d. Carry into seconds comes from the comparison with $60.
 * Preserve the byte order of the original audit counters. */
static void galaga_tick_clock(void)
{
    uint8_t ticks = eb_bcd_add8(galaga_front.clock[3], 1u);
    uint8_t carry = ticks >= 0x60u;
    uint8_t i = 3u;
    galaga_front.clock[3] = ticks == 0x60u ? 0u : ticks;
    while (i != 0u) {
        uint8_t old;
        --i;
        old = galaga_front.clock[i];
        galaga_front.clock[i] = eb_bcd_add8(old, carry);
        carry = old > 0x99u || (old == 0x99u && carry != 0u);
    }
}

/* $099f..09e0. The text reads from high addresses to low. The old
 * credit count determines the display mode for this interrupt. */
static void galaga_credit_line(uint8_t credits)
{
    static const uint8_t credit[6] = {0x1d, 0x12, 0x0d, 0x0e, 0x1b, 0x0c};
    static const uint8_t free_play[9] = {0x22, 0x0a, 0x15, 0x19, 0x24, 0x0e, 0x0e, 0x1b, 0x0f};
    uint8_t i;
    if (galaga_front.last_credits == 0xa0u) {
        i = 9u;
        do {
            --i;
            EB_HW_TILE_WRITE(0x34u + i, free_play[i]);
        } while (i != 0u);
    } else {
        uint8_t pos = 0x35u;
        i = 6u;
        do {
            --i;
            EB_HW_TILE_WRITE(0x37u + i, credit[i]);
        } while (i != 0u);
        if (credits >= 0x10u) {
            EB_HW_TILE_WRITE(pos, credits >> 4);
            --pos;
        }
        EB_HW_TILE_WRITE(pos, credits & 15u);
        --pos;
        EB_HW_TILE_WRITE(pos, 0x24u);
    }
}

/* $0a0b and $0a22 execute DAA after subtraction without whole-byte
 * borrow. Include both raw digit and half-borrow tests for special
 * controller values such as the $a0 free-play marker. */
static uint8_t galaga_credit_difference(uint8_t higher, uint8_t lower)
{
    uint8_t delta = higher - lower;
    uint8_t corrected = delta;
    if ((higher & 15u) < (lower & 15u) || (delta & 15u) > 9u)
        corrected -= 6u;
    if (delta > 0x99u) corrected -= 0x60u;
    return corrected;
}

/* $0977..0a26. Return 1 for the jump to the service tests at $336c.
 * The foreground observes mode changes after this interrupt task. */
uint8_t galaga_credit_task(uint8_t credits)
{
    uint8_t previous = galaga_front.last_credits;
    if (credits == 0xbbu) return 1u;
    if (galaga_front.mode == GALAGA_PLAYING) galaga_tick_clock();
    else galaga_credit_line(credits);
    if (galaga_front.mode == 0u) return 0u;
    if (galaga_front.mode == GALAGA_ATTRACT && credits != 0u) {
        uint8_t i;
        galaga_front.mode = GALAGA_WAIT_START;
        /* The two fills skip $9aa8. */
        for (i = 0u; i < 8u; ++i) {
            galaga_front.requests[i] = 0u;
            EB_HW_AUDIO_COMMAND(i, 0u);
        }
        for (i = 9u; i < 24u; ++i) {
            galaga_front.requests[i] = 0u;
            EB_HW_AUDIO_COMMAND(i, 0u);
        }
    }
    if (credits == previous) return 0u;
    galaga_front.last_credits = credits;
    if (credits < previous) {
        galaga_front.two_player = galaga_credit_difference(previous, credits) - 1u;
        galaga_front.mode = GALAGA_PLAYING;
    } else if (credits != 0xa0u) {
        galaga_front.coin_sound = galaga_credit_difference(credits, previous);
        EB_HW_AUDIO_COMMAND(GALAGA_SOUND_COIN, galaga_front.coin_sound);
    }
    return 0u;
}

/* $039d..03d7. The three bonus illustrations occupy the first three
 * sprite slots. Keep the small descriptor cursor as a board offset. */
typedef struct {
    uint8_t display_phase;         /* $920b */
    uint8_t enabled[128];          /* $8800..887f */
    uint8_t code_color[128];       /* $8b00..8b7f */
    uint8_t position[128];         /* $9300..937f */
    uint8_t attributes[128];       /* $9b00..9b7f */
} galaga_prompt_t;

galaga_prompt_t galaga_prompt;
uint16_t galaga_bonus_cursor;      /* $9280 */

/* $0a53 for byte values. Both headings leave the digit colors in place.
 * The caller reserves up to three columns and receives the next address. */
static uint16_t galaga_draw_number(uint16_t address, uint8_t value)
{
    uint16_t cell = (uint16_t)(address - GALAGA_TILES);
    uint8_t hundreds = 0u, tens = 0u;
    while (value >= 100u) {
        ++hundreds;
        value -= 100u;
    }
    while (value >= 10u) {
        ++tens;
        value -= 10u;
    }
    if (hundreds != 0u) {
        EB_HW_TILE_WRITE(cell, hundreds);
        cell -= 0x20u;
    }
    if (hundreds != 0u || tens != 0u) {
        EB_HW_TILE_WRITE(cell, tens);
        cell -= 0x20u;
    }
    EB_HW_TILE_WRITE(cell, value);
    return (uint16_t)(GALAGA_TILES + cell - 0x20u);
}

/* $043d..0451. Back up two columns into each padded bonus heading. */
static void galaga_bonus_row(const uint8_t *table, uint8_t row, uint8_t value)
{
    uint16_t address = galaga_draw_message(table, 27u + row, 0u);
    uint8_t slot = row + row;
    if (address < 0x8060u || address > 0x83bfu) return;
    address += 0x40u;
    /*@ prove(address < 0x8400u); @*/
    address = galaga_draw_number(address, value);
    galaga_draw_message(table, 30u, address);

    /* $129e..12d4 specialized to the three descriptors at $0452. */
    galaga_prompt.code_color[slot] = 6u;
    galaga_prompt.code_color[slot + 1u] = 9u;
    galaga_prompt.enabled[slot] = 1u;
    galaga_prompt.position[slot] = 0x19u;
    galaga_prompt.position[slot + 1u] = 0xacu + row * 24u;
    galaga_prompt.attributes[slot + 1u] = 0u;
    /* Keep the shared object state for the other processors. Publish
     * the completed bonus illustration without copying the object planes. */
    EB_HW_SPRITE_WRITE(row, galaga_prompt.position[slot],
        galaga_prompt.position[slot + 1u], galaga_prompt.code_color[slot],
        galaga_prompt.code_color[slot + 1u]);
    galaga_bonus_cursor += 4u;
}

void galaga_start_prompt(const uint8_t *table, uint8_t first, uint8_t second)
{
    galaga_prompt.display_phase = 0u;
    galaga_draw_message(table, 19u, 0u);
    galaga_draw_message(table, 1u, 0u);
    galaga_bonus_cursor = 0x0452u;
    if (first == 0xffu) return;
    galaga_bonus_row(table, 0u, first);
    if (second == 0xffu) return;
    galaga_bonus_row(table, 1u, second & 0x7fu);
    if (second < 0x80u) galaga_bonus_row(table, 2u, second);
}

/* $03d8..043c. Keep the two foreground polls separate. The credit task
 * releases the first one and the board timer releases the second one.
 * Each call returns zero to yield or one to advance to the next phase.
 * The reserve bytes and active player already live in galaga_front.
 *
 * The board exchanges the two player banks at $110c. During play the
 * first bank therefore holds the current player's stage and bonus. */
enum {
    GALAGA_STAGE_NUMBER = 0, /* $9821 */
    GALAGA_WAVE_CURSOR = 1,  /* $9822, offset relative to $8920 */
    GALAGA_STAGE_PHASE = 4,  /* $9825 */
    GALAGA_FIRST_BONUS = 29, /* $983e and $987e */
    GALAGA_STAGE_TIME = 30,  /* $983f, ticks left on the attack clock */
    GALAGA_SURVIVORS = 2,    /* $9843 in player_one_tail */
    GALAGA_SWARM_SOUND = 7,  /* $9848 in player_one_tail */
    GALAGA_ELIMINATED = 0xff /* $04e6, zero reserves before a loss */
};

typedef struct {
    uint8_t player_one[31];       /* $9821..983f */
    uint8_t player_one_tail[31];  /* $9841..985f */
    uint8_t player_two[31];       /* $9861..987f */
    uint8_t other[48];            /* $9880..98af, inactive pilot ID and tail */
    uint8_t formation[48];        /* $98b0..98df, packed inactive formation */
    uint8_t score_events[16];     /* $9290..929f, hit counts by award */
    uint8_t delay;                /* $92af */
    uint8_t task;                 /* $9012 */
    uint8_t stage_flag;           /* $98f2 */
    uint8_t credit_flag;          /* $99b9 */
    uint8_t challenge_targets;    /* $92a8, decremented for each hit in a group */
    uint8_t stage_delay;          /* $92ae, separate from the start poll */
} galaga_start_t;

galaga_start_t galaga_start;
volatile uint8_t galaga_start_latch; /* $a005, pulsed low then high */

/* $003c. Clear three object planes, preserving the code/color plane. */
static void galaga_clear_objects(void)
{
    uint8_t i;
    for (i = 0u; i < 128u; ++i) {
        galaga_prompt.position[i] = 0u;
        galaga_prompt.attributes[i] = 0u;
        galaga_prompt.enabled[i] = 0x80u;
    }
}

/* $127b. Initialize ten pairs starting at $8b64 after the score reset. */
static void galaga_start_objects(void)
{
    uint8_t i;
    for (i = 100u; i < 120u; i += 2u) {
        galaga_prompt.code_color[i] = 0x30u;
        galaga_prompt.code_color[i + 1u] = i < 104u ? 9u : 11u;
        galaga_prompt.attributes[i] = i < 104u ? 0u : 1u;
    }
}

uint8_t galaga_begin_game(const uint8_t *table, uint8_t reserves)
{
    uint8_t i;
    if (galaga_front.mode == GALAGA_WAIT_START) return 0u;
    galaga_front.requests[GALAGA_SOUND_MODE] = galaga_front.mode;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_MODE, galaga_front.mode);
    galaga_clear_screen();
    galaga_clear_objects();
    EB_HW_SPRITES_CLEAR();
    galaga_start_latch = 0u;
    galaga_start_latch = 1u;

    for (i = 0u; i < 31u; ++i) {
        galaga_start.player_one[i] = 0u;
        galaga_start.player_one_tail[i] = 0u;
        galaga_start.player_two[i] = 0u;
    }
    galaga_front.active_player = 0u;
    for (i = 0u; i < 48u; ++i) galaga_start.other[i] = 0u;
    for (i = 0u; i < 16u; ++i) galaga_start.formation[i] = 0u;
    galaga_front.requests[GALAGA_SOUND_MODE] = 0u;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_MODE, 0u);
    galaga_start.credit_flag = 0u;
    galaga_front.requests[GALAGA_SOUND_START] = 1u;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_START, 1u);
    galaga_start.task = 1u;
    galaga_start.stage_flag = 1u;
    galaga_init_scores(reserves);
    galaga_start_objects();
    galaga_draw_message(table, 4u, 0u);
    galaga_start.delay = 8u;
    return 1u;
}

uint8_t galaga_finish_start(const uint8_t *table, uint8_t first_bonus)
{
    uint8_t i;
    if (galaga_start.delay != 0u) return 0u;
    for (i = 0u; i < 16u; ++i) galaga_start.score_events[i] = 0u;
    for (i = 0u; i < 48u; ++i) galaga_start.formation[i] = 0u;
    galaga_draw_message(table, 11u, 0x83b0u);
    galaga_start.other[0] = 1u;
    galaga_start.player_one[GALAGA_FIRST_BONUS] = first_bonus;
    galaga_start.player_two[GALAGA_FIRST_BONUS] = first_bonus;
    return 1u;
}

/* $060f calls $0185. Announce each new stage once, before $01bc draws
 * the badges. Stage 3 and every fourth stage thereafter are challenges.
 * The stage counter is a byte, so the stage after 255 displays zero. */
void galaga_announce_stage(const uint8_t *table)
{
    uint8_t phase;
    ++galaga_start.player_one[GALAGA_STAGE_NUMBER];
    phase = (uint8_t)((galaga_start.player_one[GALAGA_STAGE_NUMBER] + 1u) & 3u);
    galaga_start.player_one[GALAGA_STAGE_PHASE] = phase;
    if (phase == 0u) {
        galaga_draw_message(table, 7u, 0u);
        galaga_front.requests[GALAGA_SOUND_CHALLENGE] = 1u;
        EB_HW_AUDIO_COMMAND(GALAGA_SOUND_CHALLENGE, 1u);
        galaga_start.challenge_targets = 8u;
    } else {
        uint16_t address = galaga_draw_message(table, 6u, 0u);
        if (address >= GALAGA_TILES + 0x40u && address < GALAGA_COLORS)
            galaga_draw_number(address, galaga_start.player_one[GALAGA_STAGE_NUMBER]);
        galaga_start.challenge_targets = 0u;
    }
    galaga_start.stage_delay = 3u;
    galaga_prompt.display_phase = 3u;
}

/* Shared clocks run across foreground transitions. Only a cabinet reset
 * clears the frame divider. A "half second" here means 32 video frames. */
typedef struct {
    uint8_t frame;          /* $92a0, including the eight-frame badge wait */
    uint8_t half_seconds;   /* $92a1, wraps independently of the phase */
    uint8_t timer_phase;    /* $92a2, even for the countdown tick */
    uint8_t wave_delay;     /* $92ac, challenge group spacing */
    uint8_t capture_delay;  /* $92ad, fighter capture and return */
} galaga_clock_t;

CC8B_HOT galaga_clock_t galaga_clock;

/* Sub CPU $051f..0539. On the boundary force the phase odd before the
 * increment. The next frame increments it again to end the pulse. */
static void galaga_advance_clock(void)
{
    uint8_t position;
    ++galaga_clock.frame;
    position = galaga_clock.frame & 31u;
    if (position == 0u) {
        ++galaga_clock.half_seconds;
        galaga_clock.timer_phase |= 1u;
    }
    if (position < 2u) ++galaga_clock.timer_phase;
}

/* Main IRQ slot 23, $1dd8..1deb. The four counters stop at zero.
 * A newly armed timer shares the current divider, even late in a period. */
static void galaga_count_down(void)
{
    if (galaga_clock.timer_phase & 1u) return;
    if (galaga_clock.wave_delay) --galaga_clock.wave_delay;
    if (galaga_clock.capture_delay) --galaga_clock.capture_delay;
    if (galaga_start.stage_delay) --galaga_start.stage_delay;
    if (galaga_start.delay) --galaga_start.delay;
}

void galaga_tick_timers(void)
{
    galaga_advance_clock();
    galaga_count_down();
}

/* $137e..13b2. Each of the four passes writes one quadrant of the row
 * of reserve fighters. Leave overlapping stage badges intact. Above
 * eight reserves the byte comparison never blanks any fighter. */
void galaga_draw_reserves(void)
{
    static const uint8_t first[4] = {0x1du, 0x1cu, 0x3du, 0x3cu};
    uint8_t part, index;
    for (part = 0u; part < 4u; ++part) {
        uint8_t cell = first[part];
        uint8_t tile = 0x4au + part;
        for (index = 0u; index < 8u; ++index) {
            uint8_t old = EB_HW_TILE_READ(cell);
            if (index == galaga_front.reserves[0]) tile = 0x24u;
            if (old < 0x36u || old >= 0x4au) EB_HW_TILE_WRITE(cell, tile);
            cell -= 2u;
        }
    }
}

/* $117f..1241. The original waits on the video frame counter between
 * emblems. Save the cursor and denominations instead of spinning in a
 * poll. Each column of an emblem occupies two cells in the rotated map. */
typedef struct {
    uint8_t column, fifties, tens, ones, due;
} galaga_badges_t;

static CC8B_BSS galaga_badges_t galaga_badges;

static void galaga_badge_column(uint8_t tile)
{
    uint8_t cell = galaga_badges.column;
    uint8_t color = ((tile + 2u) & 12u) == 8u ? 1u : 2u;
    EB_HW_TILE_WRITE(cell, tile);
    EB_HW_TILE_WRITE(cell + 32u, tile + 1u);
    EB_HW_COLOR_WRITE(cell + 32u, color);
    EB_HW_COLOR_WRITE(cell, color);
    --galaga_badges.column;
}

static void galaga_draw_badge(void)
{
    uint8_t tile;
    if (galaga_badges.fifties) {
        --galaga_badges.fifties;
        tile = 0x46u;
    } else if (galaga_badges.tens) {
        /* Forty is a thirty followed by a ten, each with its own wait. */
        uint8_t tens = galaga_badges.tens;
        if (tens > 3u) tens = 3u;
        galaga_badges.tens -= tens;
        tile = (uint8_t)(0x36u + (tens << 2));
    } else if (galaga_badges.ones >= 5u) {
        galaga_badges.ones -= 5u;
        tile = 0x38u;
    } else {
        --galaga_badges.ones;
        tile = 0x36u;
    }
    galaga_badge_column(tile);
    if (tile >= 0x3au) galaga_badge_column(tile + 2u);
}

/* $01bc enters with the stage phase in the alternate accumulator.
 * $05e6 sets the alternate carry for a silent, immediate player swap.
 * Return one when the caller can proceed to the stage timer poll. */
uint8_t galaga_begin_badges(uint8_t frame, uint8_t immediate)
{
    uint8_t cell, row;
    uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
    for (row = 0u; row < 64u; row += 32u) {
        for (cell = row + 2u; cell < row + 20u; ++cell) {
            if (EB_HW_TILE_READ(cell) < 0x4au) EB_HW_TILE_WRITE(cell, 0x24u);
        }
    }
    galaga_badges.column = 1u;
    galaga_badges.fifties = galaga_badges.tens = 0u;
    while (stage >= 50u) {
        stage -= 50u;
        ++galaga_badges.fifties;
        galaga_badges.column += 2u;
    }
    while (stage >= 10u) {
        stage -= 10u;
        ++galaga_badges.tens;
    }
    if (galaga_badges.tens == 4u) galaga_badges.column += 4u;
    else if (galaga_badges.tens) galaga_badges.column += 2u;
    galaga_badges.ones = stage;
    if (stage >= 5u) stage -= 4u;
    galaga_badges.column += stage;
    if (galaga_badges.column > 1u && !immediate) {
        galaga_badges.due = frame + 8u;
        return 0u;
    }
    while (galaga_badges.column > 1u) galaga_draw_badge();
    galaga_draw_reserves();
    return 1u;
}

uint8_t galaga_step_badges(uint8_t frame)
{
    uint8_t phase;
    if (galaga_badges.column <= 1u) return 1u;
    if (frame != galaga_badges.due) return 0u;
    phase = galaga_start.player_one[GALAGA_STAGE_PHASE];
    galaga_front.requests[GALAGA_SOUND_BADGE] = phase;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_BADGE, phase);
    galaga_draw_badge();
    if (galaga_badges.column > 1u) {
        galaga_badges.due = frame + 8u;
        return 0u;
    }
    galaga_draw_reserves();
    return 1u;
}

/* Pairs in the shared object planes. The first coordinate is horizontal,
 * the next is the low byte of the nine-bit vertical coordinate. */
enum {
    GALAGA_WINGMAN = 0x60, GALAGA_FIGHTER = 0x62,
    GALAGA_FIRST_SHOT = 0x64, GALAGA_SECOND_SHOT = 0x66,
    GALAGA_FIRST_BOMB = 0x68, GALAGA_BOMB_END = 0x78,
    GALAGA_CAPTURE_ACTIVE = 10,        /* $982b */
    GALAGA_DUAL = 6,                   /* $9827 in player_one */
    GALAGA_SHOTS_FIRED = 5,            /* $9846..47 in player_one_tail */
    GALAGA_SOUND_FIRE = 15
};

typedef struct {
    uint8_t loss;                      /* $9213, lost or captured fighter */
    uint8_t stride;                    /* $92a3, alternate 1 and 2 pixels */
    uint8_t direction[2];              /* $92a4..a5, one per shot */
} galaga_pilot_t;

CC8B_BSS galaga_pilot_t galaga_pilot;

/* Main $1355..137d. The foreground has already waited for $9287 to
 * clear and redrawn the reserves. The upright fighter starts at Y=297,
 * the opposite orientation at Y=55. No control or shot state is reset. */
void galaga_spawn_fighter(uint8_t flipped)
{
    galaga_prompt.code_color[GALAGA_FIGHTER] = 6u;
    galaga_prompt.code_color[GALAGA_FIGHTER + 1u] = 9u;
    galaga_prompt.position[GALAGA_FIGHTER] = 122u;
    galaga_prompt.position[GALAGA_FIGHTER + 1u] = flipped ? 55u : 41u;
    galaga_prompt.attributes[GALAGA_FIGHTER + 1u] = flipped ? 0u : 1u;
    galaga_prompt.attributes[GALAGA_FIGHTER] = 0u;
    galaga_pilot.loss = 0u;
    galaga_start.credit_flag = 1u;
}

/* Main $1f8f..1fe6. Read the active-low directional bits of the selected
 * input port. The demo enters at $1f9c with the same two bits. Stopping
 * resets the stride. A blocked step still advances it. */
void galaga_move_fighter(uint8_t controls, uint8_t flipped)
{
    uint8_t x, step;
    uint8_t dual = galaga_start.player_one[GALAGA_DUAL] & 1u;
    if ((controls & 0x0au) == 0x0au) {
        galaga_pilot.stride = 0u;
        return;
    }
    galaga_pilot.stride ^= 1u;
    step = galaga_pilot.stride ? 1u : 2u;
    x = galaga_prompt.position[GALAGA_FIGHTER];
    if (!x) return;
    if (flipped) controls ^= 0x0au;
    if (controls & 2u) {
        if (x < 18u) return;
        x -= step;
    } else {
        if (x >= 225u || (dual && x >= 209u)) return;
        x += step;
    }
    galaga_prompt.position[GALAGA_FIGHTER] = x;
    if (dual) galaga_prompt.position[GALAGA_WINGMAN] = x + 15u;
}

/* Main $1f0e..1f8e. Bit 4 is an active-low fire pulse. The demo can
 * bypass the input test by passing zero. X=0 marks an available slot.
 * A dual fighter launches one wide shot and counts it once. */
void galaga_fire(uint8_t controls, uint8_t flipped)
{
    uint8_t slot = GALAGA_FIRST_SHOT;
    uint8_t flags, angle, motion;
    if (controls & 0x10u) return;
    if (galaga_prompt.position[GALAGA_FIRST_SHOT]) {
        if (galaga_prompt.position[GALAGA_SECOND_SHOT]) return;
        slot = GALAGA_SECOND_SHOT;
    }
    if (galaga_prompt.attributes[GALAGA_FIGHTER + 1u] & 4u) return;
    galaga_prompt.attributes[slot + 1u] = galaga_prompt.attributes[GALAGA_FIGHTER + 1u];
    galaga_prompt.position[slot] = galaga_prompt.position[GALAGA_FIGHTER];
    galaga_prompt.position[slot + 1u] = galaga_prompt.position[GALAGA_FIGHTER + 1u];
    flags = galaga_prompt.attributes[GALAGA_FIGHTER];
    galaga_prompt.attributes[slot] = flags | ((galaga_start.player_one[GALAGA_DUAL] & 1u) << 3);
    angle = galaga_prompt.code_color[GALAGA_FIGHTER] & 7u;
    galaga_prompt.code_color[slot] = angle >= 5u ? 0x30u : (angle >= 2u ? 0x31u : 0x33u);

    /* The fighter's rotation selects both the slope and the faster axis.
     * Bits 6 and 5 negate X and Y respectively, bit 7 selects a fast Y. */
    motion = (uint8_t)((flags & 3u) << 5);
    if (!flipped) motion ^= 0x60u;
    if (angle >= 4u) angle = 0x46u - angle;
    galaga_pilot.direction[slot == GALAGA_SECOND_SHOT] = motion | (angle << 1);
    galaga_prompt.enabled[slot] = 6u;
    galaga_front.requests[GALAGA_SOUND_FIRE] = 1u;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_FIRE, 1u);
    if (!++galaga_start.player_one_tail[GALAGA_SHOTS_FIRED])
        ++galaga_start.player_one_tail[GALAGA_SHOTS_FIRED + 1u];
}

/* Ten columns followed by six rows. Each pair in motion stores a
 * displacement then its anchor. Position holds the corresponding screen
 * coordinate. Columns use the low byte only, rows use nine bits. */
typedef struct {
    uint8_t motion[32];          /* $9900..991f */
    uint8_t position[32];        /* $9800..981f */
    uint8_t direction;           /* $920f, initial horizontal motion */
    uint8_t group_hundreds;      /* $9284, challenge group award */
    uint8_t group_image;         /* $9285, score popup */
} galaga_grid_t;

CC8B_BSS galaga_grid_t galaga_grid;

/* $12d5..1330. Offsets wrap before doubling. The odd column bytes are
 * untouched on the board. Retain the full orientation for the motion task. */
void galaga_formation(uint8_t flipped, uint8_t offset)
{
    static const uint8_t anchor[16] = {
        0x31u, 0x41u, 0x51u, 0x61u, 0x71u, 0x81u, 0x91u, 0xa1u, 0xb1u, 0xc1u,
        0x92u, 0x8au, 0x82u, 0x7cu, 0x76u, 0x70u
    };
    uint8_t cell;
    for (cell = 0u; cell < 32u; cell += 2u) {
        uint8_t position = anchor[cell >> 1];
        galaga_grid.motion[cell] = 0u;
        galaga_grid.motion[cell + 1u] = position;
        if (cell < 20u) {
            if (flipped & 1u) position = 0xf2u - position;
            galaga_grid.position[cell] = position;
        } else {
            position += offset;
            if (!(flipped & 1u)) position = 0xb0u - position;
            galaga_grid.position[cell] = position << 1;
            galaga_grid.position[cell + 1u] = position >> 7;
        }
    }
    galaga_grid.direction = flipped;
}

/* $2896..2915. A continuous bit stream selects the high flag of the
 * image for each of 44 slots, even across the three group boundaries.
 * Only the image byte changes. Colors are assigned during the waves. */
void galaga_seed_enemies(void)
{
    static const uint8_t flags[6] = {0xa5u, 0x5au, 0xa9u, 0x0fu, 0x0au, 0x50u};
    static const uint8_t challenge[8] = {0x1bu, 0x12u, 0x6au, 0x5du, 0x72u, 0x66u, 0x54u, 0x7au};
    static const uint8_t hundreds[4] = {10u, 15u, 20u, 30u};
    static const uint8_t popup[4] = {0xb8u, 0xb9u, 0xbcu, 0xbdu};
    uint8_t slot, bits = 0u;
    uint8_t image = 0x1bu, last = 0x12u;
    /* Store the wave cursor relative to the stream beginning at $8920. */
    galaga_start.player_one[GALAGA_WAVE_CURSOR] = 0u;
    galaga_start.player_one[GALAGA_WAVE_CURSOR + 1u] = 0u;
    if (galaga_start.player_one[GALAGA_STAGE_PHASE] == 0u) {
        uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
        uint8_t tier = stage >> 3;
        if (tier > 3u) tier = 3u;
        galaga_grid.group_hundreds = hundreds[tier];
        galaga_grid.group_image = popup[tier];
        image = challenge[(stage >> 2) & 7u];
        last = image;
    }
    for (slot = 0u; slot < 88u; slot += 2u) {
        if (slot == 40u) image = 8u;
        if (slot == 56u) image = last;
        if ((slot & 15u) == 0u) bits = flags[slot >> 4];
        galaga_prompt.code_color[slot + 8u] = image | (bits & 0x80u);
        bits <<= 1;
    }
}

/* $8920 stores alternating path and object selectors, with one gate
 * before each group. The active player's stream cursor is relative to
 * this array, so a target pointer never enters saved game state. */
typedef struct {
    uint8_t stream[128];
    uint8_t interval;     /* $92e2 */
    uint8_t bomb_mask;    /* $92e3 */
} galaga_wave_t;

CC8B_BSS galaga_wave_t galaga_wave;

/* $2c00 expands the packed difficulty row at $2cef. Its final byte
 * supplies the two motion-processor flags $99c8/$99c9. Challenge rows
 * clear both flags. Stage 14 uses fast dives but the original entry. */
static inline uint8_t galaga_fast_entry(void)
{
    uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
    return stage >= 8u && stage != 14u && (stage & 3u) != 3u;
}

static inline uint8_t galaga_fast_dive(void)
{
    uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
    return stage >= 12u && (stage & 3u) != 3u;
}

/* $25a2..26a7. Each group contains two columns of four regular enemies.
 * A mixed group adds one or two flybys in each column. Slot numbers for
 * these extra enemies are reused only after the group has flown past. */
static void galaga_build_wave(uint8_t frame)
{
    /* $26a8. Difficulty zero, indexed by stage. Stages 20..22 repeat
     * between challenges. The challenge plan cycles separately. */
    static const uint8_t plans[23] = {
        0, 0,1,0, 2,3,0,0, 4,6,5,0, 4,6,0,0, 7,9,8,0, 10,12,11
    };
    /* $26f4. Offsets of five pairs of approach selectors. The low
     * nibble of each insertion byte gives the extra enemy count, the
     * upper bits select their appearance in reverse insertion order. */
    static const uint8_t routes[13] = {0,10,0,20,30,0,20,30,0,20,30,0,20};
    static const uint8_t insertions[65] = {
        0,0,0,0,0,           0,0,0,0,0,
        0x82,0,0,2,2,        0x82,0,0,2,2,        0x82,0,0,2,2,
        0x82,0x42,0xf2,2,2,  0xa4,0x52,0xf2,2,2,  0x82,0x52,0xf2,2,2,
        0xa4,0x42,0xf4,4,4,  0xa4,0x52,0xf4,4,4,
        0xa4,0x54,0xf4,4,4,  0xa4,0x54,0xf4,4,4,  0xa4,0x54,0xf4,4,4
    };
    /* Four ordinary approach patterns, then eight challenges at $27de. */
    static const uint8_t paths[120] = {
        0x00,0xc0, 0x01,0x01, 0x41,0x41, 0x40,0x40, 0x00,0x00,
        0x42,0x82, 0x03,0x85, 0x43,0xc5, 0x42,0xc4, 0x02,0x84,
        0x02,0xc2, 0x03,0x85, 0x43,0xc5, 0x42,0xc4, 0x02,0x84,
        0x00,0xc0, 0x01,0xc1, 0x41,0x81, 0x40,0x80, 0x40,0x80,
        0x06,0xc6, 0x07,0x07, 0x47,0x47, 0x46,0x46, 0x06,0x06,
        0x08,0xc8, 0x09,0xc9, 0x09,0xc9, 0x48,0x48, 0x08,0x08,
        0x0a,0x4a, 0x0b,0xcb, 0x0b,0xcb, 0x0a,0x4a, 0x16,0x56,
        0x0c,0xcc, 0x0d,0x0d, 0x4d,0x4d, 0x0c,0xcc, 0x17,0xd7,
        0x0e,0x0e, 0x0f,0x0f, 0x4f,0x4f, 0x0e,0x0e, 0x4e,0x4e,
        0x10,0x10, 0x11,0xd1, 0x11,0xd1, 0x50,0x50, 0x10,0x10,
        0x12,0x12, 0x13,0x13, 0x53,0x53, 0x52,0x52, 0x12,0x12,
        0x14,0xd4, 0x15,0x15, 0x55,0x55, 0x14,0xd4, 0x14,0xd4
    };
    /* $286e. Four left-side slots then four right-side slots per group. */
    static const uint8_t slots[40] = {
        0x58,0x5a,0x5c,0x5e, 0x28,0x2a,0x2c,0x2e,
        0x30,0x34,0x36,0x32, 0x50,0x52,0x54,0x56,
        0x42,0x46,0x40,0x44, 0x4a,0x4e,0x48,0x4c,
        0x1a,0x1e,0x20,0x24, 0x22,0x26,0x18,0x1c,
        0x08,0x0c,0x12,0x16, 0x10,0x14,0x0a,0x0e
    };
    uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
    uint8_t seed = stage ^ frame;
    uint8_t plan, path, group, out = 0u;
    if ((stage & 3u) == 3u) {
        plan = 0u;
        path = 40u + ((stage >> 2) & 7u) * 10u;
        galaga_wave.interval = 0xffu;
    } else {
        if (stage > 22u) stage = 20u + (stage & 3u);
        plan = plans[stage];
        path = routes[plan];
        galaga_wave.interval = 20u;
    }
    galaga_wave.bomb_mask = plan >= 10u ? 3u : plan != 0u;
    for (group = 0u; group < 5u; ++group) {
        uint8_t mix = insertions[plan * 5u + group];
        uint8_t extra = mix & 15u;
        uint8_t pairs = 4u + (extra >> 1);
        uint8_t i, cell, start;
        galaga_wave.stream[out++] = 0x7eu;
        start = out + 1u;
        for (i = 0u; i < pairs; ++i) {
            galaga_wave.stream[out++] = paths[path];
            galaga_wave.stream[out++] = 0xffu;
            galaga_wave.stream[out++] = paths[path + 1u];
            galaga_wave.stream[out++] = 0xffu;
        }
        path += 2u;
        /* $2612. The arcade draw at $1000 samples CPU refresh timing.
         * Use a reproducible byte generator seeded by the stage and
         * frame instead. Retry occupied cells just as the board does. */
        while (extra) {
            seed = seed * 5u + 1u;
            i = seed >> 3;
            while (i >= pairs) i -= pairs;
            cell = start + (i << 2) + ((extra & 1u) << 1);
            if (galaga_wave.stream[cell] != 0xffu) continue;
            galaga_wave.stream[cell] = 0x38u | (extra << 1) | ((mix & 0x80u) >> 1);
            --extra;
            mix <<= 1;
        }
        /* $2636. Fill each column's four holes in original slot order.
         * The largest wave uses 125 bytes plus the optional captive
         * pair and the terminator, exactly the 128-byte stream. */
        i = group << 3;
        for (cell = start; cell < out; cell += 4u)
            if (galaga_wave.stream[cell] == 0xffu) galaga_wave.stream[cell] = slots[i++];
        for (cell = start + 2u; cell < out; cell += 4u)
            if (galaga_wave.stream[cell] == 0xffu) galaga_wave.stream[cell] = slots[i++];
    }

    /* $2681. A captured fighter can follow the last left-side path
     * when the current ship is single and the stage is ordinary. */
    if (((galaga_start.player_one[GALAGA_DUAL] - 1u) & galaga_start.player_one[GALAGA_CAPTURE_ACTIVE]) &&
        galaga_start.player_one[GALAGA_STAGE_PHASE]) {
        galaga_wave.stream[out] = galaga_wave.stream[out - 4u];
        ++out;
        galaga_wave.stream[out++] = 4u;
        galaga_prompt.code_color[4] = 0x87u;
    }
    galaga_wave.stream[out] = 0x7fu;
}

void galaga_first_wave(void)
{
    galaga_build_wave(galaga_clock.frame);
}

/* $9100..91ef. The two processors share twelve 20-byte motion records.
 * Position units are half-resolution coordinates with eight fraction bits.
 * A quarter turn changes angle by 256. The low two whole bits select the
 * quadrant. Slot is the pair offset in the shared object planes. */
typedef struct {
    uint16_t y, x, angle;
    uint8_t target_y, target_x;
    uint16_t path;
    uint8_t odd_speed, even_speed, turn, ticks;
    uint8_t bomb_ticks, bomb_mask;
    uint8_t slot, offset_x, offset_y, flags;
} galaga_flight_t;

CC8B_BSS galaga_flight_t galaga_flights[12];

/* Updated on the second CPU before the first CPU reads the count.
 * A newly occupied record counts even on the frame that it lands. */
CC8B_HOT uint8_t galaga_flying;           /* $9286 */
CC8B_HOT uint8_t galaga_previous_flying;  /* $9287 */

/* $9822 in the active bank is a pointer into a short stream. Only the
 * low offset is needed in C. $9842 opens the first group after READY. */
enum {
    GALAGA_FORMED = 3,
    GALAGA_GROUP_NUMBER = 5,
    GALAGA_ATTACK_PARITY = 11, /* $982c */
    GALAGA_ATTACK_PHASE = 0,   /* $9841 */
    GALAGA_ENTRY_OPEN = 1,
    GALAGA_GROUP_BREAK = 0x7e,
    GALAGA_ENTRY_END = 0x7f
};

/* $2974..29d0. Most sprites take the palette from the low three bits of
 * the seeded image. A bonus group insertion instead chooses its species
 * from the stream marker and whether this is the second group. */
static void galaga_launch_image(uint8_t flight, uint8_t actor)
{
    uint8_t slot = actor;
    uint8_t sprite;
    if ((actor & 0x78u) == 0x78u) slot &= 0xbfu;
    galaga_flights[flight].slot = slot;
    galaga_prompt.enabled[slot] = 7u;
    galaga_prompt.enabled[slot + 1u] = flight * 20u;
    galaga_flights[flight].bomb_mask = 0u;
    if ((slot & 0x38u) == 0x38u) {
        if (actor & 0x40u) sprite = 0x12u;
        else if (galaga_start.player_one[GALAGA_GROUP_NUMBER] == 2u) sprite = 8u;
        else sprite = 0x1bu;
    } else {
        sprite = galaga_prompt.code_color[slot];
        if (sprite & 0x80u) galaga_flights[flight].bomb_mask = galaga_wave.bomb_mask;
    }
    galaga_prompt.code_color[slot] = sprite & 0x78u;
    galaga_prompt.code_color[slot + 1u] = sprite & 7u;
}

/* $29d1..2a28. The upper three bits of each path word select a pair of
 * starting poses. $29eb reads the high nibble with RLD. Its write to the
 * program bank is ignored, so the following load sees the original byte.
 * The path value identifies movement data consumed by the second CPU. */
static void galaga_launch_path(uint8_t flight, uint8_t command)
{
    static const uint16_t paths[24] = {
        0x001d, 0x2067, 0x409f, 0x20d4, 0x017b, 0x61b0, 0x01e8, 0x21f5,
        0x020b, 0x221b, 0x822b, 0x2241, 0x825d, 0x2279, 0x029e, 0x22ba,
        0x02d9, 0x22fb, 0x031d, 0x2333, 0x0fda, 0x2ff0, 0xa22b, 0xa25d
    };
    static const uint8_t poses[36] = {
        155,52,3, 155,68,3, 35,0,0, 35,120,2,
        155,44,3, 155,76,3, 43,0,0, 43,120,2,
        155,52,3, 155,52,3, 155,68,3, 155,68,3
    };
    uint16_t path = paths[command & 0x3fu];
    uint8_t pose = (uint8_t)((path >> 13) * 6u);
    if (command & 0x40u) pose += 3u;
    galaga_flights[flight].path = path & 0x1fffu;
    galaga_flights[flight].y = (uint16_t)poses[pose] << 8;
    galaga_flights[flight].x = (uint16_t)poses[pose + 1u] << 8;
    galaga_flights[flight].angle = (uint16_t)poses[pose + 2u] << 8;
    galaga_flights[flight].ticks = 1u;
    galaga_flights[flight].bomb_ticks = (command & 1u) ? 68u : 8u;
    galaga_flights[flight].flags = (command & 0x40u) ? 0x81u : 1u;
}

/* Main task 8, $2916..2a3b. A command with bit 7 set can launch on
 * the very next tick. Otherwise it waits for an eight-frame boundary.
 * A full motion pool defers the command without advancing the cursor. */
void galaga_launch_tick(uint8_t frame, uint8_t airborne)
{
    uint8_t cursor = galaga_start.player_one[GALAGA_WAVE_CURSOR];
    uint8_t flight, actor, command;
    if (cursor >= 128u) return;
    command = galaga_wave.stream[cursor];
    if (command == GALAGA_ENTRY_END) {
        if (!airborne) galaga_start.player_one[GALAGA_FORMED] = 1u;
        return;
    }
    if (command == GALAGA_GROUP_BREAK) {
        if (!galaga_start.player_one_tail[GALAGA_ENTRY_OPEN]) return;
        if (airborne) {
            galaga_clock.wave_delay = 2u;
            return;
        }
        if (!galaga_start.player_one[GALAGA_STAGE_PHASE] && galaga_clock.wave_delay) {
            if (galaga_clock.wave_delay == 1u) galaga_start.challenge_targets = 8u;
            return;
        }
        ++galaga_start.player_one[GALAGA_GROUP_NUMBER];
        ++galaga_start.player_one[GALAGA_WAVE_CURSOR];
        return;
    }
    if (!(command & 0x80u) && (frame & 7u)) return;
    if (cursor == 127u || (command & 0x3fu) >= 24u) return;
    actor = galaga_wave.stream[cursor + 1u];
    if (actor & 0x81u) return;
    for (flight = 0u; flight < 12u; ++flight) {
        if (!(galaga_flights[flight].flags & 1u)) {
            /*@ assert(flight < 12u); @*/
            galaga_launch_image(flight, actor);
            galaga_launch_path(flight, command);
            galaga_start.player_one[GALAGA_WAVE_CURSOR] += 2u;
            return;
        }
    }
}

/* Second CPU $0e5f..0ec0. The angle is linear inside each octant.
 * Mirroring a fraction uses a complement, including exact diagonals. */
static uint16_t galaga_bearing(uint8_t x, uint8_t y, uint8_t tx, uint8_t ty)
{
    uint8_t octant = 0u, small, large, fraction;
    uint8_t dx = tx - x;
    uint8_t dy = ty - y;
    if (tx < x) {
        octant = 1u;
        dx = 0u - dx;
    }
    if (ty < y) {
        octant ^= 3u;
        dy = 0u - dy;
    }
    if (dy < dx) {
        small = dy;
        large = dx;
        octant = (octant << 1) | (octant & 1u);
    } else {
        small = dx;
        large = dy;
        octant = (octant << 1) | ((octant ^ 1u) & 1u);
    }
    if (small == large) fraction = large ? 255u : 0u;
    else {
        /* The low byte of (small * 256) / large. */
        uint8_t n = 8u;
        fraction = 0u;
        do {
            uint8_t carry = small >> 7;
            small <<= 1;
            fraction <<= 1;
            if (carry || small >= large) {
                small -= large;
                ++fraction;
            }
        } while (--n);
    }
    if (octant & 1u) fraction ^= 255u;
    return ((uint16_t)octant << 7) | (fraction >> 1);
}

/* $0100. Each object slot names a row and a column in the grid. */
static const uint8_t galaga_anchors[96] = {
    20,6,20,12,20,8,20,10,28,0,28,18,30,0,30,18,
    28,2,28,16,30,2,30,16,28,4,28,14,30,4,30,14,
    28,6,28,12,30,6,30,12,28,8,28,10,30,8,30,10,
    22,6,22,12,22,8,22,10,24,0,24,18,26,0,26,18,
    24,2,24,16,26,2,26,16,24,4,24,14,26,4,26,14,
    24,6,24,12,26,6,26,12,24,8,24,10,26,8,26,10
};

/* $0aa0..0b15. The target pair ($0100) names the row and column
 * anchors. Subtract the moving grid's displacement before aiming,
 * then add it back to each displayed position during the approach. */
static void galaga_return_to_grid(galaga_flight_t *f, uint8_t flipped)
{
    uint8_t slot = f->slot;
    uint8_t row = galaga_anchors[slot], column = galaga_anchors[slot + 1u];
    uint8_t dx = galaga_grid.motion[column], dy = galaga_grid.motion[row];
    galaga_prompt.enabled[slot] = 9u;
    f->offset_x = dx;
    f->offset_y = dy;
    if (flipped) {
        dx = 0u - dx;
        dy = 0u - dy;
    }
    f->x -= (uint16_t)(int8_t)dx << 7;
    f->y += (uint16_t)(int8_t)dy << 7;
    f->target_x = galaga_grid.motion[column + 1u] >> 1;
    f->target_y = galaga_grid.motion[row + 1u];
    f->angle = galaga_bearing(f->x >> 8, f->y >> 8, f->target_x, f->target_y);
    f->flags |= 0x40u;
}

typedef struct {
    uint8_t entry, pulsing, drifting; /* $9008..900a */
    uint8_t counting, alive;          /* $92a6..92a7 */
} galaga_swarm_t;

CC8B_HOT galaga_swarm_t galaga_swarm;

/* Sub $0a01. A butterfly commits to one of eight turns partway
 * through its run. Quantize the signed horizontal separation from
 * the fighter after mirroring it into this flight's coordinates. */
static uint8_t galaga_dive_aim(galaga_flight_t *f, uint8_t flipped)
{
    uint8_t x = galaga_prompt.position[GALAGA_FIGHTER];
    uint8_t distance;
    if (x < 30u) x = 30u;
    if (x > 209u) x = 209u;
    if (flipped) x = 242u - x;
    x >>= 1;
    distance = x - (f->x >> 8);
    distance = (distance >> 1) | (x < (f->x >> 8) ? 128u : 0u);
    if (f->flags & 0x80u) distance = 0u - distance;
    distance += 24u;
    if (distance & 0x80u) distance = 0u;
    if (distance >= 48u) distance = 47u;
    return distance / 6u;
}

/* Main $2c00, difficulty zero. Each stage selects four packed
 * settings. The first pair indexes the bomb and boss tables and
 * the second selects butterfly and bee timers. The third byte gives
 * the early/late simultaneous dive limits. Only the low nibble of
 * the fourth byte is needed for continuous attacks. */
static const uint8_t galaga_attack_rows[104] = {
    0x00,0x00,0x12, 6,  0x00,0x11,0x22, 6,  0x00,0x00,0x00, 0,
    0x11,0x12,0x23, 7,  0x11,0x12,0x23, 7,  0x00,0x11,0x23, 7,
    0x00,0x00,0x00, 0,  0x21,0x23,0x33, 8,  0x21,0x24,0x33, 8,
    0x21,0x25,0x34, 8,  0x00,0x00,0x00, 0,  0x22,0x25,0x34, 8,
    0x32,0x36,0x44, 8,  0x11,0x11,0x23, 7,  0x00,0x00,0x00, 0,
    0x32,0x36,0x45, 8,  0x32,0x46,0x45, 9,  0x32,0x67,0x45, 9,
    0x00,0x00,0x00, 0,  0x42,0x67,0x46,10,  0x42,0x78,0x56,10,
    0x52,0x78,0x56,10,  0x00,0x00,0x00, 0,  0x52,0x88,0x56,12,
    0x62,0x99,0x57,12,  0x62,0x99,0x57,12
};
static CC8B_BSS uint8_t galaga_attack_row;

static uint8_t galaga_attack_band(void)
{
    uint8_t alive = galaga_swarm.alive;
    if (alive >= 40u) return 4u;
    if (alive >= 30u) return 3u;
    if (alive >= 20u) return 2u;
    return alive >= 10u;
}

/* $0909. A full formation indexes the next row's first byte. */
static uint8_t galaga_dive_bombs(void)
{
    static const uint8_t masks[29] = {
        3,3,1,1,  3,3,3,1,  7,3,3,1,  7,3,3,3,
        7,7,3,3,  15,7,3,3,  15,7,7,3,  15
    };
    return masks[(galaga_attack_rows[galaga_attack_row] >> 4) * 4u + galaga_attack_band()];
}

/* Sub $053a and $0bd1. The last attackers keep diving until the
 * fighter is lost, then return at the next decision point. */
enum { GALAGA_SOUND_DIVE = 19 };
/* Latched before the two motion tasks, also used by the main CPU to
 * prevent a fresh attacker delaying the rescued fighter indefinitely. */
static CC8B_BSS uint8_t galaga_attacks_paused;
static uint8_t galaga_repeat_dive(void)
{
    return galaga_swarm.alive < galaga_attack_rows[galaga_attack_row + 3u]
        && galaga_start.player_one_tail[GALAGA_ENTRY_OPEN]
        && !galaga_pilot.loss && !galaga_attacks_paused;
}

/* Sub $034f..0443. Each attack has an initial descent, an optional
 * repeat and a return. Keep one-byte offsets into the movement plan.
 * Two-byte destinations have a padding byte so that every original
 * handoff still has the same path value in the shared flight record. */
enum {
    DIVE_JUMP = 128, DIVE_RETURN, DIVE_FAST, DIVE_HOME, DIVE_AIM,
    DIVE_DESCEND, DIVE_ARM, DIVE_TOP, DIVE_COLUMN, DIVE_ROW
};

static uint8_t galaga_dive_segment(galaga_flight_t *f, uint8_t flipped)
{
    static const uint8_t legs[245] = {
        /* Bee */
        0x12,24,30,  0x12,0,52,  0x12,0xfb,38,  0x12,0,2,
        DIVE_DESCEND,46,  0x12,0xfa,60,  DIVE_RETURN,79,0,
        0x12,0xf8,16,  0x12,0xfa,92,  0x12,0,35,  DIVE_TOP,
        DIVE_COLUMN,  DIVE_FAST,45,0,  DIVE_ARM,171,  0x12,1,40,
        0x12,10,24,  DIVE_JUMP,3,0,  DIVE_ARM,176,  0x23,8,30,
        0x23,0,25,  0x23,0xf8,22,  0x23,0,2,  DIVE_DESCEND,48,
        0x23,0xf7,38,  DIVE_RETURN,79,0,  0x23,0xf0,10,  0x23,0xf5,49,
        0x23,0,16,  DIVE_JUMP,29,0,  0x12,0xf8,16,  0x12,0,64,
        DIVE_HOME,  0x12,0,255,  0xff,
        /* Butterfly */
        0x12,24,29,  0x12,0,40,  0x12,0xfa,2,  DIVE_AIM,63,59,54,50,40,38,36,34,
        0x12,4,48,  0x12,0xfc,48,  0x12,0,24,  DIVE_TOP,
        DIVE_COLUMN,  DIVE_RETURN,189,0,  DIVE_FAST,136,0,
        DIVE_ARM,176,  0x12,1,40,  0x12,10,21,  DIVE_JUMP,93,0,
        DIVE_ARM,192,  0x23,8,16,  0x23,0,35,  0x23,0xf8,15,
        0x23,0,72,  DIVE_TOP,  DIVE_COLUMN,  DIVE_RETURN,189,0,
        DIVE_ARM,176,  0x23,8,32,  0x23,0,8,  0x23,0xf8,2,
        DIVE_AIM,52,49,45,41,34,38,31,24,  0x23,8,24,  0x23,0xf8,24,
        0x23,0,16,  DIVE_TOP,  DIVE_COLUMN,  DIVE_JUMP,125,0,
        DIVE_HOME,  0x12,0,255,  0xff,
        /* Boss and escorts */
        0x12,24,20,  0x12,3,42,  0x12,16,64,  0x12,1,32,
        0x12,0xfe,113,  DIVE_COLUMN,  DIVE_ROW,  DIVE_RETURN,189,0,
        DIVE_FAST,225,0,  DIVE_ARM,171,  0x12,2,32,  DIVE_JUMP,197,0,
        DIVE_ARM,176,  0x23,4,26,  0x23,3,29,  0x23,26,37,
        0x23,3,16,  0x23,0xfd,72,  DIVE_JUMP,209,0,
    };
    uint8_t leg, action, turn, x, y;
    if (f->path < 0x34fu || f->path >= 0x444u) return 0u;
    leg = f->path - 0x34fu;
    /* Branches take effect on this tick. Changing the repeat speed,
     * rearming or repositioning instead waits until the next tick. */
    for (;;) {
        action = legs[leg];
        switch (action) {
        case DIVE_JUMP:
            leg = legs[leg + 1u];
            continue;
        case DIVE_RETURN:
            leg = galaga_repeat_dive() ? leg + 3u : legs[leg + 1u];
            continue;
        case DIVE_HOME:
            galaga_return_to_grid(f, flipped);
            ++leg;
            continue;
        case DIVE_FAST:
            leg = galaga_fast_dive() ? legs[leg + 1u] : leg + 3u;
            break;
        case DIVE_AIM:
            /* $0a01. Extend the current butterfly turn by the duration
             * selected for the fighter's horizontal position. */
            f->ticks = legs[leg + 1u + galaga_dive_aim(f, flipped)];
            f->path = 0x34fu + leg + 9u;
            return 1u;
        case DIVE_DESCEND:
            /* $0b4e. Wait on this heading for the bee's trigger row.
             * Zero ticks wraps to 255 until the test at $0c2d succeeds. */
            f->target_y = legs[leg + 1u];
            f->target_x = 0u;
            f->flags |= 0x20u;
            f->path = 0x34fu + leg + 2u;
            return 1u;
        case DIVE_ARM:
            /* $0ba8. Reset the heading and arm the next two drops. */
            turn = legs[leg + 1u];
            if (f->flags & 0x80u) turn = 128u - turn;
            f->angle = (uint16_t)turn << 2;
            f->bomb_ticks = 30u;
            f->bomb_mask = galaga_dive_bombs();
            leg += 2u;
            break;
        case DIVE_TOP:
            f->y = (f->y & 255u) | 0x9c00u;
            ++leg;
            break;
        case DIVE_COLUMN:
            /* $0b5f. Reappear above this enemy's column. Keep each
             * fractional byte and hold the visible sprite still. */
            x = galaga_grid.position[galaga_anchors[f->slot + 1u]];
            if (flipped) x = 242u - x;
            f->x = (f->x & 255u) | ((uint16_t)(x >> 1) << 8);
            if (galaga_repeat_dive()) {
                galaga_front.requests[GALAGA_SOUND_DIVE] = 1u;
                EB_HW_AUDIO_COMMAND(GALAGA_SOUND_DIVE, 1u);
            }
            ++leg;
            break;
        case DIVE_ROW:
            y = galaga_grid.motion[galaga_anchors[f->slot] + 1u] + 32u;
            f->y = (f->y & 255u) | ((uint16_t)y << 8);
            ++leg;
            break;
        default:
            /* Alternating speeds, signed turn per tick, duration. */
            if (action != 0x12u && action != 0x23u) return 0u;
            f->odd_speed = action & 15u;
            f->even_speed = action >> 4;
            turn = legs[leg + 1u];
            f->turn = (f->flags & 0x80u) ? 0u - turn : turn;
            f->ticks = legs[leg + 2u];
            f->path = 0x34fu + leg + 3u;
            return 1u;
        }
        f->path = 0x34fu + leg;
        f->ticks = 1u;
        return 2u;
    }
}

/* During an abduction the boss remains a live flight. The beam task on
 * the main CPU holds its countdown at 255 until the beam has closed.
 * Keep that slot and the captured fighter's matching grid column distinct. */
enum {
    BEAM_IDLE, BEAM_AIM, BEAM_OPEN, BEAM_WAIT, BEAM_CLOSE, BEAM_BREAK,
    BEAM_TOW, BEAM_LAND, BEAM_RELEASE, BEAM_CAPTION
};
typedef struct {
    uint8_t phase, column, boss, flight;
    uint8_t rows, ticks, interval, lifting, caught, engaged;
} galaga_beam_t;
static CC8B_BSS galaga_beam_t galaga_beam;

/* $0454 and $046b on the motion CPU. The first turn is shared by the
 * approach, the return carrying a fighter, and the ordinary boss dive.
 * On a miss, leave through the bottom and resume a normal attack. */
static uint8_t galaga_capture_leg(galaga_flight_t *f, uint8_t flipped)
{
    uint8_t speed = 0x12u, turn = 0u;
    switch (f->path) {
    case 0x0444u:
        turn = 24u;
        f->ticks = 20u;
        break;
    case 0x0447u:
        turn = 3u;
        f->ticks = 42u;
        break;
    case 0x044au:
        turn = 16u;
        f->ticks = 64u;
        break;
    case 0x044du:
        turn = 1u;
        f->ticks = 32u;
        break;
    case 0x0450u:
        turn = 0xfeu;
        f->ticks = 120u;
        break;
    case 0x0453u:
        galaga_prompt.position[f->slot] = 0u;
        galaga_prompt.enabled[f->slot] = 0x80u;
        f->flags = 0u;
        return 2u;
    case 0x0454u:
    case 0x046bu:
        turn = 24u;
        f->ticks = 20u;
        break;
    case 0x0457u: {
        /* Sub $0a53. Center the beam on an eight-pixel grid inside
         * the margins, then aim at half-resolution row 72. */
        uint8_t x = ((galaga_prompt.position[GALAGA_FIGHTER] + 3u) & 0xf8u) + 1u;
        if (x < 41u) x = 41u;
        if (x > 201u) x = 201u;
        if (flipped) x = 242u - x;
        galaga_beam.column = x;
        galaga_beam.phase = BEAM_AIM;
        galaga_beam.boss = f->slot;
        galaga_beam.flight = galaga_prompt.enabled[f->slot + 1u] / 20u;
        f->angle = galaga_bearing(f->x >> 8, f->y >> 8, x >> 1, 72u);
        ++f->path;
        f->ticks = 4u;
        break;
    }
    case 0x045bu:
        f->flags |= 0x20u;
        f->target_y = 72u;
        f->target_x = 0u;
        f->path += 2u;
        return 1u;
    case 0x045du:
        speed = 0u;
        turn = 0xfcu;
        f->ticks = 255u;
        break;
    case 0x0460u:
        speed = 0x23u;
        f->ticks = 48u;
        break;
    case 0x0463u:
        f->y = (f->y & 255u) | 0x9c00u;
        f->path = 0x0464u;
        f->ticks = 1u;
        return 2u;
    case 0x046eu:
        galaga_return_to_grid(f, flipped);
        ++f->path;
        f->ticks = 255u;
        break;
    default:
        return 0u;
    }
    f->odd_speed = speed & 15u;
    f->even_speed = speed >> 4;
    f->turn = (f->flags & 0x80u) ? 0u - turn : turn;
    f->path += 3u;
    return 1u;
}

/* Flight records retain the motion CPU's original path offsets. Store
 * just the movement data here. Omit its interrupt vectors, anchor table,
 * dive paths and unrelated code between the five data ranges. */
static uint16_t galaga_leg_index(uint16_t path)
{
    if (path >= 0x160u && path < 0x34fu) return 195u + (path - 0x160u);
    if (path >= 0x67u && path < 0xf8u) return 50u + (path - 0x67u);
    if (path >= 0x4bu && path < 0x66u) return 23u + (path - 0x4bu);
    if (path >= 0x1du && path < 0x34u) return path - 0x1du;
    if (path >= 0xfdau && path < 0xffdu) return 690u + (path - 0xfdau);
    return 0xffffu;
}

enum {
    GALAGA_LEG_BONUS = 0xf7, GALAGA_LEG_FAST = 0xf0,
    GALAGA_LEG_AIM = 0xfe, GALAGA_LEG_HOME = 0xfb, GALAGA_LEG_END = 0xff
};

/* Sub $090e..091f, $0bdc. A leg gives even/odd speeds, signed turn
 * and duration. Zero speed spins in place. Forks hold a relative path
 * displacement and one padding byte to preserve the original spacing.
 * The top routes for challenges 3 and 4 each have two launch poses. */
static uint8_t galaga_flight_segment(galaga_flight_t *f, uint8_t flipped)
{
    static const uint8_t legs[725] = {
        /* Top. Ordinary, bonus target and fast approach. */
        0x23,6,22,  0x23,0,25,  GALAGA_LEG_BONUS,40,0,  0x23,0xf0,2,
        GALAGA_LEG_FAST,53,0,  0x23,0xf0,36,  GALAGA_LEG_HOME,  0x23,0,255,
        GALAGA_LEG_END,
        0x23,0xf0,38,  0x23,20,19,  GALAGA_LEG_AIM,13,11,10,8,6,4,3,1,  0x23,0xff,255,
        GALAGA_LEG_END,
        0x44,0xe4,24,  GALAGA_LEG_HOME,  0x44,0,255,  GALAGA_LEG_END,
        /* Side. Ordinary, bonus target and fast approach. */
        0x23,8,8,  0x23,3,27,  0x23,8,15,  0x23,22,21,  GALAGA_LEG_BONUS,17,0,
        0x23,22,3,  GALAGA_LEG_FAST,30,0,  0x23,22,25,  GALAGA_LEG_HOME,  0x23,0,255,
        GALAGA_LEG_END,
        0x23,22,1,  GALAGA_LEG_AIM,13,12,10,8,6,4,3,1,  0x23,0xfc,48,  0x23,0,255,
        GALAGA_LEG_END,
        0x44,39,14,  GALAGA_LEG_HOME,  0x44,0,255,  GALAGA_LEG_END,
        /* Top, alternating speeds. Ordinary, bonus target and fast approach. */
        0x33,6,24,  0x23,0,24,  GALAGA_LEG_BONUS,17,0,  0x23,0xf0,8,
        GALAGA_LEG_FAST,33,0,  0x23,0xf0,32,  GALAGA_LEG_HOME,  0x23,0,255,
        GALAGA_LEG_END,
        0x23,0xf0,32,  0x23,16,13,  GALAGA_LEG_AIM,26,24,21,16,12,8,5,3,  0x23,0xfe,48,
        0x23,0,255,  GALAGA_LEG_END,
        0x33,0xe0,16,  GALAGA_LEG_HOME,  0x44,0,255,  GALAGA_LEG_END,
        /* Side, alternating speeds. Ordinary, bonus target and fast approach. */
        0x23,3,24,  0x33,4,16,  0x23,8,10,  0x44,22,18,  GALAGA_LEG_BONUS,128,0,
        0x44,22,3,  GALAGA_LEG_FAST,141,0,  0x44,22,29,  GALAGA_LEG_HOME,  0x23,0,255,
        GALAGA_LEG_END,
        /* $00f1. The score-card team turns once, then flies offscreen. */
        0x12,24,23,  0x12,0,128,  GALAGA_LEG_END,
        /* $0160. Resume the bonus and fast branches of the side route. */
        0x44,22,6,  GALAGA_LEG_AIM,12,11,10,8,6,4,2,1,  0x23,0xfe,48,  0x23,0,255,
        GALAGA_LEG_END,
        0x66,32,20,  GALAGA_LEG_HOME,  0x44,0,255,  GALAGA_LEG_END,
        /* Top, fast turn. Ordinary, bonus target and fast approach. */
        0x23,6,24,  0x23,0,24,  GALAGA_LEG_BONUS,17,0,  0x44,0xf0,8,
        GALAGA_LEG_FAST,33,0,  0x44,0xf0,32,  GALAGA_LEG_HOME,  0x23,0,255,
        GALAGA_LEG_END,
        0x44,0xf0,38,  0x23,16,11,  GALAGA_LEG_AIM,34,32,30,27,24,21,18,16,
        0x23,0xfe,48,  0x23,0,255,  GALAGA_LEG_END,
        0x66,0xe0,16,  GALAGA_LEG_HOME,  0x44,0,255,  GALAGA_LEG_END,
        /* Side, wide turn. Ordinary, bonus target and fast approach. */
        0x23,3,32,  0x23,8,15,  0x23,22,18,  GALAGA_LEG_BONUS,17,0,  0x23,22,3,
        GALAGA_LEG_FAST,33,0,  0x23,22,29,  GALAGA_LEG_HOME,  0x23,0,255,
        GALAGA_LEG_END,
        0x23,22,1,  GALAGA_LEG_AIM,13,12,11,9,7,5,3,2,  0x23,2,32,  0x23,0xfc,18,
        0x23,0,255,  GALAGA_LEG_END,
        0x44,32,20,  GALAGA_LEG_HOME,  0x44,0,255,  GALAGA_LEG_END,
        /* Challenge 1, top and side. */
        0x23,0,16,  0x23,1,64,  0x22,12,55,  0x23,0,255,  GALAGA_LEG_END,
        0x23,2,58,  0x23,16,9,  0x23,0,24,  0x23,32,16,  0x23,0,24,  0x23,32,13,
        0x23,0,255,  GALAGA_LEG_END,
        /* Challenge 2, top and side. */
        0x23,0,16,  0x23,1,48,  0,64,8,  0x23,0xff,48,  0x23,0,255,  GALAGA_LEG_END,
        0x23,0,48,  0x23,5,128,  0x23,5,76,  0x23,4,1,  0x23,0,80,  GALAGA_LEG_END,
        /* Challenge 3, top and side. */
        0x23,0,40,  0x23,6,29,  0x23,0,17,  0,64,8,  0x23,0,17,  0x23,0xfa,29,
        0x23,0,80,  GALAGA_LEG_END,
        0x23,0,33,  0,32,16,  0x23,0xf8,32,  0x23,0xff,32,  0x23,0xf8,27,
        0x23,0xe8,11,  0x23,0,33,  0,32,8,  0x23,0,66,  GALAGA_LEG_END,
        /* Challenge 4, top and side. */
        0x23,0,8,  0,32,8,  0x23,0xf0,32,  0x23,16,32,  0x23,0xf0,64,  0x23,16,32,
        0x23,0xf0,32,  0,32,8,  0x23,0,48,  GALAGA_LEG_END,
        0x23,16,12,  0x23,0,32,  0x23,0xe8,16,  0x23,0xf4,16,  0x23,0xe8,16,
        0x23,0xf4,50,  0x23,0xe8,16,  0x23,0xf4,50,  0x23,0xe8,16,  0x23,0xf4,16,
        0x23,0xe8,14,  0x23,2,48,  GALAGA_LEG_END,
        /* Challenge 5, top and side. */
        0x23,0xf1,8,  0x23,0,16,  0x23,5,60,  0x23,7,66,  0x23,10,64,  0x23,16,45,
        0x23,32,25,  0,0xfc,20,  0x23,2,74,  GALAGA_LEG_END,
        0x23,4,32,  0x23,0,22,  0x23,0xf0,48,  0x23,0,18,  0x23,16,48,  0x23,0,18,
        0x23,16,48,  0x23,0,22,  0x23,4,32,  0x23,0,16,  GALAGA_LEG_END,
        /* Challenge 6, top and side. */
        0x23,0,21,  0,32,8,  0x23,0,17,  0,0xe0,8,  0x23,0,24,  0,32,8,  0x23,0,19,
        0,0xe0,8,  0x23,0,31,  0,32,8,  0x23,0,48,  GALAGA_LEG_END,
        0x23,2,14,  0x23,0,52,  0x23,18,25,  0x23,0,32,  0x23,0xe0,14,  0x23,0,18,
        0x23,32,14,  0x23,0,12,  0x23,0xe0,14,  0x23,27,8,  0x23,0,16,  GALAGA_LEG_END,
        /* Challenge 7, top and side. */
        0x23,0,13,  0,0xc0,4,  0x23,0,33,  0,64,6,  0x23,0,81,  0,0xc0,6,  0x23,0,115,
        GALAGA_LEG_END,
        0x23,8,32,  0x23,0,22,  0x23,0xe0,12,  0x23,2,11,  0x23,17,12,  0x23,2,11,
        0x23,0xe0,12,  0x23,0,22,  0x23,8,32,  GALAGA_LEG_END,
        /* Challenge 8, top and side. */
        0x23,0,27,  0x23,0xf0,64,  0x23,0,9,  0x23,5,17,  0x23,0,16,  0x23,16,64,
        0x23,4,48,  GALAGA_LEG_END,
        0x23,2,53,  0x23,8,16,  0x23,16,60,  0x23,0,255,  GALAGA_LEG_END,
    };
    uint16_t path = f->path;
    uint16_t index;
    uint8_t speed, turn;
    /* The missed capture reuses the ordinary dive's column reset,
     * but its repeat branch skips the boss-specific row reset. */
    if (path == 0x0464u) {
        f->path = 0x0420u;
        galaga_dive_segment(f, flipped);
        f->path = 0x0465u;
        return 2u;
    }
    if (path == 0x0465u) {
        f->path = galaga_repeat_dive() ? 0x0425u : 0x040cu;
        return galaga_dive_segment(f, flipped);
    }
    if (path >= 0x444u && path < 0x473u) return galaga_capture_leg(f, flipped);
    if (path >= 0x34fu && path < 0x444u) return galaga_dive_segment(f, flipped);
    index = galaga_leg_index(path);
    if (index >= sizeof legs) return 0u;
    speed = legs[index];
    if (speed == GALAGA_LEG_END) {
        /* $0e4d. Retire card, challenge and bonus targets. */
        galaga_prompt.enabled[f->slot] = 0x80u;
        galaga_prompt.position[f->slot] = 0u;
        f->flags = 0u;
        return 2u;
    }
    if (speed == GALAGA_LEG_FAST) {
        /* $0955. Both alternatives consume one tick before turning. */
        if (galaga_fast_entry()) path += legs[index + 1u];
        else path += 3u;
        f->path = path;
        f->ticks = 1u;
        return 2u;
    }
    if (speed == GALAGA_LEG_AIM) {
        /* $0b16. Bonus targets extend their turn by one of eight times.
         * The sprite transfer latches fighter X before movement. Mirror
         * the aiming bands for the opposite launch and cocktail screen. */
        uint8_t x = galaga_prompt.position[GALAGA_FIGHTER];
        if (!x) x = 128u;
        if (!((f->flags >> 7) ^ flipped)) x = 242u - x;
        x += 14u;
        f->ticks = legs[index + x / 30u];
        f->path = path + 9u;
        return 1u;
    }
    if (speed == GALAGA_LEG_BONUS) {
        /* $0b98. Slots $38..3e peel away before the homing turn. */
        path += (f->slot & 0x38u) == 0x38u ? legs[index + 1u] : 3u;
        index = galaga_leg_index(path);
    } else if (speed == GALAGA_LEG_HOME) {
        galaga_return_to_grid(f, flipped);
        ++index;
        ++path;
    }
    if (index > sizeof legs - 3u) return 0u;
    speed = legs[index];
    if (speed && speed != 0x12u && speed != 0x22u && speed != 0x23u &&
        speed != 0x33u && speed != 0x44u && speed != 0x66u) return 0u;
    f->odd_speed = speed & 15u;
    f->even_speed = speed >> 4;
    turn = legs[index + 1u];
    f->turn = (f->flags & 0x80u) ? 0u - turn : turn;
    f->ticks = legs[index + 2u];
    f->path = path + 3u;
    return 1u;
}

/* $0c46..0d02. Use the pre-turn heading for this frame. Move at the
 * requested speed on the major axis and by a proportional amount on
 * the other. The slope folds about the middle of each quadrant. */
static void galaga_steer(galaga_flight_t *f, uint8_t frame)
{
    static const uint8_t flip[4] = {2u, 0u, 1u, 3u};
    uint8_t slot = f->slot;
    uint8_t angle = (uint8_t)f->angle;
    uint8_t quadrant = (f->angle >> 8) & 3u;
    uint8_t octant = (quadrant << 1) | (angle >> 7);
    uint8_t speed = (frame & 1u) ? f->odd_speed : f->even_speed;
    uint8_t pose = (quadrant & 1u) ? angle ^ 255u : angle;
    uint16_t major, minor;
    f->angle += (uint16_t)(int8_t)f->turn;
    if (pose >= 235u) pose = 6u;
    else {
        pose += 21u;
        pose = ((pose >> 1) + (pose >> 2)) >> 5;
    }
    galaga_prompt.code_color[slot] = (galaga_prompt.code_color[slot] & 0xf8u) | pose;
    galaga_prompt.attributes[slot] = flip[quadrant];
    major = (uint16_t)speed << 7;
    if ((octant + 1u) & 4u) major = 0u - major;
    if (angle & 0x80u) angle ^= 255u;
    minor = (uint16_t)angle * speed;
    if (((octant ^ 2u) - 1u) & 4u) minor = 0u - minor;
    if ((quadrant ^ octant) & 1u) {
        f->y += major;
        f->x += minor;
    } else {
        f->x += major;
        f->y += minor;
    }
}

/* Enemy fire occupies the eight sprite pairs after the player shots.
 * $92b0..bf stores a signed-magnitude X rate and a five-bit remainder
 * for each. The odd byte of each sprite holds Y, with bit 8 in attributes. */
typedef struct {
    uint8_t rate, fraction;
} galaga_bomb_t;
static CC8B_BSS galaga_bomb_t galaga_bombs[8];

static void galaga_bombs_reset(void)
{
    uint8_t slot;
    for (slot = GALAGA_FIRST_BOMB; slot < GALAGA_BOMB_END; slot += 2u) {
        galaga_prompt.enabled[slot] = 0x80u;
        galaga_prompt.position[slot] = 0u;
    }
    /* Both motion bytes are replaced on allocation. */
}

/* Motion CPU $0db5..0de8. The dividend's low byte still holds the Y
 * slot number. This small bias matters near a rounding boundary. Scale
 * the quotient by 5/32 and clamp to 48. A whole unit contributes 40,
 * so we only need the first whole bit and eight fractional bits. */
static uint8_t galaga_bomb_rate(uint8_t dx, uint8_t dy, uint8_t fraction)
{
    uint8_t rate = 0u, bits = 8u;
    if (dx >= dy) {
        dx -= dy;
        if (dx >= dy) return 48u;
        rate = 40u;
    }
    do {
        uint8_t carry = dx >> 7;
        dx = (dx << 1) | (fraction >> 7);
        fraction <<= 1;
        if (carry || dx >= dy) {
            dx -= dy;
            ++fraction;
        }
    } while (--bits);
    rate += ((uint16_t)fraction + (fraction >> 2)) >> 3;
    return rate > 48u ? 48u : rate;
}

/* Motion CPU $0d63..0df8. Sample the fighter once, on the release
 * frame. A blocked shot still consumes its bit in the flight mask. */
static void galaga_drop_bomb(galaga_flight_t *f)
{
    uint8_t slot, source, x, y, target, dx, dy, rate, index;
    if (!(f->bomb_mask & 1u) || f->y < 0x4c00u ||
        !galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] ||
        galaga_pilot.loss || galaga_clock.capture_delay) return;
    for (slot = GALAGA_FIRST_BOMB; slot < GALAGA_BOMB_END; slot += 2u)
        if (galaga_prompt.enabled[slot] == 0x80u) break;
    if (slot == GALAGA_BOMB_END) return;

    galaga_prompt.enabled[slot] = 6u;
    galaga_prompt.attributes[slot] = 1u;
    /* Advance byte indexes to the Y slots once for both sprite planes. */
    source = f->slot;
    x = galaga_prompt.position[source];
    ++source;
    y = galaga_prompt.position[source];
    galaga_prompt.position[slot] = x;
    ++slot;
    galaga_prompt.position[slot] = y;
    galaga_prompt.attributes[slot] = (galaga_prompt.attributes[slot] & 0xfeu)
                                   | (galaga_prompt.attributes[source] & 1u);
    y = (y >> 1) | (galaga_prompt.attributes[slot] << 7);
    target = galaga_prompt.position[GALAGA_FIGHTER];
    dx = target < x ? x - target : target - x;
    dy = y < 149u ? 149u - y : y - 149u;
    rate = galaga_bomb_rate(dx, dy, slot);
    index = (uint8_t)(slot - GALAGA_FIRST_BOMB) >> 1;
    galaga_bombs[index].rate = target < x ? rate | 0x80u : rate;
    galaga_bombs[index].fraction = 0u;
}

/* Main task 13, $1eaa..1f0d. Move down two then three pixels, retaining
 * the fractional X advance. The formation task clips expired shots. */
static void galaga_bombs_tick(void)
{
    uint8_t slot, index, rate, step, row;
    uint8_t fall = 2u + (galaga_clock.frame & 1u);
    for (slot = GALAGA_FIRST_BOMB; slot < GALAGA_BOMB_END; slot += 2u) {
        if (galaga_prompt.code_color[slot] != 0x30u || !galaga_prompt.position[slot]) {
            galaga_prompt.enabled[slot] = 0x80u;
            continue;
        }
        index = (uint8_t)(slot - GALAGA_FIRST_BOMB) >> 1;
        rate = galaga_bombs[index].rate;
        step = galaga_bombs[index].fraction + (rate & 0x7eu);
        galaga_bombs[index].fraction = step & 31u;
        step >>= 5;
        if (rate & 0x80u) step = 0u - step;
        galaga_prompt.position[slot] += step;
        row = slot + 1u;
        galaga_prompt.position[row] += fall;
        if (galaga_prompt.position[row] < fall)
            galaga_prompt.attributes[row] ^= 1u;
    }
}

/* $0d03..0d65. Screen Y is nine bits. Upright play mirrors the
 * half-pixel row before restoring the low bit. */
static void galaga_project_flight(galaga_flight_t *f, uint8_t flipped)
{
    uint8_t slot = f->slot;
    uint8_t x = (uint8_t)(f->x >> 7);
    uint16_t y = f->y >> 7;
    if (flipped) x = 0xf2u - x;
    else y = 0x161u - y;
    if (f->flags & 0x40u) {
        x += f->offset_x;
        y += (uint16_t)(int8_t)f->offset_y;
    }
    galaga_prompt.position[slot] = x;
    ++slot;
    galaga_prompt.position[slot] = (uint8_t)y;
    galaga_prompt.attributes[slot] = (galaga_prompt.attributes[slot] & 0xfeu) | ((y >> 8) & 1u);
    /* A blocked shot consumes a firing opportunity too. */
    if (!--f->bomb_ticks) {
        galaga_drop_bomb(f);
        f->bomb_mask >>= 1;
        f->bomb_ticks = galaga_wave.interval;
    }
}

/* $08d3. Count records on entry to the pass. The main CPU observes
 * the previous count. Return zero on an unsupported path or attack. */
uint8_t galaga_move_flights(uint8_t frame, uint8_t flipped)
{
    uint8_t i;
    galaga_previous_flying = galaga_flying;
    galaga_flying = 0u;
    for (i = 0u; i < 12u; ++i) {
        galaga_flight_t *f = &galaga_flights[i];
        uint8_t slot, status;
        if (!(f->flags & 1u)) continue;
        ++galaga_flying;
        slot = f->slot;
        if (slot >= 96u || (slot & 1u)) return 0u;
        status = galaga_prompt.enabled[slot];
        if (status != 7u && status != 9u && status != 3u) {
            galaga_prompt.enabled[slot] = 0x80u;
            galaga_prompt.position[slot] = 0u;
            f->flags = 0u;
            continue;
        }
        if (!--f->ticks) {
            uint8_t result = galaga_flight_segment(f, flipped);
            if (!result) return 0u;
            if (result == 2u) continue;
        }
        if ((f->flags & 0x40u) &&
            (uint8_t)((f->y >> 8) - f->target_y + 1u) <= 2u &&
            (uint8_t)((f->x >> 8) - f->target_x + 1u) <= 2u) {
            /* $0e0c. Snap to the anchor and give the formation task
             * ownership. Keep the final angle and sprite flags. */
            f->flags &= 0xfeu;
            f->y = (uint16_t)f->target_y << 8;
            f->x = (uint16_t)f->target_x << 8;
            galaga_prompt.enabled[slot] = 2u;
        } else {
            /* $0c2d. Start the bee's roll on the next tick when it
             * reaches the trigger row or has just passed it. */
            if ((f->flags & 0x20u) && (uint8_t)((f->y >> 8) - f->target_y + 1u) <= 1u) {
                f->ticks = 1u;
                f->flags &= 0xdfu;
            }
            galaga_steer(f, frame);
        }
        galaga_project_flight(f, flipped);
    }
    return 1u;
}

/* Even slots in the object planes also index pending hits. An odd byte
 * at the same board address belongs to an unrelated control register. */
typedef struct {
    uint8_t pending[96];         /* $9200, $9202, ... $925e */
    uint8_t airborne;            /* $9288, hits on flying enemies */
    uint8_t rescuing;            /* $901d, skip the captured fighters */
    uint8_t rescue_step;         /* $928b */
    uint8_t rescue_spin;         /* $928d */
    uint8_t trio_left;           /* $99b0..b2, transformed group award */
    uint8_t trio_hundreds;
    uint8_t trio_image;
} galaga_hits_t;

CC8B_BSS galaga_hits_t galaga_hits;

enum {
    GALAGA_SHOTS_HIT = 3,        /* $9844 in player_one_tail */
    GALAGA_CAPTIVE = 7,          /* $9828 in player_one, 1 if absent */
    GALAGA_TRIO_LEADER = 12,     /* $982d */
    GALAGA_BOSS_AWARD = 15,      /* $9830, four pairs of points and image */
    GALAGA_HUNDREDS = 15,        /* $929f in the pending score counters */
    GALAGA_HIT_NORMAL = 0x81
};

/* The byte after a moving object's state holds the offset into twelve
 * 20-byte records. Clear only the motion flags so the slot can be reused. */
static void galaga_stop_flight(uint8_t enemy)
{
    uint8_t offset = galaga_prompt.enabled[enemy + 1u];
    if (offset < 240u) galaga_flights[offset / 20u].flags = 0u;
}

/* Sub $081e..08c9. Return the pending explosion or points image. A
 * completed challenge group takes precedence over a single target. */
static uint8_t galaga_air_hit(uint8_t enemy, uint8_t color)
{
    uint8_t boss;
    galaga_stop_flight(enemy);
    ++galaga_hits.airborne;
    if (!--galaga_start.challenge_targets) {
        galaga_start.score_events[GALAGA_HUNDREDS] += galaga_grid.group_hundreds;
        return galaga_grid.group_image;
    }
    if (color == 7u) return 0xb8u;
    if (galaga_start.player_one[GALAGA_TRIO_LEADER] == enemy || (enemy & 0x38u) == 0x38u) {
        if (--galaga_hits.trio_left) return GALAGA_HIT_NORMAL;
        galaga_start.score_events[GALAGA_HUNDREDS] += galaga_hits.trio_hundreds;
        return galaga_hits.trio_image;
    }
    if (color != 1u) return GALAGA_HIT_NORMAL;

    /* A diving boss may have a fighter in tow. Its matching slot in the
     * first four pairs begins the rescue sequence on this very hit. */
    boss = enemy & 7u;
    if (galaga_prompt.enabled[boss] == 9u) {
        galaga_stop_flight(boss);
        galaga_prompt.code_color[boss + 1u] = 9u;
        galaga_start.player_one[GALAGA_CAPTIVE] = boss;
        galaga_prompt.enabled[boss] = 0u;
        galaga_hits.rescue_step = 0u;
        galaga_hits.rescuing = 1u;
        galaga_hits.rescue_spin = 1u;
        galaga_front.requests[17] = 1u;
        EB_HW_AUDIO_COMMAND(17u, 1u);
    }
    galaga_clock.capture_delay = 6u;
    galaga_start.score_events[GALAGA_HUNDREDS] += galaga_start.player_one[GALAGA_BOSS_AWARD + boss];
    return galaga_start.player_one[GALAGA_BOSS_AWARD + boss + 1u];
}

/* Sub $07d7..0814. The main CPU collects these score counters later.
 * States 1 and 2 occupy the formation. Flying targets count twice. */
static void galaga_destroy_enemy(uint8_t enemy, uint8_t color, uint8_t state)
{
    uint8_t sound, points = 1u, image = GALAGA_HIT_NORMAL;
    if ((uint8_t)(state - 1u) > 1u) {
        image = galaga_air_hit(enemy, color);
        points = 2u;
    }
    galaga_hits.pending[enemy] = image;
    if (galaga_start.player_one[GALAGA_CAPTIVE] == enemy) {
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
        galaga_start.player_one[GALAGA_CAPTIVE] = 1u;
    }
    sound = 1u + ((color - 1u) & 3u);
    if (color == 7u) {
        sound = 7u;
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
    }
    galaga_front.requests[sound] = 1u;
    EB_HW_AUDIO_COMMAND(sound, 1u);
    galaga_start.score_events[color] += points;
}

/* Both the tractor beam and rescue rotate a fighter through the seven
 * poses in each quadrant. $2188 converts the two flip bits to a quadrant
 * and back. Stop only on the next upright pose, never partway through. */
static uint8_t galaga_spin(uint8_t slot, uint8_t keep_turning)
{
    uint8_t quadrant = galaga_prompt.attributes[slot] & 3u;
    uint8_t pose = galaga_prompt.code_color[slot] & 7u;
    quadrant ^= quadrant >> 1;
    if (!keep_turning && !quadrant && pose == 6u) return 1u;
    if (quadrant & 1u) {
        if (pose) --pose;
        else { --quadrant; ++pose; }
    } else {
        if (pose < 6u) ++pose;
        else { quadrant = (quadrant - 1u) & 3u; --pose; }
    }
    galaga_prompt.code_color[slot] = pose;
    galaga_prompt.attributes[slot] = quadrant ^ (quadrant >> 1);
    return 0u;
}

static void galaga_center(uint8_t slot, uint8_t target)
{
    if (galaga_prompt.position[slot] < target) ++galaga_prompt.position[slot];
    else if (galaga_prompt.position[slot] > target) --galaga_prompt.position[slot];
}

/* Main $2000. After the escorting boss dies, wait for the remaining
 * dives. The player keeps control until the rescued ship faces up.
 * A fighter lost in the meantime is replaced instead of doubled. */
static void galaga_rescue(void)
{
    uint8_t slot = galaga_start.player_one[GALAGA_CAPTIVE];
    uint8_t partner;
    if (!galaga_hits.rescue_step) {
        galaga_hits.rescue_step = 1u;
        galaga_clock.capture_delay = 2u;
        return;
    }
    if (galaga_hits.rescue_step == 1u) {
        galaga_hits.rescue_spin = galaga_clock.capture_delay | galaga_previous_flying;
        if (galaga_spin(slot, galaga_hits.rescue_spin)) galaga_hits.rescue_step = 2u;
        return;
    }
    if (galaga_prompt.position[slot] != 128u) galaga_center(slot, 128u);
    else if (galaga_prompt.position[slot + 1u] != 41u || !galaga_prompt.attributes[slot + 1u]) {
        if (!++galaga_prompt.position[slot + 1u]) galaga_prompt.attributes[slot + 1u] ^= 1u;
    } else galaga_hits.rescue_step = 3u;
    partner = galaga_prompt.code_color[GALAGA_FIGHTER] == 6u;
    if (partner && galaga_prompt.position[GALAGA_FIGHTER] != 113u) {
        galaga_center(GALAGA_FIGHTER, 113u);
        return;
    }
    if (galaga_hits.rescue_step != 3u) return;
    galaga_prompt.position[slot] = 0u;
    galaga_prompt.enabled[slot] = 0x80u;
    if (partner) {
        galaga_start.player_one[GALAGA_DUAL] = 1u;
        galaga_prompt.code_color[GALAGA_WINGMAN] = 6u;
        galaga_prompt.code_color[GALAGA_WINGMAN + 1u] = 9u;
        galaga_prompt.position[GALAGA_WINGMAN] = 128u;
        galaga_prompt.position[GALAGA_WINGMAN + 1u] = 41u;
        galaga_prompt.attributes[GALAGA_WINGMAN] = 0u;
        galaga_prompt.attributes[GALAGA_WINGMAN + 1u] = 1u;
    } else {
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
        galaga_spawn_fighter(0u);
        galaga_prompt.position[GALAGA_FIGHTER] = 128u;
    }
    galaga_hits.rescuing = 0u;
    galaga_front.requests[17] = 0u;
    EB_HW_AUDIO_COMMAND(17u, 0u);
}

/* Main $238a. Ten rows of a six-column cone. The first five rows
 * have a transparent character on each side. Each lower row adds six
 * consecutive character codes. The tile map advances up the columns. */
static void galaga_beam_row(uint8_t row, uint8_t erase)
{
    uint16_t cell = 0x438u - ((uint16_t)galaga_beam.column << 2) + row;
    uint8_t col, glyph = row < 6u ? 0x4eu + ((row - 1u) << 2) : 0x62u + (row - 6u) * 6u;
    for (col = 0u; col < 6u; ++col) {
        uint8_t tile = 0x24u;
        if (!erase && (row >= 6u || (col && col < 5u))) tile = glyph++;
        EB_HW_TILE_WRITE(cell, tile);
        cell -= 32u;
    }
}

/* Main $2222. Change the entire beam's palette every fourth frame.
 * The color writes include rows which have not been drawn yet. */
static void galaga_beam_color(void)
{
    uint16_t cell = 0x399u - ((uint16_t)galaga_beam.column << 2);
    uint8_t col, row, color = (galaga_clock.frame >> 2) & 3u;
    color = color ? color + 23u : 24u;
    for (col = 0u; col < 6u; ++col) {
        for (row = 0u; row < 10u; ++row) {
            EB_HW_COLOR_WRITE(cell, color);
            ++cell;
        }
        cell += 22u;
    }
}

/* $20f2. Lift one pixel per tick. A shot fired during the spin follows
 * the current pose. Destroying the boss releases the ship and lets it
 * descend under its own power before steering resumes. */
static void galaga_lift(void)
{
    uint8_t upright = galaga_spin(GALAGA_FIGHTER, galaga_beam.lifting);
    if (galaga_beam.phase == BEAM_BREAK || galaga_beam.phase == BEAM_RELEASE) {
        if (galaga_prompt.position[GALAGA_FIGHTER + 1u] != 41u) {
            if (!++galaga_prompt.position[GALAGA_FIGHTER + 1u])
                galaga_prompt.attributes[GALAGA_FIGHTER + 1u] ^= 1u;
        } else if (upright) galaga_beam.lifting = 0u;
        return;
    }
    if (upright) {
        galaga_beam.caught = 1u;
        return;
    }
    if (!galaga_beam.lifting) return;
    galaga_center(GALAGA_FIGHTER, galaga_prompt.position[galaga_beam.boss]);
    if (!galaga_prompt.position[GALAGA_FIGHTER + 1u]--)
        galaga_prompt.attributes[GALAGA_FIGHTER + 1u] ^= 1u;
    if (galaga_prompt.position[GALAGA_FIGHTER + 1u] == 224u) {
        galaga_beam.lifting = 0u;
        galaga_prompt.code_color[GALAGA_FIGHTER + 1u] = 7u;
    }
}

static void galaga_beam_sound(uint8_t cue, uint8_t enabled)
{
    galaga_front.requests[cue] = enabled;
    EB_HW_AUDIO_COMMAND(cue, enabled);
}

/* Main $19b2. Pause for the caption and the captured-fighter music.
 * Transfer the red fighter from the player's slot to the boss's column.
 * It trails the returning boss, then rises 36 pixels into the back row. */
static void galaga_tow(const uint8_t *table)
{
    uint8_t boss = galaga_beam.boss;
    uint8_t captive = boss & 7u;
    if (galaga_clock.capture_delay) {
        if (galaga_clock.capture_delay == 4u) {
            galaga_clock.capture_delay = 3u;
            galaga_beam_sound(9u, 1u);
        }
        galaga_flights[galaga_beam.flight].ticks = 4u;
        return;
    }
    if (galaga_beam.phase == BEAM_TOW) {
        galaga_draw_message(table, 11u, 0x83b1u);
        galaga_prompt.position[GALAGA_FIGHTER] = 0u;
        galaga_prompt.code_color[captive] = galaga_prompt.code_color[captive + 1u] = 7u;
        galaga_prompt.attributes[captive] = 0u;
        galaga_beam.phase = BEAM_LAND;
    }
    if (galaga_prompt.enabled[boss] == 9u) {
        galaga_prompt.position[captive] = galaga_prompt.position[boss];
        galaga_prompt.position[captive + 1u] = galaga_prompt.position[boss + 1u] + 16u;
        galaga_prompt.attributes[captive + 1u] = galaga_prompt.attributes[boss + 1u] ^
            (galaga_prompt.position[captive + 1u] < 16u);
    } else if (galaga_beam.rows < 36u) {
        ++galaga_beam.rows;
        galaga_prompt.code_color[captive] = 6u;
        if (!galaga_prompt.position[captive + 1u]--) galaga_prompt.attributes[captive + 1u] ^= 1u;
    } else {
        galaga_prompt.enabled[captive] = 1u;
        galaga_start.player_one[GALAGA_CAPTIVE] = 1u;
        galaga_beam_sound(9u, 0u);
        galaga_beam.phase = BEAM_IDLE;
        galaga_beam.engaged = 0u;
        galaga_pilot.loss = 2u;
    }
}

/* Main $21cb..2389. The aperture opens a row at a time. Only the
 * 64-frame hold can latch the ship. Its 54-pixel mouth uses a wrapped
 * byte comparison, so the two boundary pixels are asymmetric. */
static void galaga_beam_tick(const uint8_t *table)
{
    galaga_flight_t *flight = &galaga_flights[galaga_beam.flight];
    uint8_t phase = galaga_beam.phase;
    if (phase == BEAM_CAPTION) {
        /* Task 17 precedes the beam task. Its first tick, including
         * the caption and divider reload, is on the next interrupt. */
        galaga_beam.phase = BEAM_TOW;
        galaga_draw_message(table, 10u, 0u);
        galaga_clock.capture_delay = 6u;
        return;
    }
    if (phase == BEAM_TOW || phase == BEAM_LAND) {
        galaga_tow(table);
        return;
    }
    if (phase == BEAM_AIM) {
        if (galaga_prompt.enabled[galaga_beam.boss] != 9u) {
            galaga_beam.phase = BEAM_IDLE;
            return;
        }
        if (flight->odd_speed) return;
        flight->turn = flight->angle & 256u ? 0xf4u : 12u;
        if ((uint8_t)((flight->angle >> 1) - 120u) >= 16u) return;
        flight->turn = 0u;
        /* High nibble of the fourth difficulty byte at main $2cef. */
        galaga_beam.interval = galaga_attack_row < 12u || galaga_attack_row == 20u ? 12u :
            galaga_attack_row < 40u ? 9u : galaga_attack_row < 76u ? 6u : 3u;
        galaga_beam.engaged = galaga_beam.rows = galaga_beam.lifting = galaga_beam.caught = 0u;
        galaga_beam.ticks = 1u;
        galaga_beam.phase = BEAM_OPEN;
        return;
    }
    if (phase == BEAM_RELEASE) {
        galaga_lift();
        if (galaga_prompt.position[GALAGA_FIGHTER + 1u] == 41u &&
            galaga_prompt.code_color[GALAGA_FIGHTER] == 6u &&
            !galaga_prompt.attributes[GALAGA_FIGHTER]) {
            galaga_beam.phase = BEAM_IDLE;
            galaga_beam.engaged = 0u;
            galaga_prompt.code_color[GALAGA_FIGHTER + 1u] = 9u;
        }
        return;
    }
    if (!(galaga_clock.frame & 3u)) galaga_beam_color();
    if (phase != BEAM_BREAK && galaga_prompt.enabled[galaga_beam.boss] != 9u) {
        galaga_beam.phase = BEAM_BREAK;
        galaga_beam.ticks = 1u;
        galaga_beam.interval = 3u;
        galaga_beam.rows = 0u;
        galaga_beam.lifting = 0u;
        return;
    }
    if (galaga_beam.engaged) galaga_lift();
    if (--galaga_beam.ticks) {
        if (phase == BEAM_WAIT && !galaga_beam.engaged && !galaga_pilot.loss &&
            (uint8_t)(galaga_beam.column - galaga_prompt.position[GALAGA_FIGHTER] + 27u) < 54u) {
            galaga_beam_sound(5u, 0u);
            galaga_beam_sound(6u, 1u);
            galaga_beam.engaged = galaga_beam.lifting = 1u;
            galaga_beam.interval = 10u;
        }
        return;
    }
    galaga_beam.ticks = galaga_beam.interval;
    if (phase == BEAM_BREAK) {
        if (++galaga_beam.rows <= 10u) {
            galaga_beam_row(galaga_beam.rows, 1u);
            return;
        }
        galaga_beam.phase = galaga_beam.engaged ? BEAM_RELEASE : BEAM_IDLE;
        galaga_beam_sound(5u, 0u);
        galaga_beam_sound(6u, 0u);
        return;
    }
    flight->ticks = 255u;
    if (phase == BEAM_OPEN) {
        if (!galaga_beam.rows) galaga_beam_sound(5u, 1u);
        if (++galaga_beam.rows <= 10u) galaga_beam_row(galaga_beam.rows, 0u);
        else {
            galaga_beam.rows = 10u;
            galaga_beam.phase = BEAM_WAIT;
            galaga_beam.ticks = 64u;
        }
        return;
    }
    if (phase == BEAM_WAIT) galaga_beam.phase = BEAM_CLOSE;
    if (galaga_beam.rows) {
        galaga_beam_row(galaga_beam.rows, 1u);
        --galaga_beam.rows;
        return;
    }
    galaga_beam_sound(5u, 0u);
    galaga_beam_sound(6u, 0u);
    if (!galaga_beam.caught) {
        galaga_beam.phase = BEAM_IDLE;
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
        galaga_start.player_one[GALAGA_CAPTIVE] = 1u;
        flight->ticks = 1u;
        return;
    }
    galaga_beam.phase = BEAM_CAPTION;
    flight->path = 0x046bu;
    galaga_start.credit_flag = 0u;
}

/* Sub $05ee..06f4. Test one fighter against the moving objects
 * before the main CPU moves the ship. Vertical distance is measured in
 * half pixels of the nine-bit sprite coordinate. A hit by a diving ship
 * earns points, but does not count as a successful shot. */
static uint8_t galaga_fighter_hit(uint8_t ship)
{
    uint8_t x = galaga_prompt.position[ship];
    uint8_t y, slot, end, hit = 0u;
    if (!x || galaga_pilot.loss) return 0u;
    y = (galaga_prompt.position[ship + 1u] >> 1)
      | (galaga_prompt.attributes[ship + 1u] << 7);

    /* While a wave is entering, only the four special slots can ram
     * the fighter. The eight enemy projectiles are always dangerous. */
    slot = galaga_swarm.entry ? 0x38u : 0u;
    end = galaga_swarm.entry ? 0x40u : 0x60u;
    for (; slot < GALAGA_BOMB_END; slot += 2u) {
        uint8_t state, row, color;
        if (slot == end) slot = GALAGA_FIRST_BOMB;
        state = galaga_prompt.enabled[slot];
        if (state & 0x80u || (state & 0xfeu) == 4u) continue;
        if (slot < 96u && (galaga_hits.pending[slot] & 0x80u)) continue;
        if (!galaga_prompt.position[slot] ||
            (uint8_t)(galaga_prompt.position[slot] - x + 6u) >= 13u) continue;
        row = (galaga_prompt.position[slot + 1u] >> 1)
            | (galaga_prompt.attributes[slot + 1u] << 7);
        if ((uint8_t)(row - y + 3u) >= 7u) continue;
        hit = 1u;
        if (slot >= GALAGA_FIRST_BOMB) {
            galaga_prompt.position[slot] = 0u;
            galaga_prompt.enabled[slot] = 0x80u;
            break;
        }
        color = galaga_prompt.code_color[slot + 1u] & 15u;
        if (color) galaga_destroy_enemy(slot, color, 3u);
        else {
            galaga_prompt.code_color[slot + 1u] = 1u;
            galaga_front.requests[4] = 1u;
            EB_HW_AUDIO_COMMAND(4u, 1u);
        }
    }
    return hit;
}

/* Sub $0649. Use the wingman's slot for a blast whenever one ship
 * survives. The live ship always occupies the primary control slot. */
static void galaga_fighter_blast(uint8_t slot, uint8_t x)
{
    galaga_prompt.position[slot] = x - 8u;
    galaga_prompt.position[slot + 1u] -= 8u;
    galaga_prompt.code_color[slot] = 0x20u;
    galaga_prompt.code_color[slot + 1u] = 11u;
    galaga_prompt.enabled[slot] = 8u;
    galaga_prompt.enabled[slot + 1u] = 15u;
    galaga_prompt.attributes[slot] = 12u;
    galaga_start.player_one[GALAGA_DUAL] = 0u;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_LOSS, 1u);
}

/* Test the right-hand ship first. A second simultaneous threat can
 * destroy the survivor during the same scan. */
static void galaga_fighter_contacts(void)
{
    if (galaga_start.player_one[GALAGA_DUAL] && galaga_fighter_hit(GALAGA_WINGMAN)) {
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
        galaga_fighter_blast(GALAGA_WINGMAN, galaga_prompt.position[GALAGA_WINGMAN]);
    }
    if (!galaga_fighter_hit(GALAGA_FIGHTER)) return;
    if (galaga_start.player_one[GALAGA_DUAL]) {
        uint8_t x = galaga_prompt.position[GALAGA_FIGHTER];
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
        galaga_prompt.position[GALAGA_FIGHTER] = galaga_prompt.position[GALAGA_WINGMAN];
        galaga_fighter_blast(GALAGA_WINGMAN, x);
    } else {
        galaga_fighter_blast(GALAGA_FIGHTER, galaga_prompt.position[GALAGA_FIGHTER]);
        galaga_start.credit_flag = 0u;
        galaga_pilot.loss = 1u;
    }
}

/* Sub $0749..07d6. Keep the original shot coordinates throughout the
 * scan. A single shot can hit several overlapping enemies. A collision
 * clears the shot's Y pair, and the movement task retires it later. */
void galaga_shot_contacts(uint8_t slot)
{
    uint8_t x = galaga_prompt.position[slot];
    uint8_t y = (galaga_prompt.position[slot + 1u] >> 1)
              | (galaga_prompt.attributes[slot + 1u] << 7);
    uint8_t dual = galaga_start.player_one[GALAGA_DUAL];
    uint8_t enemy, state, dx, dy, color;
    for (enemy = galaga_hits.rescuing ? 8u : 0u; enemy < 96u; enemy += 2u) {
        state = galaga_prompt.enabled[enemy];
        if ((galaga_hits.pending[enemy] | state) & 0x80u) continue;
        if ((state & 0xfeu) == 4u) continue;
        dy = (galaga_prompt.position[enemy + 1u] >> 1)
           | (galaga_prompt.attributes[enemy + 1u] << 7);
        if ((uint8_t)(dy - y + 3u) >= 6u) continue;
        dx = galaga_prompt.position[enemy] - x;
        if (dual) {
            /* Two separate eleven-pixel windows with a four-pixel gap. */
            if ((uint8_t)(dx + 6u) >= 11u && (uint8_t)(dx - 9u) >= 11u) continue;
        } else if ((uint8_t)(dx + 5u) >= 11u) continue;

        if (!++galaga_start.player_one_tail[GALAGA_SHOTS_HIT])
            ++galaga_start.player_one_tail[GALAGA_SHOTS_HIT + 1u];
        galaga_prompt.position[slot + 1u] = 0u;
        galaga_prompt.attributes[slot + 1u] = 0u;
        color = galaga_prompt.code_color[enemy + 1u] & 15u;
        if (!color) {
            /* First boss hit only damages its armor. */
            galaga_prompt.code_color[enemy + 1u] = 1u;
            galaga_front.requests[4] = 1u;
            EB_HW_AUDIO_COMMAND(4u, 1u);
        } else if (color == 11u) {
            galaga_prompt.position[enemy] = 0u;
            galaga_prompt.enabled[enemy] = 0x80u;
            return;
        } else {
            galaga_destroy_enemy(enemy, color, state);
        }
    }
}

/* Second CPU $0704..0769. Preserve the ninth Y bit inside the shared
 * attribute byte. Crossing a vertical edge hides the shot by clearing
 * its X and flags, leaving the final Y and its high bit available. */
static void galaga_step_shot(uint8_t slot, uint8_t motion)
{
    uint8_t x = galaga_prompt.position[slot];
    uint8_t y, before, slow;
    if (!x) return;
    slow = motion & 7u;
    y = motion & 0x80u ? slow : 6u;
    if (motion & 0x40u) x -= y;
    else x += y;
    if (x < 240u) {
        galaga_prompt.position[slot] = x;
        before = galaga_prompt.position[slot + 1u];
        y = motion & 0x80u ? 6u : slow;
        if (motion & 0x20u) {
            y = before - y;
            if (y > before) galaga_prompt.attributes[slot + 1u] ^= 1u;
        } else {
            y += before;
            if (y < before) galaga_prompt.attributes[slot + 1u] ^= 1u;
        }
        galaga_prompt.position[slot + 1u] = y;
        if ((galaga_prompt.attributes[slot + 1u] & 1u) ? y < 56u : y >= 40u) {
            galaga_shot_contacts(slot);
            return;
        }
    }
    galaga_prompt.position[slot] = 0u;
    galaga_prompt.attributes[slot] = 0u;
}

/* Second CPU $06f5. Advance both shots in launch-slot order. */
void galaga_move_shots(void)
{
    galaga_step_shot(GALAGA_FIRST_SHOT, galaga_pilot.direction[0]);
    galaga_step_shot(GALAGA_SECOND_SHOT, galaga_pilot.direction[1]);
}

/* The entry task and the two grid tasks can overlap while the last
 * enemies settle. Publish the running total once per four-frame scan. */
void galaga_formation_start(void)
{
    uint8_t i;
    /* $01d9..0224. Odd object offsets cannot name a fighter. The board
     * uses one for "none" and seeds each boss with a 100-point award. */
    for (i = 0u; i < 96u; i += 2u) galaga_hits.pending[i] = 0u;
    galaga_hits.airborne = galaga_hits.trio_left = 0u;
    galaga_start.player_one[GALAGA_ATTACK_PARITY] = 0u;
    galaga_start.player_one_tail[GALAGA_ATTACK_PHASE] = 0u;
    galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 0u;
    galaga_start.player_one[GALAGA_GROUP_NUMBER] = 0u;
    galaga_start.player_one[GALAGA_FORMED] = 0u;
    galaga_start.player_one[GALAGA_TRIO_LEADER] = 1u;
    galaga_start.player_two[GALAGA_TRIO_LEADER] = 1u;
    galaga_start.player_one[GALAGA_CAPTIVE] = 1u;
    for (i = 0u; i < 8u; i += 2u) {
        galaga_start.player_one[GALAGA_BOSS_AWARD + i] = 1u;
        galaga_start.player_one[GALAGA_BOSS_AWARD + i + 1u] = 0xb5u;
    }
    galaga_swarm.entry = galaga_swarm.drifting = 1u;
    galaga_swarm.pulsing = galaga_swarm.counting = galaga_swarm.alive = 0u;
}

/* Main $1dec. The upright grid expands for 32 steps and contracts
 * for 32. One bit per step controls each of ten columns and six rows.
 * Select that bit directly from the pattern, saving the board's
 * sixteen-byte rotating copy at $9920. */
static void galaga_pulse(void)
{
    static const uint8_t pattern[64] = {
        0xff,0x77,0x55,0x14,0x10,0x10,0x14,0x55,0x77,0xff,0x00,0x10,0x14,0x55,0x77,0xff,
        0xff,0x77,0x55,0x51,0x10,0x10,0x51,0x55,0x77,0xff,0x00,0x10,0x51,0x55,0x77,0xff,
        0xff,0x77,0x57,0x15,0x10,0x10,0x15,0x57,0x77,0xff,0x00,0x10,0x15,0x57,0x77,0xff,
        0xff,0xf7,0xd5,0x91,0x10,0x10,0x91,0xd5,0xf7,0xff,0x00,0x10,0x91,0xd5,0xf7,0xff
    };
    uint8_t phase = galaga_grid.direction;
    uint8_t delta, mask, index, axis;
    if (phase & 0x80u) {
        delta = 1u;
        mask = 1u << ((0u - phase) & 7u);
        --phase;
        index = (phase & 24u) << 1;
        if (phase == 0x80u) phase = 0u;
    } else {
        delta = 255u;
        mask = 1u << (phase & 7u);
        index = (phase & 24u) << 1;
        ++phase;
        if (phase == 32u) phase = 0xa0u;
    }
    galaga_grid.direction = phase;
    for (axis = 0u; axis < 32u; axis += 2u) {
        if (axis == 10u) delta = 0u - delta;
        if (pattern[index++] & mask) {
            galaga_grid.motion[axis] += delta;
            galaga_grid.position[axis] += delta;
            if (galaga_grid.position[axis] == (delta == 1u ? 0u : 255u))
                galaga_grid.position[axis + 1u] ^= 1u;
        }
    }
}

/* Main $2a90. Sweep all ten columns by one pixel every fourth frame.
 * Once everyone has returned, hand off at the next center crossing. */
static void galaga_drift(void)
{
    uint8_t column, delta;
    if (!(galaga_swarm.entry | galaga_swarm.alive)) {
        galaga_swarm.drifting = 0u;
        return;
    }
    delta = galaga_grid.direction ? 255u : 1u;
    for (column = 0u; column < 20u; column += 2u) {
        galaga_grid.motion[column] += delta;
        galaga_grid.position[column] += delta;
    }
    if (galaga_start.player_one[GALAGA_FORMED] && !galaga_grid.motion[0]) {
        galaga_grid.direction = galaga_swarm.drifting = 0u;
        galaga_swarm.pulsing = galaga_front.requests[0] = 1u;
        EB_HW_AUDIO_COMMAND(0u, 1u);
    } else if (galaga_grid.motion[0] == 32u) galaga_grid.direction = 1u;
    else if (galaga_grid.motion[0] == 224u) galaga_grid.direction = 0u;
}

/* Main $245f. Rotate a landing enemy through the mirrored poses first,
 * then forward to pose six. Its wings start moving on the next visit. */
static void galaga_settle(uint8_t slot)
{
    uint8_t pose = galaga_prompt.code_color[slot] & 7u;
    if (galaga_prompt.attributes[slot] & 1u) {
        if (pose) --galaga_prompt.code_color[slot];
        else galaga_prompt.attributes[slot] &= 0xfeu;
    } else if (pose == 6u) galaga_prompt.enabled[slot] = 1u;
    else ++galaga_prompt.code_color[slot];
}

static void galaga_place_enemy(uint8_t slot)
{
    uint8_t row = galaga_anchors[slot], column = galaga_anchors[slot + 1u];
    galaga_prompt.position[slot] = galaga_grid.position[column];
    galaga_prompt.position[slot + 1u] = galaga_grid.position[row];
    galaga_prompt.attributes[slot + 1u] = galaga_grid.position[row + 1u];
}

/* Main $2422. A returning flight still aims at the unshifted grid.
 * Only its displayed position follows the moving column and row. */
static void galaga_track_grid(uint8_t slot)
{
    uint8_t flight = galaga_prompt.enabled[slot + 1u] / 20u;
    if (flight >= 12u) return;
    galaga_flights[flight].offset_x = galaga_grid.motion[galaga_anchors[slot + 1u]];
    galaga_flights[flight].offset_y = galaga_grid.motion[galaga_anchors[slot]];
}

static void galaga_hide_effect(uint8_t slot)
{
    galaga_prompt.enabled[slot] = 0x80u;
    galaga_prompt.position[slot] = 0u;
    galaga_prompt.attributes[slot] = 0u;
}

/* Main $24b2. The last two blast images occupy four tiles. Recenter
 * on the original target when the blast gives way to a points tile. */
static void galaga_explosion(uint8_t slot)
{
    uint8_t next = slot + 1u;
    uint8_t image = galaga_prompt.enabled[next];
    if (image != 0x45u) {
        ++image;
        galaga_prompt.enabled[next] = image;
        if (image == 0x44u) {
            galaga_prompt.position[slot] -= 8u;
            if (galaga_prompt.position[next] < 8u) galaga_prompt.attributes[next] ^= 1u;
            galaga_prompt.position[next] -= 8u;
            galaga_prompt.attributes[slot] = 12u;
        }
        galaga_prompt.code_color[slot] = image == 0x45u ? 0x48u : image;
        return;
    }
    image = galaga_hits.pending[slot];
    if (image == 1u) {
        galaga_hide_effect(slot);
        return;
    }
    galaga_prompt.code_color[slot] = image;
    if (image >= 0x37u) galaga_prompt.code_color[next] = image < 0x3au ? 13u : 14u;
    if (image < 0x3bu) {
        galaga_prompt.position[slot] += 8u;
        galaga_prompt.attributes[slot] = 0u;
    } else galaga_prompt.attributes[slot] = 8u;
    galaga_prompt.position[next] += 8u;
    if (galaga_prompt.position[next] < 8u) galaga_prompt.attributes[next] ^= 1u;
    galaga_prompt.enabled[slot] = 5u;
    galaga_prompt.enabled[next] = 19u;
}

/* $254d reads the sprite copies made by both CPUs before motion. Only
 * states 3 and 6 need those old coordinates, and only on odd frames.
 * Save one visibility byte per object due on this pass. In particular,
 * a shot whose Y is cleared by a hit must stay occupied until next tick. */
static CC8B_BSS uint8_t galaga_visible[32];

void galaga_latch_bounds(uint8_t frame)
{
    uint8_t slot, state, y;
    if (!(frame & 1u)) return;
    for (slot = frame & 2u; slot < 128u; slot += 4u) {
        state = galaga_prompt.enabled[slot];
        /* A shot can be allocated between the sprite copy and task 12.
         * Latch its slot even if it is still empty at the copy. */
        if (state != 3u && state != 6u &&
            (slot < GALAGA_FIRST_BOMB || slot >= GALAGA_BOMB_END)) continue;
        y = (galaga_prompt.position[slot + 1u] >> 1)
          | (galaga_prompt.attributes[slot + 1u] << 7);
        galaga_visible[slot >> 2] = galaga_prompt.position[slot] < 244u
                                  && y >= 11u && y < 165u;
    }
}

/* Main $1db9, $23dd. Consume hits every frame. On odd frames update
 * alternating pairs of objects. Explosions and shots do not count
 * toward the number of enemies remaining. */
void galaga_formation_step(uint8_t frame)
{
    uint8_t slot, state, timer, wings;
    if (galaga_swarm.pulsing && !(frame & 3u)) galaga_pulse();
    if (galaga_swarm.drifting && (frame & 3u) == 1u) galaga_drift();
    for (slot = 0u; slot < 96u; slot += 2u) {
        if (!(galaga_hits.pending[slot] & 0x80u)) continue;
        galaga_hits.pending[slot] &= 0x7fu;
        galaga_prompt.enabled[slot] = 4u;
        galaga_prompt.enabled[slot + 1u] = 0x40u;
        galaga_prompt.code_color[slot + 1u] = 10u;
    }
    if (!(frame & 1u)) {
        if (frame & 2u) {
            galaga_swarm.alive = galaga_swarm.counting;
            galaga_swarm.counting = 0u;
        }
        return;
    }
    wings = (galaga_clock.timer_phase >> 1) & 1u;
    for (slot = frame & 2u; slot < 128u; slot += 4u) {
        state = galaga_prompt.enabled[slot];
        switch (state) {
        case 1u:
            galaga_prompt.code_color[slot] = (galaga_prompt.code_color[slot] & 0xfeu) | wings;
            if (slot < 96u && galaga_prompt.display_phase) galaga_place_enemy(slot);
            ++galaga_swarm.counting;
            break;
        case 2u:
            galaga_settle(slot);
            if (slot < 96u) galaga_place_enemy(slot);
            ++galaga_swarm.counting;
            break;
        case 3u:
        case 6u:
            if (!galaga_visible[slot >> 2]) {
                if (state == 3u) galaga_stop_flight(slot);
                galaga_prompt.enabled[slot] = 0x80u;
                galaga_prompt.position[slot] = 0u;
            } else if (state == 3u) ++galaga_swarm.counting;
            break;
        case 4u:
            if (slot < 96u) galaga_explosion(slot);
            break;
        case 5u:
            if (!--galaga_prompt.enabled[slot + 1u]) galaga_hide_effect(slot);
            break;
        case 7u:
            galaga_prompt.enabled[slot] = 3u;
            ++galaga_swarm.counting;
            break;
        case 8u:
            timer = galaga_prompt.enabled[slot + 1u] - 1u;
            if (!timer) galaga_hide_effect(slot);
            else {
                galaga_prompt.enabled[slot + 1u] = timer;
                if (!(timer & 3u)) galaga_prompt.code_color[slot] += 4u;
            }
            break;
        case 9u:
            if (slot < 96u) galaga_track_grid(slot);
            ++galaga_swarm.counting;
            break;
        }
    }
}

/* Main $2c47 seeds the three independent diver clocks. The boss and
 * escorts share one path. Store their object offsets in reverse order
 * so each following IRQ can release one member with a single pop. */
static CC8B_BSS uint8_t galaga_dive_delay[3];
static CC8B_BSS uint8_t galaga_team[4], galaga_team_count, galaga_team_leader;
static CC8B_BSS uint16_t galaga_team_path;

static void galaga_attacks_reset(void)
{
    uint8_t stage = galaga_start.player_one[GALAGA_STAGE_NUMBER];
    if (stage > 26u) stage = 23u + ((stage - 23u) & 3u);
    galaga_attack_row = stage ? (stage - 1u) << 2 : 0u;
    galaga_dive_delay[0] = 22u;
    galaga_dive_delay[1] = galaga_dive_delay[2] = 2u;
    galaga_team_count = 0u;
}

/* $1079..110b. Undo the upright screen projection, preserving the
 * half-pixel parity. Bit 1 of the leader's slot mirrors the whole team.
 * The first path leg initializes velocity and turn on the next tick. */
static void galaga_dive(uint8_t slot, uint16_t path, uint8_t leader)
{
    uint8_t i;
    if (galaga_prompt.enabled[slot] != 1u) return;
    galaga_front.requests[GALAGA_SOUND_DIVE] = 1u;
    EB_HW_AUDIO_COMMAND(GALAGA_SOUND_DIVE, 1u);
    for (i = 0u; i < 12u; ++i) {
        galaga_flight_t *f = &galaga_flights[i];
        uint16_t y;
        if (f->flags & 1u) continue;
        y = galaga_prompt.position[slot + 1u];
        if (galaga_prompt.attributes[slot + 1u] & 1u) y += 256u;
        f->x = (uint16_t)galaga_prompt.position[slot] << 7;
        f->y = (uint16_t)(353u - y) << 7;
        f->angle = 256u;
        f->path = path;
        f->ticks = 1u;
        f->bomb_ticks = 30u;
        /* $10ff. The score card uses the same dive launcher unarmed. */
        f->bomb_mask = galaga_prompt.display_phase ? galaga_dive_bombs() : 0u;
        f->slot = slot;
        f->flags = leader & 2u ? 0x81u : 1u;
        galaga_prompt.enabled[slot] = 9u;
        galaga_prompt.enabled[slot + 1u] = i * 20u;
        return;
    }
}

/* $1c36..1d32. Each boss looks at a different overlapping group of
 * three butterflies. Prefer two available escorts, then one, then none.
 * A fighter captured by this boss launches after all its escorts. */
static void galaga_queue_team(void)
{
    static const uint8_t bosses[4] = {48,52,54,50};
    static const uint8_t escorts[6] = {72,80,88,90,82,74};
    static const uint8_t hundreds[3] = {1,5,13};
    static const uint8_t images[3] = {0xb5,0xb7,0xba};
    uint8_t boss = 0u, count = 0u, first = 0u;
    uint8_t i, j, present, award;
    galaga_team_path = galaga_prompt.display_phase ? 0x0411u : 0x00f1u;
    /* Main $1c07. Do not advance the parity while a captive or dual
     * fighter is present. Every second free turn sends one lone boss. */
    if (!galaga_start.player_one[GALAGA_CAPTURE_ACTIVE]) {
        ++galaga_start.player_one[GALAGA_ATTACK_PARITY];
        if (galaga_prompt.display_phase == 3u &&
            !(galaga_start.player_one[GALAGA_ATTACK_PARITY] & 1u)) {
            for (boss = 48u; boss < 56u; boss += 2u) {
                if (galaga_prompt.enabled[boss] != 1u) continue;
                galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 1u;
                galaga_start.player_one[GALAGA_CAPTIVE] = boss;
                galaga_team_path = 0x0454u;
                break;
            }
            if (boss == 56u) return;
        }
    }
    for (i = 0u; galaga_team_path != 0x0454u && i < 4u; ++i) {
        if (galaga_prompt.enabled[bosses[i]] != 1u) continue;
        present = 0u;
        for (j = i; j < i + 3u; ++j) {
            if (galaga_prompt.enabled[escorts[j]] == 1u) ++present;
        }
        if (present <= count) continue;
        boss = bosses[i];
        first = i;
        count = present;
        if (count >= 2u) { count = 2u; break; }
    }
    if (!boss) {
        for (boss = 48u; boss < 56u; boss += 2u)
            if (galaga_prompt.enabled[boss] == 1u) break;
        if (boss == 56u) {
            /* $1c84. No boss can take this captive on another run. */
            for (i = 0u; i < 8u; i += 2u) {
                if (galaga_prompt.enabled[i] == 1u) {
                    galaga_dive(i, 0x0444u, i);
                    break;
                }
            }
            return;
        }
    }
    award = GALAGA_BOSS_AWARD + (boss & 7u);
    galaga_start.player_one[award] = hundreds[count];
    galaga_start.player_one[award + 1u] = images[count];
    i = galaga_prompt.enabled[boss & 7u] == 1u ? 1u : 0u;
    if (i) galaga_team[0] = boss & 7u;
    galaga_team_count = count + i + 1u;
    galaga_team[count + i] = galaga_team_leader = boss;
    for (j = first; count; ++j) {
        if (galaga_prompt.enabled[escorts[j]] == 1u) {
            --count;
            galaga_team[count + i] = escorts[j];
        }
    }
}

/* Main $0857, $1b6b..1c05. Task 16 updates only on the 16-tick
 * boundary, except when draining a queued team. Expiry of an earlier
 * clock leaves the later clocks untouched. */
static void galaga_attacks_tick(void)
{
    /* $08cd and $08eb. The stage clock selects one of three columns. */
    static const uint8_t waits[60] = {
        9,7,5,  8,6,4,  7,5,4,  6,4,3,  5,3,3,
        4,3,3,  4,2,2,  3,3,2,  3,2,2,  2,2,2,
        6,5,4,  5,4,3,  5,3,3,  4,3,2,  4,2,2,
        3,3,2,  3,2,1,  2,2,1,  2,1,1,  1,1,1
    };
    /* $0929. At 40 alive the final row reads the byte at $0935. */
    static const uint8_t boss_waits[13] = {6,10,15,15,4,8,13,13,4,6,10,10,58};
    uint8_t row = galaga_attack_row;
    uint8_t repeating = galaga_swarm.alive < galaga_attack_rows[row + 3u];
    uint8_t delay = galaga_start.stage_delay;
    uint8_t lane, slot, end, index, limit;
    if (repeating && galaga_front.requests[0]) {
        galaga_front.requests[0] = 0u;
        EB_HW_AUDIO_COMMAND(0u, 0u);
    }
    if (galaga_team_count) {
        --galaga_team_count;
        /* $1caa. The card team flies off screen instead of homing. */
        galaga_dive(galaga_team[galaga_team_count], galaga_team_path, galaga_team_leader);
        return;
    }
    if (galaga_clock.frame & 15u) return;
    for (lane = 0u; lane < 3u; ++lane) {
        if (--galaga_dive_delay[lane]) continue;
        limit = galaga_attack_rows[row + 2u];
        if (delay < 60u) limit &= 15u;
        else limit >>= 4;
        if (galaga_prompt.display_phase == 1u) limit = 2u; /* demo, $187e */
        if (galaga_previous_flying >= limit) {
            galaga_dive_delay[lane] = 1u;
            return;
        }
        if (!galaga_prompt.display_phase) galaga_dive_delay[lane] = lane == 2u ? 255u : 13u;
        else if (repeating) galaga_dive_delay[lane] = 2u;
        else if (!lane) {
            index = (galaga_attack_rows[row] & 15u) * 4u + galaga_attack_band();
            galaga_dive_delay[lane] = boss_waits[index];
        } else {
            index = galaga_attack_rows[row + 1u];
            if (lane == 1u) index = (index >> 4) * 3u;
            else index = 30u + (index & 15u) * 3u;
            if (delay < 40u) ++index;
            if (!delay) ++index;
            galaga_dive_delay[lane] = waits[index];
        }
        if (!lane) {
            galaga_queue_team();
            return;
        }
        slot = lane == 1u ? 64u : 8u;
        end = lane == 1u ? 96u : 48u;
        for (; slot < end; slot += 2u) {
            if (galaga_prompt.enabled[slot] == 1u) {
                galaga_dive(slot, lane == 1u ? 0x03a9u : 0x034fu, slot);
                return;
            }
        }
        return;
    }
}

/* $99ea..eb. The cabinet audit counts bonus fighters in packed decimal.
 * Keep it across games, independent of which player's bank is active. */
CC8B_BSS uint16_t galaga_bonus_audit;

/* $07d8. Tile $24 is an unused leading digit. Carry goes to the
 * next higher cell because the rotated display runs right to left. */
static void galaga_add_digit(uint8_t cell, uint8_t add)
{
    uint8_t digit;
    if (!add) return;
    digit = EB_HW_TILE_READ(0x300u + cell) + add;
    if (digit >= 0x24u) digit -= 0x24u;
    while (digit >= 10u) {
        EB_HW_TILE_WRITE(0x300u + cell, digit - 10u);
        ++cell;
        digit = EB_HW_TILE_READ(0x300u + cell);
        if (digit == 0x24u) digit = 0u;
        ++digit;
    }
    EB_HW_TILE_WRITE(0x300u + cell, digit);
}

/* $0771. The high score compares only six cells, even though the
 * player's field can show a seventh. A blank loses to any digit. */
static void galaga_high_score(uint8_t cell)
{
    uint8_t high = 0xf2u;
    uint8_t replace = 0u;
    do {
        uint8_t digit = EB_HW_TILE_READ(0x300u + cell);
        if (!replace) {
            uint8_t old = EB_HW_TILE_READ(0x300u + high);
            if (digit != old) {
                if (digit == 0x24u || (old != 0x24u && digit < old)) return;
                replace = 1u;
            }
        }
        if (replace) EB_HW_TILE_WRITE(0x300u + high, digit);
        --cell;
        --high;
    } while (high >= 0xedu);
}

/* $0728..07d7. Drain the secondary CPU's sixteen score counters in
 * order. $07fb..080a is indexed backwards, with a BCD value in tens.
 * The active player always occupies the first bank after a swap. */
void galaga_collect_points(uint8_t repeat_bonus)
{
    static const uint8_t tens[16] = {
        0u, 0x15u, 8u, 5u, 8u, 8u, 8u, 0x50u,
        0u, 0u, 0u, 0u, 0u, 0u, 0u, 0x10u
    };
    uint8_t cell = galaga_front.active_player ? 0xe4u : 0xf9u;
    uint8_t i, high, low, next;
    for (i = 0u; i < 16u; ++i) {
        uint8_t count = galaga_start.score_events[i];
        if (!count) continue;
        do {
            --galaga_start.score_events[i];
            galaga_add_digit(cell, tens[i] & 15u);
            galaga_add_digit(cell + 1u, tens[i] >> 4);
        } while (--count);
    }
    galaga_high_score(cell + 4u);

    /* $078e. Compare the two digits in units of 10,000. The high bit
     * on the repeat setting suppresses further awards after the second. */
    high = EB_HW_TILE_READ(0x304u + cell);
    low = EB_HW_TILE_READ(0x303u + cell);
    if (high == 0x24u) high = 0u;
    if (low == 0x24u) low = 0u;
    next = galaga_start.player_one[GALAGA_FIRST_BONUS];
    if ((uint8_t)(high * 10u + low) != next) return;
    if (next < (repeat_bonus & 0x7fu)) next = repeat_bonus & 0x7fu;
    else next += repeat_bonus;
    galaga_start.player_one[GALAGA_FIRST_BONUS] = next;
    galaga_front.requests[10] = next;
    EB_HW_AUDIO_COMMAND(10u, next);
    ++galaga_front.reserves[0];
    galaga_draw_reserves();
    galaga_bonus_audit = eb_bcd_add16(galaga_bonus_audit, 1u);
}

/* The foreground yields at the original polling loops. Clocks, controls
 * and credit changes still run once per video interrupt during a wait. */
enum {
    GALAGA_SCORE_CARD, GALAGA_INSERT_COIN, GALAGA_PROMPT,
    GALAGA_START_WAIT, GALAGA_BADGES, GALAGA_STAGE_WAIT,
    GALAGA_READY, GALAGA_FLYING, GALAGA_STAGE_CLEAR, GALAGA_NEXT_STAGE,
    GALAGA_HIT_LABEL, GALAGA_HIT_COUNT, GALAGA_BONUS_LABEL,
    GALAGA_BONUS_VALUE, GALAGA_PERFECT, GALAGA_RESULTS,
    GALAGA_LOSS_WAIT, GALAGA_GAME_OVER, GALAGA_LEAVE, GALAGA_RETURN, GALAGA_STATISTICS,
    GALAGA_INITIALS, GALAGA_FANFARE
};
typedef struct {
    uint8_t phase;
    uint8_t attract_step;
    uint8_t fire_held;
} galaga_session_t;
CC8B_HOT galaga_session_t galaga_session;
static CC8B_BSS uint8_t galaga_scroll;  /* $99b4, remaining single-pixel row steps */

/* $0310..0332. Five six-tile scores, units first, followed by three
 * initials per row. These survive new credits and reset only at power-on.
 * Keep the editor off the direct page. It never runs during combat. */
typedef struct {
    uint8_t scores[30];
    uint8_t names[15];
    uint8_t row, letter;
    uint8_t direction, repeat;
    uint8_t credits, ink, waiting;
} galaga_honors_t;
static CC8B_BSS galaga_honors_t galaga_honors;
static CC8B_BSS uint16_t galaga_fanfare;  /* sound interrupts until the phrase ends */

static void galaga_reset_rankings(void)
{
    static const uint8_t founders[5] = {23,10,22,12,24}; /* N.A.M.C.O */
    uint8_t i, digit = 0u, name = 0u;
    for (i = 0u; i < 5u; ++i) {
        galaga_honors.scores[digit++] = 0u;
        galaga_honors.scores[digit++] = 0u;
        galaga_honors.scores[digit++] = 0u;
        galaga_honors.scores[digit++] = 0u;
        galaga_honors.scores[digit++] = 2u;
        galaga_honors.scores[digit++] = 36u;
        galaga_honors.names[name++] = founders[i];
        galaga_honors.names[name++] = 42u;
        galaga_honors.names[name++] = founders[i];
    }
    galaga_honors.direction = galaga_honors.repeat = 0u;
    galaga_honors.row = galaga_honors.letter = galaga_honors.ink = 0u;
    galaga_honors.credits = galaga_honors.waiting = 0u;
    galaga_fanfare = 0u;
}

/* $331b, $3328. Text runs right to left in board address order.
 * A zero ink leaves the existing row colors alone. */
static void galaga_rank_text(uint16_t cell, const uint8_t *text, uint8_t count, uint8_t ink)
{
    do {
        EB_HW_TILE_WRITE(cell, *text);
        if (ink) EB_HW_COLOR_WRITE(cell, ink);
        ++text;
        cell -= 32u;
    } while (--count);
}

/* $321d. The attract card and editor share the same five live rows. */
static void galaga_rank_rows(void)
{
    static const uint8_t heading[14] = {28,12,24,27,14,36,36,36,36,36,23,10,22,14};
    static const uint8_t suffix[10] = {28,29,23,13,27,13,29,17,29,17};
    uint8_t i, name = 0u;
    galaga_rank_text(0x292u, heading, 14u, 0u);
    for (i = 0u; i < 5u; ++i) {
        uint16_t cell = 0x354u + i * 2u;
        uint8_t digit = name * 2u + 6u;
        EB_HW_TILE_WRITE(cell, i + 1u);
        EB_HW_TILE_WRITE(cell - 32u, suffix[i * 2u]);
        EB_HW_TILE_WRITE(cell - 64u, suffix[i * 2u + 1u]);
        cell -= 160u;
        do {
            --digit;
            EB_HW_TILE_WRITE(cell, galaga_honors.scores[digit]);
            cell -= 32u;
        } while (digit != name * 2u);
        cell -= 192u;
        EB_HW_TILE_WRITE(cell, galaga_honors.names[name]);
        EB_HW_TILE_WRITE(cell - 32u, galaga_honors.names[name + 1u]);
        EB_HW_TILE_WRITE(cell - 64u, galaga_honors.names[name + 2u]);
        name += 3u;
    }
}

/* $3214. THE GALACTIC HEROES and ** BEST 5 **. */
static void galaga_rankings(void)
{
    static const uint8_t title[19] = {
        29,17,14,36,16,10,21,10,12,29,18,12,36,17,14,27,24,14,28
    };
    static const uint8_t best[12] = {38,38,36,11,14,28,29,36,5,36,38,38};
    galaga_rank_text(0x325u, title, 19u, 2u);
    galaga_rank_text(0x2ccu, best, 12u, 4u);
    galaga_rank_rows();
}

/* $31f7. Compare from the hundred-thousands digit. Even when a seventh
 * digit is visible, it does not participate. Equal scores stay ahead. */
static uint8_t galaga_beats_row(uint8_t units, uint8_t first)
{
    uint8_t i = 6u;
    do {
        uint8_t old, digit;
        --i;
        old = galaga_honors.scores[first + i];
        digit = EB_HW_TILE_READ(0x300u + units + i);
        if (old == digit) continue;
        if (digit == 36u) return 0u;
        if (old == 36u) old = 0u;
        if (digit != old) return digit > old;
    } while (i);
    return 0u;
}

/* $3180. Highlight all 22 cells, including the gaps in the row. */
static void galaga_show_entry(void)
{
    uint16_t cell = 0x374u + galaga_honors.row * 2u;
    uint8_t count = 22u;
    galaga_rank_rows();
    do {
        EB_HW_COLOR_WRITE(cell, 5u);
        cell -= 32u;
    } while (--count);
}

/* $3000..30aa. Enter from the cleared statistics screen. */
static uint8_t galaga_begin_initials(void)
{
    static const uint8_t prompt[21] = { /* ENTER YOUR INITIALS ! */
        14,23,29,14,27,36,34,24,30,27,36,18,23,18,29,18,10,21,28,36,44
    };
    static const uint8_t heading[16] = {28,12,24,27,14,36,36,36,36,36,36,36,23,10,22,14};
    static const uint8_t top[5] = {29,24,25,36,5};
    uint8_t units = galaga_front.active_player ? 0xe3u : 0xf8u;
    uint8_t row = 5u, first = 30u, i;
    uint16_t cell = 0x309u;
    while (row && galaga_beats_row(units, first - 6u)) {
        first -= 6u;
        --row;
    }
    if (row == 5u) return 0u;
    galaga_honors.row = row;
    if (!row) {
        galaga_fanfare = 641u;
        galaga_front.requests[12] = 255u;
        EB_HW_AUDIO_COMMAND(12u, 255u);
    } else {
        galaga_front.requests[16] = row + 1u;
        EB_HW_AUDIO_COMMAND(16u, row + 1u);
    }
    /* Shift from the bottom so the five rows can overlap in place. */
    for (i = 24u; i > first; --i)
        galaga_honors.scores[i + 5u] = galaga_honors.scores[i - 1u];
    for (i = 12u; i > first / 2u; --i)
        galaga_honors.names[i + 2u] = galaga_honors.names[i - 1u];
    for (i = 0u; i < 3u; ++i) galaga_honors.names[first / 2u + i] = 36u;
    galaga_rank_text(0x324u, prompt, 21u, 4u);
    galaga_rank_text(0x2e7u, heading, 16u, 0u);
    galaga_rank_text(0x250u, top, 5u, 4u);
    i = 6u;
    do {
        uint8_t digit;
        --i;
        digit = EB_HW_TILE_READ(0x300u + units + i);
        galaga_honors.scores[first + i] = digit;
        EB_HW_TILE_WRITE(cell, digit);
        cell -= 32u;
    } while (i);
    EB_HW_TILE_WRITE(0x149u, 10u);
    EB_HW_TILE_WRITE(0x129u, 10u);
    EB_HW_TILE_WRITE(0x109u, 10u);
    galaga_show_entry();
    galaga_honors.letter = galaga_honors.ink = 0u;
    galaga_honors.credits = galaga_front.last_credits;
    galaga_honors.waiting = 1u;
    galaga_start.stage_delay = 4u;
    return 1u;
}

/* $30aa..317f. Fire confirms a letter. Holding a direction steps at
 * frame three, then every sixteen frames through A..Z, blank and dot.
 * Return true while the foreground must stay in the editor. */
static uint8_t galaga_enter_initials(uint8_t controls, uint8_t credits)
{
    uint8_t letter = galaga_honors.letter;
    uint8_t name = galaga_honors.row * 3u + letter;
    uint16_t cell = 0x149u - letter * 32u;
    uint8_t direction, tile;
    if (letter == 3u) return galaga_clock.frame != 0u;
    if (galaga_honors.waiting) {
        if (galaga_start.stage_delay) return 1u;
        galaga_honors.waiting = 0u;
        galaga_start.stage_delay = 40u;
        galaga_show_entry();
        if (credits == 0xa0u || credits <= galaga_honors.credits) return 1u;
    }
    /* $32ed. Timeout and a new coin accept the remaining displayed
     * letters, including A in any cell the player has not yet reached. */
    if (!galaga_start.stage_delay || (credits != 0xa0u && credits > galaga_honors.credits)) {
        do {
            galaga_honors.names[name] = EB_HW_TILE_READ(cell);
            ++name;
            cell -= 32u;
        } while (++letter < 3u);
        return 0u;
    }
    if (!(galaga_clock.frame & 15u)) {
        galaga_honors.ink ^= 5u;
        EB_HW_COLOR_WRITE(cell, galaga_honors.ink);
    }
    if (!(controls & 16u)) {
        galaga_honors.ink = 0u;
        EB_HW_COLOR_WRITE(cell, 0u);
        galaga_honors.names[name] = EB_HW_TILE_READ(cell);
        galaga_start.stage_delay = 40u;
        galaga_show_entry();
        if (++galaga_honors.letter == 3u) galaga_clock.frame = 76u;
        return 1u;
    }
    direction = controls & 10u;
    if (direction != galaga_honors.direction) {
        galaga_honors.direction = direction;
        galaga_honors.repeat = 253u;
    }
    if (++galaga_honors.repeat & 15u) return 1u;
    if (direction != 8u && direction != 2u) return 1u;
    galaga_start.stage_delay = 40u;
    tile = EB_HW_TILE_READ(cell);
    if (direction == 8u) {
        ++tile;
        if (tile == 43u) tile = 10u;
        if (tile == 37u) tile = 42u;
    } else {
        --tile;
        if (tile == 9u) tile = 42u;
        if (tile == 41u) tile = 36u;
    }
    EB_HW_TILE_WRITE(cell, tile);
    return 1u;
}

/* $02f8..030f and $00d6. Leave the unused far corner of color RAM alone.
 * Start with the upright factory high score and an empty playfield. */
void galaga_reset(void)
{
    static const uint8_t labels[17] = {
        14u,27u,24u,12u,28u,36u,17u,16u,18u,17u,36u,36u,36u,36u,25u,30u,1u
    };
    uint8_t i;
    for (i = 0u; i < 64u; ++i) {
        EB_HW_TILE_WRITE(0x3c0u + i, 0x24u);
        EB_HW_TILE_WRITE(i, 0x24u);
        EB_HW_COLOR_WRITE(i, 3u);
    }
    galaga_clear_screen();
    for (i = 0u; i < 5u; ++i) EB_HW_TILE_WRITE(0x3edu + i, i == 4u ? 2u : 0u);
    for (i = 0u; i < 17u; ++i) EB_HW_TILE_WRITE(0x3cbu + i, labels[i]);
    galaga_clear_objects();
    EB_HW_SPRITES_CLEAR();
    for (i = 0u; i < 24u; ++i) galaga_front.requests[i] = 0u;
    for (i = 0u; i < 4u; ++i) galaga_front.clock[i] = 0u;
    galaga_reset_rankings();
    galaga_front.mode = GALAGA_ATTRACT;
    galaga_front.two_player = galaga_front.active_player = 0u;
    galaga_front.last_credits = galaga_front.coin_sound = 0u;
    galaga_front.reserves[0] = galaga_front.reserves[1] = 0u;
    galaga_prompt.display_phase = 0u;
    galaga_start.delay = galaga_start.task = galaga_start.credit_flag = 0u;
    galaga_start.player_one[GALAGA_STAGE_NUMBER] = 0u;
    galaga_start.challenge_targets = 0u;
    galaga_clock.frame = galaga_clock.half_seconds = galaga_clock.timer_phase = 0u;
    galaga_clock.wave_delay = galaga_clock.capture_delay = 0u;
    galaga_beam.phase = galaga_beam.engaged = galaga_attacks_paused = 0u;
    galaga_pilot.loss = galaga_pilot.stride = 0u;
    galaga_pilot.direction[0] = galaga_pilot.direction[1] = 0u;
    galaga_bonus_audit = 0u;
    galaga_swarm.entry = galaga_swarm.pulsing = galaga_swarm.drifting = 0u;
    galaga_swarm.counting = galaga_swarm.alive = 0u;
    for (i = 0u; i < 96u; i += 2u) galaga_hits.pending[i] = 0u;
    galaga_flying = galaga_previous_flying = 0u;
    galaga_hits.rescuing = 0u;
    galaga_hits.rescue_step = galaga_hits.rescue_spin = 0u;
    galaga_hits.trio_hundreds = galaga_hits.trio_image = 0u;
    for (i = 0u; i < 12u; ++i) galaga_flights[i].flags = 0u;
    for (i = 0u; i < 16u; ++i) galaga_start.score_events[i] = 0u;
    galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 0u;
    galaga_session.phase = GALAGA_SCORE_CARD;
    galaga_scroll = galaga_session.fire_held = galaga_session.attract_step = 0u;
    galaga_start.stage_delay = 2u;
}

/* The extra enemy positions depend on our deterministic draw. Replay
 * the original draw if a pilot returns in the middle of an entry. */
static CC8B_BSS uint8_t galaga_entry_frame[2];

/* $01c5..0224. Replace the flight stream and reset the group cursor.
 * The score, reserves, fighter and the running 32-frame divider survive. */
static void galaga_prepare_stage(void)
{
    galaga_seed_enemies();
    galaga_entry_frame[galaga_front.active_player] = galaga_clock.frame;
    galaga_first_wave();
    galaga_clock.wave_delay = 2u;
    galaga_formation(0u, 0u);
    galaga_formation_start();
    galaga_attacks_reset();
    galaga_bombs_reset();
    galaga_start.stage_delay = 120u;
}

/* Main $17b2. The first five steps write the card one line at a time.
 * The fighter then demonstrates what the enemies on the card are worth,
 * followed by two runs against a live formation and the ranking table. */
enum {
    CARD_TARGETS = 5, CARD_PLAY, CARD_PAUSE, CARD_COPYRIGHT,
    DEMO_WAIT, DEMO_START, DEMO_FIRST, DEMO_RETURN, DEMO_SECOND, DEMO_RANKS
};

/* $195c and $129e, expanded into the same object planes used in play. */
static void galaga_card_enemy(uint8_t index)
{
    static const uint8_t slots[10] = {8,10,12,52,48,50,74,54,88,82};
    static const uint8_t image[10] = {30,22,14,14,14,14,22,14,22,22};
    static const uint8_t shade[10] = {3,2,0,0,0,0,2,0,2,2};
    static const uint8_t x[10] = {68,68,124,52,100,148,164,196,180,212};
    static const uint8_t y[10] = {116,132,160,184,184,184,200,184,200,200};
    uint8_t slot = slots[index];
    galaga_prompt.code_color[slot] = image[index];
    galaga_prompt.code_color[slot + 1u] = shade[index];
    galaga_prompt.position[slot] = x[index];
    galaga_prompt.position[slot + 1u] = y[index];
    galaga_prompt.enabled[slot] = 1u;
    EB_HW_SPRITE_WRITE(slot >> 1, x[index], y[index], image[index], shade[index]);
}

/* Main $1700..17b1. Move for a number of four-frame intervals, then
 * shoot once. A burst also fires on every available frame. Tracking
 * follows the selected object, so the positions depend on real hits. */
enum {
    DEMO_PAUSE = 64, TRACK = 129, LEFT = 130, RIGHT = 136, HOLD = 138,
    BURST_LEFT = 162, BURST_RIGHT = 168, BURST_HOLD = 170, DEMO_END = 192
};

typedef struct {
    uint8_t cursor, command, remaining, target;
} galaga_demo_t;
static CC8B_BSS galaga_demo_t galaga_demo;

static uint8_t galaga_demo_controls(void)
{
    /* $1928, $1887 and $181f in playback order. A value below 64
     * selects the sprite to track. The stored index is a sprite number,
     * while the game stores coordinates in consecutive X/Y pairs. */
    static const uint8_t script[] = {
        27,TRACK,61,TRACK,10, DEMO_PAUSE+2, 25,TRACK,40,TRACK,8,
        24,TRACK,46,TRACK,3, 26,TRACK,17,TRACK,5, DEMO_PAUSE+2,DEMO_END,

        HOLD,4,LEFT,7,BURST_HOLD,40,RIGHT,16,BURST_HOLD,56,LEFT,18,
        BURST_HOLD,32,RIGHT,20,BURST_HOLD,32,LEFT,6,BURST_RIGHT,14,
        BURST_LEFT,23,RIGHT,18,BURST_LEFT,20,24,RIGHT,27,TRACK,42,
        DEMO_PAUSE+31,DEMO_PAUSE+12,DEMO_END,

        24,HOLD,8,RIGHT,6,TRACK,40,TRACK,5,DEMO_PAUSE+20,26,RIGHT,18,
        TRACK,15,BURST_LEFT,22,BURST_HOLD,20,RIGHT,24,RIGHT,16,
        DEMO_PAUSE+3,LEFT,16,RIGHT,6,BURST_LEFT,32,DEMO_PAUSE+22,DEMO_END
    };
    uint8_t command = galaga_demo.command;
    if (command >= 128u) {
        uint8_t controls = command & 10u;
        if (command & 32u) galaga_fire(0u, 0u);
        if (command == TRACK) {
            uint8_t x = galaga_prompt.position[GALAGA_FIGHTER];
            uint8_t target = galaga_prompt.position[galaga_demo.target];
            controls = x == target ? 10u : x < target ? 8u : 2u;
        }
        galaga_move_fighter(controls, 0u);
        if (galaga_clock.frame & 3u) return 0u;
        if (--galaga_demo.remaining) return 0u;
        galaga_fire(0u, 0u);
    } else if (command >= DEMO_PAUSE) {
        if (galaga_clock.frame & 15u) return 0u;
        if (--galaga_demo.remaining) return 0u;
    }
    command = script[galaga_demo.cursor++];
    if (command == DEMO_END) {
        galaga_demo.command = 0u;
        return 1u;
    }
    galaga_demo.command = command;
    if (command < DEMO_PAUSE) galaga_demo.target = command << 1;
    else if (command < 128u) galaga_demo.remaining = command & 31u;
    else galaga_demo.remaining = script[galaga_demo.cursor++];
    return 0u;
}

/* Discard the demonstration's pending hits on every exit, including a
 * coin in the middle of a dive. Keep the actual score and credit rows. */
static void galaga_clear_playfield(void)
{
    uint8_t i;
    galaga_clear_screen();
    galaga_clear_objects();
    EB_HW_SPRITES_CLEAR();
    for (i = 0u; i < 12u; ++i) galaga_flights[i].flags = 0u;
    for (i = 0u; i < 16u; ++i) galaga_start.score_events[i] = 0u;
    for (i = 0u; i < 96u; i += 2u) galaga_hits.pending[i] = 0u;
    galaga_swarm.entry = galaga_swarm.pulsing = galaga_swarm.drifting = 0u;
    galaga_swarm.counting = galaga_swarm.alive = 0u;
    galaga_team_count = galaga_flying = galaga_previous_flying = 0u;
    galaga_prompt.display_phase = galaga_start.credit_flag = 0u;
    galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 0u;
    galaga_beam.phase = galaga_beam.engaged = 0u;
    galaga_hits.rescuing = galaga_pilot.loss = galaga_pilot.stride = 0u;
    galaga_clock.capture_delay = galaga_start.challenge_targets = 0u;
}

/* Run the card, both demonstrations and the rankings without changing
 * the credit task's mode or collecting any of the simulated player's points. */
static void galaga_attract(const uint8_t *table)
{
    uint8_t i, step = galaga_session.attract_step;
    switch (step) {
    default:
        if (galaga_start.stage_delay) return;
        galaga_start.stage_delay = 2u;
        galaga_draw_message(table, 14u + step, 0u);
        if (step >= 2u) galaga_card_enemy(step - 2u);
        break;
    case CARD_TARGETS:
        if (galaga_start.stage_delay) return;
        for (i = 3u; i < 10u; ++i) galaga_card_enemy(i);
        galaga_start.player_one[GALAGA_STAGE_NUMBER] = 1u;
        galaga_start.player_one[GALAGA_DUAL] = 0u;
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 1u;
        galaga_formation(0u, 0u);
        galaga_formation_start();
        galaga_swarm.entry = galaga_swarm.drifting = 0u;
        galaga_start_objects();
        galaga_spawn_fighter(0u);
        galaga_attacks_reset();
        galaga_dive_delay[0] = galaga_dive_delay[1] = 13u;
        galaga_dive_delay[2] = 255u;
        galaga_demo.cursor = galaga_demo.command = 0u;
        break;
    case CARD_PLAY:
        if (!galaga_demo_controls()) return;
        galaga_start.stage_delay = 9u;
        break;
    case CARD_PAUSE:
        if (galaga_start.stage_delay != 6u) return;
        galaga_prompt.position[GALAGA_FIGHTER] = 0u;
        galaga_draw_message(table, 19u, 0u);
        galaga_draw_message(table, 20u, 0u);
        break;
    case CARD_COPYRIGHT:
        if (galaga_start.stage_delay != 1u) return;
        galaga_clear_playfield();
        break;
    case DEMO_WAIT:
        if ((galaga_clock.frame & 31u) != 31u) return;
        galaga_draw_message(table, 2u, 0u);
        break;
    case DEMO_START:
        galaga_start.player_one[GALAGA_STAGE_PHASE] = 1u;
        galaga_start.player_one[GALAGA_CAPTURE_ACTIVE] = 0u;
        galaga_prepare_stage();
        galaga_start_objects();
        galaga_spawn_fighter(0u);
        galaga_prompt.display_phase = 1u;
        galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 1u;
        galaga_start.player_one[GALAGA_ATTACK_PARITY] = 1u;
        break;
    case DEMO_FIRST:
        if (!galaga_demo_controls()) return;
        galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 0u;
        break;
    case DEMO_RETURN:
        /* $1808 calls $134c. Let the last attack finish before the
         * next run. Keep the coin task responsive during the wait. */
        if (galaga_previous_flying || galaga_flying) return;
        galaga_spawn_fighter(0u);
        galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 1u;
        break;
    case DEMO_SECOND:
        if (!galaga_demo_controls()) return;
        galaga_clear_playfield();
        galaga_rankings();
        galaga_start.delay = 10u;
        break;
    case DEMO_RANKS:
        if (galaga_start.delay != 1u) return;
        galaga_clear_playfield();
        galaga_start.stage_delay = 2u;
        galaga_session.attract_step = 0u;
        return;
    }
    ++galaga_session.attract_step;
}

/* $0612..0631. Only a fresh fighter goes through the READY sequence. */
static void galaga_ready(const uint8_t *table)
{
    galaga_prepare_stage();
    galaga_draw_message(table, 4u + galaga_front.active_player, 0x826eu);
    if (EB_HW_TILE_READ(0x270u) == 0x24u) galaga_draw_message(table, 3u, 0u);
    galaga_draw_reserves();
    galaga_spawn_fighter(0u);
    galaga_start.delay = 3u;
    galaga_session.phase = GALAGA_READY;
}

/* $0632. An ordinary stage change enters here without respawning the
 * fighter or drawing PLAYER 1 over the next stage's heading. */
static void galaga_open_entry(const uint8_t *table)
{
    galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 1u;
    galaga_draw_message(table, 11u, 0x83b0u);
    galaga_draw_message(table, 11u, 0x83aeu);
    galaga_session.phase = GALAGA_FLYING;
}

/* $0650..06c5. The challenge counts airborne hits, independently of
 * the player's lifetime hit total. Each hit earns another 100 points
 * unless all 40 were hit, which replaces the bonus with 10,000. */
static CC8B_BSS uint8_t galaga_perfect_flashes;

static void galaga_challenge_results(const uint8_t *table)
{
    uint8_t hits = galaga_hits.airborne;
    uint16_t address;
    if (galaga_start.delay) return;
    switch (galaga_session.phase) {
    case GALAGA_HIT_LABEL:
        galaga_draw_message(table, 8u, 0u);
        galaga_session.phase = GALAGA_HIT_COUNT;
        break;
    case GALAGA_HIT_COUNT:
        galaga_draw_number(0x8110u, hits);
        galaga_session.phase = GALAGA_BONUS_LABEL;
        break;
    case GALAGA_BONUS_LABEL:
        if (hits == 40u) {
            galaga_perfect_flashes = 7u;
            galaga_session.phase = GALAGA_PERFECT;
            return;
        }
        galaga_draw_message(table, 9u, 0u);
        galaga_session.phase = GALAGA_BONUS_VALUE;
        break;
    case GALAGA_BONUS_VALUE:
        address = 0x81d3u;
        if (hits) {
            address = galaga_draw_number(address, hits);
            EB_HW_TILE_WRITE(address - GALAGA_TILES, 0u);
            address = galaga_step_screen(address);
        }
        EB_HW_TILE_WRITE(address - GALAGA_TILES, 0u);
        galaga_start.score_events[GALAGA_HUNDREDS] += hits;
        galaga_session.phase = GALAGA_RESULTS;
        break;
    case GALAGA_PERFECT:
        if (galaga_clock.frame & 15u) return;
        galaga_draw_message(table, 11u + (galaga_perfect_flashes & 1u), 0u);
        if (--galaga_perfect_flashes) return;
        galaga_draw_message(table, 13u, 0u);
        galaga_start.score_events[GALAGA_HUNDREDS] += 100u;
        galaga_session.phase = GALAGA_RESULTS;
        break;
    }
    if (galaga_session.phase == GALAGA_RESULTS) {
        galaga_collect_points(7u);
        /* $06bf. Both calls to the three-pulse wait run after the award. */
        galaga_start.delay = 6u;
    } else galaga_start.delay = 3u;
}

/* $04dc. Run the badge animation and the three-pulse caption timer
 * together, regardless of which type of stage just finished. */
static void galaga_next_stage(const uint8_t *table)
{
    galaga_announce_stage(table);
    galaga_begin_badges(galaga_clock.frame, 0u);
    galaga_session.phase = GALAGA_NEXT_STAGE;
}

/* $0a53. Suppress leading zeroes when drawing a pilot's word counters.
 * Subtract decimal place values so even a five-digit result stays a word. */
static void galaga_draw_total(uint16_t cell, uint16_t value)
{
    static const uint16_t place[5] = {10000u, 1000u, 100u, 10u, 1u};
    uint8_t i, visible = 0u;
    for (i = 0u; i < 5u; ++i) {
        uint8_t digit = 0u;
        while (value >= place[i]) {
            ++digit;
            value -= place[i];
        }
        if (digit || visible || i == 4u) {
            EB_HW_TILE_WRITE(cell, digit);
            cell -= 32u;
            visible = 1u;
        }
    }
}

/* $0a72..0ad6. Preserve the board's slight rounding bias. Normalize
 * both words together, then use only the high byte of the shot count
 * as divisor. The quotient and remainder yield two fractional bytes.
 * Extract four decimal digits and round using the fifth. */
static uint16_t galaga_hit_ratio(uint16_t hits, uint16_t shots)
{
    uint16_t fraction, quotient, ratio = 0u;
    uint8_t divisor, digit, i;
    if (!shots) return 0u;
    while (!((shots | hits) & 0x8000u)) {
        hits <<= 1;
        shots <<= 1;
    }
    divisor = shots >> 8;
    if (!divisor) return 0u;
    quotient = hits / divisor;
    fraction = ((uint16_t)(hits % divisor) << 8) / divisor;
    digit = quotient >> 8;
    quotient &= 255u;
    for (i = 0u; i < 4u; ++i) {
        ratio = (uint16_t)((ratio << 4) | (digit & 15u));
        fraction *= 10u;
        quotient = quotient * 10u + (fraction >> 8);
        fraction &= 255u;
        digit = quotient >> 8;
        quotient &= 255u;
    }
    return digit < 5u ? ratio : eb_bcd_add16(ratio, 1u);
}

/* $0514..0543. The totals include multiple hits by one shot and both
 * sides of a dual fighter fire together. Keep the ratio's single decimal
 * place and trailing percent sign even for a pilot who never fired. */
static void galaga_statistics(const uint8_t *table)
{
    uint16_t shots = galaga_word(galaga_start.player_one_tail + GALAGA_SHOTS_FIRED);
    uint16_t hits = galaga_word(galaga_start.player_one_tail + GALAGA_SHOTS_HIT);
    uint16_t ratio = galaga_hit_ratio(hits, shots);
    uint16_t cell = 0x138u;
    uint8_t i, visible = 0u;
    galaga_draw_message(table, 21u, 0u);
    galaga_draw_message(table, 22u, 0u);
    galaga_draw_total(0x132u, shots);
    galaga_draw_message(table, 24u, 0u);
    galaga_draw_total(0x135u, hits);
    galaga_draw_message(table, 25u, 0u);
    for (i = 0u; i < 4u; ++i) {
        uint8_t digit = ratio >> 12;
        if (i == 3u) {
            EB_HW_TILE_WRITE(cell, 0x2au);
            cell -= 32u;
        }
        if (digit || visible || i >= 2u) {
            EB_HW_TILE_WRITE(cell, digit);
            cell -= 32u;
            visible = 1u;
        }
        ratio <<= 4;
    }
    galaga_draw_message(table, 26u, GALAGA_TILES + cell);
    galaga_start.stage_delay = 14u;
    galaga_session.phase = GALAGA_STATISTICS;
}

/* Main $110c..1168. Only the active pilot needs motion records. Swap
 * the two 64-byte banks and compress each parked enemy into one byte.
 * Bit 7 marks a live enemy, including a red captive in slot 0, 2, 4 or 6.
 * Bits 3..6 identify its sprite family and bits 0..2 preserve its color
 * (and hence boss damage). Both scores stay in their own tile cells. */
static void galaga_exchange_players(void)
{
    uint8_t i, value, slot;
    value = galaga_front.reserves[0];
    galaga_front.reserves[0] = galaga_front.reserves[1];
    galaga_front.reserves[1] = value;
    value = galaga_front.active_player;
    galaga_front.active_player = galaga_start.other[0];
    galaga_start.other[0] = value;
    for (i = 0u; i < 31u; ++i) {
        value = galaga_start.player_one[i];
        galaga_start.player_one[i] = galaga_start.player_two[i];
        galaga_start.player_two[i] = value;
        value = galaga_start.player_one_tail[i];
        galaga_start.player_one_tail[i] = galaga_start.other[i + 1u];
        galaga_start.other[i + 1u] = value;
    }
    for (slot = 0u; slot < 96u; slot += 2u) {
        uint8_t incoming = galaga_start.formation[slot >> 1];
        value = galaga_prompt.code_color[slot] & 0x7fu;
        if (galaga_prompt.enabled[slot] == 1u)
            value = 0x80u | (value & 0x78u) | (galaga_prompt.code_color[slot + 1u] & 7u);
        galaga_start.formation[slot >> 1] = value;
        if (incoming & 0x80u) {
            galaga_prompt.enabled[slot] = 1u;
            galaga_prompt.code_color[slot] = (incoming & 0x78u) + 6u;
            galaga_prompt.code_color[slot + 1u] = incoming & 7u;
        } else {
            galaga_prompt.enabled[slot] = 0x80u;
            galaga_prompt.code_color[slot] = incoming;
            galaga_prompt.position[slot] = 0u;
        }
    }
}

/* $0612..0631. A capture consumes a spare but keeps the pilot at the
 * controls. The other seat also stays parked once it has been eliminated. */
static void galaga_replacement(const uint8_t *table)
{
    if (galaga_front.two_player)
        galaga_draw_message(table, 4u + galaga_front.active_player, 0x826eu);
    galaga_draw_reserves();
    galaga_spawn_fighter(0u);
    galaga_draw_message(table, 3u, 0u);
    if (galaga_start.stage_delay > 90u) galaga_start.stage_delay = 120u;
    else galaga_start.stage_delay += 30u;
    galaga_start.delay = 3u;
    galaga_session.phase = GALAGA_READY;
}

/* $058e..0603. Switch only once the previous formation is off screen.
 * The active task flags follow from the stored wave cursor and sound.
 * Neither live missiles nor pending awards can cross a turn boundary. */
static void galaga_change_turn(const uint8_t *table)
{
    uint8_t slot;
    galaga_start.player_one[GALAGA_STAGE_TIME] = galaga_start.stage_delay;
    galaga_exchange_players();
    galaga_start.stage_delay = galaga_start.player_one[GALAGA_STAGE_TIME];
    galaga_front.requests[0] = galaga_start.player_one_tail[GALAGA_SWARM_SOUND];
    EB_HW_AUDIO_COMMAND(0u, galaga_front.requests[0]);
    for (slot = 0u; slot < 96u; slot += 2u) {
        galaga_hits.pending[slot] = 0u;
        galaga_prompt.attributes[slot] = 0u;
    }
    galaga_start_objects();
    galaga_pilot.stride = 0u;
    galaga_hits.airborne = galaga_hits.trio_left = 0u;
    galaga_swarm.alive = galaga_start.player_one_tail[GALAGA_SURVIVORS];
    galaga_swarm.counting = 0u;
    galaga_swarm.entry = galaga_swarm.drifting = galaga_swarm.pulsing = 0u;
    galaga_begin_badges(galaga_clock.frame, 1u);
    if (!galaga_swarm.alive) {
        galaga_announce_stage(table);
        galaga_session.phase = galaga_begin_badges(galaga_clock.frame, 0u)
            ? GALAGA_STAGE_WAIT : GALAGA_BADGES;
        return;
    }
    galaga_attacks_reset();
    if (!galaga_start.player_one[GALAGA_FORMED])
        galaga_build_wave(galaga_entry_frame[galaga_front.active_player]);
    galaga_formation(0u, 63u);
    galaga_prompt.display_phase = 3u;
    galaga_draw_message(table, 3u, 0u);
    galaga_session.phase = GALAGA_RETURN;
    galaga_scroll = 126u;
}

/* Main interrupt $1d38. The board offsets the six nine-bit row anchors
 * one pixel per tick, moving up on exit and down on entry. The 63-unit
 * entry offset in galaga_formation is in half-resolution coordinates. */
static void galaga_scroll_turn(const uint8_t *table)
{
    uint8_t slot, row;
    uint8_t delta = galaga_session.phase == GALAGA_RETURN ? 1u : 255u;
    if (galaga_scroll) {
        --galaga_scroll;
        for (row = 20u; row < 32u; row += 2u) {
            galaga_grid.position[row] += delta;
            if (galaga_grid.position[row] == (delta == 1u ? 0u : 255u))
                galaga_grid.position[row + 1u] ^= 1u;
        }
        for (slot = 0u; slot < 96u; slot += 2u) {
            if (galaga_prompt.enabled[slot] != 1u) continue;
            galaga_prompt.code_color[slot] = (galaga_prompt.code_color[slot] & 0xfeu)
                                            | ((galaga_clock.timer_phase >> 1) & 1u);
            galaga_place_enemy(slot);
        }
        return;
    }
    if (galaga_session.phase == GALAGA_LEAVE) galaga_change_turn(table);
    else {
        galaga_swarm.entry = !galaga_start.player_one[GALAGA_FORMED];
        galaga_swarm.drifting = galaga_swarm.entry;
        galaga_swarm.pulsing = !galaga_swarm.entry;
        galaga_replacement(table);
    }
}

/* Main $081b, $049e and $04e2. The last missile can still win a
 * replacement. Let the blast finish and any surviving divers land. */
static void galaga_after_loss(const uint8_t *table)
{
    if (galaga_start.delay || galaga_beam.phase || galaga_hits.rescuing) return;
    galaga_collect_points(7u);
    if (!galaga_front.reserves[0]) {
        if (galaga_front.two_player)
            galaga_draw_message(table, 4u + galaga_front.active_player, 0x824eu);
        galaga_draw_message(table, 2u, 0u);
        galaga_front.requests[0] = 0u;
        EB_HW_AUDIO_COMMAND(0u, 0u);
        galaga_session.phase = GALAGA_GAME_OVER;
        galaga_start.delay = 6u;
        return;
    }
    if (galaga_previous_flying || galaga_flying) return;
    --galaga_front.reserves[0];
    if (galaga_front.two_player && galaga_front.reserves[1] != GALAGA_ELIMINATED &&
        galaga_pilot.loss == 1u) {
        uint8_t slot;
        /* Only enemies settled on the grid survive the packed exchange.
         * Finish the last landing and remove any remaining blast images. */
        for (slot = 0u; slot < 96u; slot += 2u) {
            if (galaga_prompt.enabled[slot] == 2u) galaga_prompt.enabled[slot] = 1u;
            else if (galaga_prompt.enabled[slot] != 1u) galaga_hide_effect(slot);
        }
        for (slot = 96u; slot < 128u; slot += 2u) galaga_hide_effect(slot);
        galaga_start.player_one_tail[GALAGA_SURVIVORS] = galaga_swarm.alive;
        if (!galaga_swarm.alive && galaga_swarm.entry)
            galaga_start.player_one_tail[GALAGA_SURVIVORS] = 1u;
        galaga_start.player_one_tail[GALAGA_SWARM_SOUND] = galaga_front.requests[0];
        galaga_front.requests[0] = 0u;
        EB_HW_AUDIO_COMMAND(0u, 0u);
        galaga_session.phase = GALAGA_LEAVE;
        galaga_scroll = 126u;
    } else galaga_replacement(table);
}

/* $054a..056d. First place finishes the current phrase and a final
 * chord before play can resume. The sound CPU advances twice per frame.
 * Count its 640 note ticks and terminator even on a silent target.
 * The chord starts on that terminator and adds 30 more ticks. */
static uint8_t galaga_finish_initials(uint8_t controls, uint8_t credits)
{
    if (galaga_session.phase == GALAGA_FANFARE) {
        if (galaga_fanfare > 2u) {
            galaga_fanfare -= 2u;
            return 0u;
        }
        galaga_fanfare = 0u;
        galaga_front.requests[12] = 0u;
        return 1u;
    }
    if (!galaga_honors.row) {
        if (galaga_fanfare <= 2u) galaga_fanfare += 641u;
        galaga_fanfare -= 2u;
    }
    if (galaga_enter_initials(controls, credits)) return 0u;
    if (galaga_honors.row) {
        galaga_front.requests[16] = 0u;
        EB_HW_AUDIO_COMMAND(16u, 0u);
        return 1u;
    }
    galaga_front.requests[12] = 1u;
    EB_HW_AUDIO_COMMAND(12u, 1u);
    galaga_fanfare += 30u;
    galaga_session.phase = GALAGA_FANFARE;
    return 0u;
}

/* $0562..0579. Only a player with another turn can resume here. */
static void galaga_finish_player(const uint8_t *table)
{
    if (galaga_front.two_player && galaga_front.reserves[1] != GALAGA_ELIMINATED) {
        galaga_front.reserves[0] = GALAGA_ELIMINATED;
        galaga_change_turn(table);
        return;
    }
    galaga_session.attract_step = 0u;
    galaga_start.stage_delay = 2u;
    galaga_front.mode = GALAGA_ATTRACT;
    galaga_session.phase = GALAGA_INSERT_COIN;
}

/* Active-high adapter actions become the controller's active-low input.
 * A fire press supplies one pulse even when held through another frame. */
void galaga_frame(const uint8_t *table, uint8_t credits, uint8_t actions)
{
    uint8_t controls = 0xffu;
    uint8_t demo = galaga_session.phase == GALAGA_SCORE_CARD &&
        ((galaga_session.attract_step >= CARD_PLAY && galaga_session.attract_step <= CARD_COPYRIGHT)
         || (galaga_session.attract_step >= DEMO_FIRST && galaga_session.attract_step <= DEMO_SECOND));
    uint8_t press = actions & EB_ACTION_PRIMARY;
    if (actions & EB_ACTION_LEFT) controls &= 0xf7u;
    if (actions & EB_ACTION_RIGHT) controls &= 0xfdu;
    if (press && !galaga_session.fire_held) controls &= 0xefu;
    galaga_session.fire_held = press;
    /* Motion CPU first. Only its previous active count controls the next
     * launch. Then dispatch the main CPU tasks in interrupt slot order. */
    galaga_advance_clock();
    galaga_attacks_paused = galaga_hits.rescuing || galaga_beam.engaged;
    if (demo || (galaga_session.phase >= GALAGA_FLYING && galaga_session.phase <= GALAGA_GAME_OVER)) {
        galaga_latch_bounds(galaga_clock.frame);
        galaga_move_flights(galaga_clock.frame, 0u);
        galaga_move_shots();
        if (galaga_session.phase == GALAGA_FLYING && !galaga_beam.engaged &&
            (!galaga_hits.rescuing || galaga_hits.rescue_step < 2u)) galaga_fighter_contacts();
        if (galaga_swarm.entry && !galaga_pilot.loss) {
            galaga_launch_tick(galaga_clock.frame, galaga_previous_flying);
            if (galaga_start.player_one[GALAGA_FORMED]) galaga_swarm.entry = 0u;
        }
    }
    if ((galaga_session.phase >= GALAGA_READY && galaga_session.phase <= GALAGA_GAME_OVER) ||
        galaga_session.phase <= GALAGA_PROMPT)
        galaga_formation_step(galaga_clock.frame);
    if (demo || (galaga_session.phase >= GALAGA_FLYING && galaga_session.phase <= GALAGA_GAME_OVER)) {
        galaga_bombs_tick();
        if (demo && !galaga_swarm.entry && galaga_session.attract_step != DEMO_RETURN)
            galaga_attacks_tick();
        else if (galaga_session.phase == GALAGA_FLYING && !galaga_swarm.entry &&
            galaga_swarm.alive && !galaga_pilot.loss && !galaga_attacks_paused &&
            galaga_start.player_one[GALAGA_STAGE_PHASE]) galaga_attacks_tick();
    }
    if (galaga_beam.phase) galaga_beam_tick(table);
    if (galaga_hits.rescuing) {
        galaga_rescue();
        /* A shot already in flight can free the captive during the
         * blast. Cancel the pending replacement once the pilot docks. */
        if (!galaga_hits.rescuing && galaga_session.phase == GALAGA_LOSS_WAIT) {
            galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 1u;
            galaga_session.phase = GALAGA_FLYING;
        }
    }
    if (!credits && galaga_session.phase == GALAGA_SCORE_CARD) galaga_attract(table);
    galaga_flash_players(galaga_clock.frame);
    if (galaga_session.phase >= GALAGA_READY && galaga_session.phase < GALAGA_LEAVE &&
        !galaga_pilot.loss &&
        (!galaga_hits.rescuing || galaga_hits.rescue_step < 2u) &&
        (!galaga_beam.engaged || galaga_beam.lifting)) {
        if (!galaga_beam.engaged) galaga_move_fighter(controls, 0u);
        if (galaga_session.phase >= GALAGA_FLYING && galaga_session.phase <= GALAGA_NEXT_STAGE)
            galaga_fire(controls, 0u);
    }
    galaga_count_down();
    if (galaga_credit_task(credits)) return;

    switch (galaga_session.phase) {
    case GALAGA_SCORE_CARD:
    case GALAGA_INSERT_COIN:
        if (galaga_front.mode == GALAGA_WAIT_START) {
            galaga_clear_playfield();
            galaga_start_prompt(table, 2u, 7u);
            galaga_session.phase = GALAGA_PROMPT;
        } else if (galaga_session.phase == GALAGA_INSERT_COIN) {
            galaga_session.phase = GALAGA_SCORE_CARD;
        }
        break;
    case GALAGA_PROMPT:
        if (galaga_begin_game(table, 2u)) galaga_session.phase = GALAGA_START_WAIT;
        break;
    case GALAGA_START_WAIT:
        if (!galaga_finish_start(table, 2u)) break;
        galaga_announce_stage(table);
        galaga_session.phase = galaga_begin_badges(galaga_clock.frame, 0u)
            ? GALAGA_STAGE_WAIT : GALAGA_BADGES;
        break;
    case GALAGA_BADGES:
        if (!galaga_step_badges(galaga_clock.frame)) break;
        galaga_session.phase = GALAGA_STAGE_WAIT;
        /* fall through */
    case GALAGA_STAGE_WAIT:
        if (!galaga_start.stage_delay) galaga_ready(table);
        break;
    case GALAGA_READY:
        if (galaga_start.delay) break;
        galaga_open_entry(table);
        /* fall through */
    case GALAGA_FLYING:
        galaga_collect_points(7u);
        if (galaga_hits.rescuing || galaga_beam.engaged) break;
        if (galaga_pilot.loss) {
            galaga_start.player_one_tail[GALAGA_ENTRY_OPEN] = 0u;
            galaga_start.delay = 4u;
            galaga_session.phase = GALAGA_LOSS_WAIT;
            break;
        }
        /* $080b..0818 and $049f. An empty gap between groups is not a
         * clear. Wait four divider pulses for the final effects to drain. */
        if (galaga_swarm.entry || galaga_swarm.alive ||
            !galaga_start.player_one[GALAGA_FORMED]) break;
        galaga_front.requests[0] = 0u;
        EB_HW_AUDIO_COMMAND(0u, 0u);
        galaga_start.delay = 4u;
        galaga_session.phase = GALAGA_STAGE_CLEAR;
        break;
    case GALAGA_STAGE_CLEAR:
        if (galaga_start.delay) break;
        galaga_collect_points(7u);
        if (!galaga_start.player_one[GALAGA_STAGE_PHASE]) {
            uint8_t sound = galaga_hits.airborne == 40u ? 20u : 14u;
            galaga_front.requests[sound] = 1u;
            EB_HW_AUDIO_COMMAND(sound, 1u);
            galaga_start.delay = 3u;
            galaga_session.phase = GALAGA_HIT_LABEL;
            break;
        }
        galaga_next_stage(table);
        break;
    case GALAGA_NEXT_STAGE:
        if (!galaga_step_badges(galaga_clock.frame) || galaga_start.stage_delay) break;
        galaga_prepare_stage();
        galaga_open_entry(table);
        break;
    case GALAGA_LOSS_WAIT:
        galaga_after_loss(table);
        break;
    case GALAGA_LEAVE:
    case GALAGA_RETURN:
        galaga_scroll_turn(table);
        break;
    case GALAGA_GAME_OVER:
        if (!galaga_start.delay) {
            galaga_clear_playfield();
            galaga_statistics(table);
        }
        break;
    case GALAGA_STATISTICS:
        if (galaga_start.stage_delay) break;
        galaga_clear_screen();
        if (galaga_begin_initials()) galaga_session.phase = GALAGA_INITIALS;
        else galaga_finish_player(table);
        break;
    case GALAGA_INITIALS:
    case GALAGA_FANFARE:
        if (!galaga_finish_initials(controls, credits)) break;
        galaga_clear_screen();
        galaga_finish_player(table);
        break;
    case GALAGA_RESULTS:
        if (galaga_start.delay) break;
        /* $06c5. Erase hits, bonus and perfect before the next heading. */
        galaga_draw_message(table, 11u, 0x83b0u);
        galaga_draw_message(table, 11u, 0x83b3u);
        galaga_draw_message(table, 11u, 0u);
        galaga_next_stage(table);
        break;
    default:
        galaga_challenge_results(table);
        break;
    }
}
