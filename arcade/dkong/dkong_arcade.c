/*
 * Donkey Kong, US set 1 (Nintendo, 1981). Native C translation of the
 * cabinet, scores, opening, girders, conveyors, elevators and rivets.
 * Addresses refer to the main CPU program.
 * See README.md for the execution boundaries and original-byte tests.
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw.h>
#include <cc8b_hw_audio.h>

/* Optional practice switch. Keep the demo and normal builds unprotected. */
#ifndef DK_INVINCIBLE
#define DK_INVINCIBLE 0u
#endif

/* Send each trigger when the game issues it. Coin and impact carry the
 * initial countdown. Tune and music carry the selected number. */
enum {
    DK_AUDIO_COIN = 0, DK_AUDIO_IMPACT = 1,
    DK_AUDIO_TUNE = 2, DK_AUDIO_MUSIC = 3,
    DK_AUDIO_STEP = 4, DK_AUDIO_JUMP = 5, DK_AUDIO_FALL = 6,
    DK_AUDIO_REWARD = 7, DK_AUDIO_DEATH = 8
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
    uint8_t footstep, jump_sound, fall_sound;      /* $6080..81, $6084 */
    uint8_t impact, coin_sound;                    /* $6082..83 */
    uint8_t reward_sound;                          /* $6085, jumps and hammers */
    uint8_t death_sound;                           /* $6088 */
    uint8_t music;                                 /* $6089 */
    uint8_t tune, tune_ticks;                      /* $608A..8B */
    uint8_t palette;                               /* $7D86..87, packed */
    uint32_t score[2], high_score;                 /* $60B2..BA, packed BCD */
    uint8_t write_slot, read_slot;                 /* $60B0..B1, normalized */
    dk_task_t tasks[32];                           /* $60C0..FF */
    uint8_t screen;                                /* $6227 */
    dk_player_t active;                            /* $6228..2F */
    uint8_t climb_tick, intro;                     /* $62AF climb/throw delay, $6385 */
    uint8_t jumps, ladder_row;                     /* $638D..8E */
    uint8_t leap, bounce;                          /* $63C2..C5, normalized */
    uint8_t bonus;                                 /* $638C, BCD hundreds */
    uint8_t timeout;                               /* $63B8 */
} dk_game_t;

/* The player, hammers and oil drum share this 16-byte layout.
 * Position, shape and collision extents have the same offsets in each. */
typedef struct {
    uint8_t active, held, walk_phase, x, sub_x, y, sub_y;
    uint8_t tile, color, width, height;
    uint8_t previous_x, previous_y, reserved, launch_y, step_wait;
} dk_object_t;

/* Player motion at $6210..25. The two fixed-point velocities are words
 * in native byte order. Only the reference test needs the Z80 byte order. */
typedef struct {
    uint16_t vx, vy;
    uint8_t age, climbing, airborne, carrying, picked_up;
    uint8_t at_break, broken, top, bottom, reserved;
    uint8_t landing, descending, fatal, unsupported;
    uint8_t half_step, unused, hand, scored;
} dk_motion_t;

enum {
    DK_WILD = 1, DK_FIRST_ROLL = 2, DK_BLUE = 0x80,
    DK_ON_LADDER = 1, DK_ROLL_RIGHT = 2, DK_ROLL_LEFT = 4, DK_OVER_EDGE = 8
};

typedef struct {
    uint16_t vx, vy;
    uint8_t active, wild, motion, x, sub_x, y, sub_y;
    uint8_t tile, color, width, height, bounces, spin_wait, age;
    uint8_t blue, ladder_end, last_floor;
} dk_barrel_t;

/* $6400..649F, five fireballs. Base coordinates drive the AI.
 * X and Y are the displayed position including the vertical bob. */
typedef struct {
    uint8_t active, x, y, tile, color, width, height;
    uint8_t direction, base_x, base_y, bob, climb_wait, sprite_wait, turn_wait;
    uint8_t launch, pursuit, path_index, pause, reached_top, ladder_end;
} dk_fireball_t;

/* The lift and spring slots have fixed shapes. Keep only the fields
 * that change in play, with an index into the spring path at $39AA. */
typedef struct {
    uint8_t active, x, y, direction;
} dk_elevator_t;

typedef struct {
    uint8_t active, x, y, tile, mode, path_index;
} dk_spring_t;

/* $6290..99. The last eight bytes mark individual rivets as present. */
enum { DK_RIVET_COUNT = 16, DK_RIVET_CONTACT = 17, DK_RIVET_FIRST = 18 };

typedef struct {
    dk_object_t player;
    dk_motion_t motion;
    dk_object_t hammer[2], oil;
    uint8_t fixtures[40];  /* $6280..A7, includes rivets */
    /* $62A8..B4. Keep indices in place of ROM and RAM pointers. */
    uint8_t path_index, throw_slot, time_limit, remaining, blue_at, speed;
    uint8_t bonus_ticks; /* $62B4, non-barrel board countdown */
    uint8_t held_x, held_y;  /* Last displayed throw coordinates. */
    uint8_t throw_type, throw_pose, help_tick, requested, throwing;
    uint8_t oil_lit, ignite, timeout_phase, timeout_ticks;
    uint8_t popup_phase, popup_ticks, popup_kind; /* $6340..42 */
    uint8_t smash_x, smash_y, smash_tile;         /* Sprite 75 */
    uint8_t smashing, smash_slot, smash_phase, smash_ticks, smash_steps;
    uint8_t smash_target;                        /* $6351..52 selects the object list */
    uint8_t clear_phase;                         /* $6388 */
    uint8_t death_phase, spins;                   /* $639D..9E */
    uint8_t death_tile, death_color;              /* Sprite 19 during death */
    uint8_t title_ticks, title_cycle;             /* $638A..8B */
    uint8_t saved_music;                          /* $6389 */
    uint16_t hammer_age;                          /* $6394..95 */
    uint8_t ladder_x[21], top[21], bottom[21];  /* $6300, $6315, $632A */
    uint8_t difficulty, difficulty_period, last_frame, difficulty_divider;
    uint8_t oil_delay, oil_ticks, fire_request, fire_count;
    dk_fireball_t fireball[5];
    dk_object_t kong[2];     /* $64A0, $64C0, left and right contact boxes */
    uint8_t collected_prize;
    uint8_t prize_x[3];      /* Sprite slots 67..69, zero once collected */
    uint8_t demo_step, demo_ticks;               /* $63CC..CD */
    uint8_t riding_lift, spring_request;
    dk_spring_t spring[10];      /* $6500, stride $10 */
    dk_elevator_t elevator[6];   /* $6600, stride $10 */
    dk_object_t pie[6];          /* $65A0, stride $10 */
    uint8_t pie_request, pie_delay;  /* $639A..9B */
    uint8_t belt_top, belt_left, belt_right, belt_bottom; /* $63A3..A6 */
    uint8_t pulley[3];
    dk_barrel_t barrel[10];                    /* $6700, stride $20 */
} dk_stage_t;

static dk_stage_t dk_stage;
static dk_game_t dk_game;

/* $6100..61A9. Positions, rank labels, padding and display digits are
 * derived when drawn. Only these eight bytes travel with a score. */
typedef struct {
    uint32_t score;             /* six packed decimal digits */
    uint8_t name[3];            /* tile codes */
    uint8_t pending;            /* 1 or 3 until the player signs, then 0 */
} dk_rank_t;

typedef struct {
    uint8_t repeat, hidden, blink, seconds, ticks;
    uint8_t cursor, length, row;
} dk_entry_t;

static dk_rank_t dk_ranks[5];
static dk_entry_t dk_entry;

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
 * The first twelve records hold Kong's group and the captive.
 * A direct adapter also tracks flame visibility and the player image. */
#if defined(EB_HW_SPRITE_WRITE) != defined(EB_HW_SPRITES_CLEAR)
#error "Provide both EB_HW_SPRITE_WRITE and EB_HW_SPRITES_CLEAR"
#endif
#ifndef EB_HW_SPRITE_WRITE
static uint8_t dk_sprites[384]; /* $6900..6A7F, 96 four-byte sprites */
#define dk_pose dk_sprites
#define DK_COMMIT_POSE(slot)
#define DK_COMMIT_GROUP()
#define DK_MARK_OIL_VISIBLE()
#define DK_MARK_PLAYER_IMAGE(image)
#define DK_BELT_PLAYER_X() (dk_sprites[19u * 4u] = dk_stage.player.x)
#define DK_FINISH_PLAYER(image) (dk_sprites[19u * 4u + 1u] = (image))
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

/* The board hides a sprite by clearing X alone. A direct adapter
 * can discard the other attributes of an invisible sprite. */
static void dk_hide_sprite(uint8_t slot)
{
    dk_sprites[(uint16_t)slot * 4u] = 0u;
}

static void dk_clear_sprite_buffer(void)
{
#ifdef DK_ZERO_BYTES
    DK_ZERO_BYTES(dk_sprites, sizeof(dk_sprites));
#else
    uint16_t i;
    for (i = 0u; i < 384u; ++i) dk_sprites[i] = 0u;
#endif
}

/* $03F2 writes just the image byte at $6A29. A coin can clear the
 * display while the demo's oil timer is still running. Keep X hidden. */
static void dk_flame_image(uint8_t image)
{
    dk_sprites[74u * 4u + 1u] = image;
}

#else
static uint8_t dk_pose[48];
static uint8_t dk_oil_visible;
static uint8_t dk_visible_player;
#define DK_MARK_OIL_VISIBLE() (dk_oil_visible = 1u)
#define DK_MARK_PLAYER_IMAGE(image) (dk_visible_player = (image))
#define DK_BELT_PLAYER_X() EB_HW_SPRITE_WRITE(19u, dk_stage.player.x, dk_stage.player.y, \
                                             dk_visible_player, dk_stage.player.color)
#define DK_FINISH_PLAYER(image) dk_show_player(image)

static void dk_flame_image(uint8_t image)
{
    /* The direct sprite API writes a whole record. A hidden slot
     * needs no update until the next board places the drum again. */
    if (dk_oil_visible)
        EB_HW_SPRITE_WRITE(74u, dk_stage.oil.x, dk_stage.oil.y, image, dk_stage.oil.color);
}

static void dk_hide_sprite(uint8_t slot)
{
    EB_HW_SPRITE_WRITE(slot, 0u, 0u, 0u, 0u);
}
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
    dk_oil_visible = 0u;
    EB_HW_SPRITES_CLEAR();
}
#endif

static void dk_clear_stage(void)
{
#ifdef DK_ZERO_BYTES
    DK_ZERO_BYTES(&dk_stage, sizeof(dk_stage));
#else
    uint8_t *p = (uint8_t *)&dk_stage;
    uint8_t *end = p + sizeof(dk_stage);
    while (p != end) *p++ = 0u;
#endif
}

/* $0852/$0874. Video RAM is column-major, right to left. The short
 * clear leaves the two score rows and most of the lives rows intact. */
static void dk_clear_screen(void)
{
#ifdef DK_BLANK_COLUMNS
    DK_BLANK_COLUMNS(0u);
#else
    uint16_t i;
    for (i = 0u; i < 1024u; ++i) EB_HW_TILE_WRITE(i, 0x10u);
#endif
    dk_clear_sprites();
}

