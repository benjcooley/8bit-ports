/*
 * Donkey Kong, US set 1 (Nintendo, 1981). Native C translation of the
 * cabinet, scores, opening and first board setup. Addresses refer to the main CPU program.
 * See README.md for the execution boundaries and original-byte tests.
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw.h>
#include <cc8b_hw_audio.h>

/* Send each trigger when the game issues it. Coin and impact carry the
 * initial countdown. Tune and music carry the selected number. */
enum {
    DK_AUDIO_COIN = 0, DK_AUDIO_IMPACT = 1,
    DK_AUDIO_TUNE = 2, DK_AUDIO_MUSIC = 3
};

enum {
    DK_STARTUP = 0, DK_ATTRACT = 1, DK_WAIT_START = 2, DK_PLAYING = 3,
    DK_RIGHT = 1, DK_LEFT = 2, DK_UP = 4, DK_DOWN = 8,
    DK_JUMP = 0x10, DK_RESET = 0x40, DK_JUMP_EDGE = 0x80,
    DK_START_ONE = 4, DK_START_TWO = 8, DK_COIN = 0x80,
    DK_SCORE = 0, DK_CLEAR_SCORE = 1, DK_SHOW_SCORE = 2,
    DK_TEXT = 3, DK_SHOW_CREDITS = 4, DK_BONUS = 5, DK_SHOW_LIVES = 6
};

typedef struct {
    uint8_t lives, level;
    uint8_t stage_index;  /* Offset within the stage sequence at $3A65. */
    uint8_t new_game, extra_life;
    uint8_t height, last_stage;  /* $622E..2F, last stage pointer low byte. */
} dk_player_t;

typedef struct {
    uint8_t kind, parameter;
} dk_task_t;

typedef struct {
    uint8_t credits, coins, coin_armed;             /* $6001..03 */
    uint8_t mode, no_credits, phase;               /* $6005, $6007, $600A */
    uint8_t wait_low, wait_high;                   /* $6008..09 */
    uint8_t score_player, turn, two_player;        /* $600D..0F */
    uint8_t input, raw_input;                      /* $6010..11 */
    uint8_t random, idle_counter, frame;           /* $6018..1A */
    uint8_t initial_lives, bonus_thousands;        /* $6020..21 */
    uint8_t one_price, two_price;                  /* $6022..23, on screen */
    uint8_t coins_needed, credits_given, upright;  /* $6024..26 */
    dk_player_t saved[2];                          /* $6040, $6048 */
    uint8_t impact, coin_sound;                    /* $6082..83 */
    uint8_t music;                                 /* $6089 */
    uint8_t tune, tune_ticks;                      /* $608A..8B */
    uint8_t palette;                               /* $7D86..87, packed */
    uint32_t score[2], high_score;                 /* $60B2..BA, packed BCD */
    uint8_t write_slot, read_slot;                 /* $60B0..B1, normalized */
    dk_task_t tasks[32];                           /* $60C0..FF */
    uint8_t screen;                                /* $6227 */
    dk_player_t active;                            /* $6228..2F */
    uint8_t climb_tick, intro;                     /* $62AF, $6385 */
    uint8_t jumps, ladder_row;                     /* $638D..8E */
    uint8_t leap, bounce;                          /* $63C2..C5, normalized */
    uint8_t bonus;                                 /* $638C, BCD hundreds */
    uint8_t timeout;                               /* $63B8 */
} dk_game_t;

/* $6200, $6680, $6690, $66A0. Only fields needed at spawn are named.
 * The other bytes start cleared and belong to the movement routines. */
typedef struct {
    uint8_t active, motion[2], x, sub_x, y, sub_y;
    uint8_t tile, color, width, height, motion_tail[4], facing;
} dk_object_t;

typedef struct {
    dk_object_t player, hammer[2], oil;
    uint8_t params[64];                         /* $6280..62BF */
    uint8_t ladder_x[21], top[21], bottom[21];  /* $6300, $6315, $632A */
    uint8_t fireball[5][4], barrel[10][4];      /* $6407, $6707, stride $20 */
} dk_stage_t;

static dk_stage_t dk_stage;
static dk_game_t dk_game;
/* Tile offsets retain the original column order. Ladder removal reads
 * the same tile store that receives the drawing commands. */
#if defined(EB_HW_TILE_WRITE) != defined(EB_HW_TILE_READ)
#error "Provide both EB_HW_TILE_WRITE and EB_HW_TILE_READ"
#endif
#ifndef EB_HW_TILE_WRITE
static uint8_t dk_tiles[1024]; /* $7400..77FF */
#define EB_HW_TILE_WRITE(index, value) (dk_tiles[(index)] = (value))
#define EB_HW_TILE_READ(index) (dk_tiles[(index)])
#endif

/* Sprite records are x, image, palette, y in the original buffer.
 * Only the first twelve records participate in motion and pose changes.
 * A direct adapter needs those 48 bytes of state, but no output buffer. */
#if defined(EB_HW_SPRITE_WRITE) != defined(EB_HW_SPRITES_CLEAR)
#error "Provide both EB_HW_SPRITE_WRITE and EB_HW_SPRITES_CLEAR"
#endif
#ifndef EB_HW_SPRITE_WRITE
static uint8_t dk_sprites[384]; /* $6900..6A7F, 96 four-byte sprites */
#define dk_pose dk_sprites
#define DK_COMMIT_POSE(slot)
#define DK_COMMIT_GROUP()
#define EB_HW_SPRITE_WRITE(slot, x, y, image, palette) dk_buffer_sprite(slot, x, y, image, palette)
#define EB_HW_SPRITES_CLEAR() dk_clear_sprite_buffer()
#define dk_clear_sprites() EB_HW_SPRITES_CLEAR()

static void dk_buffer_sprite(uint8_t slot, uint8_t x, uint8_t y, uint8_t image, uint8_t palette)
{
    uint16_t at = (uint16_t)slot * 4u;
    dk_sprites[at] = x;
    dk_sprites[at + 1u] = image;
    dk_sprites[at + 2u] = palette;
    dk_sprites[at + 3u] = y;
}

static void dk_clear_sprite_buffer(void)
{
    uint16_t i;
    for (i = 0u; i < 384u; ++i) dk_sprites[i] = 0u;
}

#else
static uint8_t dk_pose[48];
#define DK_COMMIT_POSE(slot) dk_commit_pose(slot)
#define DK_COMMIT_GROUP() dk_commit_group()

static void dk_commit_pose(uint8_t slot)
{
    uint8_t at = (uint8_t)(slot * 4u);
    EB_HW_SPRITE_WRITE(slot, dk_pose[at], dk_pose[at + 3u],
                       dk_pose[at + 1u], dk_pose[at + 2u]);
}

