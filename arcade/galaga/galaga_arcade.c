/*
 * Galaga main CPU display routines, translated from the supplied program.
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
#ifndef EB_HW_TILE_WRITE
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

/* $0160..0184. Each overlapping LDIR propagates the initial byte through
 * 0x380 cells. HL ends on the last copied byte, so the first RST $18 fill
 * overwrites color $87bf. The final cell at $87ff stays untouched. */
void galaga_clear_screen(void)
{
    uint16_t i;
    for (i = 0x40u; i < 0x3c0u; ++i) EB_HW_TILE_WRITE(i, 0x24u);
    for (i = 0x40u; i < 0x3c0u; ++i) EB_HW_COLOR_WRITE(i, 0u);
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
    GALAGA_SOUND_MODE = 23,
    GALAGA_SOUND_COIN = 24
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
    GALAGA_STAGE_PHASE = 4,  /* $9825 */
    GALAGA_FIRST_BONUS = 29  /* $983e and $987e */
};

typedef struct {
    uint8_t player_one[31];       /* $9821..983f */
    uint8_t player_one_tail[31];  /* $9841..985f */
    uint8_t player_two[31];       /* $9861..987f */
    uint8_t stage[48];            /* $9880..98af */
    uint8_t work[48];             /* $98b0..98df */
    uint8_t timers[16];           /* $9290..929f */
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
    for (i = 0u; i < 48u; ++i) galaga_start.stage[i] = 0u;
    for (i = 0u; i < 16u; ++i) galaga_start.work[i] = 0u;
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
    for (i = 0u; i < 16u; ++i) galaga_start.timers[i] = 0u;
    for (i = 0u; i < 48u; ++i) galaga_start.work[i] = 0u;
    galaga_draw_message(table, 11u, 0x83b0u);
    galaga_start.stage[0] = 1u;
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