static void dk_clear_field(void)
{
    uint16_t column;
#ifdef DK_BLANK_COLUMNS
    DK_BLANK_COLUMNS(4u);
#else
    uint8_t i;
    for (column = 0u; column < 1024u; column += 32u) {
        for (i = 4u; i < 32u; ++i) EB_HW_TILE_WRITE(column + i, 0x10u);
    }
#endif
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

/* $025A, $3565. A power-on reset restores the five factory scores.
 * A new credit or a player change must leave the table alone. */
static void dk_seed_rankings(void)
{
    static const uint16_t seed[5] = {0x7650u, 0x6100u, 0x5950u, 0x5050u, 0x4300u};
    uint8_t i;
    for (i = 0u; i < 5u; ++i) {
        dk_ranks[i].score = seed[i];
        dk_ranks[i].pending = 0u;
        dk_ranks[i].name[0] = 0x10u;
        dk_ranks[i].name[1] = 0x10u;
        dk_ranks[i].name[2] = 0x10u;
    }
}

/* $056B..059A. Work from the least significant digit so the shift
 * always extracts the low nibble. */
static void dk_write_digits(uint16_t at, uint32_t value)
{
    uint8_t count = 6u;
    do {
        EB_HW_TILE_WRITE(at, (uint8_t)(value & 15u));
        at += 32u;
        value >>= 4;
    } while (--count != 0u);
}

/* The five score rows are two tiles apart. The editable initials
 * occupy the first three positions of a twelve-space name field. */
static void dk_draw_rank(uint8_t row)
{
    static const uint8_t suffix[10] = {
        0x23u, 0x24u, 0x1eu, 0x14u, 0x22u, 0x14u, 0x24u, 0x18u, 0x24u, 0x18u
    };
    uint8_t column;
    uint8_t pair = (uint8_t)(row * 2u);
    uint16_t at = 0x394u + pair;
    EB_HW_TILE_WRITE(at, row + 1u);
    EB_HW_TILE_WRITE(at - 32u, suffix[pair]);
    EB_HW_TILE_WRITE(at - 64u, suffix[pair + 1u]);
    EB_HW_TILE_WRITE(at - 96u, 0x10u);
    EB_HW_TILE_WRITE(at - 128u, 0x10u);
    dk_write_digits(at - 320u, dk_ranks[row].score);
    EB_HW_TILE_WRITE(at - 352u, 0x10u);
    EB_HW_TILE_WRITE(at - 384u, 0x10u);
    at -= 416u;
    for (column = 0u; column < 12u; ++column) {
        uint8_t tile = 0x10u;
        if (column < 3u) tile = dk_ranks[row].name[column];
        EB_HW_TILE_WRITE(at, tile);
        at -= 32u;
    }
}

/* $05E9. Rows run from right to left in memory. The caption index
 * maps message IDs to a two-byte tile offset and a terminated run.
 * $14..18 are the five ranking rows, seeded from $3565 on reset. */
static void dk_message(uint8_t id)
{
    static const uint16_t offset[32] = {
        0x001u, 0x000u, 0x00eu, 0x01bu, 0x028u, 0x035u, 0x000u, 0x042u,
        0x000u, 0x05cu, 0x073u, 0x000u, 0x08bu, 0x0f0u, 0x104u, 0x10cu,
        0x11bu, 0x131u, 0x147u, 0x15fu, 0x000u, 0x000u, 0x000u, 0x000u,
        0x000u, 0x092u, 0x172u, 0x0aau, 0x0b9u, 0x000u, 0x0ccu, 0x0d5u,
    };
    static const uint8_t caption[398] = {
        0u,
        /* Game over */
        0x96u, 0x02u, 0x17u, 0x11u, 0x1du, 0x15u, 0x10u, 0x10u, 0x1fu, 0x26u,
        0x15u, 0x22u, 0x3fu,
        /* Player one */
        0x94u, 0x02u, 0x20u, 0x1cu, 0x11u, 0x29u, 0x15u, 0x22u, 0x10u, 0x30u,
        0x32u, 0x31u, 0x3fu,
        /* Player two */
        0x94u, 0x02u, 0x20u, 0x1cu, 0x11u, 0x29u, 0x15u, 0x22u, 0x10u, 0x30u,
        0x33u, 0x31u, 0x3fu,
        /* High score */
        0x80u, 0x02u, 0x18u, 0x19u, 0x17u, 0x18u, 0x10u, 0x23u, 0x13u, 0x1fu,
        0x22u, 0x15u, 0x3fu,
        /* Credit */
        0x9fu, 0x01u, 0x13u, 0x22u, 0x15u, 0x14u, 0x19u, 0x24u, 0x10u, 0x10u,
        0x10u, 0x10u, 0x3fu,
        /* Height question */
        0x5eu, 0x03u, 0x18u, 0x1fu, 0x27u, 0x10u, 0x18u, 0x19u, 0x17u, 0x18u,
        0x10u, 0x13u, 0x11u, 0x1eu, 0x10u, 0x29u, 0x1fu, 0x25u, 0x10u, 0x17u,
        0x15u, 0x24u, 0x10u, 0xfbu, 0x10u, 0x3fu,
        /* Only 1 player button */
        0x29u, 0x03u, 0x1fu, 0x1eu, 0x1cu, 0x29u, 0x10u, 0x01u, 0x10u, 0x20u,
        0x1cu, 0x11u, 0x29u, 0x15u, 0x22u, 0x10u, 0x12u, 0x25u, 0x24u, 0x24u,
        0x1fu, 0x1eu, 0x3fu,
        /* 1 or 2 players button */
        0x29u, 0x03u, 0x01u, 0x10u, 0x1fu, 0x22u, 0x10u, 0x02u, 0x10u, 0x20u,
        0x1cu, 0x11u, 0x29u, 0x15u, 0x22u, 0x23u, 0x10u, 0x12u, 0x25u, 0x24u,
        0x24u, 0x1fu, 0x1eu, 0x3fu,
        /* Push */
        0x27u, 0x02u, 0x20u, 0x25u, 0x23u, 0x18u, 0x3fu,
        /* Rank, score, name */
        0x92u, 0x03u, 0x22u, 0x11u, 0x1eu, 0x1bu, 0x10u, 0x10u, 0x23u, 0x13u,
        0x1fu, 0x22u, 0x15u, 0x10u, 0x10u, 0x1eu, 0x11u, 0x1du, 0x15u, 0x10u,
        0x10u, 0x10u, 0x10u, 0x3fu,
        /* Insert coin */
        0xa7u, 0x02u, 0x19u, 0x1eu, 0x23u, 0x15u, 0x22u, 0x24u, 0x10u, 0x13u,
        0x1fu, 0x19u, 0x1eu, 0x10u, 0x3fu,
        /* Player, coin */
        0x0au, 0x03u, 0x10u, 0x10u, 0x20u, 0x1cu, 0x11u, 0x29u, 0x15u, 0x22u,
        0x10u, 0x10u, 0x10u, 0x10u, 0x13u, 0x1fu, 0x19u, 0x1eu, 0x3fu,
        /* Copyright year */
        0x5cu, 0x02u, 0x49u, 0x4au, 0x01u, 0x09u, 0x08u, 0x01u, 0x3fu,
        /* Publisher */
        0x7du, 0x03u, 0x1eu, 0x19u, 0x1eu, 0x24u, 0x15u, 0x1eu, 0x14u, 0x1fu,
        0x10u, 0x1fu, 0x16u, 0x10u, 0x11u, 0x1du, 0x15u, 0x22u, 0x19u, 0x13u,
        0x11u, 0x10u, 0x19u, 0x1eu, 0x13u, 0x2bu, 0x3fu,
        /* Name registration */
        0x06u, 0x03u, 0x1eu, 0x11u, 0x1du, 0x15u, 0x10u, 0x22u, 0x15u, 0x17u,
        0x19u, 0x23u, 0x24u, 0x22u, 0x11u, 0x24u, 0x19u, 0x1fu, 0x1eu, 0x3fu,
        /* Name */
        0x88u, 0x02u, 0x1eu, 0x11u, 0x1du, 0x15u, 0x2eu, 0x3fu,
        /* Underline */
        0xe9u, 0x01u, 0x2du, 0x2du, 0x2du, 0x10u, 0x10u, 0x10u, 0x10u, 0x10u,
        0x10u, 0x10u, 0x10u, 0x10u, 0x3fu,
        /* A to J */
        0x0bu, 0x03u, 0x11u, 0x10u, 0x12u, 0x10u, 0x13u, 0x10u, 0x14u, 0x10u,
        0x15u, 0x10u, 0x16u, 0x10u, 0x17u, 0x10u, 0x18u, 0x10u, 0x19u, 0x10u,
        0x1au, 0x3fu,
        /* K to T */
        0x0du, 0x03u, 0x1bu, 0x10u, 0x1cu, 0x10u, 0x1du, 0x10u, 0x1eu, 0x10u,
        0x1fu, 0x10u, 0x20u, 0x10u, 0x21u, 0x10u, 0x22u, 0x10u, 0x23u, 0x10u,
        0x24u, 0x3fu,
        /* U to Z, punctuation, erase and end */
        0x0fu, 0x03u, 0x25u, 0x10u, 0x26u, 0x10u, 0x27u, 0x10u, 0x28u, 0x10u,
        0x29u, 0x10u, 0x2au, 0x10u, 0x2bu, 0x10u, 0x2cu, 0x44u, 0x45u, 0x46u,
        0x47u, 0x48u, 0x10u, 0x3fu,
        /* Registration timer */
        0xf2u, 0x02u, 0x22u, 0x15u, 0x17u, 0x19u, 0x10u, 0x24u, 0x19u, 0x1du,
        0x15u, 0x10u, 0x10u, 0x30u, 0x03u, 0x00u, 0x31u, 0x10u, 0x3fu,
        /* Registration complete */
        0x72u, 0x03u, 0x29u, 0x1fu, 0x25u, 0x22u, 0x10u, 0x1eu, 0x11u, 0x1du,
        0x15u, 0x10u, 0x27u, 0x11u, 0x23u, 0x10u, 0x22u, 0x15u, 0x17u, 0x19u,
        0x23u, 0x24u, 0x15u, 0x22u, 0x15u, 0x14u, 0x42u, 0x3fu,
    };
    uint8_t tile;
    uint16_t at, next;
    if (id >= 0x14u && id <= 0x18u) {
        dk_draw_rank((uint8_t)(id - 0x14u));
        return;
    }
    if (id >= 32u) return;
    next = offset[id];
    if (!next) return;
    at = caption[next++];
    at |= (uint16_t)caption[next++] << 8;
    while ((tile = caption[next++]) != 0x3fu) {
        EB_HW_TILE_WRITE(at, tile);
        at -= 32u;
    }
}

/* $0616. The queued credit task is enabled only during attract mode.
 * The start prompt calls this directly every eighth tick. */
static void dk_draw_credits(void)
{
    dk_message(5u);
    EB_HW_TILE_WRITE(0x0bfu, dk_game.credits >> 4);
    EB_HW_TILE_WRITE(0x09fu, dk_game.credits & 15u);
}

/* $0A53, $09EE. The labels survive the short field clear. */
static void dk_draw_up(uint8_t player)
{
    uint16_t at = player == 1u ? 0x340u : 0x0e0u;
    EB_HW_TILE_WRITE(at, player);
    EB_HW_TILE_WRITE(at - 32u, 0x25u);
    EB_HW_TILE_WRITE(at - 64u, 0x20u);
}

/* $0779. The five-coins-per-credit setting needs a second digit
 * for the ten-coin price of a two-player game. */
static void dk_draw_prices(void)
{
    dk_game.palette = 0u;
    dk_clear_field();
    dk_draw_up(1u);
    if (dk_game.two_player) dk_draw_up(2u);
    EB_HW_TILE_WRITE(0x28cu, 1u);
    EB_HW_TILE_WRITE(0x28eu, 2u);
    EB_HW_TILE_WRITE(0x16cu, dk_game.one_price);
    if (dk_game.two_price == 10u) {
        EB_HW_TILE_WRITE(0x18eu, 1u);
        EB_HW_TILE_WRITE(0x16eu, 0u);
    } else {
        EB_HW_TILE_WRITE(0x16eu, dk_game.two_price);
    }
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
    dk_draw_up(1u);
    dk_switches(dip);
    dk_seed_rankings();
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

/* $011C clears all sound latches together. */
static void dk_silence(void)
{
    dk_game.footstep = dk_game.jump_sound = dk_game.fall_sound = 0u;
    dk_game.coin_sound = dk_game.reward_sound = dk_game.death_sound = 0u;
    dk_game.music = dk_game.tune = dk_game.tune_ticks = dk_game.impact = 0u;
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
        dk_silence();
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
    uint8_t first = (dk_game.phase == 0u);
    if (first) {
        dk_clear_field();
        dk_game.palette = 0u;
        dk_game.no_credits = 0u;
        dk_enqueue(DK_TEXT, 0x0cu);
        dk_game.phase = 1u;
        dk_rankings();
    }
    if ((dk_game.frame & 7u) == 0u) {
        dk_message(dk_game.credits == 1u ? 9u : 10u);
        dk_draw_credits();
        return;
    }
    if (first) return;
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
    dk_clear_field();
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
 * ladder. Kind 2 advances the slope once per two columns. Kind 3
 * draws a belt with distinct end tiles. Kinds 4, 5 and 6 erase a
 * girder, draw a flat beam and fill the support below the oil drum. */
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
            if (kind >= 3u) {
                uint8_t tile = 0xfeu;
                if (kind == 3u) {
                    EB_HW_TILE_WRITE(at, 0xb3u);
                    EB_HW_TILE_WRITE(end, 0xb2u);
                    at += 32u;
                    columns -= 2u;
                    tile = 0xb1u;
                } else if (kind == 4u) tile = 0xe0u;
                else if (kind == 5u) tile = 0xb0u;
                while (columns) {
                    EB_HW_TILE_WRITE(at, tile);
                    at += 32u;
                    --columns;
                }
                continue;
            }
            do {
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
        if ((dk_game.climb_tick & 15u) == 0u) dk_shorten_ladder();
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
    dk_silence();
    if (--dk_game.wait_high != 0u) return;
    dk_clear_field();
    dk_enqueue(DK_SHOW_LIVES, dk_stage.player.active);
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

/* The two retractable ladders start as broken ladders. Their moving
 * portions are sprites, so only the ends belong in the tile map. */
static const uint8_t dk_conveyor_board[136] = { /* $3B5D */
    0x06u, 0x8fu, 0x90u, 0x70u, 0x90u,
    0x06u, 0x8fu, 0x98u, 0x70u, 0x98u,
    0x06u, 0x8fu, 0xa0u, 0x70u, 0xa0u,
    0x00u, 0x63u, 0x18u, 0x63u, 0x58u,
    0x00u, 0x63u, 0x80u, 0x63u, 0xa8u,
    0x00u, 0x63u, 0xd0u, 0x63u, 0xf8u,
    0x00u, 0x53u, 0x18u, 0x53u, 0x58u,
    0x00u, 0x53u, 0xa8u, 0x53u, 0xd0u,
    0x00u, 0x9bu, 0x80u, 0x9bu, 0xa8u,
    0x00u, 0x9bu, 0xd0u, 0x9bu, 0xf8u,
    0x01u, 0x23u, 0x58u, 0x23u, 0x80u,
    0x01u, 0xdbu, 0x58u, 0xdbu, 0x80u,
    0x00u, 0x2bu, 0x80u, 0x2bu, 0xa8u,
    0x00u, 0xd3u, 0x80u, 0xd3u, 0xa8u,
    0x00u, 0xa3u, 0xa8u, 0xa3u, 0xd0u,
    0x00u, 0x2bu, 0xd0u, 0x2bu, 0xf8u,
    0x00u, 0xd3u, 0xd0u, 0xd3u, 0xf8u,
    0x00u, 0x93u, 0x38u, 0x93u, 0x58u,
    0x02u, 0x97u, 0x38u, 0x68u, 0x38u,
    0x03u, 0xefu, 0x58u, 0x10u, 0x58u,
    0x03u, 0xf7u, 0x80u, 0x88u, 0x80u,
    0x03u, 0x77u, 0x80u, 0x08u, 0x80u,
    0x02u, 0xa7u, 0xa8u, 0x50u, 0xa8u,
    0x02u, 0xe7u, 0xa8u, 0xb8u, 0xa8u,
    0x02u, 0x3fu, 0xa8u, 0x18u, 0xa8u,
    0x03u, 0xefu, 0xd0u, 0x10u, 0xd0u,
    0x02u, 0xefu, 0xf8u, 0x10u, 0xf8u,
    0xaau,
};

/* $3BE5. Twelve complete ladders followed by the twenty-one ledges.
 * Draw the ledges over the ends of the ladders and the shaft rails. */
static const uint8_t dk_elevator_board[166] = { /* $3BE5 */
    0x00u, 0x63u, 0x18u, 0x63u, 0x58u,
    0x00u, 0x63u, 0x88u, 0x63u, 0xd0u,
    0x00u, 0x53u, 0x18u, 0x53u, 0x58u,
    0x00u, 0x53u, 0x88u, 0x53u, 0xd0u,
    0x00u, 0xe3u, 0x68u, 0xe3u, 0x90u,
    0x00u, 0xe3u, 0xb8u, 0xe3u, 0xd0u,
    0x00u, 0xcbu, 0x90u, 0xcbu, 0xb0u,
    0x00u, 0xb3u, 0x58u, 0xb3u, 0x78u,
    0x00u, 0x9bu, 0x80u, 0x9bu, 0xa0u,
    0x00u, 0x93u, 0x38u, 0x93u, 0x58u,
    0x00u, 0x23u, 0x88u, 0x23u, 0xc0u,
    0x00u, 0x1bu, 0xc0u, 0x1bu, 0xe8u,
    0x02u, 0x97u, 0x38u, 0x68u, 0x38u,
    0x02u, 0xb7u, 0x58u, 0x10u, 0x58u,
    0x02u, 0xefu, 0x68u, 0xe0u, 0x68u,
    0x02u, 0xd7u, 0x70u, 0xc8u, 0x70u,
    0x02u, 0xbfu, 0x78u, 0xb0u, 0x78u,
    0x02u, 0xa7u, 0x80u, 0x90u, 0x80u,
    0x02u, 0x67u, 0x88u, 0x48u, 0x88u,
    0x02u, 0x27u, 0x88u, 0x10u, 0x88u,
    0x02u, 0xefu, 0x90u, 0xc8u, 0x90u,
    0x02u, 0xa7u, 0xa0u, 0x98u, 0xa0u,
    0x02u, 0xbfu, 0xa8u, 0xb0u, 0xa8u,
    0x02u, 0xd7u, 0xb0u, 0xc8u, 0xb0u,
    0x02u, 0xefu, 0xb8u, 0xe0u, 0xb8u,
    0x02u, 0x27u, 0xc0u, 0x10u, 0xc0u,
    0x02u, 0xefu, 0xd0u, 0xd8u, 0xd0u,
    0x02u, 0x67u, 0xd0u, 0x50u, 0xd0u,
    0x02u, 0xcfu, 0xd8u, 0xc0u, 0xd8u,
    0x02u, 0xb7u, 0xe0u, 0xa8u, 0xe0u,
    0x02u, 0x9fu, 0xe8u, 0x88u, 0xe8u,
    0x02u, 0x27u, 0xe8u, 0x10u, 0xe8u,
    0x02u, 0xefu, 0xf8u, 0x10u, 0xf8u,
    0xaau,
};

/* The US stage order begins with the girder board and then rivets.
 * On the latter board, draw all fourteen ladders before the six beams. */
static const uint8_t dk_rivet_board[101] = { /* $3C8B */
    0x00u, 0x7bu, 0x80u, 0x7bu, 0xa8u,
    0x00u, 0x7bu, 0xd0u, 0x7bu, 0xf8u,
    0x00u, 0x33u, 0x58u, 0x33u, 0x80u,
    0x00u, 0x53u, 0x58u, 0x53u, 0x80u,
    0x00u, 0xabu, 0x58u, 0xabu, 0x80u,
    0x00u, 0xcbu, 0x58u, 0xcbu, 0x80u,
    0x00u, 0x2bu, 0x80u, 0x2bu, 0xa8u,
    0x00u, 0xd3u, 0x80u, 0xd3u, 0xa8u,
    0x00u, 0x23u, 0xa8u, 0x23u, 0xd0u,
    0x00u, 0x5bu, 0xa8u, 0x5bu, 0xd0u,
    0x00u, 0xa3u, 0xa8u, 0xa3u, 0xd0u,
    0x00u, 0xdbu, 0xa8u, 0xdbu, 0xd0u,
    0x00u, 0x1bu, 0xd0u, 0x1bu, 0xf8u,
    0x00u, 0xe3u, 0xd0u, 0xe3u, 0xf8u,
    0x05u, 0xb7u, 0x30u, 0x48u, 0x30u,
    0x05u, 0xcfu, 0x58u, 0x30u, 0x58u,
    0x05u, 0xd7u, 0x80u, 0x28u, 0x80u,
    0x05u, 0xdfu, 0xa8u, 0x20u, 0xa8u,
    0x05u, 0xe7u, 0xd0u, 0x18u, 0xd0u,
    0x05u, 0xefu, 0xf8u, 0x10u, 0xf8u,
    0xaau,
};

static const uint8_t dk_conveyor_prizes[12] = { /* $3E3C */
    0x53u, 0x73u, 0x0au, 0xa0u,
    0x8bu, 0x74u, 0x0au, 0xf0u,
    0xdbu, 0x75u, 0x0au, 0xa0u,
};

static const uint8_t dk_elevator_prizes[12] = { /* $3E48 */
    0x5bu, 0x73u, 0x0au, 0xc8u,
    0xe3u, 0x74u, 0x0au, 0x60u,
    0x1bu, 0x75u, 0x0au, 0x80u,
};

static const uint8_t dk_rivet_prizes[12] = { /* $3E54 */
    0xdbu, 0x73u, 0x0au, 0xc8u,
    0x93u, 0x74u, 0x0au, 0xf0u,
    0x33u, 0x75u, 0x0au, 0x50u,
};

/* The three prizes use the same slots on each board. Their original
 * coordinates remain available after a pickup hides the sprite. */
static const uint8_t *dk_prizes(void)
{
    if (dk_game.screen == 2u) return dk_conveyor_prizes;
    if (dk_game.screen == 3u) return dk_elevator_prizes;
    return dk_rivet_prizes;
}

static const uint8_t dk_stage_defaults[40] = { /* $3D9C */
    0x00u, 0x00u, 0x23u, 0x68u, 0x01u, 0x11u, 0x00u, 0x00u,
    0x00u, 0x10u, 0xdbu, 0x68u, 0x01u, 0x40u, 0x00u, 0x00u,
    0x08u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x80u, 0x01u, 0xc0u, 0xffu, 0x01u, 0xffu, 0xffu, 0x34u,
};

static const uint8_t dk_pile[16] = { /* $3DDC */
    0x1eu, 0x18u, 0x0bu, 0x4bu, 0x14u, 0x18u, 0x0bu, 0x4bu,
    0x1eu, 0x18u, 0x0bu, 0x3bu, 0x14u, 0x18u, 0x0bu, 0x3bu,
};

/* $2441. The original's six-byte checksum selects entry 16 for
 * broken ladders on this set. Complete ladders start at entry zero. */
static void dk_ladders(const uint8_t *geometry)
{
    uint8_t whole = 0u, broken = 16u;
    while (geometry[0] != 0xaau) {
        if (geometry[0] <= 1u) {
            uint8_t slot = geometry[0] == 0u ? whole++ : broken++;
            dk_stage.ladder_x[slot] = geometry[1];
            dk_stage.top[slot] = geometry[2];
            dk_stage.bottom[slot] = geometry[4];
        }
        geometry += 5;
    }
}

/* $0F56..0FD6. Byte wrap before the cap matters on level 22. */
static void dk_stage_init(void)
{
    uint8_t i, speed;
    uint8_t time = (uint8_t)(dk_game.active.level * 10u + 40u);
    dk_clear_stage();
    for (i = 0u; i < 40u; ++i) dk_stage.fixtures[i] = dk_stage_defaults[i];
    dk_game.climb_tick = 1u;
    dk_game.intro = dk_game.jumps = dk_game.ladder_row = 0u;
    dk_game.leap = dk_game.bounce = 0u;
    dk_game.timeout = 0u;
    if (time > 80u) time = 80u;
    dk_stage.oil_delay = 4u;
    dk_stage.oil_ticks = 16u;
    dk_stage.time_limit = dk_stage.remaining = dk_stage.blue_at = time;
    speed = (uint8_t)(220u - time * 2u);
    if (speed < 40u) speed = 40u;
    dk_stage.speed = dk_stage.bonus_ticks = speed;
    dk_stage.player.width = 4u;
    dk_stage.player.height = 8u;
    if (dk_game.screen == 4u) return;
    for (i = 0u; i < 3u; ++i) {
        EB_HW_SPRITE_WRITE(64u + i, (uint8_t)(0x4fu + i * 16u), 0x18u, 0x3au, 0x0fu);
    }
}

/* $0D27. Each shaft has a pair of 17-tile vertical rails. */
static void dk_elevator_supports(void)
{
    uint8_t i;
    for (i = 0u; i < 17u; ++i) {
        EB_HW_TILE_WRITE(0x30du + i, 0xfdu);
        EB_HW_TILE_WRITE(0x32du + i, 0xfcu);
        EB_HW_TILE_WRITE(0x20du + i, 0xfdu);
        EB_HW_TILE_WRITE(0x22du + i, 0xfcu);
    }
}

/* $0D43. The top platform has two pairs of four-tile supports. */
static void dk_rivet_supports(void)
{
    uint8_t i;
    for (i = 0u; i < 4u; ++i) {
        EB_HW_TILE_WRITE(0x287u + i, 0xfdu);
        EB_HW_TILE_WRITE(0x2a7u + i, 0xfcu);
        EB_HW_TILE_WRITE(0x147u + i, 0xfdu);
        EB_HW_TILE_WRITE(0x167u + i, 0xfcu);
    }
}

/* $0D00. Each occupied gap uses a tile above and below the beam. */
static void dk_draw_rivets(void)
{
    uint8_t row;
    for (row = 10u; row <= 25u; row += 5u) {
        EB_HW_TILE_WRITE(0x2c0u + row, 0xb8u);
        EB_HW_TILE_WRITE(0x2c1u + row, 0xb7u);
        EB_HW_TILE_WRITE(0x120u + row, 0xb8u);
        EB_HW_TILE_WRITE(0x121u + row, 0xb7u);
    }
}

/* $11A6, $122A. Hammers share their image and contact box. */
static void dk_hammers(uint8_t x0, uint8_t y0, uint8_t x1, uint8_t y1)
{
    uint8_t i;
    for (i = 0u; i < 2u; ++i) {
        dk_object_t *hammer = &dk_stage.hammer[i];
        hammer->active = 1u;
        hammer->x = i ? x1 : x0;
        hammer->y = i ? y1 : y0;
        hammer->tile = 0x1eu;
        hammer->color = 7u;
        hammer->width = 3u;
        hammer->height = 9u;
        EB_HW_SPRITE_WRITE(70u + i, hammer->x, hammer->y, hammer->tile, hammer->color);
    }
}

/* $11FA. The flame sits one sprite above its drum. The first
 * girder flame starts hidden, the conveyor flame starts lit. */
static void dk_place_drum(uint8_t x, uint8_t y, uint8_t flame)
{
    dk_stage.oil.active = 1u;
    dk_stage.oil.x = x;
    dk_stage.oil.y = y;
    dk_stage.oil.tile = flame;
    dk_stage.oil.color = 1u;
    DK_MARK_OIL_VISIBLE();
    EB_HW_SPRITE_WRITE(74u, x, y, flame, 1u);
    EB_HW_SPRITE_WRITE(63u, x, y + 16u, 0x49u, 0x0cu);
}

/* $0FD7..101A. The girder board has a stationary barrel pile, the
 * oil drum and ten rolling barrel slots. */
static void dk_girder_objects(void)
{
    uint8_t i;
    for (i = 0u; i < 16u; i += 4u) {
        EB_HW_SPRITE_WRITE(42u + (i >> 2), dk_pile[i], dk_pile[i + 3u],
                           dk_pile[i + 1u], dk_pile[i + 2u]);
    }
    dk_place_drum(0x27u, 0xe0u, 0x70u);
    dk_hammers(0x24u, 0x64u, 0xbbu, 0xc0u);
    for (i = 0u; i < 10u; ++i) {
        dk_stage.barrel[i].width = 2u;
        dk_stage.barrel[i].height = 2u;
    }
}

static void dk_place_prizes(void)
{
    const uint8_t *prize = dk_prizes();
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        dk_stage.prize_x[i] = prize[0];
        EB_HW_SPRITE_WRITE(67u + i, prize[0], prize[3], prize[1], prize[2]);
        prize += 4;
    }
}

/* $1186. Both boards reserve these ten sprite slots. Only the
 * elevator board launches springs. */
static void dk_prepare_springs(void)
{
    uint8_t i;
    for (i = 0u; i < 10u; ++i) {
        dk_stage.spring[i].tile = 0x3bu;
        EB_HW_SPRITE_WRITE(32u + i, 0u, 0u, 0x3bu, 0u);
    }
}

/* $3E1C. A moving ladder leaves its fixed top and bottom tiles alone. */
static void dk_draw_ladder(uint8_t side)
{
    uint8_t at = (uint8_t)(side * 8u + 2u);
    EB_HW_SPRITE_WRITE(17u + side, dk_stage.fixtures[at],
                       dk_stage.fixtures[at + 1u], 0x46u, 3u);
}

/* $3E24, $26A6. Each belt has two mirrored three-frame pulleys.
 * The split middle belt drives its halves in opposite directions. */
static void dk_draw_pulleys(uint8_t belt)
{
    uint8_t phase = dk_stage.pulley[belt];
    uint8_t first = (uint8_t)(57u + belt * 2u);
    uint8_t y = belt == 0u ? 0x5cu : (belt == 1u ? 0x84u : 0xd4u);
    EB_HW_SPRITE_WRITE(first, belt == 1u ? 0x8cu : 0x17u, y, 0x50u + phase, 0u);
    if (belt != 1u && phase) phase = (uint8_t)(3u - phase);
    EB_HW_SPRITE_WRITE(first + 1u, belt == 1u ? 0x73u : 0xe7u, y, 0xd0u + phase, 0u);
}

/* $101F..1086. The pie slots keep their default collision boxes
 * until launch. The center oil fire is already burning on entry. */
static void dk_conveyor_objects(void)
{
    uint8_t i;
    for (i = 0u; i < 6u; ++i) {
        dk_object_t *pie = &dk_stage.pie[i];
        pie->tile = 0x4bu;
        pie->color = 0x0eu;
        pie->width = 4u;
        pie->height = 2u;
        EB_HW_SPRITE_WRITE(46u + i, 0u, 0u, pie->tile, pie->color);
    }
    dk_place_drum(0x7fu, 0x78u, 0x40u);
    dk_stage.oil.width = 2u;
    dk_stage.ignite = 1u;
    dk_draw_ladder(0u);
    dk_draw_ladder(1u);
    for (i = 0u; i < 3u; ++i) dk_draw_pulleys(i);
    dk_hammers(0x23u, 0x8du, 0x7bu, 0xb4u);
    dk_place_prizes();
}

/* $1087..1130. The left platforms rise and the right ones descend.
 * The shaft caps stay fixed. The two fireballs are active before
 * their first movement tick draws them. */
static void dk_elevator_objects(void)
{
    static const uint8_t start_y[6] = { 0xf4u, 0xc0u, 0x8cu, 0x70u, 0xa4u, 0xd8u };
    uint8_t i;
    for (i = 0u; i < 6u; ++i) {
        dk_elevator_t *lift = &dk_stage.elevator[i];
        lift->active = 1u;
        lift->x = i < 3u ? 0x37u : 0x77u;
        lift->y = start_y[i];
        lift->direction = i < 3u ? 8u : 0u;
        EB_HW_SPRITE_WRITE(22u + i, lift->x, lift->y, 0x44u, 3u);
    }
    dk_place_prizes();
    for (i = 0u; i < 2u; ++i) {
        dk_fireball_t *fire = &dk_stage.fireball[i];
        uint8_t x = i ? 0x77u : 0x37u;
        fire->active = 1u;
        fire->x = fire->base_x = i ? 0xebu : 0x58u;
        fire->y = fire->base_y = i ? 0x60u : 0x80u;
        EB_HW_SPRITE_WRITE(28u + i * 2u, x, 0x60u, 0x45u, 0x0fu);
        EB_HW_SPRITE_WRITE(29u + i * 2u, x, 0xf7u, 0x45u, 0x8fu);
    }
}

/* $1131..1185. The two additional enemy records are stationary
 * contact boxes at Kong's feet, with their own sprite slots. */
static void dk_rivet_objects(void)
{
    uint8_t i;
    dk_hammers(0x1bu, 0x8cu, 0x7cu, 0x64u);
    dk_place_prizes();
    for (i = 0u; i < 2u; ++i) {
        dk_object_t *foot = &dk_stage.kong[i];
        foot->active = 1u;
        foot->x = i ? 0x8du : 0x73u;
        foot->y = 0x50u;
        foot->tile = 0x3fu;
        foot->color = 0x0cu;
        foot->width = foot->height = 8u;
        EB_HW_SPRITE_WRITE(20u + i, foot->x, foot->y, foot->tile, foot->color);
    }
}

/* $0C91, $0D5F. Queue the bonus panel before setting up the board.
 * The foreground task runs later and sees the new level timer. */
static void dk_setup_board(void)
{
    uint8_t i;
    uint8_t rivets = dk_game.screen == 4u;
    const uint8_t *geometry = dk_girders;
    dk_clear_field();
    dk_game.bonus = 0u;
    dk_enqueue(DK_BONUS, 1u);
    dk_game.palette = 2u;
    dk_game.music = 8u;
    if (dk_game.screen == 2u) {
        dk_game.palette = 1u;
        dk_game.music = 9u;
        geometry = dk_conveyor_board;
    } else if (dk_game.screen == 3u) {
        dk_elevator_supports();
        dk_game.music = 10u;
        geometry = dk_elevator_board;
    } else if (rivets) {
        dk_rivet_supports();
        dk_game.palette = 3u;
        dk_game.music = 11u;
        geometry = dk_rivet_board;
    }
    EB_HW_AUDIO_COMMAND(DK_AUDIO_MUSIC, dk_game.music);
    dk_draw_segments(geometry);
    if (rivets) dk_draw_rivets();
    if (dk_game.screen == 2u) {
        /* $3FA6. Move the fixed rung down two rows on both sides
         * to leave the upper section for the retracting sprite. */
        EB_HW_TILE_WRITE(0x36cu, 0x10u);
        EB_HW_TILE_WRITE(0x36eu, 0xc0u);
        EB_HW_TILE_WRITE(0x08cu, 0x10u);
        EB_HW_TILE_WRITE(0x08eu, 0xc0u);
    }
    dk_stage_init();
    for (i = 0u; i < 5u; ++i) {
        dk_fireball_t *f = &dk_stage.fireball[i];
        f->tile = rivets ? 0x4du : 0x3du;
        f->color = 1u;
        f->width = rivets ? 4u : 3u;
        f->height = rivets ? 1u : 2u;
    }
    if (dk_game.screen == 1u) dk_girder_objects();
    else if (rivets) dk_rivet_objects();
    else {
        dk_prepare_springs();
        if (dk_game.screen == 2u) dk_conveyor_objects();
        else dk_elevator_objects();
    }
    dk_ladders(geometry);
    dk_game.wait_high = 64u;
    ++dk_game.phase;
    dk_stand();
    if (rivets) {
        dk_move_group(0u, 0x44u);
        dk_pose[0] += 16u;
        dk_pose[4] += 16u;
        dk_pose[3] -= 8u;
        dk_pose[7] -= 8u;
        DK_COMMIT_POSE(0u);
        DK_COMMIT_POSE(1u);
    } else if (dk_game.screen == 1u) {
        dk_move_group(3u, 0xfcu);
    }
}

static uint8_t dk_board_supported(void)
{
    return dk_game.screen >= 1u && dk_game.screen <= 4u;
}

/* A valid board follows its height card after the full delay. */
static void dk_board_ready(void)
{
    if (dk_board_supported() && !--dk_game.wait_high) dk_setup_board();
}

/* A conveyor moves only sprite X. Direct adapters remember the visible
 * image because takeoff, ladder and hammer poses may differ from the
 * tile in the player's motion record. */
static void dk_show_player(uint8_t image)
{
    DK_MARK_PLAYER_IMAGE(image);
    EB_HW_SPRITE_WRITE(19u, dk_stage.player.x, dk_stage.player.y,
                       image, dk_stage.player.color);
}

/* $1DA6. A change of pose in the player record does not necessarily
 * change the display. Takeoff, for example, waits until the next tick. */
static void dk_draw_player(void)
{
    dk_show_player(dk_stage.player.tile);
}

/* $123C. The elevator board starts on the short left ledge. */
static void dk_place_player(void)
{
    dk_stage.player.active = 1u;
    dk_stage.player.x = dk_game.screen == 3u ? 0x16u : 0x3fu;
    dk_stage.player.tile = 0x80u;
    dk_stage.player.color = 2u;
    dk_stage.player.y = dk_game.screen == 3u ? 0xe0u : 0xf0u;
    dk_draw_player();
    dk_stage.player.step_wait = 1u;
}

static void dk_footstep(void)
{
    dk_game.footstep = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_STEP, dk_game.footstep);
}

/* $241F. The upper platform ends at the stack of barrels. */
static uint8_t dk_left_blocked(void)
{
    return dk_stage.player.x < 0x16u ||
           ((dk_game.screen & 1u) && dk_stage.player.y < 0x58u && dk_stage.player.x < 0x6cu);
}

/* $2333. A sloping girder rises one pixel per sixteen horizontal
 * pixels. The ground and the highest short platform have flat ends. */
static uint8_t dk_girder_y(uint8_t x, uint8_t y, uint8_t dx)
{
    if ((x & 15u) != (dx == 1u ? 0u : 15u)) return y;
    if (y == 0xf0u && x < 0x80u) return y;
    if (y == 0x4cu && x < 0x98u) return y;
    if ((y & 0x20u) != 0u && y != 0x4cu) return (uint8_t)(y - dx);
    return (uint8_t)(y + dx);
}

/* $1C8F..1CF1. Two pixel steps alternate with one animation tick.
 * The two directions traverse the same four poses in opposite order.
 * Phase 4 is the other occurrence of pose zero in the cycle at $3009. */
static void dk_walk(uint8_t dx)
{
    static const uint8_t right[5] = {2u, 0u, 4u, 0u, 1u};
    static const uint8_t left[5] = {1u, 4u, 0u, 0u, 2u};
    if (dk_stage.player.step_wait != 0u) {
        dk_stage.player.x += dx;
        if (dk_game.screen == 1u)
            dk_stage.player.y = dk_girder_y(dk_stage.player.x, dk_stage.player.y, dx);
        --dk_stage.player.step_wait;
    } else {
        uint8_t phase = dk_stage.player.walk_phase;
        phase = dx == 1u ? right[phase] : left[phase];
        dk_stage.player.walk_phase = phase;
        dk_stage.player.tile = (uint8_t)((phase & 3u) | (dx == 1u ? 0x80u : 0u));
        if ((phase & 1u) != 0u) dk_footstep();
        dk_stage.player.step_wait = 2u;
    }
    dk_draw_player();
}

/* $1CF2..1D8E. Climbing up takes one more tick per step than descending.
 * On a broken ladder the upward countdown stalls at the missing rung. */
static void dk_player_climb(uint8_t up)
{
    uint8_t feet, pose;
    if (dk_stage.player.step_wait != 0u) {
        if (up && dk_stage.motion.broken) {
            dk_stage.motion.at_break = 1u;
            if ((uint8_t)(dk_stage.motion.bottom - 19u) >= dk_stage.player.y) return;
        }
        --dk_stage.player.step_wait;
        return;
    }
    dk_stage.player.step_wait = up ? 4u : 3u;
    dk_stage.player.y += up ? 0xfeu : 2u;
    dk_stage.motion.half_step ^= 1u;
    if (dk_stage.motion.half_step) {
        dk_stage.player.x = (uint8_t)((dk_stage.player.x & 0xf8u) | 3u);
        dk_stage.motion.hand ^= 1u;
        if (!dk_stage.motion.hand) dk_footstep();
    } else {
        feet = (uint8_t)(dk_stage.player.y + 8u);
        if (feet == dk_stage.motion.top || feet == dk_stage.motion.bottom) {
            dk_stage.player.tile = 6u;
            dk_stage.motion.at_break = 0u;
            dk_stage.motion.climbing = 0u;
            dk_draw_player();
            return;
        }
        feet -= dk_stage.motion.top;
        pose = feet == 8u ? 5u : (feet == 12u ? 4u : 3u);
        dk_stage.player.tile = (uint8_t)(((dk_stage.player.tile & 0x80u) ^ 0x80u) | pose);
    }
    dk_stage.motion.climbing = 1u;
    dk_draw_player();
}

/* $236E and $1B03. Several ladders share a column. Search until both
 * the aligned X and an endpoint match. Slots 16..20 lack a top entry. */
static void dk_find_ladder(void)
{
    uint8_t x = (uint8_t)((dk_stage.player.x & 0xf8u) | 3u);
    uint8_t feet = (uint8_t)(dk_stage.player.y + 8u);
    uint8_t i;
    for (i = 0u; i < 21u; ++i) {
        uint8_t top;
        if (dk_stage.ladder_x[i] != x) continue;
        top = dk_stage.top[i];
        if (feet != top && feet != dk_stage.bottom[i]) continue;
        dk_stage.player.tile = (uint8_t)((dk_stage.player.tile & 0x80u) | 6u);
        dk_stage.motion.broken = (uint8_t)(i >= 16u);
        if (feet == top && dk_stage.motion.broken) return;
        dk_stage.motion.top = top;
        dk_stage.motion.bottom = dk_stage.bottom[i];
        if (feet == top) {
            if (dk_game.input & DK_DOWN) dk_player_climb(0u);
        } else if (dk_game.input & DK_UP) dk_player_climb(1u);
        return;
    }
}

/* $1B6E. Coordinates and velocities use 8.8 fixed point. Horizontal
 * velocity is latched on the jump edge and cannot be steered in flight. */
static void dk_takeoff(void)
{
    dk_stage.motion.airborne = 1u;
    dk_stage.motion.vx = 0u;
    if (dk_game.input & DK_RIGHT) dk_stage.motion.vx = 0x0080u;
    else if (dk_game.input & DK_LEFT) dk_stage.motion.vx = 0xff80u;
    dk_stage.motion.vy = 0x0148u;
    dk_stage.motion.age = 0u;
    dk_stage.player.sub_x = dk_stage.player.sub_y = 0u;
    dk_stage.player.tile = (uint8_t)((dk_stage.player.tile & 0x80u) | 14u);
    dk_stage.player.launch_y = dk_stage.player.y;
    dk_game.jump_sound = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_JUMP, dk_game.jump_sound);
}

/* $239C. The original stores the pixel before its fractional byte.
 * Adding 8 + 16*t each tick reproduces the discrete parabolic arc. */
static void dk_jump_step(void)
{
    uint16_t x = ((uint16_t)dk_stage.player.x << 8) | dk_stage.player.sub_x;
    uint16_t y = ((uint16_t)dk_stage.player.y << 8) | dk_stage.player.sub_y;
    x += dk_stage.motion.vx;
    y -= dk_stage.motion.vy;
    y += ((uint16_t)dk_stage.motion.age << 4) + 8u;
    ++dk_stage.motion.age;
    dk_stage.player.x = (uint8_t)(x >> 8);
    dk_stage.player.sub_x = (uint8_t)x;
    dk_stage.player.y = (uint8_t)(y >> 8);
    dk_stage.player.sub_y = (uint8_t)y;
}

/* $2B9B. The low nibble gives the surface height for a sloped tile.
 * $C0 and the high halves of each tile group are passable. */
static uint8_t dk_surface(uint8_t tile, uint8_t feet)
{
    uint8_t row = (uint8_t)(feet & 0xf8u);
    if (tile < 0xb0u || (tile & 8u) || tile == 0xc0u) return feet;
    if (tile < 0xc0u) return (uint8_t)(row - 1u);
    row += tile & 7u;
    return (uint8_t)(row - ((tile & 0x10u) ? 1u : 9u));
}

/* $2B29, $2B9B. The girder board samples the center and accepts a
 * shallow overlap. On flat boards check each foot, left first. A foot
 * already below the surface hits its side instead of landing. */
enum { DK_NO_FLOOR, DK_LANDED, DK_HIT_EDGE };

static uint8_t dk_floor_probe(uint8_t x, uint8_t feet)
{
    uint8_t tile = EB_HW_TILE_READ(dk_cell(x, feet));
    uint8_t surface = dk_surface(tile, feet);
    if (surface >= feet && (tile & 0xf8u) != 0xb0u) return DK_NO_FLOOR;
    if ((uint8_t)(dk_stage.player.previous_y + 7u) > surface) {
        if (dk_game.screen != 1u) return DK_HIT_EDGE;
        if ((uint8_t)(feet - surface) >= 4u) return DK_NO_FLOOR;
    }
    dk_stage.player.y = (uint8_t)(surface - 7u);
    return DK_LANDED;
}

static uint8_t dk_floor_contact(void)
{
    uint8_t feet = (uint8_t)(dk_stage.player.y + 7u);
    uint8_t x = dk_stage.player.x;
    uint8_t hit;
    if (dk_game.screen == 1u) return dk_floor_probe(x, feet);
    hit = dk_floor_probe((uint8_t)(x - 3u), feet);
    if (hit) return hit;
    return dk_floor_probe((uint8_t)(x + 4u), feet);
}

/* $2913. Y has a one-pixel bias. Both axes must overlap strictly.
 * All extents are small and the Y increment wraps as a byte. */
static uint8_t dk_contact(uint8_t x, uint8_t y, uint8_t width, uint8_t height,
                          uint8_t other_x, uint8_t other_y,
                          uint8_t other_width, uint8_t other_height)
{
    uint8_t dy = (uint8_t)(y - other_y);
    uint8_t dx;
    if (y < other_y) dy = (uint8_t)(0u - dy);
    if ((uint8_t)(dy + 1u) >= (uint8_t)(height + other_height)) return 0u;
    dx = (uint8_t)(x - other_x);
    if (x < other_x) dx = (uint8_t)(0u - dx);
    return dx < (uint8_t)(width + other_width);
}

/* $29AF. Only test moving platforms after both feet miss the fixed
 * scenery. The previous height distinguishes a landing from striking
 * the side or getting caught underneath the platform. */
static uint8_t dk_lift_contact(void)
{
    uint8_t i, previous = dk_stage.player.previous_y;
    for (i = 0u; i < 6u; ++i) {
        const dk_elevator_t *lift = &dk_stage.elevator[i];
        uint8_t top;
        if (!lift->active || !dk_contact(dk_stage.player.x, dk_stage.player.y,
                4u, 8u, lift->x, lift->y, 8u, 4u)) continue;
        top = (uint8_t)(lift->y - 4u);
        if ((uint8_t)(previous + 5u) < top) {
            dk_stage.player.y = (uint8_t)(top - 8u);
            dk_stage.riding_lift = 1u;
            return DK_LANDED;
        }
        if ((uint8_t)(previous - 14u) < top) return DK_HIT_EDGE;
        if (!DK_INVINCIBLE) dk_stage.player.active = 0u;
        return DK_NO_FLOOR;
    }
    return DK_NO_FLOOR;
}

/* $2954 and $2913. Test once on the way up, in slot order. The Y
 * distance includes an extra pixel before the two extents are compared.
 * The hammer follows the jump immediately, but starts swinging only
 * when the player has finished landing. */
static void dk_grab_hammer(void)
{
    uint8_t i;
    if (dk_game.screen == 3u) return;
    dk_stage.motion.picked_up = 0u;
    dk_game.reward_sound = 0u;
    for (i = 0u; i < 2u; ++i) {
        dk_object_t *hammer = &dk_stage.hammer[i];
        if (!(hammer->active & 1u)) continue;
        if (!dk_contact(dk_stage.player.x, dk_stage.player.y, 4u, 8u,
                        hammer->x, hammer->y, hammer->width, hammer->height)) continue;
        hammer->held = 1u;
        dk_stage.motion.picked_up = 1u;
        dk_game.reward_sound = 64u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_REWARD, dk_game.reward_sound);
        return;
    }
}