static void dk_commit_group(void)
{
    uint8_t slot;
    for (slot = 2u; slot < 12u; ++slot) dk_commit_pose(slot);
}

static void dk_clear_sprites(void)
{
    uint8_t i;
    for (i = 0u; i < 48u; ++i) dk_pose[i] = 0u;
    EB_HW_SPRITES_CLEAR();
}
#endif

static void dk_clear_stage(void)
{
    uint8_t *p = (uint8_t *)&dk_stage;
    uint8_t *end = p + sizeof(dk_stage);
    while (p != end) *p++ = 0u;
}

/* $0852/$0874. Video RAM is column-major, right to left. The short
 * clear leaves the two score rows and most of the lives rows intact. */
static void dk_clear_screen(void)
{
    uint16_t i;
    for (i = 0u; i < 1024u; ++i) EB_HW_TILE_WRITE(i, 0x10u);
    dk_clear_sprites();
}

static void dk_clear_field(void)
{
    uint16_t column;
    uint8_t i;
    for (column = 0u; column < 1024u; column += 32u) {
        for (i = 4u; i < 32u; ++i) EB_HW_TILE_WRITE(column + i, 0x10u);
    }
    for (column = 0x122u; column <= 0x2c2u; column += 32u) {
        EB_HW_TILE_WRITE(column, 0x10u);
        EB_HW_TILE_WRITE(column + 1u, 0x10u);
    }
    dk_clear_sprites();
}

/* $0266..02BC. The next vertical blank samples the switches and boots. */
void dk_reset(void)
{
    uint8_t *p = (uint8_t *)&dk_game;
    uint8_t *end = p + sizeof(dk_game);
    uint8_t i;
    while (p != end) *p++ = 0u;
    dk_clear_stage();
    dk_clear_screen();
    for (i = 0u; i < 32u; ++i) {
        dk_game.tasks[i].kind = 0xffu;
        dk_game.tasks[i].parameter = 0xffu;
    }
}

/* $309F. A busy destination drops the task without advancing the writer. */
void dk_enqueue(uint8_t kind, uint8_t parameter)
{
    uint8_t slot = dk_game.write_slot;
    if ((dk_game.tasks[slot].kind & 0x80u) == 0u) return;
    dk_game.tasks[slot].kind = kind;
    dk_game.tasks[slot].parameter = parameter;
    dk_game.write_slot = (uint8_t)((slot + 1u) & 31u);
}

/* $0207..0259. Odd coinage codes cost 2..5 coins, even codes award
 * 1..4 credits. The two-player price is one coin for multiple credits. */
static void dk_switches(uint8_t dip)
{
    static const uint8_t thresholds[4] = { 0x07u, 0x10u, 0x15u, 0x20u };
    uint8_t rate = (uint8_t)((dip >> 5) & 3u);
    dk_game.initial_lives = (uint8_t)(3u + (dip & 3u));
    dk_game.bonus_thousands = thresholds[(dip >> 2) & 3u];
    dk_game.upright = (uint8_t)(dip >> 7);
    dk_game.coins_needed = 1u;
    dk_game.credits_given = 1u;
    dk_game.two_price = 2u;
    if ((dip & 0x10u) != 0u) {
        dk_game.coins_needed = (uint8_t)(rate + 2u);
        dk_game.two_price = (uint8_t)(dk_game.coins_needed * 2u);
    } else if (rate != 0u) {
        dk_game.credits_given = (uint8_t)(rate + 1u);
        dk_game.two_price = 1u;
    }
    dk_game.one_price = dk_game.coins_needed;
}

/* $01C3. The initial player-two score consists of six blank tiles. */
static void dk_startup(uint8_t dip)
{
    dk_game.score[0] = 0x003700u;
    dk_game.score[1] = 0xaaaaaau;
    dk_game.high_score = 0x007650u;
    dk_game.no_credits = 1u;
    dk_game.active.level = 1u;
    dk_game.active.lives = 1u;
    dk_switches(dip);
    dk_game.mode = DK_ATTRACT;
    dk_game.screen = 1u;
    dk_enqueue(DK_TEXT, 4u);
    dk_enqueue(DK_SHOW_SCORE, 2u);
    dk_enqueue(DK_SHOW_SCORE, 0u);
}

/* $0057. The second addend is advanced by the foreground idle loop. */
uint8_t dk_random(void)
{
    dk_game.random = (uint8_t)(dk_game.random + dk_game.frame + dk_game.idle_counter);
    return dk_game.random;
}

/* $0087..00AE. The upright cabinet shares a stick between both players. */
static void dk_input(uint8_t in0, uint8_t in1)
{
    uint8_t raw = in0;
    if (dk_game.upright == 0u && dk_game.turn != 0u) raw = in1;
    dk_game.input = (uint8_t)(raw & 15u);
    if ((raw & DK_JUMP) != 0u && (dk_game.raw_input & DK_JUMP) == 0u)
        dk_game.input |= DK_JUMP_EDGE;
    dk_game.raw_input = raw;
}

/* $017B. A low sample arms the switch. The $90 test precedes the
 * decimal add, so 89 credits plus four can actually reach 93. */
static void dk_coin(uint8_t in2)
{
    if ((in2 & DK_COIN) == 0u) {
        dk_game.coin_armed = 1u;
        return;
    }
    if (dk_game.coin_armed == 0u) return;
    dk_game.coin_armed = 0u;
    if (dk_game.mode != DK_PLAYING) {
        dk_game.coin_sound = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_COIN, dk_game.coin_sound);
    }
    ++dk_game.coins;
    if (dk_game.coins != dk_game.coins_needed) return;
    dk_game.coins = 0u;
    if (dk_game.credits >= 0x90u) return;
    dk_game.credits = eb_bcd_add8(dk_game.credits, dk_game.credits_given);
    dk_enqueue(DK_SHOW_CREDITS, 0u);
}

/* $0965. Schedule the credit count, heading and five ranking rows. */
static void dk_rankings(void)
{
    uint8_t row;
    dk_enqueue(DK_SHOW_CREDITS, 0u);
    for (row = 0x14u; row < 0x1au; ++row) dk_enqueue(DK_TEXT, row);
}

/* $073C..0794. Stop at the end of the initial rankings display. */
static void dk_attract(void)
{
    if (dk_game.credits != 0u) {
        dk_game.phase = 0u;
        dk_game.mode = DK_WAIT_START;
    } else if (dk_game.phase == 0u) {
        dk_enqueue(DK_TEXT, 0x1bu);
        dk_enqueue(DK_TEXT, 0x1cu);
        dk_rankings();
        dk_game.wait_high = 2u;
        dk_game.phase = 1u;
    } else if (dk_game.phase == 1u) {
        /* RST $20 decrements the high byte only as the low byte hits 0. */
        --dk_game.wait_low;
        if (dk_game.wait_low == 0u && --dk_game.wait_high == 0u)
            dk_game.phase = 2u;
    }
}

/* $0977. Adding packed 99 modulo 100 spends exactly one credit. */
static void dk_spend_credit(void)
{
    dk_game.credits = eb_bcd_add8(dk_game.credits, 0x99u);
    dk_enqueue(DK_SHOW_CREDITS, 0u);
}

/* $08B2..095D. The first prompt frame only draws. On each eighth
 * frame the redraw ($08ED..08F0) leaves B=0 for the AND at $08F6. */
static void dk_wait_start(uint8_t in2)
{
    uint8_t buttons;
    if (dk_game.phase == 0u) {
        dk_game.no_credits = 0u;
        dk_enqueue(DK_TEXT, 0x0cu);
        dk_game.phase = 1u;
        dk_rankings();
        return;
    }
    if ((dk_game.frame & 7u) == 0u) return;
    buttons = (uint8_t)(in2 & (DK_START_ONE | DK_START_TWO));
    if (dk_game.credits == 1u) buttons &= DK_START_ONE;
    if (buttons != DK_START_ONE && buttons != DK_START_TWO) return;

    dk_spend_credit();
    dk_game.turn = 0u;
    dk_game.two_player = 0u;
    dk_game.saved[0].lives = dk_game.initial_lives;
    dk_game.saved[0].level = 1u;
    dk_game.saved[0].stage_index = 0u;
    dk_game.saved[0].new_game = 1u;
    dk_game.saved[0].extra_life = 0u;
    dk_game.saved[0].height = 0u;
    dk_game.saved[0].last_stage = 0u;
    if (buttons == DK_START_TWO) {
        dk_spend_credit();
        dk_game.two_player = 1u;
        dk_game.saved[1] = dk_game.saved[0];
        dk_enqueue(DK_CLEAR_SCORE, 1u);
    } else {
        dk_game.saved[1].lives = 0u;
        dk_game.saved[1].level = 0u;
        dk_game.saved[1].stage_index = 0u;
        dk_game.saved[1].new_game = 0u;
        dk_game.saved[1].extra_life = 0u;
        dk_game.saved[1].height = 0u;
        dk_game.saved[1].last_stage = 0u;
    }
    dk_enqueue(DK_CLEAR_SCORE, 0u);
    dk_game.phase = 0u;
    dk_game.mode = DK_PLAYING;
}

/* $380D */
static const uint8_t dk_opening[61] = {
    0x02u, 0x97u, 0x38u, 0x68u, 0x38u,
    0x02u, 0xdfu, 0x54u, 0x10u, 0x54u,
    0x02u, 0xefu, 0x6du, 0x20u, 0x6du,
    0x02u, 0xdfu, 0x8eu, 0x10u, 0x8eu,
    0x02u, 0xefu, 0xafu, 0x20u, 0xafu,
    0x02u, 0xdfu, 0xd0u, 0x10u, 0xd0u,
    0x02u, 0xefu, 0xf1u, 0x10u, 0xf1u,
    0x00u, 0x53u, 0x18u, 0x53u, 0x54u,
    0x00u, 0x63u, 0x18u, 0x63u, 0x54u,
    0x00u, 0x93u, 0x38u, 0x93u, 0x54u,
    0x00u, 0x83u, 0x54u, 0x83u, 0xf1u,
    0x00u, 0x93u, 0x54u, 0x93u, 0xf1u,
    0xaau,
};

/* $385C */
static const uint8_t dk_standing_pose[48] = {
    0x47u, 0x27u, 0x08u, 0x50u, 0x2fu, 0xa7u, 0x08u, 0x50u,
    0x3bu, 0x25u, 0x08u, 0x50u, 0x00u, 0x70u, 0x08u, 0x48u,
    0x3bu, 0x23u, 0x07u, 0x40u, 0x46u, 0xa9u, 0x08u, 0x44u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x30u, 0x29u, 0x08u, 0x44u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x00u, 0x70u, 0x0au, 0x48u,
    0x6fu, 0x10u, 0x09u, 0x23u, 0x6fu, 0x11u, 0x0au, 0x33u,
};

/* $388C */
static const uint8_t dk_climbing_pose[40] = {
    0x50u, 0x34u, 0x08u, 0x3cu, 0x00u, 0x35u, 0x08u, 0x3cu,
    0x53u, 0x32u, 0x08u, 0x40u, 0x63u, 0x33u, 0x08u, 0x40u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x53u, 0x36u, 0x08u, 0x50u,
    0x63u, 0x37u, 0x08u, 0x50u, 0x6bu, 0x31u, 0x08u, 0x41u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x6au, 0x14u, 0x0au, 0x48u,
};

/* $38B4 */
static const uint8_t dk_leap_steps[23] = {
    0xfdu, 0xfdu, 0xfdu, 0xfdu, 0xfdu, 0xfdu, 0xfdu, 0xfeu,
    0xfeu, 0xfeu, 0xfeu, 0xfeu, 0xfeu, 0xffu, 0xffu, 0xffu,
    0xffu, 0x00u, 0x00u, 0x01u, 0x01u, 0x01u, 0x7fu,
};

/* $38CB */
static const uint8_t dk_bounce_steps[17] = {
    0xffu, 0xffu, 0xffu, 0xffu, 0xffu, 0x00u, 0xffu, 0x00u,
    0x00u, 0x01u, 0x00u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x7fu,
};

/* $38DC */
static const uint8_t dk_tilts[80] = {
    0x04u, 0x7fu, 0xf0u, 0x10u, 0xf0u, 0x02u, 0xdfu, 0xf2u,
    0x70u, 0xf8u, 0x02u, 0x6fu, 0xf8u, 0x10u, 0xf8u, 0xaau,
    0x04u, 0xdfu, 0xd0u, 0x90u, 0xd0u, 0x02u, 0xdfu, 0xdcu,
    0x20u, 0xd1u, 0xaau, 0xffu, 0xffu, 0xffu, 0xffu, 0xffu,
    0x04u, 0xdfu, 0xa8u, 0x20u, 0xa8u, 0x04u, 0x5fu, 0xb0u,
    0x20u, 0xb0u, 0x02u, 0xdfu, 0xb0u, 0x20u, 0xbbu, 0xaau,
    0x04u, 0xdfu, 0x88u, 0x30u, 0x88u, 0x04u, 0xdfu, 0x90u,
    0xb0u, 0x90u, 0x02u, 0xdfu, 0x9au, 0x20u, 0x8fu, 0xaau,
    0x04u, 0xbfu, 0x68u, 0x20u, 0x68u, 0x04u, 0x3fu, 0x70u,
    0x20u, 0x70u, 0x02u, 0xdfu, 0x6eu, 0x20u, 0x79u, 0xaau,
};