/* $2ED4. The swing changes direction every eight ticks. The second
 * half of the 512-tick lifetime flashes on the global frame clock.
 * Keep both base images intact. Only the sprite output changes pose. */
static void dk_hammer_tick(void)
{
    dk_object_t *hammer;
    uint8_t slot, image, pose, color = 7u;
    uint8_t dx = 0u, dy = 0xf0u;
    if (dk_game.screen == 3u || !(dk_stage.player.active & 1u)) return;
    slot = (dk_stage.hammer[0].held & 1u) ? 0u : 1u;
    hammer = &dk_stage.hammer[slot];
    /* A hammer uses the final two shared object bytes as X/Y offsets.
     * Even without a pickup, the second slot gets the overhead offset. */
    if (!(dk_stage.motion.carrying | dk_stage.motion.picked_up)) {
        hammer->launch_y = 0u;
        hammer->step_wait = 0xf0u;
        return;
    }
    image = (uint8_t)((dk_stage.player.tile & 0x80u) | 0x1eu);
    hammer->width = 6u;
    hammer->height = 3u;
    if (!dk_stage.motion.carrying) {
        dk_stage.saved_music = dk_game.music;
    } else {
        dk_stage.motion.picked_up = 0u;
        dk_game.music = 4u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_MUSIC, dk_game.music);
        pose = (uint8_t)((dk_stage.player.tile << 1) | (image & 0x80u) | 8u);
        if (dk_stage.hammer_age & 8u) {
            pose |= 1u;
            image |= 1u;
            hammer->width = 5u;
            hammer->height = 6u;
            dx = (pose & 0x80u) ? 16u : 0xf0u;
            dy = 0u;
        }
        ++dk_stage.hammer_age;
        if (dk_stage.hammer_age == 512u) {
            dk_stage.hammer_age = 0u;
            dk_stage.motion.carrying = 0u;
            hammer->held = 0u;
            hammer->active = 0u;
            dx = (uint8_t)(0u - dk_stage.player.x);
            pose = dk_stage.player.tile;
            dk_game.music = dk_stage.saved_music;
            EB_HW_AUDIO_COMMAND(DK_AUDIO_MUSIC, dk_game.music);
        } else if (dk_stage.hammer_age >= 256u && (dk_game.frame & 8u)) {
            color = 1u;
        }
        dk_show_player(pose);
    }
    hammer->launch_y = dx;
    hammer->step_wait = dy;
    hammer->x = (uint8_t)(dk_stage.player.x + dx);
    hammer->y = (uint8_t)(dk_stage.player.y + dy);
    EB_HW_SPRITE_WRITE(70u + slot, hammer->x, hammer->y, image, color);
}