/* $392C */
static const uint8_t dk_landing[6] = {
    0x02u, 0xdfu, 0x58u, 0xa0u, 0x55u, 0xaau,
};

/* $3CF0 */
static const uint8_t dk_heights[24] = {
    0x10u, 0x82u, 0x85u, 0x8bu,
    0x10u, 0x85u, 0x80u, 0x8bu,
    0x10u, 0x87u, 0x85u, 0x8bu,
    0x81u, 0x80u, 0x80u, 0x8bu,
    0x81u, 0x82u, 0x85u, 0x8bu,
    0x81u, 0x85u, 0x80u, 0x8bu,
};

/* $2FF0. The board counts columns from the right. Narrow the complement
 * before applying the tile mask to avoid a promoted word temporary. */
static uint16_t dk_cell(uint8_t x, uint8_t y)
{
    uint16_t index = (uint16_t)(((uint16_t)((uint8_t)~x & 0xf8u) << 2) + (y >> 3));
    /*@ prove(index < 1024u); @*/
    return index;
}

/* $0DA7. Descriptors give kind and both endpoints in pixels.
 * Kind 0 draws a ladder. Kind 1 draws only the ends of a broken
 * ladder. Kind 2 advances the slope once per two
 * columns. Kind 4 erases the previous girder before it tilts. */
static void dk_draw_segments(const uint8_t *list)
{
    while (*list != 0xaau) {
        uint8_t kind = list[0], x = list[1], y = list[2];
        uint8_t end_x = list[3], end_y = list[4], start_y = y;
        uint16_t at = dk_cell(x, y);
        uint16_t end = dk_cell(end_x, end_y);
        list += 5;
        if (kind <= 1u) {
            EB_HW_TILE_WRITE(at, (uint8_t)(0xf0u + (y & 7u)));
            ++at;
            EB_HW_TILE_WRITE(at, (uint8_t)(0xc0u + (y & 7u)));
            ++at;
            if (kind == 1u) {
                EB_HW_TILE_WRITE(end - 1u, 0xc0u);
            } else {
                while (at < end) {
                    EB_HW_TILE_WRITE(at, 0xc0u);
                    ++at;
                }
            }
            EB_HW_TILE_WRITE(end, (uint8_t)(0xd0u + (end_y & 7u)));
            if ((end_y & 7u) != 0u)
                EB_HW_TILE_WRITE(end + 1u, (uint8_t)(0xe0u + (end_y & 7u)));
        } else {
            uint8_t columns = (uint8_t)(((x - end_x) >> 3) + 1u);
            uint8_t second = 0u;
            do {
                if (kind == 4u) {
                    EB_HW_TILE_WRITE(at, 0xe0u);
                } else {
                    uint8_t tile = (uint8_t)(0xf0u + (y & 7u));
                    EB_HW_TILE_WRITE(at, tile);
                    if ((at & 31u) != 31u && (tile != 0xf0u || second != 0u))
                        EB_HW_TILE_WRITE(at + 1u, (uint8_t)(tile - 0x10u));
                    if (start_y != end_y) {
                        second ^= 1u;
                        if (second == 0u) {
                            if (start_y < end_y) {
                                ++y;
                                if ((y & 7u) == 0u) ++at;
                            } else {
                                if ((y & 7u) == 0u) --at;
                                --y;
                            }
                        }
                    }
                }
                at += 32u;
            } while (--columns != 0u);
        }
    }
}

/* $0038, $004E. The group of ten sprites begins at $6908. The two
 * extra records at $6900 stay stationary during the five bounces. */
static void dk_move_group(uint8_t field, uint8_t delta)
{
    uint8_t i;
    for (i = (uint8_t)(8u + field); i < 48u; i += 4u) {
        dk_pose[i] += delta;
        DK_COMMIT_POSE(i >> 2);
    }
}

static void dk_set_pose(const uint8_t *pose)
{
    uint8_t i;
    for (i = 0u; i < 40u; ++i) dk_pose[8u + i] = pose[i];
    DK_COMMIT_GROUP();
}

static void dk_stand(void)
{
    uint8_t i;
    dk_set_pose(dk_standing_pose);
    for (i = 0u; i < 8u; ++i) dk_pose[i] = dk_standing_pose[40u + i];
    DK_COMMIT_POSE(0u);
    DK_COMMIT_POSE(1u);
}

/* $304A. Replace two ladder columns one row at a time, using the
 * adjacent columns as background. */
static void dk_shorten_ladder(void)
{
    uint8_t row = dk_game.ladder_row;
    uint8_t tile = EB_HW_TILE_READ(0x200u + row);
    EB_HW_TILE_WRITE(0x1e0u + row, tile);
    tile = EB_HW_TILE_READ(0x1c0u + row);
    EB_HW_TILE_WRITE(0x1a0u + row, tile);
    --dk_game.ladder_row;
}

/* $306F. Every eighth update consumes an extra random byte. Omitting
 * that draw changes the sequence seen by subsequent stage logic. */
static void dk_climb(void)
{
    ++dk_game.climb_tick;
    if ((dk_game.climb_tick & 7u) == 0u) {
        dk_move_group(3u, 0xfcu);
        dk_pose[9] ^= 0x81u;
        DK_COMMIT_POSE(2u);
        dk_pose[13] ^= 0x81u;
        DK_COMMIT_POSE(3u);
        dk_pose[29] ^= 0x81u;
        DK_COMMIT_POSE(7u);
        dk_pose[33] ^= 0x81u;
        DK_COMMIT_POSE(8u);
        dk_pose[45] ^= (uint8_t)(dk_random() & 0x80u);
        DK_COMMIT_POSE(11u);
        if ((dk_game.climb_tick & 15u) == 0u) dk_shorten_ladder();
    }
}

/* $0A76..0BD9. Each call advances one vertical blank. The two motion
 * cursors are byte offsets into the original displacement tables. */
static void dk_intro(void)
{
    uint8_t dy;
    switch (dk_game.intro) {
    case 0:
        dk_game.palette = 2u;
        dk_draw_segments(dk_opening);
        EB_HW_TILE_WRITE(0x2a3, 0x10u);
        EB_HW_TILE_WRITE(0x263, 0x10u);
        EB_HW_TILE_WRITE(0x1aa, 0xd4u);
        dk_game.climb_tick = 0u;
        dk_game.leap = 0u;
        dk_game.bounce = 0u;
        dk_game.wait_high = 64u;
        break;
    case 1:
        if (--dk_game.wait_high != 0u) return;
        dk_set_pose(dk_climbing_pose);
        dk_move_group(0u, 0x30u);
        dk_move_group(3u, 0x99u);
        dk_game.ladder_row = 31u;
        dk_pose[12] = 0u;
        DK_COMMIT_POSE(3u);
        dk_game.tune = 1u;
        dk_game.tune_ticks = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
        break;
    case 2:
        dk_climb();
        if (dk_pose[11] >= 0x5du) return;
        dk_game.wait_high = 32u;
        break;
    case 3:
    case 5:
        if (--dk_game.wait_high != 0u) return;
        break;
    case 4:
        if ((dk_game.frame & 1u) != 0u) return;
        dy = dk_leap_steps[dk_game.leap];
        if (dy != 0x7fu) {
            ++dk_game.leap;
            dk_move_group(3u, dy);
            return;
        }
        dk_stand();
        dk_move_group(0u, 0x50u);
        dk_move_group(3u, 0xfcu);
        do { dk_shorten_ladder(); } while (dk_game.ladder_row != 10u);
        dk_game.impact = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_IMPACT, dk_game.impact);
        dk_draw_segments(dk_landing);
        EB_HW_TILE_WRITE(0x0aa, 0x10u);
        EB_HW_TILE_WRITE(0x08a, 0x10u);
        dk_game.jumps = 5u;
        dk_game.wait_high = 32u;
        break;
    case 6:
        if ((dk_game.frame & 1u) != 0u) return;
        dy = dk_bounce_steps[dk_game.bounce];
        if (dy != 0x7fu) {
            ++dk_game.bounce;
            dk_move_group(3u, dy);
            dk_move_group(0u, 0xffu);
            return;
        }
        dk_game.bounce = 0u;
        dk_game.impact = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_IMPACT, dk_game.impact);
        --dk_game.jumps;
        dk_draw_segments(dk_tilts + (dk_game.jumps << 4));
        if (dk_game.jumps != 0u) return;
        dk_game.wait_high = 176u;
        break;
    case 7:
        if (dk_game.wait_high == 144u) {
            dk_game.tune = 15u;
            dk_game.tune_ticks = 3u;
            EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
            ++dk_pose[25];
            DK_COMMIT_POSE(6u);
        } else if (dk_game.wait_high == 24u) {
            --dk_pose[25];
            DK_COMMIT_POSE(6u);
        }
        if (--dk_game.wait_high != 0u) return;
        dk_game.intro = 0u;
        dk_game.wait_high = 1u;
        ++dk_game.phase;
        return;
    }
    ++dk_game.intro;
}

/* $0BDA..0C90. Each new stage adds one 4-row figure. A repeated
 * stage reuses the previous height. The cap precedes the increment. */
static void dk_height(void)
{
    uint8_t row, code, digits;
    uint16_t top = 0x1bcu, label = 0x2dcu;
    uint8_t stage = (uint8_t)(0x65u + dk_game.active.stage_index);
    dk_game.coin_sound = 0u;
    dk_game.impact = 0u;
    dk_game.tune = 0u;
    dk_game.tune_ticks = 0u;
    if (--dk_game.wait_high != 0u) return;
    dk_clear_field();
    dk_enqueue(DK_SHOW_LIVES, 0u);
    dk_game.palette = 1u;
    dk_game.tune = 2u;
    dk_game.tune_ticks = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
    if (dk_game.active.height >= 6u) dk_game.active.height = 5u;
    if (dk_game.active.last_stage != stage) ++dk_game.active.height;
    dk_game.active.last_stage = stage;
    for (row = 0u; row < dk_game.active.height; ++row) {
        uint16_t at = top;
        for (code = 0x50u; code != 0x68u; code += 4u) {
            EB_HW_TILE_WRITE(at, code);
            EB_HW_TILE_WRITE(at - 1u, (uint8_t)(code + 1u));
            EB_HW_TILE_WRITE(at - 2u, (uint8_t)(code + 2u));
            EB_HW_TILE_WRITE(at - 3u, (uint8_t)(code + 3u));
            at += 32u;
        }
        digits = (uint8_t)(row * 4u);
        EB_HW_TILE_WRITE(label + 96u, dk_heights[digits]);
        EB_HW_TILE_WRITE(label + 64u, dk_heights[digits + 1u]);
        EB_HW_TILE_WRITE(label + 32u, dk_heights[digits + 2u]);
        EB_HW_TILE_WRITE(label - 32u, 0x8bu);
        top -= 4u;
        label -= 4u;
    }
    dk_enqueue(DK_TEXT, 7u);
    dk_game.wait_high = 160u;
    dk_game.phase = 10u;
}

/* First board. Keep the geometry in one place for rendering and climbing. */
static const uint8_t dk_girders[121] = { /* $3AE4 */
    0x02u, 0x97u, 0x38u, 0x68u, 0x38u,
    0x02u, 0x9fu, 0x54u, 0x10u, 0x54u,
    0x02u, 0xdfu, 0x58u, 0xa0u, 0x55u,
    0x02u, 0xefu, 0x6du, 0x20u, 0x79u,
    0x02u, 0xdfu, 0x9au, 0x10u, 0x8eu,
    0x02u, 0xefu, 0xafu, 0x20u, 0xbbu,
    0x02u, 0xdfu, 0xdcu, 0x10u, 0xd0u,
    0x02u, 0xffu, 0xf0u, 0x80u, 0xf7u,
    0x02u, 0x7fu, 0xf8u, 0x00u, 0xf8u,
    0x00u, 0xcbu, 0x57u, 0xcbu, 0x6fu,
    0x00u, 0xcbu, 0x99u, 0xcbu, 0xb1u,
    0x00u, 0xcbu, 0xdbu, 0xcbu, 0xf3u,
    0x00u, 0x63u, 0x18u, 0x63u, 0x54u,
    0x01u, 0x63u, 0xd5u, 0x63u, 0xf8u,
    0x00u, 0x33u, 0x78u, 0x33u, 0x90u,
    0x00u, 0x33u, 0xbau, 0x33u, 0xd2u,
    0x00u, 0x53u, 0x18u, 0x53u, 0x54u,
    0x01u, 0x53u, 0x92u, 0x53u, 0xb8u,
    0x00u, 0x5bu, 0x76u, 0x5bu, 0x92u,
    0x00u, 0x73u, 0xb6u, 0x73u, 0xd6u,
    0x00u, 0x83u, 0x95u, 0x83u, 0xb5u,
    0x00u, 0x93u, 0x38u, 0x93u, 0x54u,
    0x01u, 0xbbu, 0x70u, 0xbbu, 0x98u,
    0x01u, 0x6bu, 0x54u, 0x6bu, 0x75u,
    0xaau,
};