enum { DK_SMASH_BARREL, DK_SMASH_FIRE, DK_SMASH_PIE, DK_SMASH_OIL };
enum { DK_FIRE_HIT = 11, DK_OIL_HIT = 16 };

/* $2901 scans seven slots on the rivet board. The last two are
 * Kong's feet. Both player contact and jump scoring use these boxes. */
static uint8_t dk_foot_contact(uint8_t x, uint8_t y, uint8_t width, uint8_t height)
{
    uint8_t i;
    for (i = 0u; i < 2u; ++i) {
        const dk_object_t *foot = &dk_stage.kong[i];
        if (foot->active && dk_contact(x, y, width, height, foot->x, foot->y,
                                       foot->width, foot->height)) return 1u;
    }
    return 0u;
}

/* $2880, $28B0, $28E0, $2913, $3E99. The hammer needs a slot
 * (1..10 barrels or 1..6 pies, 11..15 fireballs, 16 flame).
 * Only the girder board counts multiple matches for a jump. */
static uint8_t dk_enemy_contact(uint8_t x, uint8_t y, uint8_t width, uint8_t height,
                                uint8_t count_all)
{
    uint8_t i, count = 0u;
    if (dk_game.screen == 1u) {
        for (i = 0u; i < 10u; ++i) {
            const dk_barrel_t *barrel = &dk_stage.barrel[i];
            if (!(barrel->active & 1u)) continue;
            if (!dk_contact(x, y, width, height, barrel->x, barrel->y,
                            barrel->width, barrel->height)) continue;
            if (!count_all) return (uint8_t)(i + 1u);
            ++count;
        }
    }
    for (i = 0u; i < 5u; ++i) {
        const dk_fireball_t *fire = &dk_stage.fireball[i];
        if (!(fire->active & 1u)) continue;
        if (!dk_contact(x, y, width, height, fire->x, fire->y,
                        fire->width, fire->height)) continue;
        if (!count_all) return (uint8_t)(i + DK_FIRE_HIT);
        if (dk_game.screen != 1u) return 1u;
        ++count;
    }
    if (count_all && dk_game.screen == 4u)
        return dk_foot_contact(x, y, width, height);
    if (dk_game.screen == 2u) {
        for (i = 0u; i < 6u; ++i) {
            const dk_object_t *pie = &dk_stage.pie[i];
            if (!(pie->active & 1u)) continue;
            if (dk_contact(x, y, width, height, pie->x, pie->y, pie->width, pie->height))
                return count_all ? 1u : (uint8_t)(i + 1u);
        }
        if ((dk_stage.oil.active & 1u) && dk_contact(x, y, width, height, dk_stage.oil.x,
                dk_stage.oil.y, dk_stage.oil.width, dk_stage.oil.height))
            return count_all ? 1u : DK_OIL_HIT;
    }
    if (dk_game.screen == 3u) {
        for (i = 0u; i < 10u; ++i) {
            const dk_spring_t *spring = &dk_stage.spring[i];
            if (spring->active && dk_contact(x, y, width, height, spring->x, spring->y,
                                             2u, 2u)) return 1u;
        }
    }
    return count;
}

/* $2853, $3E88..3EFE. Test the space below the jump at its apex.
 * Horizontal input widens the box even when the jump began in place. */
static void dk_jump_score(void)
{
    uint8_t width = (dk_game.input & (DK_LEFT | DK_RIGHT)) ? 19u : 5u;
    uint8_t y = (uint8_t)(dk_stage.player.y + 12u);
    uint8_t count = dk_enemy_contact(dk_stage.player.x, y, width, 8u, 1u);
    /* $1C20. No hit leaves a previous popup alone. The low three
     * bits encode one, two and three or more objects as 1, 3 and 7. */
    if (!count) return;
    dk_stage.popup_kind = count >= 3u ? 7u : (count == 2u ? 3u : 1u);
    dk_stage.popup_phase = 1u;
    dk_stage.motion.scored = 1u;
}

/* $1DBD, $3E70. The next tick uses the player's position before
 * movement. Sprite 76 remains visible for 64 ticks. */
static void dk_popup_tick(void)
{
    uint8_t points, x, y, tile;
    if (!dk_stage.popup_phase) return;
    if (dk_stage.popup_phase == 2u) {
        if (--dk_stage.popup_ticks) return;
        dk_hide_sprite(76u);
        dk_stage.popup_phase = 0u;
        return;
    }
    dk_stage.popup_ticks = 64u;
    dk_stage.popup_phase = 2u;
    if (dk_stage.popup_kind & 1u) {
        points = dk_stage.popup_kind == 7u ? 5u : dk_stage.popup_kind;
        dk_enqueue(DK_SCORE, points);
        tile = (uint8_t)(0x7au + points);
        y = (uint8_t)(dk_stage.player.y + 20u);
        x = dk_stage.player.x;
    } else if (!dk_stage.popup_kind && dk_game.screen != 1u) {
        /* $1DE2. The three prizes share the level-dependent award. */
        uint8_t prize = dk_stage.collected_prize;
        uint8_t level = dk_game.active.level;
        points = level == 1u ? 3u : (level == 2u ? 5u : 8u);
        tile = level == 1u ? 0x7du : (level == 2u ? 0x7eu : 0x7fu);
        dk_enqueue(DK_SCORE, points);
        x = dk_stage.prize_x[prize];
        y = dk_prizes()[prize * 4u + 3u];
        dk_stage.prize_x[prize] = 0u;
        dk_hide_sprite((uint8_t)(67u + prize));
    } else {
        /* $1DF5. A blue barrel or fireball can pay over 300.
         * Read the existing random byte without advancing the sequence. */
        if (dk_stage.popup_kind == 2u || !(dk_game.random & 3u)) {
            points = 3u;
            tile = 0x7du;
        } else if (dk_game.random & 1u) {
            points = 5u;
            tile = 0x7eu;
        } else {
            points = 8u;
            tile = 0x7fu;
        }
        dk_enqueue(DK_SCORE, points);
        x = dk_stage.smash_x;
        dk_stage.smash_x = 0u;
        y = dk_stage.smash_y;
        dk_hide_sprite(75u);
    }
    EB_HW_SPRITE_WRITE(76u, x, y, tile, 7u);
    /* Prizes set the switch at $1DE2. On boards 1 and 3, $1E41
     * also sets it for jump and hammer points. Emit one edge. */
    if (dk_stage.popup_kind && !(dk_game.screen & 1u)) return;
    dk_game.reward_sound = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_REWARD, dk_game.reward_sound);
}

/* $1D95. A grounded rivet sounds immediately. In flight, remember
 * the award and play the same cue once the player lands. */
static void dk_score_cue(void)
{
    dk_stage.motion.scored = 0u;
    if (dk_game.screen == 1u) return;
    dk_game.tune = 13u;
    dk_game.tune_ticks = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
}

/* $1A33..1AC2. Arm on the center pixel and remove on departure.
 * The program decodes Y-1 by bits 7 and 5, with the last band
 * ($C0..CF) belonging to the lowest pair too. Jumping, walking and
 * doubling back all use this latch. Each rivet pays only once. */
static void dk_remove_rivet(void)
{
    uint8_t x = dk_stage.player.x;
    uint8_t band, row, slot;
    uint16_t cell;
    if (x == 0x4bu || x == 0xb3u) {
        dk_stage.fixtures[DK_RIVET_CONTACT] = 1u;
        return;
    }
    if (dk_stage.fixtures[DK_RIVET_CONTACT] != 1u) return;
    dk_stage.fixtures[DK_RIVET_CONTACT] = 0u;
    band = (uint8_t)(dk_stage.player.y - 1u);
    if (band >= 0xd0u) return;
    row = (uint8_t)(((band >> 6) & 2u) | ((band >> 5) & 1u));
    if (band >= 0xc0u) row = 3u;
    slot = (uint8_t)(DK_RIVET_FIRST + row * 2u + (x >> 7));
    if (!dk_stage.fixtures[slot]) return;
    dk_stage.fixtures[slot] = 0u;
    --dk_stage.fixtures[DK_RIVET_COUNT];
    cell = x < 0x80u ? 0x2cbu : 0x12bu;
    cell += row * 5u;
    EB_HW_TILE_WRITE(cell, 0x10u);
    EB_HW_TILE_WRITE(cell - 1u, 0x10u);
    EB_HW_TILE_WRITE(cell + 1u, 0x10u);
    dk_stage.popup_phase = 1u;
    dk_stage.popup_kind = 1u;
    dk_stage.motion.scored = 1u;
    if (!dk_stage.motion.airborne) dk_score_cue();
}

static void dk_airborne(void)
{
    uint8_t floor_hit;
    dk_stage.player.previous_x = dk_stage.player.x;
    dk_stage.player.previous_y = dk_stage.player.y;
    dk_jump_step();
    /* $1BC8. A wall reflects X and starts a new arc with the current
     * vertical speed. The reflected step happens during this same tick. */
    if (dk_left_blocked() || dk_stage.player.x >= 0xeau) {
        if (dk_stage.player.x >= 0xeau) {
            dk_stage.motion.vx = 0xff80u;
            dk_stage.player.tile &= 0x7fu;
        } else {
            dk_stage.motion.vx = 0x0080u;
            dk_stage.player.tile |= 0x80u;
        }
        if (!dk_stage.motion.fatal) {
            dk_stage.motion.vy = (uint16_t)(((uint16_t)dk_stage.motion.age << 4) -
                                            dk_stage.motion.vy);
            dk_stage.motion.age = 0u;
        }
        dk_jump_step();
    }
    floor_hit = dk_floor_contact();
    if (!floor_hit && dk_game.screen == 3u) floor_hit = dk_lift_contact();
    if (floor_hit == DK_HIT_EDGE) {
        /* $2B7A, $1C3A. Both travel directions snap to the center
         * of the current column and start a vertical drop. */
        dk_stage.player.x = (uint8_t)((dk_stage.player.x & 0xf8u) | 3u);
        dk_stage.motion.descending = 1u;
        dk_stage.motion.vx = dk_stage.motion.vy = 0u;
        dk_stage.motion.age = 0u;
    } else if (floor_hit == DK_LANDED) {
        dk_stage.motion.airborne = 0u;
        dk_stage.player.active = dk_stage.motion.fatal ^ 1u;
        dk_stage.player.tile = (uint8_t)((dk_stage.player.tile & 0x80u) | 15u);
        dk_stage.motion.landing = 4u;
        dk_stage.motion.descending = 0u;
        if (dk_stage.motion.scored == 1u) dk_score_cue();
    } else if (dk_stage.motion.descending) {
        if (!DK_INVINCIBLE && (uint8_t)(dk_stage.player.y - 15u) >= dk_stage.player.launch_y) {
            dk_stage.motion.fatal = 1u;
            dk_game.fall_sound = 3u;
            EB_HW_AUDIO_COMMAND(DK_AUDIO_FALL, dk_game.fall_sound);
        }
    } else if (dk_stage.motion.age == 20u) {
        dk_stage.motion.descending = 1u;
        dk_jump_score();
    } else if (dk_stage.motion.age == 19u) {
        dk_grab_hammer();
    }
    dk_draw_player();
}

/* $1AC3. The original tests landing recovery before accepting any input.
 * A carried hammer permits walking but blocks ladders and jumping. */
static void dk_move_player(void)
{
    if (dk_stage.motion.airborne) {
        dk_airborne();
    } else if (dk_stage.motion.landing) {
        if (--dk_stage.motion.landing != 0u) return;
        dk_stage.motion.carrying = dk_stage.motion.picked_up;
        dk_stage.player.tile &= 0x80u;
        dk_stage.player.walk_phase = 0u;
        dk_draw_player();
    } else if (dk_stage.motion.climbing) {
        if (dk_game.input & DK_DOWN) dk_player_climb(0u);
        else if (dk_game.input & DK_UP) dk_player_climb(1u);
    } else if (!dk_stage.motion.carrying && (dk_game.input & DK_JUMP_EDGE)) {
        dk_takeoff();
    } else if ((dk_game.input & DK_RIGHT) && dk_stage.player.x < 0xeau) {
        dk_walk(1u);
    } else if ((dk_game.input & DK_LEFT) && !dk_left_blocked()) {
        dk_walk(0xffu);
    } else if (!dk_stage.motion.carrying) {
        dk_find_ladder();
    }
}

/* $23DE. Rotate every fourth tick using the two sprite flip bits. */
static void dk_spin(dk_barrel_t *b, uint8_t left)
{
    if (--b->spin_wait) return;
    b->spin_wait = 4u;
    if (((b->tile ^ b->color) >> 7) == left) b->color ^= 0x80u;
    else b->tile ^= 0x80u;
}

/* $24B4. Contact frees the barrel slot before the next reservation. */
static uint8_t dk_oil_contact(dk_barrel_t *b)
{
    if (b->y < 0xe8u || b->x < 0x20u || b->x >= 0x2au) return 0u;
    if (b->blue) dk_stage.ignite = 3u;
    b->active = 0u;
    b->x = 0u;
    dk_stage.oil_lit = 1u;
    dk_game.impact = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_IMPACT, dk_game.impact);
    return 1u;
}

/* $20EC, $2053. Wild barrels bounce through successive girders.
 * A rolling barrel leaving the edge has a shorter, damped bounce. */
static void dk_falling_barrel(dk_barrel_t *b)
{
    uint16_t x = ((uint16_t)b->x << 8) | b->sub_x;
    uint16_t y = ((uint16_t)b->y << 8) | b->sub_y;
    uint8_t feet, surface;
    x += b->vx;
    y -= b->vy;
    y += ((uint16_t)b->age << 4) + 8u;
    ++b->age;
    b->x = (uint8_t)(x >> 8);
    b->sub_x = (uint8_t)x;
    b->y = (uint8_t)(y >> 8);
    b->sub_y = (uint8_t)y;
    feet = (uint8_t)(b->y + 4u);
    surface = feet;
    if (!b->wild || (uint8_t)(b->y - 26u) >= b->last_floor)
        surface = dk_surface(EB_HW_TILE_READ(dk_cell(b->x, feet)), feet);
    if (surface >= feet) {
        if ((uint8_t)(b->x + 8u) < 16u) {
            b->active = b->x = 0u;
            return;
        }
        if (dk_oil_contact(b)) return;
        /* $206B uses bit zero of the integer velocity byte, even
         * after a rebound sets it to +1. */
        if (!b->wild) dk_spin(b, (uint8_t)((b->vx >> 8) & 1u));
        else if (--b->spin_wait == 0u) {
            b->tile ^= 1u;
            b->spin_wait = 4u;
        }
        return;
    }
    b->y = (uint8_t)(surface - 4u);
    if (b->wild) {
        if (b->y >= 0xe0u) {
            b->tile = (uint8_t)((b->tile & 0xfcu) | 1u);
            b->wild = b->motion = 0u;
            b->vx = 0xff00u;
            b->vy = 0x00b0u;
            b->bounces = 1u;
        } else {
            uint8_t drift = 1u;
            if (dk_stage.oil_lit) drift = dk_game.random;
            else if (dk_game.active.level == 2u) drift = 0xb1u;
            else if (dk_game.active.level > 2u) drift = 0xe9u;
            /* $2146 computes a rebound speed but never saves it. */
            if (dk_stage.oil_lit && dk_stage.difficulty == 5u) {
                /* $231A rotates the signed distance through both bytes. */
                uint8_t delta = (uint8_t)(dk_stage.player.x - b->x);
                uint8_t high = dk_stage.player.x < b->x ? 0xfcu : 0u;
                high |= delta >> 6;
                b->vx = (uint16_t)(((uint16_t)high << 8) |
                                  (uint8_t)((delta << 2) | (delta >> 6)));
            } else if (dk_stage.oil_lit && dk_stage.difficulty >= 3u) {
                b->vx = dk_stage.player.x >= b->x ? drift : (uint16_t)(0xff00u | drift);
            } else {
                b->vx = (drift & 1u) ? drift : (uint16_t)(0xff00u | drift);
            }
            b->last_floor = b->y;
        }
    } else {
        ++b->bounces;
        if (b->bounces > 2u) {
            b->motion = (b->vx >> 8) == 1u ? DK_ROLL_RIGHT : DK_ROLL_LEFT;
            return;
        }
        if (b->bounces == 1u && (b->blue || (uint8_t)(b->y - 22u) < dk_stage.player.y))
            b->vx = (b->vx >> 8) ? 0x0100u : 0xff00u;
        b->vy = (uint16_t)(((uint16_t)b->age << 4) - b->vy) >> 2;
    }
    b->age = b->sub_x = b->sub_y = 0u;
}