static const uint8_t dk_stage_defaults[64] = { /* $3D9C */
    0x00u, 0x00u, 0x23u, 0x68u, 0x01u, 0x11u, 0x00u, 0x00u,
    0x00u, 0x10u, 0xdbu, 0x68u, 0x01u, 0x40u, 0x00u, 0x00u,
    0x08u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x80u, 0x01u, 0xc0u, 0xffu, 0x01u, 0xffu, 0xffu, 0x34u,
    0xc3u, 0x39u, 0x00u, 0x67u, 0x80u, 0x69u, 0x1au, 0x01u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x04u, 0x00u, 0x10u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
};

static const uint8_t dk_pile[16] = { /* $3DDC */
    0x1eu, 0x18u, 0x0bu, 0x4bu, 0x14u, 0x18u, 0x0bu, 0x4bu,
    0x1eu, 0x18u, 0x0bu, 0x3bu, 0x14u, 0x18u, 0x0bu, 0x3bu,
};

/* $2441. The original's six-byte checksum selects entry 16 for
 * broken ladders on this set. Complete ladders start at entry zero. */
static void dk_ladders(void)
{
    uint8_t i, whole = 0u, broken = 16u;
    for (i = 0u; dk_girders[i] != 0xaau; i += 5u) {
        uint8_t slot;
        if (dk_girders[i] > 1u) continue;
        slot = dk_girders[i] == 0u ? whole++ : broken++;
        dk_stage.ladder_x[slot] = dk_girders[i + 1u];
        dk_stage.top[slot] = dk_girders[i + 2u];
        dk_stage.bottom[slot] = dk_girders[i + 4u];
    }
}

/* $0F56..0FD6. Byte wrap before the cap matters on level 22. */
static void dk_stage_init(void)
{
    uint8_t i, speed;
    uint8_t time = (uint8_t)(dk_game.active.level * 10u + 40u);
    dk_clear_stage();
    for (i = 0u; i < 64u; ++i) dk_stage.params[i] = dk_stage_defaults[i];
    dk_game.climb_tick = dk_stage.params[0x2f];
    dk_game.intro = dk_game.jumps = dk_game.ladder_row = 0u;
    dk_game.leap = dk_game.bounce = 0u;
    dk_game.timeout = 0u;
    if (time > 80u) time = 80u;
    for (i = 0x30u; i < 0x33u; ++i) dk_stage.params[i] = time;
    speed = (uint8_t)(220u - time * 2u);
    if (speed < 40u) speed = 40u;
    dk_stage.params[0x33] = dk_stage.params[0x34] = speed;
    dk_stage.player.width = 4u;
    dk_stage.player.height = 8u;
    for (i = 0u; i < 3u; ++i) {
        EB_HW_SPRITE_WRITE(64u + i, (uint8_t)(0x4fu + i * 16u), 0x18u, 0x3au, 0x0fu);
    }
}

/* $0FD7..101A and $11A6..123B. Set up the stationary barrel pile,
 * five fireball slots, oil, hammers and ten rolling barrel slots. */
static void dk_girder_objects(void)
{
    uint8_t i;
    for (i = 0u; i < 16u; i += 4u) {
        EB_HW_SPRITE_WRITE(42u + (i >> 2), dk_pile[i], dk_pile[i + 3u],
                           dk_pile[i + 1u], dk_pile[i + 2u]);
    }
    for (i = 0u; i < 5u; ++i) {
        dk_stage.fireball[i][0] = 0x3du;
        dk_stage.fireball[i][1] = 1u;
        dk_stage.fireball[i][2] = 3u;
        dk_stage.fireball[i][3] = 2u;
    }
    dk_stage.oil.active = 1u;
    dk_stage.oil.x = 0x27u;
    dk_stage.oil.tile = 0x70u;
    dk_stage.oil.color = 1u;
    dk_stage.oil.y = 0xe0u;
    EB_HW_SPRITE_WRITE(74u, dk_stage.oil.x, dk_stage.oil.y,
                       dk_stage.oil.tile, dk_stage.oil.color);
    EB_HW_SPRITE_WRITE(63u, 0x27u, 0xf0u, 0x49u, 0x0cu);
    for (i = 0u; i < 2u; ++i) {
        dk_stage.hammer[i].active = 1u;
        dk_stage.hammer[i].x = i == 0u ? 0x24u : 0xbbu;
        dk_stage.hammer[i].tile = 0x1eu;
        dk_stage.hammer[i].color = 0x07u;
        dk_stage.hammer[i].y = i == 0u ? 0x64u : 0xc0u;
        EB_HW_SPRITE_WRITE(70u + i, dk_stage.hammer[i].x, dk_stage.hammer[i].y,
                           dk_stage.hammer[i].tile, dk_stage.hammer[i].color);
        dk_stage.hammer[i].width = 3u;
        dk_stage.hammer[i].height = 9u;
    }
    for (i = 0u; i < 10u; ++i) {
        dk_stage.barrel[i][2] = 2u;
        dk_stage.barrel[i][3] = 2u;
    }
}

/* $0C91, $0D5F. Queue the bonus panel before setting up the board.
 * The foreground task runs later and sees the new level timer. */
static void dk_first_board(void)
{
    if (--dk_game.wait_high != 0u) return;
    dk_clear_field();
    dk_game.bonus = 0u;
    dk_enqueue(DK_BONUS, 1u);
    dk_game.palette = 2u;
    dk_game.music = 8u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_MUSIC, dk_game.music);
    dk_draw_segments(dk_girders);
    dk_stage_init();
    dk_girder_objects();
    dk_ladders();
    dk_game.wait_high = 64u;
    dk_game.phase = 11u;
    dk_stand();
    dk_move_group(3u, 0xfcu);
}

/* $123C. The life counter excludes the player now on the board. */
static void dk_spawn(void)
{
    if (--dk_game.wait_high != 0u) return;
    dk_stage.player.active = 1u;
    dk_stage.player.x = 0x3fu;
    dk_stage.player.tile = 0x80u;
    dk_stage.player.color = 2u;
    dk_stage.player.y = 0xf0u;
    EB_HW_SPRITE_WRITE(19u, dk_stage.player.x, dk_stage.player.y,
                       dk_stage.player.tile, dk_stage.player.color);
    dk_stage.player.facing = 1u;
    dk_game.phase = 12u;
    dk_enqueue(DK_SHOW_LIVES, 1u);
}