/* $216D. Before the drum lights, barrels take available ladders.
 * Afterward the stick and the random byte influence the choice. */
static void dk_barrel_ladder(dk_barrel_t *b)
{
    uint8_t i;
    uint8_t feet = (uint8_t)(b->y + 5u);
    for (i = 0u; i < 21u; ++i) {
        if (dk_stage.ladder_x[i] != b->x) continue;
        if (dk_stage.bottom[i] == feet) return;
        if (dk_stage.top[i] != feet) continue;
        b->ladder_end = (uint8_t)(dk_stage.bottom[i] - 5u);
        if (dk_stage.oil_lit) {
            uint8_t toward = dk_stage.player.x < b->x ? DK_RIGHT : DK_LEFT;
            if ((uint8_t)(dk_stage.player.y - 4u) < feet ||
                (dk_game.random & 3u) > (dk_stage.difficulty >> 1)) return;
            if (dk_stage.player.x != b->x && !(dk_game.input & toward) &&
                (dk_game.random & 0x18u)) return;
        }
        ++b->tile;
        b->motion |= DK_ON_LADDER;
        return;
    }
}

static void dk_roll_barrel(dk_barrel_t *b)
{
    uint8_t left, dx;
    if (b->motion & DK_ON_LADDER) {
        if (++b->y != b->ladder_end) {
            if (--b->spin_wait == 0u) {
                b->tile ^= 1u;
                b->spin_wait = 4u;
            }
        } else {
            b->tile = b->blue ? 0x19u : 0x15u;
            b->motion ^= 7u;
        }
        return;
    }
    left = (uint8_t)(b->motion == DK_ROLL_LEFT);
    dx = left ? 0xffu : 1u;
    b->x += dx;
    if ((b->x & 7u) == 3u) {
        dk_barrel_ladder(b);
        return;
    }
    b->y = (uint8_t)(dk_girder_y(b->x, (uint8_t)(b->y - 3u), dx) + 3u);
    dk_spin(b, left);
    if (dk_oil_contact(b)) return;
    if (b->x >= 0x1cu && b->x < 0xe4u) return;
    b->vx = b->x < 0x1cu ? 0xffa0u : 0x0060u;
    b->vy = 0xfff0u;
    b->age = b->bounces = b->sub_x = b->sub_y = 0u;
    b->motion = DK_OVER_EDGE;
}

/* $1F72. Only released barrels move. Each owns one sprite slot. */
static void dk_barrels(void)
{
    uint8_t slot;
    for (slot = 0u; slot < 10u; ++slot) {
        dk_barrel_t *b = &dk_stage.barrel[slot];
        if (b->active != 1u) continue;
        if (b->wild || !(b->motion & 7u)) dk_falling_barrel(b);
        else dk_roll_barrel(b);
        EB_HW_SPRITE_WRITE(32u + slot, b->x, b->y, b->tile, b->color);
    }
}

static const uint8_t dk_throw_poses[120] = { /* $3932 */
    0x00u, 0x70u, 0x08u, 0x44u, 0x2bu, 0xacu, 0x08u, 0x4cu,
    0x3bu, 0xaeu, 0x08u, 0x4cu, 0x3bu, 0xafu, 0x08u, 0x3cu,
    0x4bu, 0xb0u, 0x07u, 0x3cu, 0x4bu, 0xadu, 0x08u, 0x4cu,
    0x00u, 0x70u, 0x08u, 0x44u, 0x00u, 0x70u, 0x08u, 0x44u,
    0x00u, 0x70u, 0x08u, 0x44u, 0x00u, 0x70u, 0x0au, 0x44u,
    0x47u, 0x27u, 0x08u, 0x4cu, 0x2fu, 0xa7u, 0x08u, 0x4cu,
    0x3bu, 0x25u, 0x08u, 0x4cu, 0x00u, 0x70u, 0x08u, 0x44u,
    0x3bu, 0x23u, 0x07u, 0x3cu, 0x4bu, 0x2au, 0x08u, 0x3cu,
    0x4bu, 0x2bu, 0x08u, 0x4cu, 0x2bu, 0xaau, 0x08u, 0x3cu,
    0x2bu, 0xabu, 0x08u, 0x4cu, 0x00u, 0x70u, 0x0au, 0x44u,
    0x00u, 0x70u, 0x08u, 0x44u, 0x4bu, 0x2cu, 0x08u, 0x4cu,
    0x3bu, 0x2eu, 0x08u, 0x4cu, 0x3bu, 0x2fu, 0x08u, 0x3cu,
    0x2bu, 0x30u, 0x07u, 0x3cu, 0x2bu, 0x2du, 0x08u, 0x4cu,
    0x00u, 0x70u, 0x08u, 0x44u, 0x00u, 0x70u, 0x08u, 0x44u,
    0x00u, 0x70u, 0x08u, 0x44u, 0x00u, 0x70u, 0x0au, 0x44u,
};

static const uint8_t dk_throw_path[12] = { /* $39C3 */
    0x1eu, 0x4eu, 0xbbu, 0x4cu, 0xd8u, 0x4eu, 0x59u, 0x4eu,
    0x7fu, 0xbbu, 0x4du, 0x7fu,
};

static const uint8_t dk_help_left[40] = { /* $39CF */
    0x47u, 0x27u, 0x08u, 0x50u, 0x2du, 0x26u, 0x08u, 0x50u,
    0x3bu, 0x25u, 0x08u, 0x50u, 0x00u, 0x70u, 0x08u, 0x48u,
    0x3bu, 0x24u, 0x07u, 0x40u, 0x4bu, 0x28u, 0x08u, 0x40u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x30u, 0x29u, 0x08u, 0x44u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x00u, 0x70u, 0x0au, 0x48u,
};

/* $07CB..084A. Each five-bit column replaces the original vertical
 * runs at $3D08. The two halves have independent top rows. Palette
 * bits come from the high end of the rotating byte in reverse order. */
static void dk_title(void)
{
    static const uint8_t columns[50] = {
        /* D, O, N, K, E, Y */
        31u,17u,14u,0u, 31u,17u,31u,0u, 31u,6u,12u,31u,0u,
        31u,4u,14u,17u,0u, 31u,21u,21u,0u, 7u,28u,7u,
        /* K, O, N, G */
        0u,0u,0u, 31u,31u,6u,27u,0u, 31u,31u,17u,31u,0u,
        31u,6u,12u,31u,0u, 14u,31u,17u,21u,12u,0u,0u
    };
    uint8_t i, cycle;
    uint16_t at = 0x388u;
    if (!dk_stage.title_ticks) {
        dk_stage.title_ticks = 96u;
        dk_stage.title_cycle = 0x5fu;
    } else if (!--dk_stage.title_ticks) {
        dk_stage.title_cycle = 0u;
        dk_game.wait_high = 2u;
        dk_game.phase = 7u;
        return;
    }
    cycle = dk_stage.title_cycle;
    dk_game.palette = (uint8_t)((cycle >> 7) | ((cycle >> 5) & 2u));
    dk_stage.title_cycle = (uint8_t)((cycle << 2) | (cycle >> 6));
    for (i = 0u; i < 50u; ++i) {
        uint8_t bits = columns[i], row = 0u;
        if (i == 25u) at = 0x38fu;
        while (bits) {
            if (bits & 1u) EB_HW_TILE_WRITE(at + row, 0xb0u);
            bits >>= 1;
            ++row;
        }
        at -= 32u;
    }
    dk_enqueue(DK_TEXT, 0x1eu);
    dk_enqueue(DK_TEXT, 0x1fu);
    dk_set_pose(dk_help_left);
    EB_HW_TILE_WRITE(0x0afu, 0x9fu);
    EB_HW_TILE_WRITE(0x08fu, 0x9eu);
    dk_move_group(0u, 0x44u);
    dk_move_group(3u, 0x78u);
}

static const uint8_t dk_help_right[40] = { /* $39F7 */
    0x49u, 0xa6u, 0x08u, 0x50u, 0x2fu, 0xa7u, 0x08u, 0x50u,
    0x3bu, 0x25u, 0x08u, 0x50u, 0x00u, 0x70u, 0x08u, 0x48u,
    0x3bu, 0x24u, 0x07u, 0x40u, 0x46u, 0xa9u, 0x08u, 0x44u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x2bu, 0xa8u, 0x08u, 0x40u,
    0x00u, 0x70u, 0x08u, 0x48u, 0x00u, 0x70u, 0x0au, 0x48u,
};

/* $2C8F..2DDA. Reserve an unused barrel before charging the bonus.
 * State 2 belongs to Kong's hand. Only state 1 moves on the girders. */
static void dk_throw_tick(void)
{
    uint8_t slot = dk_stage.throw_slot;
    uint8_t pose, x;
    dk_barrel_t *barrel;
    if (!dk_stage.throwing) {
        if (!dk_stage.requested) return;
        for (slot = 0u; slot < 10u; ++slot) {
            if (!(dk_stage.barrel[slot].active & 3u)) break;
        }
        if (slot == 10u) return;
        dk_stage.throw_slot = slot;
        barrel = &dk_stage.barrel[slot];
        barrel->active = 2u;
        dk_stage.throwing = 1u;
        dk_enqueue(DK_BONUS, 1u);
        --dk_stage.remaining;
        if (!dk_stage.remaining) dk_stage.timeout_phase = 1u;
        if (dk_stage.remaining < 4u) {
            uint8_t at = (uint8_t)(dk_stage.remaining * 4u);
            EB_HW_SPRITE_WRITE(42u + dk_stage.remaining, 0u, dk_pile[at + 3u],
                               dk_pile[at + 1u], dk_pile[at + 2u]);
        }
        barrel->blue = (uint8_t)(dk_stage.throw_type >> 7);
        barrel->tile = barrel->blue ? 0x19u : 0x15u;
        barrel->color = barrel->blue ? 0x0cu : 0x0bu;
    } else {
        barrel = &dk_stage.barrel[slot];
    }

    --dk_game.climb_tick;
    if (dk_game.climb_tick) return;
    dk_game.climb_tick = 24u;
    pose = dk_stage.throw_pose;
    if (pose) {
        /* Both throws start at pose 2. The wild drop skips pose 0. */
        if (!(dk_stage.throw_type & DK_WILD)) --pose;
        dk_set_pose(dk_throw_poses + (uint8_t)(pose * 40u));
        --dk_stage.throw_pose;
        if (!dk_stage.throw_pose) {
            dk_game.climb_tick = 1u;
            if (dk_stage.throw_type & DK_WILD) dk_stage.path_index = 9u;
        }
    }

    /* A high X bit flips the barrel image. The final marker releases
     * it from the last visible location and preserves subpixel state. */
    x = dk_throw_path[dk_stage.path_index];
    if (x != 0x7fu) {
        if (x & 0x80u) barrel->tile ^= 3u;
        dk_stage.held_x = (uint8_t)(x & 0x7fu);
        dk_stage.held_y = dk_throw_path[dk_stage.path_index + 1u];
        EB_HW_SPRITE_WRITE(32u + slot, dk_stage.held_x, dk_stage.held_y,
                           barrel->tile, barrel->color);
        dk_stage.path_index += 2u;
        return;
    }
    dk_stage.path_index = 0u;
    barrel->wild = (uint8_t)(dk_stage.throw_type & DK_WILD);
    if (!barrel->wild) barrel->motion = DK_ROLL_RIGHT;
    barrel->active = 1u;
    barrel->spin_wait = 1u;
    barrel->vx = 0u;
    barrel->vy = 0u;
    barrel->age = 0u;
    dk_stage.throwing = 0u;
    dk_stage.requested = 0u;
    barrel->x = dk_stage.held_x;
    barrel->y = dk_stage.held_y;
    dk_set_pose(dk_standing_pose);
    dk_move_group(3u, 0xfcu);
}

/* $2C03..2C8E. The opening drop and two rolls consume no random
 * numbers. Later throws wait for the low five frame bits to fall
 * between one and the current difficulty. Zero difficulty accepts
 * every tick because the original byte loop wraps. */
static void dk_choose_throw(void)
{
    uint8_t remaining = dk_stage.remaining;
    uint8_t type = 0u;
    if (dk_stage.throwing || !remaining) return;
    if ((uint8_t)(dk_stage.time_limit - 2u) < remaining) {
        type = dk_stage.time_limit == remaining ? DK_WILD : DK_FIRST_ROLL;
    } else if (!(dk_stage.throw_type & DK_FIRST_ROLL)) {
        uint8_t phase = (uint8_t)(dk_game.frame & 31u);
        if (dk_stage.difficulty && (!phase || phase > dk_stage.difficulty)) return;
        if ((dk_stage.time_limit >> 1) >= remaining && !(dk_game.idle_counter & 1u)) return;
        if (!(dk_random() & 15u)) type = DK_WILD;
    }
    dk_stage.throw_pose = type == DK_WILD ? 2u : 3u;
    dk_stage.requested = 1u;
    if (dk_stage.blue_at == remaining) {
        uint8_t i;
        dk_stage.blue_at -= 8u;
        for (i = 0u; i < 5u; ++i) {
            if (!dk_stage.fireball[i].active) {
                type |= DK_BLUE;
                break;
            }
        }
    }
    dk_stage.throw_type = type;
}

/* $0514. Three consecutive character codes run across one row. */
static void dk_help_text(uint16_t at, uint8_t tile)
{
    EB_HW_TILE_WRITE(at, tile);
    EB_HW_TILE_WRITE(at + 32u, (uint8_t)(tile - 1u));
    EB_HW_TILE_WRITE(at + 64u, (uint8_t)(tile - 2u));
}

/* $0413..04BD, $0514. On the girder board the HELP counter is nonzero
 * exactly while the animation is enabled. Throws take pose priority. */
static void dk_help_tick(void)
{
    uint8_t tick = dk_stage.help_tick;
    uint8_t offset = 0u;
    /* $03FB. Kong rides the upper belt. Preserve his displacement
     * from the standing pose when the HELP animation reloads it. */
    if (dk_game.screen == 2u) {
        dk_move_group(0u, dk_stage.belt_top);
        offset = (uint8_t)(dk_pose[16] - 0x3bu);
    }
    if (tick || !dk_game.frame) {
        ++tick;
        if (tick == 128u) tick = 0u;
        dk_stage.help_tick = tick;
        if (!dk_stage.throwing && !(tick & 31u)) {
            if (!tick) {
                dk_set_pose(dk_standing_pose);
            } else {
                if (tick & 32u) dk_set_pose(dk_help_left);
                else dk_set_pose(dk_help_right);
                dk_game.impact = 3u;
                EB_HW_AUDIO_COMMAND(DK_AUDIO_IMPACT, dk_game.impact);
            }
            if (dk_game.screen == 4u) dk_move_group(0u, 0x44u);
            else if (dk_game.screen == 2u) dk_move_group(0u, offset);
            else if (dk_game.screen == 1u) dk_move_group(3u, 0xfcu);
        }
    }
    if (dk_game.screen == 4u) {
        /* $04BE. Face the player and show HELP on that side only. */
        uint8_t left = dk_stage.player.x < 0x80u;
        uint8_t flip = left ? 0x80u : 0u;
        dk_pose[1] = (uint8_t)((dk_pose[1] & 0x7fu) | flip);
        dk_pose[5] = (uint8_t)((dk_pose[5] & 0x7fu) | flip);
        DK_COMMIT_POSE(0u);
        DK_COMMIT_POSE(1u);
        dk_help_text(0x223u, (left && (tick & 64u)) ? 0xdfu : 0x10u);
        /* The second blank run continues the first countdown at $0D. */
        dk_help_text(0x183u, (!left && (tick & 64u)) ? 0xefu : 0x0du);
    } else {
        dk_help_text(0x1c4u, (tick & 64u) ? 0xefu : 0x10u);
    }
    if ((tick & 0x47u) == 0x40u) {
        dk_pose[5] ^= 3u;
        DK_COMMIT_POSE(1u);
    }
}

/* $2A85, $1F46. The two feet can straddle neighboring columns.
 * A walk off the end of a girder starts a vertical fall from rest. */
static void dk_test_support(void)
{
    uint8_t x, tile;
    uint16_t cell;
    /* Walking off a moving lift sets the latch after this test. The
     * following tick begins the fall even if a jump has just started. */
    if (dk_stage.motion.unsupported) {
        dk_stage.motion.unsupported = 0u;
    } else {
        if (dk_stage.motion.climbing || dk_stage.motion.airborne || dk_stage.riding_lift) return;
        x = (uint8_t)(dk_stage.player.x - 3u);
        cell = dk_cell(x, (uint8_t)(dk_stage.player.y + 12u));
        tile = EB_HW_TILE_READ(cell);
        if (tile >= 0xb0u && !(tile & 8u)) return;
        if (x & 7u) {
            /* Columns run from right to left. The right wall bounds X at $EA. */
            tile = EB_HW_TILE_READ(cell - 32u);
            if (tile >= 0xb0u && !(tile & 8u)) return;
        }
    }
    dk_stage.player.sub_x = dk_stage.player.sub_y = 0u;
    dk_stage.motion.vx = dk_stage.motion.vy = 0u;
    dk_stage.motion.age = 0u;
    dk_stage.motion.airborne = dk_stage.motion.descending = 1u;
    dk_stage.player.launch_y = dk_stage.player.y;
}

/* $62A0..A7. The middle and bottom directions also control pie travel. */
enum {
    DK_TOP_WAIT = 32, DK_TOP_DIRECTION = 33,
    DK_MIDDLE_WAIT = 34, DK_MIDDLE_DIRECTION = 35,
    DK_BOTTOM_WAIT = 37, DK_BOTTOM_DIRECTION = 38, DK_LIFT_WAIT = 39
};

/* $2797, $27DA. Lifts rise on the left, cross at the top and descend
 * on the right. Every 52 movement ticks restart the first free slot.
 * Inactive lifts remain hidden behind the bottom cap until reused. */
static void dk_move_lifts(void)
{
    uint8_t i;
    for (i = 0u; i < 6u; ++i) {
        dk_elevator_t *lift = &dk_stage.elevator[i];
        if (lift->active) {
            if (lift->direction & 8u) {
                if (--lift->y == 0x60u) {
                    lift->x = 0x77u;
                    lift->direction = 4u;
                }
            } else if (++lift->y == 0xf8u) {
                lift->active = 0u;
            }
        }
        if (!lift->active && !dk_stage.fixtures[DK_LIFT_WAIT]) {
            lift->active = 1u;
            lift->x = 0x37u;
            lift->y = 0xf8u;
            lift->direction = 8u;
            dk_stage.fixtures[DK_LIFT_WAIT] = 52u;
        }
        EB_HW_SPRITE_WRITE(22u + i, lift->x, lift->y, 0x44u, 3u);
    }
    if (dk_stage.fixtures[DK_LIFT_WAIT]) --dk_stage.fixtures[DK_LIFT_WAIT];
}

/* $277F. Falling into the pit or riding into a cap costs a life.
 * Practice returns to the starting ledge without resetting the board. */
static void dk_lift_fall(void)
{
    dk_stage.riding_lift = 0u;
    if (!DK_INVINCIBLE) {
        dk_stage.player.active = 0u;
        return;
    }
    uint8_t *p = (uint8_t *)&dk_stage.motion;
    uint8_t *end = p + sizeof(dk_stage.motion);
    while (p != end) *p++ = 0u;
    dk_stage.player.walk_phase = 0u;
    dk_stage.player.sub_x = dk_stage.player.sub_y = 0u;
    dk_stage.player.previous_x = dk_stage.player.previous_y = 0u;
    dk_stage.player.launch_y = 0u;
    dk_place_player();
}

/* $26FA..2796. The rider moves one tick after the lift. A jump leaves
 * the ride latch set until the first grounded check outside the shaft. */
static void dk_lift_tick(void)
{
    uint8_t x = dk_stage.player.x;
    uint8_t move = dk_game.frame & 1u;
    if (dk_stage.player.y >= 0xf0u) {
        dk_lift_fall();
        return;
    }
    if (dk_game.active.level == 1u) {
        if (dk_game.frame & 2u) return;
        move ^= 1u;
    }
    if (move) {
        dk_move_lifts();
        return;
    }
    if (!dk_stage.riding_lift || dk_stage.motion.airborne) return;
    if (x >= 0x2cu && x < 0x43u) {
        if (dk_stage.player.y < 0x71u) { dk_lift_fall(); return; }
        --dk_stage.player.y;
    } else if (x >= 0x6cu && x < 0x83u) {
        if (dk_stage.player.y >= 0xe8u) { dk_lift_fall(); return; }
        ++dk_stage.player.y;
    } else {
        dk_stage.riding_lift = 0u;
        dk_stage.motion.unsupported = 1u;
        return;
    }
    dk_draw_player();
}

/* $2207. Each end of the middle belt has a retractable ladder. Update
 * alternate sides on successive ticks. The two eight-byte records start
 * at $6280 and $6288, with the same layout on either side. */
enum { DK_LADDER_PHASE, DK_LADDER_WAIT, DK_LADDER_X, DK_LADDER_Y, DK_LADDER_STEP };

static void dk_moving_ladders(void)
{
    uint8_t side = (dk_game.frame & 1u) ? 0u : 1u;
    uint8_t *ladder = dk_stage.fixtures + side * 8u;
    uint8_t rider = dk_stage.player.x == ladder[DK_LADDER_X] &&
                    dk_stage.player.y < 0x7au && !dk_stage.motion.airborne;
    switch (ladder[DK_LADDER_PHASE]) {
    case 0u: /* Waiting at full height. The first left countdown wraps. */
        if (!--ladder[DK_LADDER_WAIT]) ladder[DK_LADDER_PHASE] = 1u;
        if (rider) dk_stage.motion.broken = ladder[DK_LADDER_PHASE];
        break;
    case 1u: /* Retract a pixel every fourth visit. */
        if (--ladder[DK_LADDER_STEP]) return;
        ladder[DK_LADDER_STEP] = 4u;
        if (++ladder[DK_LADDER_Y] == 0x78u) ladder[DK_LADDER_PHASE] = 2u;
        dk_draw_ladder(side);
        if (!rider) return;
        if (dk_stage.player.y < 0x68u || (dk_stage.player.y & 1u)) {
            /* $3FC0 changes the visible pose without changing the
             * stored climbing animation. Resume on an even rung. */
            ++dk_stage.player.y;
            dk_show_player(3u);
        } else {
            dk_stage.motion.half_step = (uint8_t)((dk_stage.player.y >> 1) & 1u);
        }
        break;
    case 2u: /* Wait for the random gate at the foot of the ladder. */
        if (!(dk_game.random & 0x3cu)) ladder[DK_LADDER_PHASE] = 3u;
        break;
    case 3u: /* Extend twice as fast as the descent. */
        if (--ladder[DK_LADDER_STEP]) return;
        ladder[DK_LADDER_STEP] = 2u;
        if (--ladder[DK_LADDER_Y] == 0x68u) {
            ladder[DK_LADDER_WAIT] = 0x80u;
            ladder[DK_LADDER_PHASE] = 0u;
        }
        dk_draw_ladder(side);
        break;
    }
}

/* $26DE, $26E9. Even ticks count down to a direction change. A new
 * direction stays at +2 or -2 for one tick before the next pixel step.
 * Pies read the previous tick's displacement before these updates. */
static uint8_t dk_belt_step(uint8_t timer, uint8_t period)
{
    uint8_t *direction = dk_stage.fixtures + timer + 1u;
    if (dk_game.frame & 1u) {
        *direction = (*direction & 0x80u) ? 0xffu : 1u;
        return *direction;
    }
    if (period && !--dk_stage.fixtures[timer]) {
        dk_stage.fixtures[timer] = period;
        *direction = (*direction & 0x80u) ? 2u : 0xfeu;
    }
    return 0u;
}

/* $26A6. The pulley animation advances one of three frames per turn. */
static void dk_turn_pulleys(uint8_t belt, uint8_t reverse)
{
    uint8_t phase = dk_stage.pulley[belt];
    if (reverse) phase = phase ? (uint8_t)(phase - 1u) : 2u;
    else phase = phase == 2u ? 0u : (uint8_t)(phase + 1u);
    dk_stage.pulley[belt] = phase;
    dk_draw_pulleys(belt);
}

/* $2602. The top belt keeps moving during the board exit. */
static void dk_top_belt(void)
{
    dk_stage.belt_top = dk_belt_step(DK_TOP_WAIT, 0x80u);
    if ((dk_game.frame & 31u) == 1u)
        dk_turn_pulleys(0u, dk_stage.fixtures[DK_TOP_DIRECTION] & 0x80u);
}

/* $25F2. The middle belt runs toward the oil drum while the player is
 * above the lower ledges. Its animation samples the countdown sign at
 * $62A2, one byte before the direction, and mirrors the right pulley. */
static void dk_conveyors(void)
{
    uint8_t y = dk_stage.player.y;
    uint8_t step;
    dk_top_belt();
    if (y < 0xc0u && !(dk_stage.fixtures[DK_MIDDLE_DIRECTION] & 0x80u))
        dk_stage.fixtures[DK_MIDDLE_DIRECTION] = 0xffu;
    dk_stage.belt_right = dk_belt_step(DK_MIDDLE_WAIT, y < 0xc0u ? 0u : 0xc0u);
    dk_stage.belt_left = (uint8_t)(0u - dk_stage.belt_right);
    if (!(dk_game.frame & 31u))
        dk_turn_pulleys(1u, !(dk_stage.fixtures[DK_MIDDLE_WAIT] & 0x80u));
    dk_stage.belt_bottom = dk_belt_step(DK_BOTTOM_WAIT, 0xffu);
    if ((dk_game.frame & 31u) == 2u)
        dk_turn_pulleys(2u, dk_stage.fixtures[DK_BOTTOM_DIRECTION] & 0x80u);

    /* $2AD3. The belt tests the height even during jumps. Publish X
     * before the wall correction, so the visible sprite can lead by one. */
    if (y == 0x50u) step = dk_stage.belt_top;
    else if (y == 0x78u) step = dk_stage.player.x < 0x80u ? dk_stage.belt_left : dk_stage.belt_right;
    else if (y == 0xc8u) step = dk_stage.belt_bottom;
    else return;
    dk_stage.player.x += step;
    DK_BELT_PLAYER_X();
    if (dk_stage.player.x >= 0xeau) --dk_stage.player.x;
    else if (dk_stage.player.x < 0x16u) ++dk_stage.player.x;
}

/* $2808, $2880. Held barrels are not live. The player's collision
 * height here is one pixel shorter than for picking up a hammer. */
static void dk_player_contact(void)
{
    uint8_t x = dk_stage.player.x;
    uint8_t y = dk_stage.player.y;
    if (dk_enemy_contact(x, y, 4u, 7u, 0u)) {
        dk_stage.player.active = 0u;
        return;
    }
    if (dk_game.screen == 4u && dk_foot_contact(x, y, 4u, 7u))
        dk_stage.player.active = 0u;
    if (dk_game.screen == 1u && (dk_stage.oil.active & 1u) &&
        dk_contact(x, y, 4u, 7u, dk_stage.oil.x, dk_stage.oil.y,
                   dk_stage.oil.width, dk_stage.oil.height)) {
        dk_stage.player.active = 0u;
    }
}

/* $1E57, $1A07, $19C5. Finishing the climb wins even on a timeout.
 * The final throw allows another 256 ticks and a jump in progress.
 * Timeout skips the impact sound and leaves the active flag alone. */
static void dk_end_play(void)
{
    if (dk_game.screen == 4u) {
        if (!dk_stage.fixtures[DK_RIVET_COUNT]) {
            dk_game.phase = 22u;
            return;
        }
    } else if (dk_stage.player.y < (dk_game.screen == 2u ? 0x51u : 0x31u)) {
        /* $1E66. The outer conveyor ladders finish one platform
         * lower. Face the center when climbing the left ladder. */
        uint8_t tile = dk_game.screen == 2u && dk_stage.player.x < 0x80u ? 0x80u : 0u;
        DK_FINISH_PLAYER(tile);
        dk_game.phase = 22u;
        return;
    }
    if (dk_stage.timeout_phase == 1u) {
        dk_stage.timeout_ticks = 0u;
        dk_stage.timeout_phase = 2u;
    } else if (dk_stage.timeout_phase == 2u) {
        if (!--dk_stage.timeout_ticks) dk_stage.timeout_phase = 3u;
    } else if (dk_stage.timeout_phase == 3u && !dk_stage.motion.airborne && !DK_INVINCIBLE) {
        ++dk_game.phase;
        dk_game.wait_high = 64u;
        return;
    }
    /* $2FCB. Off the girders a free-running clock replaces the throw
     * countdown. The timeout grace period starts on the following frame. */
    if (dk_game.screen != 1u && !--dk_stage.bonus_ticks) {
        dk_stage.ignite = 3u;
        dk_stage.spring_request = 3u;
        dk_enqueue(DK_BONUS, 1u);
        dk_stage.bonus_ticks = dk_stage.speed;
        if (!--dk_stage.remaining) dk_stage.timeout_phase = 1u;
    }
    if (dk_stage.player.active) return;
    dk_silence();
    dk_game.impact = 3u;
    EB_HW_AUDIO_COMMAND(DK_AUDIO_IMPACT, dk_game.impact);
    ++dk_game.phase;
    dk_game.wait_high = 64u;
}

/* $281D. The held bit becomes live during the pickup jump, before
 * the swing timer starts. Retain the object list and slot until the
 * next frame, when the hit sprite becomes the center of the burst. */
static void dk_hammer_contact(void)
{
    const dk_object_t *hammer;
    uint8_t hit;
    if (dk_stage.hammer[0].held & 1u) hammer = &dk_stage.hammer[0];
    else if (dk_stage.hammer[1].held & 1u) hammer = &dk_stage.hammer[1];
    else return;
    hit = dk_enemy_contact(hammer->x, hammer->y, hammer->width, hammer->height, 0u);
    if (!hit) return;
    dk_stage.smashing = 1u;
    if (hit == DK_OIL_HIT) {
        dk_stage.smash_target = DK_SMASH_OIL;
        dk_stage.smash_slot = 0u;
    } else if (hit >= DK_FIRE_HIT) {
        dk_stage.smash_target = DK_SMASH_FIRE;
        dk_stage.smash_slot = (uint8_t)(hit - DK_FIRE_HIT);
    } else {
        dk_stage.smash_target = dk_game.screen == 2u ? DK_SMASH_PIE : DK_SMASH_BARREL;
        dk_stage.smash_slot = (uint8_t)(hit - 1u);
    }
}

/* $1E8C..1F45. The strike freezes the rest of play for 73 ticks.
 * Five six-tick flashes lead into the expanding burst. Its first
 * step inherits the six-tick delay before the interval doubles. */
static void dk_smash_tick(void)
{
    if (!dk_stage.smash_phase) {
        uint8_t i = dk_stage.smash_slot;
        /* $1ED3 tests byte 21 in every record. A fireball's animation
         * timer doubles as the random-award flag used by blue barrels. */
        if (dk_stage.smash_target == DK_SMASH_FIRE) {
            dk_fireball_t *fire = &dk_stage.fireball[i];
            fire->active = 0u;
            dk_stage.popup_kind = fire->sprite_wait ? 4u : 2u;
            dk_stage.smash_x = fire->x;
            dk_stage.smash_y = fire->y;
            dk_hide_sprite((uint8_t)(52u + i));
        } else if (dk_stage.smash_target == DK_SMASH_PIE) {
            dk_object_t *pie = &dk_stage.pie[i];
            pie->active = 0u;
            /* A pie record is only 16 bytes. The test reads Y in the
             * following record, or zero in the unused lift area. */
            dk_stage.popup_kind = i < 5u && dk_stage.pie[i + 1u].y ? 4u : 2u;
            dk_stage.smash_x = pie->x;
            dk_stage.smash_y = pie->y;
            dk_hide_sprite((uint8_t)(46u + i));
        } else if (dk_stage.smash_target == DK_SMASH_OIL) {
            /* $1EA0 selects the empty barrel sprite for a flame hit.
             * The oil remains visible after its contact box is gone. */
            dk_stage.oil.active = 0u;
            dk_stage.popup_kind = 2u;
            dk_stage.smash_x = dk_stage.smash_y = 0u;
            dk_hide_sprite(32u);
        } else {
            dk_barrel_t *barrel = &dk_stage.barrel[i];
            barrel->active = 0u;
            dk_stage.popup_kind = barrel->blue ? 4u : 2u;
            dk_stage.smash_x = barrel->x;
            dk_stage.smash_y = barrel->y;
            dk_hide_sprite((uint8_t)(32u + i));
        }
        dk_stage.smash_tile = 0x60u;
        dk_stage.smash_phase = 1u;
        dk_stage.smash_ticks = 6u;
        dk_stage.smash_steps = 5u;
        dk_game.tune = 6u;
        dk_game.tune_ticks = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
    } else if (--dk_stage.smash_ticks) {
        return;
    } else if (dk_stage.smash_phase == 1u) {
        dk_stage.smash_ticks = 6u;
        if (!--dk_stage.smash_steps) {
            dk_stage.smash_steps = 4u;
            dk_stage.smash_phase = 2u;
            return;
        }
        dk_stage.smash_tile ^= 1u;
    } else {
        dk_stage.smash_ticks = 12u;
        if (!--dk_stage.smash_steps) {
            dk_stage.smash_phase = 0u;
            dk_stage.smashing = 0u;
            dk_stage.popup_phase = 1u;
            return;
        }
        ++dk_stage.smash_tile;
    }
    EB_HW_SPRITE_WRITE(75u, dk_stage.smash_x, dk_stage.smash_y, dk_stage.smash_tile, 0x0cu);
}

/* Fireballs use the horizontal control bits but reverse the two
 * vertical values. Their base position excludes the small bob in Y. */
enum { DK_FIRE_DESCEND = 4, DK_FIRE_ASCEND = 8 };

/* $32D6..333C. A pursuing fireball can wait at the top of a ladder
 * for 255 updates. The turn clock stays frozen during the wait. */
static void dk_fire_turn(dk_fireball_t *f)
{
    if (f->pursuit == 2u) {
        if (f->pause) {
            --f->pause;
            if (f->pause) {
                f->direction = 0u;
                return;
            }
            f->pursuit = 0u;
        } else if (f->reached_top) {
            f->reached_top = 0u;
            if (dk_stage.player.y >= f->base_y) {
                f->pause = 255u;
                f->direction = 0u;
                return;
            }
            f->pursuit = 0u;
        }
    }
    if (!f->turn_wait) {
        f->turn_wait = 43u;
        /* $331B clears direction before testing the random bit. */
        f->direction = (uint8_t)(dk_game.random & 1u);
    }
    --f->turn_wait;
}

/* $333D, $236E. Match both endpoints in the same column, including
 * broken ladders. The short platforms above the girders are excluded. */
static void dk_fire_ladder(dk_fireball_t *f)
{
    uint8_t i;
    uint8_t feet = (uint8_t)(f->base_y + 8u);
    if (f->direction >= DK_FIRE_DESCEND) {
        if (feet != f->ladder_end) return;
        if (f->direction == DK_FIRE_ASCEND && f->pursuit == 2u) f->reached_top = 1u;
        f->direction = 0u;
        return;
    }
    if (dk_game.screen != 4u && f->base_y < 0x59u) return;
    for (i = 0u; i < 21u; ++i) {
        if (f->base_x != dk_stage.ladder_x[i]) continue;
        if (feet == dk_stage.top[i]) {
            f->ladder_end = dk_stage.bottom[i];
            if (f->base_y < dk_stage.player.y) f->direction = DK_FIRE_DESCEND;
            return;
        }
        if (feet == dk_stage.bottom[i]) {
            f->ladder_end = dk_stage.top[i];
            f->direction = DK_FIRE_ASCEND;
            return;
        }
    }
}

/* $33AD, $298C. Look twelve pixels below the new position. A step
 * into empty space is undone, retaining this tick's sprite facing. */
static void dk_fire_walk(dk_fireball_t *f)
{
    uint8_t dx = 0xffu;
    uint8_t tile;
    if (f->direction == DK_RIGHT) {
        f->tile |= 0x80u;
        dx = 1u;
    } else {
        f->tile &= 0x7fu;
    }
    f->base_x += dx;
    if (dk_game.screen == 1u) f->base_y = dk_girder_y(f->base_x, f->base_y, dx);
    tile = EB_HW_TILE_READ(dk_cell(f->base_x, (uint8_t)(f->base_y + 12u)));
    if (tile < 0xb0u || (tile & 8u)) {
        f->direction = dx == 1u ? DK_LEFT : DK_RIGHT;
        f->base_x -= dx;
        if (dk_game.screen == 1u)
            f->base_y = dk_girder_y(f->base_x, f->base_y, (uint8_t)(0u - dx));
    } else if (f->base_x < 0x10u) {
        f->direction = DK_RIGHT;
    } else if (f->base_x >= 0xf0u) {
        f->direction = DK_LEFT;
    }
}

/* $320E, $33E7, $3409. Direction zero waits on a ladder check but
 * moves left on an ordinary step, including the step off a ladder. */
static void dk_fire_step(dk_fireball_t *f)
{
    uint8_t check_ladder = 1u;
    if (f->direction < DK_FIRE_DESCEND) {
        check_ladder = f->pursuit == 2u || !(dk_game.random & 3u);
        dk_fire_turn(f);
        if (check_ladder && !f->direction) return;
    }
    if (check_ladder) dk_fire_ladder(f);
    if (!f->sprite_wait) {
        f->sprite_wait = 2u;
        ++f->tile;
        if ((f->tile & 15u) == 15u) f->tile ^= 2u;
    } else {
        --f->sprite_wait;
    }
    if (f->direction < DK_FIRE_DESCEND) {
        dk_fire_walk(f);
    } else if (f->direction == DK_FIRE_ASCEND) {
        if (f->climb_wait) --f->climb_wait;
        else {
            f->climb_wait = 2u;
            --f->base_y;
        }
    } else {
        ++f->base_y;
    }
}

static void dk_roam(dk_fireball_t *f)
{
    static const uint8_t bob[18] = { /* $3A7A */
        0xffu, 0u, 0xffu, 0xffu, 0xfeu, 0xfeu, 0xfeu, 0xfeu, 0xfeu,
        0xfeu, 0xfeu, 0xfeu, 0xfeu, 0xfeu, 0xfeu, 0xffu, 0xffu, 0u
    };
    dk_fire_step(f);
    f->bob = f->bob ? (uint8_t)(f->bob - 1u) : 17u;
    f->x = f->base_x;
    f->y = (uint8_t)(f->base_y + bob[f->bob]);
}

/* $342C, $3A8C. A new fireball rises from the oil drum before it
 * starts choosing a direction. The table ends just before the $AA
 * marker. That tick advances X once more without changing Y. */
static const uint8_t dk_fire_arc[31] = {
    232u, 229u, 227u, 226u, 225u, 224u, 223u, 222u,
    221u, 221u, 220u, 220u, 220u, 220u, 220u, 220u,
    221u, 221u, 222u, 223u, 224u, 225u, 226u, 227u,
    228u, 229u, 231u, 233u, 235u, 237u, 240u
};