/* $0986..0A75. Restore the current player before the opening. */
static void dk_prepare_turn(void)
{
    switch (dk_game.phase) {
    case 0:
        dk_clear_screen();
        dk_game.coin_sound = 0u;
        dk_game.phase = dk_game.turn == 0u ? 1u : 3u;
        break;
    case 1:
    case 3:
        dk_game.active = dk_game.saved[dk_game.turn];
        dk_game.screen = 1u; /* First entry in the stage sequence. */
        dk_game.wait_high = 120u;
        if (dk_game.turn != 0u) dk_game.phase = 4u;
        else if (dk_game.two_player != 0u) dk_game.phase = 2u;
        else {
            dk_game.wait_high = 1u;
            dk_game.phase = 5u;
        }
        break;
    case 2:
    case 4:
        EB_HW_TILE_WRITE(0x0e0, 2u);
        EB_HW_TILE_WRITE(0x0c0, 0x25u);
        EB_HW_TILE_WRITE(0x0a0, 0x20u);
        dk_enqueue(DK_TEXT, dk_game.phase == 2u ? 2u : 3u);
        dk_enqueue(DK_SHOW_SCORE, 1u);
        dk_game.phase = 5u;
        break;
    case 5:
        dk_enqueue(DK_TEXT, 4u);
        dk_enqueue(DK_SHOW_SCORE, 2u);
        dk_enqueue(DK_SHOW_SCORE, 0u);
        dk_enqueue(DK_SHOW_LIVES, 0u);
        EB_HW_TILE_WRITE(0x340, 1u);
        EB_HW_TILE_WRITE(0x320, 0x25u);
        EB_HW_TILE_WRITE(0x300, 0x20u);
        dk_game.phase = 6u;
        break;
    case 6:
        --dk_game.wait_high;
        if (dk_game.wait_high == 0u) {
            dk_clear_field();
            dk_game.wait_high = 1u;
            dk_game.phase = dk_game.active.new_game != 0u ? 7u : 8u;
        }
        break;
    case 7: dk_intro(); break;
    case 8: dk_height(); break;
    case 10: dk_first_board(); break;
    case 11: dk_spawn(); break;
    }
}

/* $0066..00DF. One vertical blank. The four arguments are the active-high
 * cabinet ports. Timer updates never retrigger sounds. Sound synthesis,
 * DMA and the service ROM are outside this slice. */
void dk_frame(uint8_t in0, uint8_t in1, uint8_t in2, uint8_t dip)
{
    if (dk_game.no_credits == 0u) {
        dk_input(in0, in1);
        if ((dk_game.raw_input & DK_RESET) != 0u) {
            dk_reset();
            return;
        }
    }
    --dk_game.frame;
    dk_random();
    dk_coin(in2);
    if (dk_game.no_credits == 0u) {
        if (dk_game.coin_sound != 0u) --dk_game.coin_sound;
        if (dk_game.impact != 0u) --dk_game.impact;
        if (dk_game.tune_ticks != 0u) --dk_game.tune_ticks;
    }
    switch (dk_game.mode) {
    case DK_STARTUP: dk_startup(dip); break;
    case DK_ATTRACT: dk_attract(); break;
    case DK_WAIT_START: dk_wait_start(in2); break;
    case DK_PLAYING: dk_prepare_turn(); break;
    }
}

#if defined(EB_HW_ACTIONS) != defined(EB_HW_SYSTEM)
#error "Provide both EB_HW_ACTIONS and EB_HW_SYSTEM"
#endif
#ifdef EB_HW_ACTIONS
static uint8_t dk_controls(uint8_t actions)
{
    uint8_t controls = 0u;
    if ((actions & EB_ACTION_RIGHT) != 0u) controls |= DK_RIGHT;
    if ((actions & EB_ACTION_LEFT) != 0u) controls |= DK_LEFT;
    if ((actions & EB_ACTION_UP) != 0u) controls |= DK_UP;
    if ((actions & EB_ACTION_DOWN) != 0u) controls |= DK_DOWN;
    if ((actions & EB_ACTION_PRIMARY) != 0u) controls |= DK_JUMP;
    return controls;
}

/* Sample each device once, in cabinet port order. Both coin inputs feed
 * the same switch. The separate service program is outside this core. */
void dk_hw_frame(uint8_t dip)
{
    uint8_t in0 = dk_controls(EB_HW_ACTIONS(0u));
    uint8_t in1 = dk_controls(EB_HW_ACTIONS(1u));
    uint8_t system = EB_HW_SYSTEM();
    uint8_t in2 = 0u;
    if ((system & EB_SYSTEM_START1) != 0u) in2 |= DK_START_ONE;
    if ((system & EB_SYSTEM_START2) != 0u) in2 |= DK_START_TWO;
    if ((system & (EB_SYSTEM_COIN1 | EB_SYSTEM_COIN2)) != 0u) in2 |= DK_COIN;
    dk_frame(in0, in1, in2, dip);
}
#endif

/* $05E9. The first turn needs the two player captions, the high-score
 * heading and the height caption. Values are tile IDs, not ASCII. */
static void dk_message(uint8_t id)
{
    static const uint8_t player[10] = {
        0x20u,0x1cu,0x11u,0x29u,0x15u,0x22u,0x10u,0x30u,0x32u,0x31u
    };
    static const uint8_t heading[10] = {
        0x18u,0x19u,0x17u,0x18u,0x10u,0x23u,0x13u,0x1fu,0x22u,0x15u
    };
    static const uint8_t height[22] = {
        0x18u,0x1fu,0x27u,0x10u,0x18u,0x19u,0x17u,0x18u,0x10u,0x13u,0x11u,
        0x1eu,0x10u,0x29u,0x1fu,0x25u,0x10u,0x17u,0x15u,0x24u,0x10u,0xfbu
    };
    uint8_t i;
    uint16_t at;
    if (id == 2u || id == 3u) {
        at = 0x294u;
        for (i = 0u; i < 10u; ++i) {
            EB_HW_TILE_WRITE(at, player[i]);
            at -= 32u;
        }
        if (id == 3u) EB_HW_TILE_WRITE(0x194u, 0x33u);
    } else if (id == 4u) {
        at = 0x280u;
        for (i = 0u; i < 10u; ++i) {
            EB_HW_TILE_WRITE(at, heading[i]);
            at -= 32u;
        }
    } else if (id == 7u) {
        at = 0x35eu;
        for (i = 0u; i < 22u; ++i) {
            EB_HW_TILE_WRITE(at, height[i]);
            at -= 32u;
        }
    }
}

/* $056B..059A. Work from the least significant digit so the shift
 * always extracts the low nibble. */