static void dk_launch(dk_fireball_t *f)
{
    uint8_t step = f->path_index;
    /* Both elevator enemies start on the board and never launch. */
    if (dk_game.screen == 3u) return;
    /* $34B9. On the rivet board, enter across from the player. Only
     * the first four pairs of each source table can be selected.
     * A reused slot retains its animation counters and bob phase. */
    if (dk_game.screen == 4u) {
        static const uint8_t entrance[16] = {
            0xeeu, 0xf0u, 0xdbu, 0xa0u, 0xe6u, 0xc8u, 0xd6u, 0x78u, /* $3AC4 */
            0x1bu, 0xc8u, 0x23u, 0xa0u, 0x2bu, 0x78u, 0x12u, 0xf0u  /* $3AD4 */
        };
        uint8_t i = (uint8_t)(dk_game.idle_counter & 6u);
        if (dk_stage.player.x & 0x80u) i += 8u;
        f->x = f->base_x = entrance[i];
        f->y = f->base_y = entrance[i + 1u];
        f->direction = f->launch = f->pause = 0u;
        return;
    }
    if (dk_game.screen == 2u) {
        /* $3478, $3AAC. The center drum launches toward the player's
         * half. Both arcs begin on the same pixel and last 24 steps. */
        static const uint8_t center_arc[23] = {
            128u, 123u, 120u, 118u, 116u, 115u, 114u, 113u,
            112u, 112u, 111u, 111u, 111u, 112u, 112u, 113u,
            114u, 115u, 116u, 117u, 118u, 119u, 120u
        };
        if (!step) {
            f->direction = (dk_stage.player.x & 0x80u) ? DK_RIGHT : DK_LEFT;
            f->x = f->direction == DK_RIGHT ? 0x7eu : 0x80u;
        }
        if (f->direction == DK_RIGHT) ++f->x;
        else --f->x;
        if (step < 23u) {
            f->y = center_arc[step];
            ++f->path_index;
            return;
        }
    } else {
        if (!step) f->x = 0x26u;
        ++f->x;
        if (step < 31u) {
            f->y = dk_fire_arc[step];
            ++f->path_index;
            return;
        }
    }
    f->bob = f->launch = f->direction = f->pause = 0u;
    f->base_x = f->x;
    f->base_y = f->y;
    f->path_index = 0u;
}

/* $30ED..31FF. The fireballs use a separate movement clock. On a
 * movement tick the first free slot takes the pending request.
 * A full set consumes the request. On conveyors the first vacancy
 * after reaching the difficulty limit ends the count early instead. */
static void dk_fireballs(void)
{
    uint8_t i, count = 0u;
    uint8_t frame = dk_game.frame;
    uint8_t difficulty = dk_stage.difficulty;
    if (difficulty < 2u) {
        if (!(frame & 1u)) return;
    } else if (difficulty == 2u) {
        if ((frame & 7u) >= 5u) return;
    } else if (difficulty < 5u) {
        if ((frame & 3u) == 3u) return;
    } else if ((frame & 7u) == 7u) return;

    for (i = 0u; i < 5u; ++i) {
        dk_fireball_t *f = &dk_stage.fireball[i];
        if (f->active) {
            ++count;
            f->color = dk_stage.motion.carrying ? 0u : 1u;
        } else if (dk_game.screen == 2u && count == difficulty) {
            break;
        } else if (dk_stage.fire_request) {
            ++count;
            f->active = f->launch = 1u;
            dk_stage.fire_request = 0u;
        }
    }
    if (i == 5u) dk_stage.fire_request = 0u;
    dk_stage.fire_count = count;
    if (!count && i == 5u) return;
    if (difficulty >= 3u && (dk_game.random & 3u) == 1u && frame == 1u) {
        dk_stage.fireball[1].pursuit = 2u;
        dk_stage.fireball[3].pursuit = 2u;
    }
    for (i = 0u; i < 5u; ++i) {
        dk_fireball_t *f = &dk_stage.fireball[i];
        if (!f->active) continue;
        if (f->launch) dk_launch(f);
        else dk_roam(f);
        EB_HW_SPRITE_WRITE(52u + i, f->x, f->y, f->tile, f->color);
    }
}

enum { DK_SPRING_BOUNCE = 1, DK_SPRING_FALL = 4 };

/* $2E04, $39AA. Each bounce runs for 24 vertical steps, followed
 * by a level step where the spring rebounds or drops down the shaft.
 * The initial X ranges from -8 to +7 and wraps as an unsigned byte. */
static void dk_springs(void)
{
    static const int8_t bounce_y[24] = {
        -3, -3, -3, -2, -2, -2, -2, -1, -1, 0, -1, 0,
         0,  1,  0,  1,  1,  2,  2,  2,  2, 3,  3, 3
    };
    uint8_t i;
    if (!(dk_stage.player.active & 1u)) return;
    for (i = 0u; i < 10u; ++i) {
        dk_spring_t *spring = &dk_stage.spring[i];
        if (!spring->active) {
            if (!(dk_stage.spring_request & 1u)) continue;
            dk_stage.spring_request = 0u;
            spring->active = 1u;
            spring->mode = DK_SPRING_BOUNCE;
            spring->x = (uint8_t)((dk_random() & 15u) + 0xf8u);
            spring->y = 0x50u;
            spring->path_index = 0u;
            /* The first draw is on the next tick. Reusing a slot
             * retains its last animation frame. */
            continue;
        }
        if (!(dk_game.frame & 15u)) spring->tile ^= 7u;
        if (spring->mode == DK_SPRING_FALL) {
            spring->y += 3u;
            if (spring->y >= 0xf8u) spring->active = spring->x = 0u;
        } else {
            spring->x += 2u;
            if (spring->path_index < 24u) {
                spring->y += bounce_y[spring->path_index];
                ++spring->path_index;
            } else {
                spring->path_index = 0u;
                /* The rebound shares the coin switch. On the last
                 * bounce the fall switch replaces it on the same tick. */
                if (spring->x < 0xb7u) {
                    dk_game.coin_sound = 3u;
                    EB_HW_AUDIO_COMMAND(DK_AUDIO_COIN, dk_game.coin_sound);
                } else {
                    spring->mode = DK_SPRING_FALL;
                    dk_game.coin_sound = 0u;
                    dk_game.fall_sound = 3u;
                    EB_HW_AUDIO_COMMAND(DK_AUDIO_FALL, dk_game.fall_sound);
                }
            }
        }
        EB_HW_SPRITE_WRITE(32u + i, spring->x, spring->y, spring->tile, 0u);
    }
}

/* $2523..2590. A pie request waits for the launch delay and the first
 * vacant slot. Only the middle belt can consume a second random byte. */
static void dk_launch_pie(void)
{
    uint8_t i;
    if (dk_stage.pie_delay) {
        --dk_stage.pie_delay;
        return;
    }
    if (!dk_stage.pie_request) return;
    for (i = 0u; i < 6u; ++i) {
        dk_object_t *pie = &dk_stage.pie[i];
        if (pie->active & 1u) continue;
        if (dk_random() < 0x60u || dk_stage.fixtures[DK_MIDDLE_DIRECTION] == 1u) {
            pie->y = 0xccu;
            pie->x = (dk_stage.fixtures[DK_BOTTOM_DIRECTION] & 0x80u) ? 0xf8u : 7u;
        } else {
            pie->y = 0x7cu;
            pie->x = dk_random() < 0x68u ? 0xf8u : 7u;
        }
        pie->active = 1u;
        pie->width = 8u;
        pie->height = 3u;
        dk_stage.pie_delay = 124u;
        dk_stage.pie_request = 0u;
        /* $258F decrements through HL. The random draw left it at
         * the idle counter, so the delay keeps all 124 ticks. */
        --dk_game.idle_counter;
        return;
    }
}

/* $24EA, $2591. Pies move with the previous tick's belt deltas.
 * Retire them at the center drum or beyond the two screen edges. */
static void dk_pies(void)
{
    uint8_t i;
    dk_launch_pie();
    for (i = 0u; i < 6u; ++i) {
        dk_object_t *pie = &dk_stage.pie[i];
        if (!pie->active) continue;
        if ((uint8_t)(pie->x + 7u) < 14u || (pie->y == 0x7cu && pie->x == 0x80u)) {
            pie->active = pie->x = 0u;
            dk_hide_sprite((uint8_t)(46u + i));
            continue;
        }
        if (pie->y != 0x7cu) pie->x += dk_stage.belt_bottom;
        else if (pie->x < 0x80u) pie->x += dk_stage.belt_left;
        else pie->x += dk_stage.belt_right;
        EB_HW_SPRITE_WRITE(46u + i, pie->x, pie->y, pie->tile, pie->color);
    }
}

/* $2DDB. Request the next fireball and pie after movement. Conveyors
 * halve the interval compared with rivets at the same difficulty. */
static void dk_request_fireball(void)
{
    uint8_t mask = 0u;
    uint8_t difficulty = dk_stage.difficulty;
    if (!(dk_stage.player.active & 1u)) return;
    if (dk_game.screen == 2u) difficulty += 2u;
    if (difficulty >= 7u) mask = 0x1fu;
    else if (difficulty >= 5u) mask = 0x3fu;
    else if (difficulty >= 3u) mask = 0x7fu;
    else if (difficulty) mask = 0xffu;
    if (!(dk_game.frame & mask)) dk_stage.fire_request = dk_stage.pie_request = 1u;
}

/* $19DA. Collection requires an exact match with the prize center.
 * The popup task hides the corresponding sprite on the following tick. */
static void dk_collect_prize(void)
{
    uint8_t i;
    for (i = 0u; i < 3u; ++i) {
        if (dk_stage.player.x != dk_stage.prize_x[i]) continue;
        if (dk_stage.player.y != dk_prizes()[i * 4u + 3u]) return;
        dk_stage.collected_prize = i;
        dk_stage.popup_kind = 0u;
        dk_stage.popup_phase = 1u;
        return;
    }
}

/* $197A. Keep the original order. Motion precedes throws, and the
 * foreground processes each bonus request after the interrupt returns. */
static void dk_play_frame(void)
{
    dk_popup_tick();
    if (dk_stage.smashing) {
        dk_smash_tick();
        return;
    }
    dk_move_player();
    if (dk_game.screen == 1u) {
        dk_barrels();
        if (dk_stage.player.active) {
            dk_throw_tick();
            dk_choose_throw();
        }
    }
    dk_fireballs();
    if (dk_game.screen == 3u) dk_springs();
    if (dk_game.screen == 2u) dk_pies();
    if (dk_game.screen == 2u || dk_game.screen == 4u) dk_request_fireball();
    dk_hammer_tick();
    if (dk_game.screen == 2u) dk_moving_ladders();
    if (dk_game.screen == 4u) dk_remove_rivet();
    dk_test_support();
    if (dk_game.screen == 3u) dk_lift_tick();
    if (dk_game.screen == 2u) dk_conveyors();
    if (dk_game.screen != 1u) dk_collect_prize();
    dk_help_tick();
    if (!DK_INVINCIBLE) dk_player_contact();
    dk_hammer_contact();
    dk_end_play();
}

/* $30BD. Both death and the board exit hide the moving objects. */
static void dk_hide_hazards(void)
{
    uint8_t slot;
    for (slot = 20u; slot < 22u; ++slot) dk_hide_sprite(slot);
    for (slot = 32u; slot < 42u; ++slot) dk_hide_sprite(slot);
    for (slot = 46u; slot < 57u; ++slot) dk_hide_sprite(slot);
    for (slot = 67u; slot < 72u; ++slot) dk_hide_sprite(slot);
}

/* $3A65. Each entry selects a board. After the first four levels the
 * six entries from $3A73 repeat. */
static const uint8_t dk_boards[20] = {
    1u, 4u, 1u, 3u, 4u, 1u, 2u, 3u, 4u, 1u, 2u, 1u, 3u, 4u,
    1u, 2u, 1u, 3u, 1u, 4u
};

/* $178E, $193D. The last board of each level also resets the height
 * counter and allows the victory music to finish before the next card. */
static void dk_advance_board(uint8_t level_done)
{
    ++dk_game.active.stage_index;
    if (dk_game.active.stage_index == 20u) dk_game.active.stage_index = 14u;
    dk_game.screen = dk_boards[dk_game.active.stage_index];
    if (level_done) {
        ++dk_game.active.level;
        dk_game.active.height = 0u;
    }
    dk_enqueue(DK_BONUS, 0u);
    dk_stage.clear_phase = 0u;
    dk_game.wait_high = level_done ? 224u : 48u;
    dk_game.phase = 8u;
}

/* $3A1F. The inverted group already has its final horizontal positions. */
static const uint8_t dk_falling_pose[40] = {
    0x73u, 0xa7u, 0x88u, 0x60u, 0x8bu, 0x27u, 0x88u, 0x60u,
    0x7fu, 0x25u, 0x88u, 0x60u, 0x00u, 0x70u, 0x88u, 0x68u,
    0x7fu, 0x24u, 0x87u, 0x70u, 0x74u, 0x29u, 0x88u, 0x6cu,
    0x00u, 0x70u, 0x88u, 0x68u, 0x8au, 0xa9u, 0x88u, 0x6cu,
    0x00u, 0x70u, 0x88u, 0x68u, 0x00u, 0x70u, 0x8au, 0x68u
};

/* $1826, $3A47. Four five-row strips collapse into the four stacked
 * beams. The fifth strip moves only when the falling group lands. */
static void dk_collapse_rivets(uint8_t landing)
{
    uint8_t row;
    uint16_t at;
    for (at = 0x120u; at <= 0x2c0u; at += 32u) {
        if (landing) {
            for (row = 6u; row < 11u; ++row) EB_HW_TILE_WRITE(at + row, 0x10u);
            EB_HW_TILE_WRITE(at + 11u, 0xb0u);
        } else {
            for (row = 11u; row < 31u; ++row) EB_HW_TILE_WRITE(at + row, 0x10u);
            if (at != 0x120u && at != 0x2c0u) {
                for (row = 27u; row < 31u; ++row) EB_HW_TILE_WRITE(at + row, 0xb0u);
            }
        }
    }
}

/* $1641, $17B6..196A. The last rivet may still have a score popup.
 * Finish its animation even though ordinary gameplay has stopped. */
static void dk_rivet_clear(void)
{
    uint8_t left, image;
    dk_hide_hazards();
    dk_popup_tick();
    switch (dk_stage.clear_phase) {
    case 0:
        dk_silence();
        dk_game.tune = 14u;
        dk_game.tune_ticks = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
        EB_HW_TILE_WRITE(0x223u, 0x10u);
        EB_HW_TILE_WRITE(0x243u, 0x0fu);
        EB_HW_TILE_WRITE(0x263u, 0x0eu);
        EB_HW_TILE_WRITE(0x183u, 0x0du);
        EB_HW_TILE_WRITE(0x1a3u, 0x0cu);
        EB_HW_TILE_WRITE(0x1c3u, 0x0bu);
        dk_collapse_rivets(0u);
        dk_set_pose(dk_standing_pose);
        dk_move_group(0u, 0x44u);
        dk_pose[5] = 0x13u;
        DK_COMMIT_POSE(1u);
        dk_game.wait_high = 32u;
        dk_stage.help_tick = 128u;
        break;
    case 1:
        if (--dk_game.wait_high) return;
        break;
    case 2:
        ++dk_stage.help_tick;
        if (dk_stage.help_tick & 7u) return;
        if (dk_stage.help_tick == 0u) dk_set_pose(dk_standing_pose);
        else if (dk_stage.help_tick & 8u) dk_set_pose(dk_help_left);
        else dk_set_pose(dk_help_right);
        dk_move_group(0u, 0x44u);
        if (dk_stage.help_tick) return;
        dk_game.wait_high = 32u;
        break;
    case 3:
        if (--dk_game.wait_high) return;
        dk_set_pose(dk_falling_pose);
        dk_game.fall_sound = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_FALL, dk_game.fall_sound);
        break;
    case 4:
        dk_move_group(3u, 1u);
        if (dk_pose[27] != 0xd0u) return;
        dk_pose[25] = 0x20u;
        DK_COMMIT_POSE(6u);
        EB_HW_SPRITE_WRITE(73u, 0x7fu, 0xd8u, 0x39u, 1u);
        dk_collapse_rivets(1u);
        dk_pose[3] += 40u;
        dk_pose[7] += 40u;
        DK_COMMIT_POSE(0u);
        DK_COMMIT_POSE(1u);
        dk_game.climb_tick = 0u;
        dk_game.impact = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_IMPACT, dk_game.impact);
        break;
    case 5:
        /* The zero counter wraps for the 256-tick recovery. */
        if (!--dk_game.climb_tick) {
            dk_advance_board(1u);
            return;
        }
        if (dk_game.climb_tick & 7u) return;
        image = (dk_game.climb_tick & 8u) ? 0xb9u : 0x39u;
        EB_HW_SPRITE_WRITE(73u, 0x7fu, 0xd8u, image, 1u);
        /* $3009 with direction zero cycles through three face tiles. */
        if (dk_pose[25] == 0x22u) dk_pose[25] = 0x20u;
        else ++dk_pose[25];
        DK_COMMIT_POSE(6u);
        left = dk_stage.player.x < 0x80u;
        if (dk_game.climb_tick == 0xe0u) {
            EB_HW_SPRITE_WRITE(19u, left ? 0x5fu : 0x9fu, 0x50u,
                               left ? 0x80u : 0u, dk_stage.player.color);
        } else if (dk_game.climb_tick == 0xc0u) {
            dk_game.tune = (dk_game.active.level & 1u) ? 12u : 5u;
            dk_game.tune_ticks = 3u;
            EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
            EB_HW_SPRITE_WRITE(72u, left ? 0x6fu : 0x8fu, 0x40u, 0x76u, 9u);
        }
        return;
    }
    ++dk_stage.clear_phase;
}

/* $16BB. Steer the top belt toward the ladder. At X=$5A..5C
 * the climb can start without another belt movement. */
static uint8_t dk_belt_to_ladder(void)
{
    uint8_t x = dk_pose[16];
    dk_stage.fixtures[DK_TOP_WAIT] = 0u;
    if (x < 0x5au) {
        if (dk_stage.belt_top & 0x80u) dk_stage.fixtures[DK_TOP_WAIT] = 1u;
    } else if (x >= 0x5du) {
        if (!(dk_stage.belt_top & 0x80u)) dk_stage.fixtures[DK_TOP_WAIT] = 1u;
    } else return 1u;
    dk_top_belt();
    dk_move_group(0u, dk_stage.belt_top);
    return 0u;
}

/* $1615..17B5. Three boards share the climb. The conveyors replace
 * the two timed poses with a variable wait for the top belt. */
static void dk_climb_clear(void)
{
    uint8_t at, visible, step = dk_stage.clear_phase;
    dk_hide_hazards();
    if (dk_game.screen == 2u && step) ++step;
    switch (step) {
    case 0:
        dk_silence();
        EB_HW_SPRITE_WRITE(72u, 0x80u, 0x20u, 0x76u, 9u);
        dk_pose[5] = 0x13u;
        DK_COMMIT_POSE(1u);
        EB_HW_TILE_WRITE(0x1c4u, 0x10u);
        EB_HW_TILE_WRITE(0x1e4u, 0x0fu);
        EB_HW_TILE_WRITE(0x204u, 0x0eu);
        dk_game.tune = 7u;
        dk_game.tune_ticks = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_TUNE, dk_game.tune);
        at = (uint8_t)(dk_pose[16] - 0x3bu);
        dk_set_pose(dk_standing_pose);
        if (dk_game.screen == 2u) dk_move_group(0u, at);
        else {
            if (dk_game.screen == 1u) dk_move_group(3u, 0xfcu);
            dk_game.wait_high = 32u;
        }
        break;
    case 1:
        if (--dk_game.wait_high) return;
        dk_set_pose(dk_throw_poses);
        if (dk_game.screen == 3u) dk_move_group(3u, 4u);
        dk_game.wait_high = 32u;
        break;
    case 2:
        if (dk_game.screen == 2u) {
            if (!dk_belt_to_ladder()) return;
        } else if (--dk_game.wait_high) return;
        dk_set_pose(dk_climbing_pose);
        dk_pose[12] = 0x66u;
        dk_pose[36] = dk_pose[44] = 0u;
        dk_game.climb_tick = 0u;
        if (dk_game.screen == 1u) dk_move_group(3u, 0xfcu);
        else {
            DK_COMMIT_POSE(3u);
            DK_COMMIT_POSE(9u);
            DK_COMMIT_POSE(11u);
        }
        break;
    case 3:
        dk_climb();
        if (dk_pose[19] >= 0x2cu) return;
        /* The captive rejoins the climbing group. Split the heart. */
        dk_pose[0] = dk_pose[4] = dk_pose[12] = 0u;
        dk_pose[36] = 0x6bu;
        dk_pose[44] = 0x6au;
        DK_COMMIT_POSE(0u);
        DK_COMMIT_POSE(1u);
        DK_COMMIT_POSE(3u);
        DK_COMMIT_POSE(9u);
        DK_COMMIT_POSE(11u);
        EB_HW_SPRITE_WRITE(72u, 0x80u, 0x20u, 0x77u, 9u);
        break;
    case 4:
        dk_climb();
        /* Hide each sprite as its center crosses the top margin. */
        visible = 0u;
        for (at = 8u; at < 48u; at += 4u) {
            if (dk_pose[at + 3u] < 0x19u) {
                dk_pose[at] = 0u;
                DK_COMMIT_POSE(at >> 2);
            }
            visible |= dk_pose[at];
        }
        if (visible) return;
        dk_game.wait_high = 64u;
        break;
    case 5:
        if (--dk_game.wait_high) return;
        dk_advance_board(0u);
        return;
    }
    ++dk_stage.clear_phase;
}

/* $127C. The picture rotates independently of the player record.
 * After the initial pause, alternate the facing and palette flips,
 * then hold the final pose for 128 ticks. */
static void dk_death(void)
{
    uint8_t slot;
    dk_popup_tick();
    if (--dk_game.wait_high) return;
    if (!dk_stage.death_phase) {
        dk_hide_hazards();
        dk_stage.death_tile = (uint8_t)((dk_stage.player.tile & 0x80u) | 0x78u);
        dk_stage.death_color = dk_stage.player.color;
        dk_stage.death_phase = 1u;
        dk_stage.spins = 13u;
        dk_game.wait_high = 8u;
        dk_game.death_sound = 3u;
        EB_HW_AUDIO_COMMAND(DK_AUDIO_DEATH, dk_game.death_sound);
    } else if (dk_stage.death_phase == 1u) {
        if (--dk_stage.spins) {
            if (dk_stage.death_tile & 1u) {
                dk_stage.death_tile ^= 0x80u;
                dk_stage.death_color ^= 0x80u;
            }
            dk_stage.death_tile ^= 1u;
            dk_game.wait_high = 8u;
        } else {
            dk_stage.death_tile = (uint8_t)((dk_stage.death_tile & 0x80u) | 0x7au);
            dk_stage.death_phase = 2u;
            dk_game.wait_high = 128u;
        }
    } else {
        dk_hide_sprite(19u);
        for (slot = 22u; slot < 28u; ++slot) dk_hide_sprite(slot);
        dk_game.phase += dk_game.turn ? 2u : 1u;
        dk_game.wait_high = 1u;
        return;
    }
    EB_HW_SPRITE_WRITE(19u, dk_stage.player.x, dk_stage.player.y,
                       dk_stage.death_tile, dk_stage.death_color);
}

/* $13CA. The original bubbles a 25-byte display record up from the
 * bottom of the table. An equal score moves ahead of the older one.
 * Keep the owner attached until both players have finished. */
static void dk_rank_score(void)
{
    uint32_t score = dk_game.score[dk_game.turn];
    uint8_t row = 4u;
    if (score < dk_ranks[row].score) return;
    while (row && score >= dk_ranks[row - 1u].score) {
        dk_ranks[row] = dk_ranks[row - 1u];
        --row;
    }
    dk_ranks[row].score = score;
    dk_ranks[row].pending = dk_game.turn ? 3u : 1u;
    dk_ranks[row].name[0] = 0x10u;
    dk_ranks[row].name[1] = 0x10u;
    dk_ranks[row].name[2] = 0x10u;
}

/* $12F2..138E. Preserve board and height across a handoff. A retry
 * without a handoff skips the opening and the PLAYER n card. */
static void dk_retry(void)
{
    uint16_t at;
    uint8_t column, row;
    dk_silence();
    dk_game.active.new_game = 0u;
    --dk_game.active.lives;
    dk_game.saved[dk_game.turn] = dk_game.active;
    if (dk_game.active.lives) {
        if (dk_game.turn ? dk_game.saved[0].lives : dk_game.two_player)
            dk_game.phase = 23u;
        else dk_game.phase = 8u;
        return;
    }

    dk_rank_score();
    /* $1826. Clear fourteen columns behind the game-over caption. */
    at = 0x2d4u;
    if (dk_game.two_player) {
        dk_enqueue(DK_TEXT, (uint8_t)(2u + dk_game.turn));
        --at;
    }
    for (column = 0u; column < 14u; ++column) {
        for (row = 0u; row < 5u; ++row) EB_HW_TILE_WRITE(at + row, 0x10u);
        at -= 32u;
    }
    dk_enqueue(DK_TEXT, 0u);
    dk_game.wait_high = 192u;
    dk_game.phase = (uint8_t)(16u + dk_game.turn);
}

/* $141E. Scan for player one before player two, even if player two
 * placed higher. A later score can have pushed the first off the list. */
static void dk_check_rankings(void)
{
    uint8_t owner, row, id;
    dk_draw_credits();
    if (--dk_game.wait_high) return;
    dk_clear_field();
    dk_game.turn = dk_game.score_player = 0u;
    for (owner = 1u; owner <= 3u; owner += 2u) {
        for (row = 0u; row < 5u; ++row) {
            if (dk_ranks[row].pending != owner) continue;
            dk_entry.row = row;
            dk_game.turn = dk_game.score_player = (uint8_t)(owner >> 1);
            dk_game.phase = 21u;
            for (id = 0x0du; id <= 0x18u; ++id) dk_enqueue(DK_TEXT, id);
            return;
        }
    }
    dk_game.mode = DK_ATTRACT;
    dk_game.no_credits = 1u;
    dk_game.phase = 0u;
}

/* $15FA, $360F. A single ring of thirty choices spans three rows.
 * Left and right cross row boundaries as well as wrapping at the ends. */
static void dk_name_cursor(void)
{
    uint8_t column = dk_entry.cursor;
    uint8_t y = 0x5cu;
    while (column >= 10u) {
        column -= 10u;
        y += 16u;
    }
    EB_HW_SPRITE_WRITE(29u, (uint8_t)(0x3bu + (column << 4)), y, 0x72u, 0x0cu);
}

/* $15C6. Three editable letters sit at the start of the name field.
 * Show the completed table for 128 frames before looking for another
 * player. The second scan also handles a coin inserted during entry. */
static void dk_register_name(void)
{
    uint8_t i;
    uint8_t row = dk_entry.row;
    dk_ranks[row].pending = 0u;
    for (i = 0u; i < 3u; ++i)
        dk_ranks[row].name[i] = EB_HW_TILE_READ(0x1e8u - (uint16_t)i * 32u);
    dk_game.wait_high = 128u;
    dk_game.phase = 20u;
    for (i = 0x14u; i <= 0x18u; ++i) dk_enqueue(DK_TEXT, i);
    dk_enqueue(DK_TEXT, 0x1au);
}

/* $1486..15F9. The first frame also counts toward the 62-tick
 * second. Jump is edge triggered. Holding a direction repeats every
 * ten frames, releasing it arms an immediate step on the next press. */
static void dk_enter_initials(void)
{
    uint8_t seconds, tens, repeat;
    dk_draw_credits();
    if (!dk_game.wait_high) {
        dk_game.palette = 0u;
        dk_game.wait_high = 1u;
        dk_entry.repeat = 10u;
        dk_entry.hidden = 0u;
        dk_entry.blink = 16u;
        dk_entry.seconds = 30u;
        dk_entry.ticks = 62u;
        dk_entry.cursor = dk_entry.length = 0u;
        dk_name_cursor();
    }
    if (!--dk_entry.ticks) {
        dk_entry.ticks = 62u;
        if (!--dk_entry.seconds) {
            dk_register_name();
            return;
        }
        seconds = dk_entry.seconds;
        tens = 0u;
        while (seconds >= 10u) {
            ++tens;
            seconds -= 10u;
        }
        EB_HW_TILE_WRITE(0x152u, seconds);
        EB_HW_TILE_WRITE(0x172u, tens);
    }

    repeat = dk_entry.repeat;
    dk_entry.repeat = 10u;
    if (dk_game.input & DK_JUMP_EDGE) {
        if (dk_entry.cursor == 29u) {
            dk_register_name();
            return;
        }
        if (dk_entry.cursor == 28u) {
            if (dk_entry.length) --dk_entry.length;
            EB_HW_TILE_WRITE(0x1e8u - (uint16_t)dk_entry.length * 32u, 0x10u);
        } else if (dk_entry.length < 3u) {
            EB_HW_TILE_WRITE(0x1e8u - (uint16_t)dk_entry.length * 32u,
                             (uint8_t)(0x11u + dk_entry.cursor));
            ++dk_entry.length;
        }
    } else if (!(dk_game.input & (DK_RIGHT | DK_LEFT))) {
        dk_entry.repeat = 1u;
    } else if (--repeat) {
        dk_entry.repeat = repeat;
    } else {
        if (dk_game.input & DK_LEFT) {
            if (!dk_entry.cursor) dk_entry.cursor = 30u;
            --dk_entry.cursor;
        } else if (++dk_entry.cursor == 30u) dk_entry.cursor = 0u;
        dk_name_cursor();
    }

    /* The blink uses six blank score digits from the power-on table. */
    if (!--dk_entry.blink) {
        dk_entry.blink = 16u;
        dk_entry.hidden ^= 1u;
        dk_write_digits(0x254u + dk_entry.row * 2u,
                        dk_entry.hidden ? 0xaaaaaau : dk_ranks[dk_entry.row].score);
    }
}

/* $123C. The life counter excludes the player now on the board. */
static void dk_spawn(void)
{
    if (--dk_game.wait_high != 0u) return;
    dk_place_player();
    ++dk_game.phase;
    dk_enqueue(DK_SHOW_LIVES, 1u);
}

/* $1977, $21D1..2206. The demo supplies already decoded controls. It
 * emits a step before testing the old timer, so each delay belongs to
 * the following step. The first jump consequently lasts one tick.
 * Long runs can continue past the last explicit jump at $21ED. Keep
 * the observed input bytes and delays from those adjacent reads here,
 * including unused bits in $6010, without reading beyond a C array. */
static void dk_demo_input(void)
{
    static const uint8_t controls[19] = {
        DK_JUMP_EDGE, DK_RIGHT, DK_UP, DK_LEFT,
        DK_JUMP_EDGE | DK_LEFT, DK_LEFT, DK_JUMP_EDGE | DK_LEFT, DK_RIGHT,
        DK_JUMP_EDGE | DK_RIGHT, DK_LEFT, DK_RIGHT, DK_LEFT,
        DK_UP, DK_UP, DK_JUMP_EDGE, 0xd1u, 0x21u, 0x63u, 0x07u
    };
    static const uint8_t next_delay[19] = {
        254u, 192u, 80u, 16u, 96u, 16u, 202u, 16u,
        255u, 56u, 128u, 255u, 128u, 96u, 17u, 33u, 204u, 126u, 131u
    };
    uint8_t step = dk_stage.demo_step;
    if (step >= 19u) return;
    dk_game.input = controls[step];
    if (dk_stage.demo_ticks) {
        --dk_stage.demo_ticks;
    } else {
        dk_stage.demo_ticks = next_delay[step];
        ++dk_stage.demo_step;
    }
}

/* $073C..0794. A credit takes precedence over every demo frame. */
static void dk_attract(void)
{
    if (dk_game.credits) {
        dk_game.phase = 0u;
        dk_game.mode = DK_WAIT_START;
        return;
    }
    switch (dk_game.phase) {
    case 0:
        dk_enqueue(DK_TEXT, 0x1bu);
        dk_enqueue(DK_TEXT, 0x1cu);
        dk_rankings();
        dk_draw_prices();
        dk_game.wait_high = 2u;
        dk_game.phase = 1u;
        break;
    case 1:
        if (--dk_game.wait_low || --dk_game.wait_high) return;
        dk_game.screen = 1u;
        dk_game.active.level = dk_game.active.lives = 1u;
        dk_setup_board();
        break;
    case 2: dk_spawn(); break;
    case 3:
        dk_demo_input();
        dk_play_frame();
        break;
    case 4: dk_death(); break;
    case 5:
        dk_clear_field();
        dk_game.phase = 6u;
        break;
    case 6: dk_title(); break;
    case 7:
        if (!--dk_game.wait_low && !--dk_game.wait_high) dk_game.phase = 0u;
        break;
    }
}

/* $0986..0A75. Restore the current player before the opening. */
static void dk_prepare_turn(void)
{
    switch (dk_game.phase) {
    case 0:
        dk_clear_screen();
        dk_silence();
        dk_game.phase = dk_game.turn == 0u ? 1u : 3u;
        break;
    case 1:
    case 3:
        dk_game.active = dk_game.saved[dk_game.turn];
        dk_game.screen = dk_boards[dk_game.active.stage_index];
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
        dk_game.palette = 0u;
        dk_draw_up(2u);
        dk_enqueue(DK_TEXT, dk_game.phase == 2u ? 2u : 3u);
        dk_enqueue(DK_SHOW_SCORE, 1u);
        dk_game.phase = 5u;
        break;
    case 5:
        dk_enqueue(DK_TEXT, 4u);
        dk_enqueue(DK_SHOW_SCORE, 2u);
        dk_enqueue(DK_SHOW_SCORE, 0u);
        dk_enqueue(DK_SHOW_LIVES, 0u);
        dk_draw_up(1u);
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
    case 10: dk_board_ready(); break;
    case 11: dk_spawn(); break;
    case 12: dk_play_frame(); break;
    case 13: dk_death(); break;
    case 14:
    case 15: dk_retry(); break;
    case 16:
    case 17:
        /* $138F. The score check consumes the restored tick. */
        if (--dk_game.wait_high) return;
        dk_game.wait_high = 1u;
        dk_game.phase = dk_game.saved[dk_game.turn ^ 1u].lives ? 23u : 20u;
        break;
    case 18:
    case 19:
        dk_game.turn ^= 1u;
        dk_game.score_player = dk_game.turn;
        dk_game.phase = 0u;
        break;
    case 20: dk_check_rankings(); break;
    case 21: dk_enter_initials(); break;
    case 22:
        if (dk_game.screen == 4u) dk_rivet_clear();
        else dk_climb_clear();
        break;
    case 23: /* $196B. One blank field precedes the input change. */
        dk_clear_screen();
        dk_game.phase = (uint8_t)(18u + dk_game.turn);
        break;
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
        if (dk_game.footstep != 0u) --dk_game.footstep;
        if (dk_game.jump_sound != 0u) --dk_game.jump_sound;
        if (dk_game.fall_sound != 0u) --dk_game.fall_sound;
        if (dk_game.death_sound != 0u) --dk_game.death_sound;
        if (dk_game.reward_sound != 0u) --dk_game.reward_sound;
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

static void dk_draw_score(uint8_t id)
{
    uint16_t at = id == 0u ? 0x2e1u : (id == 1u ? 0x081u : 0x1a1u);
    dk_write_digits(at, id == 2u ? dk_game.high_score : dk_game.score[id]);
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
        uint8_t time = dk_stage.time_limit, tens = 0u, i = 0u;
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

/* $02BD..0306. Process one queued command. */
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
    case DK_SHOW_CREDITS:
        if (dk_game.no_credits) dk_draw_credits();
        break;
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

/* $02D1, $037F, $03A2. The queue may empty several times between
 * interrupts. Only the first idle pass advances the board clocks. */
static void dk_foreground(void)
{
    uint8_t old, tile;
    if (dk_stage.last_frame == dk_game.frame) return;
    dk_stage.last_frame = dk_game.frame;

    /* Count from the first pass, then raise difficulty every 2048 frames.
     * Both counters and the sum wrap as bytes before the cap is applied. */
    old = dk_stage.difficulty_divider;
    ++dk_stage.difficulty_divider;
    if (!old) {
        old = dk_stage.difficulty_period;
        ++dk_stage.difficulty_period;
        if (!(old & 7u)) {
            uint8_t difficulty = (uint8_t)(dk_game.active.level + (old >> 3));
            dk_stage.difficulty = difficulty > 5u ? 5u : difficulty;
        }
    }

    /* The oil drum runs every fourth active frame on boards one and two.
     * The displayed flame changes, but the object's base tile stays put. */
    if (((dk_game.screen - 1u) & 7u) >= 2u ||
        !(dk_stage.player.active & 1u) || (dk_stage.smashing & 1u)) return;
    --dk_stage.oil_delay;
    if (dk_stage.oil_delay) return;
    dk_stage.oil_delay = 4u;
    if (!(dk_stage.ignite & 1u)) return;
    dk_stage.oil.width = 2u;
    dk_stage.oil.height = (uint8_t)(dk_stage.ignite & 2u);
    tile = (uint8_t)(0x40u + dk_stage.oil.height);
    if (!(dk_game.idle_counter & 1u)) ++tile;
    dk_flame_image(tile);

    /* Sixteen high flame updates queue one fireball for the interrupt.
     * The lower flame first appears on the next oil update. */
    if (dk_stage.oil.height) {
        --dk_stage.oil_ticks;
        if (dk_stage.oil_ticks) return;
        dk_stage.ignite = 1u;
        dk_stage.fire_request = 1u;
    }
    dk_stage.oil_ticks = 16u;
}

/* $0315. The active score label blinks once per 32 frames. While
 * waiting for a coin, RST $08 leaves the rankings and demo alone. */
static void dk_blink_up(void)
{
    uint8_t player = dk_game.score_player;
    if (dk_game.no_credits || (dk_game.frame & 15u)) return;
    if (dk_game.frame & 16u) {
        uint16_t at = player ? 0x0e0u : 0x340u;
        EB_HW_TILE_WRITE(at, 0x10u);
        EB_HW_TILE_WRITE(at - 32u, 0x10u);
        EB_HW_TILE_WRITE(at - 64u, 0x10u);
        if (!dk_game.two_player) return;
        player ^= 1u;
    }
    dk_draw_up((uint8_t)(player + 1u));
}

/* $02C7..02D0, $0350. Call for each foreground idle pass. The original
 * tests exactly the two thousands digits, ignoring the hundred-thousands. */
void dk_idle(void)
{
    uint8_t thousands = (uint8_t)(dk_game.score[dk_game.score_player] >> 12);
    dk_blink_up();
    if (dk_game.active.extra_life == 0u && thousands >= dk_game.bonus_thousands) {
        dk_game.active.extra_life = 1u;
        ++dk_game.active.lives;
        dk_draw_lives(1u); /* $037C still has A=1, excluding the current life. */
    }
    ++dk_game.idle_counter;
    dk_foreground();
}