static void dk_draw_score(uint8_t id)
{
    uint8_t count = 6u;
    uint16_t at = id == 0u ? 0x2e1u : (id == 1u ? 0x081u : 0x1a1u);
    uint32_t value = id == 2u ? dk_game.high_score : dk_game.score[id];
    do {
        EB_HW_TILE_WRITE(at, (uint8_t)(value & 15u));
        at += 32u;
        value >>= 4;
    } while (--count != 0u);
}

/* $06B8. An in-play caller can subtract the current life from the
 * displayed count. Level numbers saturate at decimal 99. */
static void dk_draw_lives(uint8_t used)
{
    uint16_t at = 0x383u;
    uint8_t i, count, tens = 0u, level;
    if (dk_game.no_credits != 0u) return;
    count = used < dk_game.active.lives ? (uint8_t)(dk_game.active.lives - used) : 0u;
    if (count > 7u) count = 7u;
    for (i = 0u; i < 6u || i < count; ++i) {
        EB_HW_TILE_WRITE(at, i < count ? 0xffu : 0x10u);
        at -= 32u;
    }
    EB_HW_TILE_WRITE(0x103, 0x1cu);
    EB_HW_TILE_WRITE(0x0e3, 0x34u);
    if (dk_game.active.level > 99u) dk_game.active.level = 99u;
    level = dk_game.active.level;
    while (level >= 10u) {
        ++tens;
        level -= 10u;
    }
    EB_HW_TILE_WRITE(0x0c3, tens);
    EB_HW_TILE_WRITE(0x0a3, level);
}

/* $051C..055E. The twenty entries at $3529 encode hundreds for 0..9
 * and thousands for 10..19. Compare the packed digits most significant
 * first, including after a six-digit rollover. */
void dk_add_score(uint8_t code)
{
    uint32_t amount;
    uint32_t score;
    if (dk_game.no_credits != 0u || code >= 20u) return;
    if (code < 10u) amount = (uint32_t)code << 8;
    else amount = (uint32_t)(code - 10u) << 12;
    score = eb_bcd_add24(dk_game.score[dk_game.score_player], amount);
    dk_game.score[dk_game.score_player] = score;
    dk_draw_score(dk_game.score_player);
    if (score > dk_game.high_score) {
        dk_game.high_score = score;
        dk_draw_score(2u);
    }
}

/* $062A. Count tens by byte subtraction, including wrap at the
 * level-22 time limit. Once the panel is present, each nonzero task
 * decrements its packed hundreds digit pair. */
static void dk_show_bonus(void)
{
    static const uint8_t panel[18] = {
        0x8du, 0x7du, 0x8cu, 0x6fu, 0u, 0x7cu, 0x6eu, 0u, 0x7cu,
        0x6du, 0u, 0x7cu, 0x6cu, 0u, 0x7cu, 0x8fu, 0x7fu, 0x8eu
    };
    uint8_t hi, lo;
    if (dk_game.bonus != 0u) {
        /* $06A8 sets timeout before DAA. Level 22 starts with $A1,
         * so adding packed 99 would give the wrong first decrement. */
        uint8_t raw = (uint8_t)(dk_game.bonus - 1u);
        if (raw == 0u) dk_game.timeout = 1u;
        if (raw > 0x99u) raw -= 0x60u;
        if ((raw & 15u) > 9u) raw -= 6u;
        dk_game.bonus = raw;
    } else {
        uint8_t time = dk_stage.params[0x30], tens = 0u, i = 0u;
        uint16_t at;
        if (dk_game.timeout != 0u) return;
        do {
            ++tens;
            time -= 10u;
        } while (time != 0u);
        dk_game.bonus = (uint8_t)((tens << 4) | (tens >> 4));
        for (at = 0x65u; at <= 0x105u; at += 32u) {
            EB_HW_TILE_WRITE(at, panel[i]);
            ++i;
            EB_HW_TILE_WRITE(at + 1u, panel[i]);
            ++i;
            EB_HW_TILE_WRITE(at + 2u, panel[i]);
            ++i;
        }
    }
    hi = (uint8_t)(dk_game.bonus >> 4);
    lo = (uint8_t)(dk_game.bonus & 15u);
    if (hi == 0u) {
        dk_game.music = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_MUSIC, dk_game.music);
        EB_HW_TILE_WRITE(0xa6, 0x70u);
        EB_HW_TILE_WRITE(0x86, 0x70u);
        lo += 0x70u;
        hi = 0x10u;
    }
    EB_HW_TILE_WRITE(0xe6, hi);
    EB_HW_TILE_WRITE(0xc6, lo);
}

/* $02BD..0306. Process one queued command. Display commands for
 * the attract and credit screens are still consumed without drawing. */
uint8_t dk_run_task(void)
{
    uint8_t slot = dk_game.read_slot;
    uint8_t kind = dk_game.tasks[slot].kind;
    uint8_t parameter;
    if ((kind & 0x80u) != 0u) return 0u;
    parameter = dk_game.tasks[slot].parameter;
    dk_game.tasks[slot].kind = 0xffu;
    dk_game.tasks[slot].parameter = 0xffu;
    dk_game.read_slot = (uint8_t)((slot + 1u) & 31u);
    switch (kind & 15u) {
    case DK_SCORE: dk_add_score(parameter); break;
    case DK_CLEAR_SCORE:
        if (parameter < 2u) dk_game.score[parameter] = 0u;
        else if (parameter == 2u) dk_game.high_score = 0u;
        if (parameter <= 2u) dk_draw_score(parameter);
        break;
    case DK_TEXT: dk_message(parameter); break;
    case DK_SHOW_SCORE:
        if (parameter <= 2u) dk_draw_score(parameter);
        break;
    case DK_SHOW_LIVES: dk_draw_lives(parameter); break;
    case DK_BONUS:
        if (parameter == 0u) {
            /* $0691. Two additions also mean two high-score comparisons. */
            dk_add_score((uint8_t)(dk_game.bonus & 15u));
            dk_add_score((uint8_t)((dk_game.bonus >> 4) + 10u));
        } else {
            dk_show_bonus();
        }
        break;
    }
    return 1u;
}

/* $02CA..02D0, $0350. Call for each foreground idle pass. The original
 * tests exactly the two thousands digits, ignoring the hundred-thousands. */
void dk_idle(void)
{
    uint8_t thousands = (uint8_t)(dk_game.score[dk_game.score_player] >> 12);
    if (dk_game.active.extra_life == 0u && thousands >= dk_game.bonus_thousands) {
        dk_game.active.extra_life = 1u;
        ++dk_game.active.lives;
        dk_draw_lives(0u);
    }
    ++dk_game.idle_counter;
}
