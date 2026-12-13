/* Donkey Kong Jr. (Nintendo, 1982), main CPU turn, player movement and foreground work.
 * Addresses mark the original operations for comparison with local listings.
 */
#include <stdint.h>
#include <cc8b.h>
#include <cc8b_hw.h>

enum {
    DKJR_SPAWN = 11, DKJR_PLAY = 12, DKJR_LOST = 13,
    DKJR_RIGHT = 1, DKJR_LEFT = 2, DKJR_UP = 4, DKJR_DOWN = 8,
    DKJR_JUMP = 16, DKJR_JUMP_EDGE = 128,
    DKJR_SHOW_CREDITS = 4, DKJR_SHOW_LIVES = 6,
    DKJR_EFFECTS = 7, DKJR_AUX_GATE = 7, DKJR_TUNE = 8,
    DKJR_TUNE_GATE = 9, DKJR_MUSIC = 10, DKJR_STEP_VOICE = 11
};

/* Display bindings and state layout. The default sparse outputs keep their
 * original positions for comparison. A target writer owns its output instead,
 * so the corresponding fields take no space in the game record. */
typedef struct {
    uint8_t x, code, palette, y;
} dkjr_sprite_t;

/* Velocities are signed 8.8 bit patterns. The board stores the integer
 * byte first and adds the two fractions before propagating carry. */
typedef struct {
    uint8_t whole, fraction;
} dkjr_velocity_t;

typedef struct {
    uint8_t active, x, y, pose, palette, timer;  /* $6200,03,05,07,08,0F */
    uint8_t stride, x_fraction, y_fraction;      /* $6202,04,06 */
    uint8_t previous_x, previous_y;             /* $620B..0C */
    uint8_t takeoff_y;                          /* $620E */
    dkjr_velocity_t horizontal, lift;            /* $6210..13 */
    uint8_t flight_ticks, climbing, airborne;    /* $6214..16 */
    uint8_t jump_locked, saved_lock;            /* $6217..18 */
    uint8_t recovery_ticks, descending;         /* $621E..1F */
    uint8_t long_fall;                          /* $6220 */
    uint8_t launch_platform;                    /* $6A8A, image at takeoff */
    uint8_t ground_blocked, platform_ready;     /* $6A8D..8E */
    uint8_t riding_platform;                    /* $6398 */
    uint8_t jump_grip, grip_blocked;            /* $6A8C, $6AA2 */
} dkjr_player_t;

typedef struct {
    uint8_t cabinet_mode;                       /* $6005, 1 in the demo */
    uint8_t wait, phase, stage;                 /* $6009, $600A, $6227 */
#ifndef EB_HW_SPRITE_WRITE
    dkjr_sprite_t first, second;                /* $694C, $6954 */
#endif
    uint8_t write_offset, read_offset;          /* $60B0..B1 minus $C0 */
    uint8_t tasks[64];                          /* $60C0..FF, kind then parameter */
    uint8_t no_credit, lives, level;            /* $6007, $6228..29 */
#ifndef EB_HW_TILE_WRITE
    uint8_t life_tiles[7];                      /* $74E2, $74C2, ... $7422 */
#endif
    uint8_t score_player, bonus, awarded;       /* $600D, $6021, $622D */
    uint8_t scores[9];                         /* $60B2..BA, P1/P2/high BCD */
#ifndef EB_HW_TILE_WRITE
    uint8_t score_tiles[18];                   /* $7781/$7521/$7641 down by $20 */
#endif
    uint8_t two_player;                         /* $600F */
#ifndef EB_HW_TILE_WRITE
    uint8_t labels[6];                          /* $7740/$74E0 down by $20 */
#endif
    uint8_t idle_counter, frame, last_frame;   /* $6019..1A, $6383 */
    uint8_t divider, period, speed;            /* $6384, $6381, $6380 */
    uint8_t paused, delay, mode, remaining;    /* $6350, $62B8..BA */
    uint8_t signal, step_x, step_y, code;      /* $63A0, $66A9..AA, $6A29 */
    uint8_t random, input, held;                /* $6018, $6010..11 */
    uint8_t turn, upright;                     /* $600E, $6026 */
    uint8_t credits, coins, coin_armed;         /* $6001..03 */
    uint8_t coins_needed, credits_given;        /* $6024..25 */
    uint8_t effect_ticks[DKJR_EFFECTS];         /* $6080..86 */
    uint8_t tune_gate, tune, accent;            /* $6088..8A */
    uint8_t accent_ticks, music, aux_ticks;     /* $608B..8D */
    uint8_t step_voice;                         /* $7D07, walk vs climb */
    uint8_t blink_palette;                      /* $6A3A */
    uint8_t popup_phase, popup_ticks;           /* $6340..41 */
    uint8_t popup_x, idle_x;                    /* $6A30, $6A28 */
} dkjr_game_t;

/* Only the moving player requests fast storage. The queue and the output
 * records stay in ordinary RAM regardless of where the player lands. */
static CC8B_BSS dkjr_game_t dkjr_game;
#ifdef DKJR_PLAYER_IN_RAM
static CC8B_BSS dkjr_player_t dkjr_player;
#else
static CC8B_HOT dkjr_player_t dkjr_player;
#endif

/* The display advances by -32 cells per column. Keep sparse output for
 * reference probes, or send it straight to the target's tile writer.
 * The two pair macros are standalone blocks. Pass ordinary locals only.
 * The score writer advances its cursor by two digits. */
#ifdef EB_HW_TILE_WRITE
#define DKJR_LIFE(index, tile) EB_HW_TILE_WRITE((uint16_t)(0xe2u - 32u * (index)), (tile))
static inline void dkjr_label_tile(uint8_t index, uint8_t tile)
{
    uint16_t cell = index < 3u ? 0x340u : 0xe0u;
    if (index >= 3u) index = (uint8_t)(index - 3u);
    EB_HW_TILE_WRITE((uint16_t)(cell - 32u * index), tile);
}
#define DKJR_LABEL(index, tile) dkjr_label_tile((index), (tile))

typedef uint16_t dkjr_score_cell_t;
#define DKJR_SCORE_START(base) ((base) == 0u ? 0x381u : ((base) == 3u ? 0x121u : 0x241u))
#define DKJR_SCORE_PAIR(cell, digits) { \
    EB_HW_TILE_WRITE((cell), (uint8_t)((digits) >> 4)); \
    EB_HW_TILE_WRITE((uint16_t)((cell) - 32u), (uint8_t)((digits) & 15u)); \
    (cell) = (uint16_t)((cell) - 64u); \
}
#else
#define DKJR_LIFE(index, tile) (dkjr_game.life_tiles[(index)] = (tile))
#define DKJR_LABEL(index, tile) (dkjr_game.labels[(index)] = (tile))

typedef uint8_t dkjr_score_cell_t;
#define DKJR_SCORE_START(base) ((uint8_t)((base) + (base)))
#define DKJR_SCORE_PAIR(cell, digits) { \
    dkjr_game.score_tiles[(cell)++] = (digits) >> 4; \
    dkjr_game.score_tiles[(cell)++] = (digits) & 15u; \
}
#endif

/* Four bytes per original sprite slot, starting at $6900. */
#ifdef EB_HW_SPRITE_WRITE
#define DKJR_PLAYER_PAIR(primary, partner, spacing) { \
    EB_HW_SPRITE_WRITE(19u, (uint8_t)(dkjr_player.x + (spacing)), \
        dkjr_player.y, (primary), 7u); \
    EB_HW_SPRITE_WRITE(21u, (uint8_t)(dkjr_player.x - (spacing)), \
        dkjr_player.y, (partner), 7u); \
}
#else
#define DKJR_PLAYER_PAIR(primary, partner, spacing) { \
    dkjr_game.first.x = (uint8_t)(dkjr_player.x + (spacing)); \
    dkjr_game.second.x = (uint8_t)(dkjr_player.x - (spacing)); \
    dkjr_game.first.code = (primary); \
    dkjr_game.second.code = (partner); \
    dkjr_game.first.palette = 7u; \
    dkjr_game.second.palette = 7u; \
    dkjr_game.first.y = dkjr_player.y; \
    dkjr_game.second.y = dkjr_player.y; \
}
#endif

#include <cc8b_hw_output.h>

/* $0291..02A3. An empty slot has bit 7 set in its first byte. Keep the
 * offsets relative to the queue so that $FE wraps back to $C0 as 62 -> 0. */
void dkjr_reset_queue(void)
{
    uint8_t i;
    for (i = 0u; i < 64u; ++i) dkjr_game.tasks[i] = 0xffu;
    dkjr_game.write_offset = 0u;
    dkjr_game.read_offset = 0u;
}

/* $309F..30BC. A busy slot drops the new request without moving the writer. */
void dkjr_enqueue(uint8_t kind, uint8_t parameter)
{
    uint8_t i = dkjr_game.write_offset;
    if ((dkjr_game.tasks[i] & 0x80u) == 0u) return;
    dkjr_game.tasks[i] = kind;
    dkjr_game.tasks[(uint8_t)(i + 1u)] = parameter;
    dkjr_game.write_offset = (uint8_t)((i + 2u) & 63u);
}

/* $056B..059A. Each score occupies three packed bytes and six tiles.
 * Draw the high digit first, starting with the most significant byte. */
static void dkjr_draw_score(uint8_t base)
{
    dkjr_score_cell_t cell = DKJR_SCORE_START(base);
    uint8_t i = (uint8_t)(base + 3u);
    do {
        uint8_t digits = dkjr_game.scores[--i];
        DKJR_SCORE_PAIR(cell, digits);
    } while (i != base);
}

/* $059B..05E8. A request for all scores visits high, P2, then P1.
 * The original nests calls for this. Iterate over the same three slots. */
static void dkjr_refresh_scores(uint8_t slot, uint8_t clear)
{
    uint8_t base = 0u;
    if (slot > 3u) slot = clear ? 3u : 1u;
    if (slot >= 2u) base = 6u;
    else if (slot == 1u) base = 3u;
    for (;;) {
        if (clear) {
            dkjr_game.scores[base] = 0u;
            dkjr_game.scores[(uint8_t)(base + 1u)] = 0u;
            dkjr_game.scores[(uint8_t)(base + 2u)] = 0u;
        }
        dkjr_draw_score(base);
        if (slot != 3u || base == 0u) return;
        base -= 3u;
    }
}

/* $3529 and $5989. Only the hundreds byte varies for normal awards.
 * Index $14 reads across the end of the regular table into $94,$77,$01.
 * Preserve this unusual value even though it is not a normal award. */
static const uint8_t dkjr_hundreds[23] = {
    0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 0u,
    0x10u, 0x20u, 0x30u, 0x40u, 0x50u, 0x60u, 0x70u, 0x80u, 0x90u,
    0x77u, 0x12u, 0x16u
};

/* $051C..056A and $11B9..11D0. The active score always gets redrawn.
 * Compare most significant bytes first and redraw a record only on a win. */
static void dkjr_add_points(uint8_t award)
{
    uint8_t base = 0u;
    uint8_t low, middle, high;
    uint32_t score, points;
    if ((dkjr_game.no_credit & 1u) != 0u) return;
    if (dkjr_game.score_player != 0u) base = 3u;
    if (award > 22u) award = 22u;
    points = (uint32_t)dkjr_hundreds[award] << 8;
    if (award == 20u) points = 0x017794u;
    score = (uint32_t)dkjr_game.scores[base] |
            ((uint32_t)dkjr_game.scores[(uint8_t)(base + 1u)] << 8) |
            ((uint32_t)dkjr_game.scores[(uint8_t)(base + 2u)] << 16);
    score = eb_bcd_add24(score, points);
    low = (uint8_t)score;
    middle = (uint8_t)(score >> 8);
    high = (uint8_t)(score >> 16);
    dkjr_game.scores[base] = low;
    dkjr_game.scores[(uint8_t)(base + 1u)] = middle;
    dkjr_game.scores[(uint8_t)(base + 2u)] = high;
    dkjr_draw_score(base);
    if (high < dkjr_game.scores[8]) return;
    if (high == dkjr_game.scores[8]) {
        if (middle < dkjr_game.scores[7]) return;
        if (middle == dkjr_game.scores[7] && low <= dkjr_game.scores[6]) return;
    }
    dkjr_game.scores[6] = low;
    dkjr_game.scores[7] = middle;
    dkjr_game.scores[8] = high;
    dkjr_draw_score(6u);
}

/* $06B8..06FD. Clear six tiles, then draw all lives except the one in use.
 * A seventh icon is possible after a bonus. The level arithmetic after the
 * cap affects only CPU registers and never writes the computed digits. */
static void dkjr_show_lives(uint8_t in_use)
{
    uint8_t i, count;
    if ((dkjr_game.no_credit & 1u) != 0u) return;
    /* Fixed tile addresses avoid a second indexed loop on both CPUs. */
    DKJR_LIFE(0, 0x10u);
    DKJR_LIFE(1, 0x10u);
    DKJR_LIFE(2, 0x10u);
    DKJR_LIFE(3, 0x10u);
    DKJR_LIFE(4, 0x10u);
    DKJR_LIFE(5, 0x10u);
    count = (uint8_t)(dkjr_game.lives - in_use);
    /* A real turn has at most six starting lives and one award. Keep an
     * invalid driver input from indexing beyond the modeled display. */
    if (count <= 7u) {
        /*@ prove(count < 8u); @*/
        for (i = 0u; i < count; ++i) DKJR_LIFE(i, 0xffu);
    }
    if (dkjr_game.level >= 44u) dkjr_game.level = 43u;
}

/* $0350..037E. The comparison uses only the thousands and ten-thousands
 * digits. The foreground awards at most one extra life to the active turn. */
void dkjr_check_bonus(void)
{
    uint8_t middle, high, thousands;
    if (dkjr_game.awarded != 0u) return;
    if (dkjr_game.score_player == 0u) {
        middle = dkjr_game.scores[1];
        high = dkjr_game.scores[2];
    } else {
        middle = dkjr_game.scores[4];
        high = dkjr_game.scores[5];
    }
    thousands = (uint8_t)((middle >> 4) | (high << 4));
    if (thousands < dkjr_game.bonus) return;
    dkjr_game.awarded = 1u;
    ++dkjr_game.lives;
    dkjr_show_lives(1u);
}

/* $0315..034F. The active label blinks every sixteen frames. When it
 * is blank the opposite label is restored only for a two-player turn. */
static void dkjr_labels(void)
{
    uint8_t player = dkjr_game.score_player;
    if ((dkjr_game.frame & 15u) != 0u || (dkjr_game.no_credit & 1u) != 0u) return;
    if ((dkjr_game.frame & 16u) != 0u) {
        if (player == 0u) {
            DKJR_LABEL(0, 0x10u);
            DKJR_LABEL(1, 0x10u);
            DKJR_LABEL(2, 0x10u);
        } else {
            DKJR_LABEL(3, 0x10u);
            DKJR_LABEL(4, 0x10u);
            DKJR_LABEL(5, 0x10u);
        }
        if (dkjr_game.two_player == 0u) return;
        player ^= 1u;
    }
    if (player == 0u) {
        DKJR_LABEL(0, 1u);
        DKJR_LABEL(1, 0x25u);
        DKJR_LABEL(2, 0x20u);
    } else {
        DKJR_LABEL(3, (uint8_t)(player + 1u));
        DKJR_LABEL(4, 0x25u);
        DKJR_LABEL(5, 0x20u);
    }
}

/* $037F..03A1, $563C. Both dividers use their value before increment.
 * Wrap the byte sum before the comparison, just like ADD A,B. */
static void dkjr_update_speed(void)
{
    uint8_t old = dkjr_game.divider;
    uint8_t speed;
    ++dkjr_game.divider;
    if (old != 0u) return;
    old = dkjr_game.period;
    ++dkjr_game.period;
    if ((old & 7u) != 0u) return;
    speed = (uint8_t)(dkjr_game.level + 1u + (old >> 3));
    if (speed >= 3u) speed = 5u;
    dkjr_game.speed = speed;
}

/* $03A2..03FA. RST $30 rotates $03 once per stage. Only stages one
 * and two (modulo eight) animate this sprite. RST $10 requires bit 0. */
static void dkjr_idle_sprite(void)
{
    uint8_t stage = (uint8_t)((dkjr_game.stage - 1u) & 7u);
    uint8_t code;
    /*@ prove(stage < 8u); @*/
    if (stage >= 2u || (dkjr_player.active & 1u) == 0u ||
        (dkjr_game.paused & 1u) != 0u) return;
    --dkjr_game.delay;
    if (dkjr_game.delay != 0u) return;
    dkjr_game.delay = 4u;
    if ((dkjr_game.mode & 1u) == 0u) return;
    dkjr_game.step_x = 2u;
    dkjr_game.step_y = dkjr_game.mode & 2u;
    code = (uint8_t)(0x40u + dkjr_game.step_y);
    if ((dkjr_game.idle_counter & 1u) == 0u) ++code;
    dkjr_game.code = code;
    if (dkjr_game.step_y != 0u) {
        --dkjr_game.remaining;
        if (dkjr_game.remaining != 0u) return;
        dkjr_game.mode = 1u;
        dkjr_game.signal = 1u;
    }
    dkjr_game.remaining = 16u;
}

/* $02C7..02E2. Foreground work can run more than once per frame.
 * The label and award checks precede the once-per-frame gate. */
static void dkjr_idle(void)
{
    dkjr_labels();
    dkjr_check_bonus();
    ++dkjr_game.idle_counter;
    if (dkjr_game.frame == dkjr_game.last_frame) return;
    dkjr_game.last_frame = dkjr_game.frame;
    dkjr_update_speed();
    dkjr_idle_sprite();
}

/* $02BD..0314. Release the slot before calling its handler.
 * Return the decoded kind/parameter for the driver, or $FFFF after idle.
 * Tasks 3 through 5 still belong to the caller. */
uint16_t dkjr_run_task(void)
{
    uint8_t i = dkjr_game.read_offset;
    uint8_t kind = dkjr_game.tasks[i];
    uint8_t parameter;
    if ((kind & 0x80u) != 0u) {
        dkjr_idle();
        return 0xffffu;
    }
    kind &= 15u;
    dkjr_game.tasks[i] = 0xffu;
    parameter = dkjr_game.tasks[(uint8_t)(i + 1u)];
    dkjr_game.tasks[(uint8_t)(i + 1u)] = 0xffu;
    dkjr_game.read_offset = (uint8_t)((i + 2u) & 63u);
    if (kind == 0u) dkjr_add_points(parameter);
    else if (kind == 1u || kind == 2u) dkjr_refresh_scores(parameter, (uint8_t)(kind == 1u));
    else if (kind == 6u) dkjr_show_lives(parameter);
    return (uint16_t)(((uint16_t)kind << 8) | parameter);
}

/* $4F24..4F39. The return word uses BC order, with X in C and Y in B. */
uint16_t dkjr_start_coordinates(uint8_t stage)
{
    if (stage == 1u) return 0xe018u;
    if (stage == 2u) return 0xe818u;
    if (stage == 3u) return 0xf030u;
    return 0xf018u;
}

/* $40AA..40F3. Each half sits eight pixels from center. Adding $64 to
 * the full pose keeps the low seven bits of the sum. OR restores the
 * original flip bit while preserving a carry into bit 7 from the index. */
void dkjr_player_sprites(void)
{
    uint8_t pose = dkjr_player.pose;
    uint8_t code = (uint8_t)((pose + 0x64u) | (pose & 0x80u));
    uint8_t offset = (code & 0x80u) != 0u ? 0xf8u : 8u;
    DKJR_PLAYER_PAIR(pose, code, offset);
}

/* $1247..127B. Return the requested task in DE order on expiry, even
 * if the full queue drops it. Waiting frames return zero. */
uint16_t dkjr_setup_player(void)
{
    uint16_t coordinates;
    --dkjr_game.wait;
    if (dkjr_game.wait != 0u) return 0u;
    coordinates = dkjr_start_coordinates(dkjr_game.stage);
    dkjr_player.active = 1u;
    dkjr_player.x = (uint8_t)coordinates;
    dkjr_player.y = (uint8_t)(coordinates >> 8);
    dkjr_player.pose = 5u;
    dkjr_player.palette = 7u;
    dkjr_player.timer = 1u;
    dkjr_player_sprites();
    ++dkjr_game.phase;
    dkjr_enqueue(DKJR_SHOW_LIVES, 1u);
    return 0x0601u;
}

/* $1B6E..1BB1, $3A59, $5812. Right wins on a simultaneous press.
 * Horizontal speed is half a pixel per tick in either direction. Lift
 * starts at 1 + 72/256 pixels. The first position change is next tick. */
static void dkjr_launch_jump(void)
{
    dkjr_player.grip_blocked = 0u;
    dkjr_player.airborne = 1u;
    dkjr_player.jump_grip = 1u;
    dkjr_player.riding_platform = 0u;
    dkjr_player.horizontal.whole = 0u;
    dkjr_player.horizontal.fraction = 0u;
    if ((dkjr_game.input & (DKJR_RIGHT | DKJR_LEFT)) != 0u) {
        dkjr_player.horizontal.fraction = 0x80u;
        if ((dkjr_game.input & DKJR_RIGHT) == 0u) dkjr_player.horizontal.whole = 0xffu;
    }
    dkjr_player.lift.whole = 1u;
    dkjr_player.lift.fraction = 0x48u;
    dkjr_player.flight_ticks = 0u;
    dkjr_player.x_fraction = 0u;
    dkjr_player.y_fraction = 0u;
    dkjr_player.pose = (uint8_t)((dkjr_player.pose & 0x80u) | 0x0eu);
    dkjr_player.takeoff_y = dkjr_player.y;
    dkjr_game.effect_ticks[1] = 3u;
}

/* $3009..3049 rotates packed two-bit poses. The stored fourth position is
 * 4, displayed as pose zero. Reversing direction retraces the same cycle.
 * The two rows decode the original $B4 (left) and $1E (right) rotations. */
static const uint8_t dkjr_left_stride[5] = {1u, 4u, 0u, 2u, 2u};
static const uint8_t dkjr_right_stride[5] = {2u, 0u, 4u, 1u, 1u};

/* $1C8F..1CF1, $11FA. Three ticks move one pixel each. The fourth
 * changes the pose in place. The upper ledge clamps X only on this tick. */
static void dkjr_walk(uint8_t right)
{
    if (dkjr_player.timer) {
        if (right) ++dkjr_player.x;
        else --dkjr_player.x;
        --dkjr_player.timer;
    } else {
        uint8_t stride = dkjr_player.stride;
        if (stride > 4u) return;
        /*@ prove(stride < 5u); @*/
        if (right) stride = dkjr_right_stride[stride];
        else stride = dkjr_left_stride[stride];
        dkjr_player.stride = stride;
        dkjr_player.pose = stride & 3u;
        if (right) dkjr_player.pose |= 0x80u;
        if ((stride & 1u) != 0u) {
            /* $1D8F, $2E84 and $0BDA. The voice selector is a direct
             * sound write. The pulse countdown starts next interrupt. */
            dkjr_game.music = 0u;
            dkjr_game.effect_ticks[0] = 3u;
            dkjr_game.step_voice = dkjr_player.climbing == 0u;
            EB_HW_AUDIO_COMMAND(DKJR_STEP_VOICE, dkjr_game.step_voice);
        }
        dkjr_player.timer = 3u;
        if (dkjr_player.y == 0x48u && dkjr_player.x < 0xa0u) dkjr_player.x = 0xa0u;
    }
    dkjr_player_sprites();
}

/* $239C..23DD, $58BD. A position is a wrapping 8.8 word. Gravitational
 * displacement on successive ticks is 8, 24, 40 ... subpixels. The
 * platform image at $6667 can supply another 240 subpixels of lift.
 * The original tests the horizontal high byte, including a standing jump. */
static void dkjr_integrate_jump(void)
{
    uint16_t x = ((uint16_t)dkjr_player.x << 8) | dkjr_player.x_fraction;
    uint16_t y = ((uint16_t)dkjr_player.y << 8) | dkjr_player.y_fraction;
    x += ((uint16_t)dkjr_player.horizontal.whole << 8) | dkjr_player.horizontal.fraction;
    y -= ((uint16_t)dkjr_player.lift.whole << 8) | dkjr_player.lift.fraction;
    y += ((uint16_t)dkjr_player.flight_ticks << 4) + 8u;
    if (!dkjr_player.horizontal.whole &&
        (uint8_t)(dkjr_player.launch_platform - 0x50u) < 4u) y -= 240u;
    dkjr_player.x = (uint8_t)(x >> 8);
    dkjr_player.x_fraction = (uint8_t)x;
    dkjr_player.y = (uint8_t)(y >> 8);
    dkjr_player.y_fraction = (uint8_t)y;
    ++dkjr_player.flight_ticks;
}

/* $2FF0 maps a foot to the rotated 32 by 32 character plane. A target
 * with tile readback can use its display directly. Otherwise the driver
 * supplies a separate collision map in the same order as $7400..77FF. */
#ifndef EB_HW_TILE_READ
static CC8B_BSS uint8_t dkjr_terrain[1024];
#define EB_HW_TILE_READ(cell) dkjr_terrain[(cell)]
#endif

/* $2B9B, $5225. Only the top three pixels of a solid character catch
 * the feet. At a boundary, the character three pixels higher must be air. */
static uint8_t dkjr_floor_at(uint8_t x, uint8_t foot)
{
    uint16_t column = (uint16_t)((uint8_t)~x & 0xf8u) << 2;
    uint16_t cell = column + (foot >> 3);
    if (EB_HW_TILE_READ(cell) < 0xd0u || dkjr_player.ground_blocked) return 0u;
    cell = column + ((uint8_t)(foot - 3u) >> 3);
    return EB_HW_TILE_READ(cell) < 0xd0u;
}

/* $1C4F..1C73, $54A9 and $5883. Fixed ground snaps the player to a
 * four-pixel boundary. A long drop leaves the active flag clear. */
static void dkjr_land(void)
{
    dkjr_player.airborne = 0u;
    dkjr_player.launch_platform = 0x54u;
    dkjr_player.active = dkjr_player.long_fall ^ 1u;
    dkjr_player.y &= 0xfcu;
    dkjr_game.effect_ticks[2] = 3u;
    dkjr_game.music = 0u;
    dkjr_player.pose = (uint8_t)((dkjr_player.pose & 0x80u) | 15u);
    dkjr_player.recovery_ticks = 4u;
    dkjr_player.descending = 0u;
    dkjr_player.platform_ready = 1u;
}

/* $1BB2..1C05. A side hit reverses the half-pixel step. The new lift
 * mirrors the vertical speed about the apex, then the board integrates
 * a second time in the same interrupt. */
static void dkjr_flight(void)
{
    uint8_t foot;
    dkjr_player.previous_x = dkjr_player.x;
    dkjr_player.previous_y = dkjr_player.y;
    dkjr_integrate_jump();
    if (dkjr_player.y >= 0xf8u) {
        dkjr_player.y = 0xf8u;
        dkjr_game.phase = dkjr_game.cabinet_mode == 1u ? 4u : DKJR_LOST;
        dkjr_game.wait = 1u;
        return;
    }
    if (dkjr_player.x < 0x13u || dkjr_player.x >= 0xecu ||
        (dkjr_game.stage != 3u && dkjr_player.y < 0x58u && dkjr_player.x < 0x50u)) {
        if (dkjr_player.x >= 0xecu) {
            dkjr_player.horizontal.whole = 0xffu;
            dkjr_player.pose &= 0x7fu;
        } else {
            dkjr_player.horizontal.whole = 0u;
            dkjr_player.pose |= 0x80u;
        }
        dkjr_player.horizontal.fraction = 0x80u;
        if (dkjr_player.long_fall != 1u) {
            uint16_t reflected = (uint16_t)dkjr_player.flight_ticks << 4;
            reflected -= ((uint16_t)dkjr_player.lift.whole << 8) | dkjr_player.lift.fraction;
            dkjr_player.lift.whole = (uint8_t)(reflected >> 8);
            dkjr_player.lift.fraction = (uint8_t)reflected;
            dkjr_player.flight_ticks = 0u;
        }
        dkjr_integrate_jump();
    }
    /* $2B53, $1C08..1C8E. Check both feet before testing for a fall.
     * A landing on this tick wins over the 24-pixel threshold. */
    foot = (uint8_t)(dkjr_player.y + 7u);
    if (dkjr_floor_at((uint8_t)(dkjr_player.x - 3u), foot) ||
        dkjr_floor_at((uint8_t)(dkjr_player.x + 4u), foot)) {
        dkjr_land();
    } else if (dkjr_player.descending) {
        if ((uint8_t)(dkjr_player.y - 24u) >= dkjr_player.takeoff_y) {
            dkjr_player.long_fall = 1u;
            dkjr_game.music = 3u;
        }
    } else if (dkjr_player.flight_ticks == 20u) {
        dkjr_player.descending = 1u;
    } else if (dkjr_player.flight_ticks == 19u && dkjr_game.stage != 3u) {
        /* $2954, no contact with a moving object. */
        dkjr_player.saved_lock = 0u;
        dkjr_game.effect_ticks[5] = 0u;
    }
    dkjr_player_sprites();
}

/* $1AC3..1B03, $1B55, $598F and $241F. A blocked right press can
 * still fall back to left. Climbing uses a separate control path. */
void dkjr_move_player(void)
{
    if (dkjr_player.airborne == 1u) {
        dkjr_flight();
        return;
    }
    if (dkjr_player.recovery_ticks) {
        if (--dkjr_player.recovery_ticks) return;
        dkjr_player.jump_locked = dkjr_player.saved_lock;
        if (!dkjr_player.climbing) {
            dkjr_player.pose &= 0x80u;
            dkjr_player.stride = 0u;
        }
        dkjr_player_sprites();
        return;
    }
    if (dkjr_player.jump_locked != 1u) {
        if (dkjr_player.climbing == 1u) return;
        if ((dkjr_game.input & DKJR_JUMP_EDGE) != 0u) {
            dkjr_launch_jump();
            return;
        }
    }
    if ((dkjr_game.input & DKJR_RIGHT) != 0u && dkjr_player.x < 0xecu) {
        dkjr_walk(1u);
    } else if ((dkjr_game.input & DKJR_LEFT) != 0u && dkjr_player.x >= 0x13u) {
        /* Stage three has no upper-left exclusion ($4049). */
        if (dkjr_game.stage != 3u && dkjr_player.y < 0x58u && dkjr_player.x < 0x50u)
            return;
        dkjr_walk(0u);
    }
}

/* $197A..1982. The blink runs before checking for a frozen playfield.
 * $1E4A and $18DD hide the two point indicators when the award expires.
 * Creating a new award and animating a paused enemy are still pending. */
static void dkjr_play(void)
{
    if (!(dkjr_game.frame & 15u)) dkjr_game.blink_palette ^= 2u;
    if (dkjr_game.popup_phase == 1u) return;
    if (dkjr_game.popup_phase == 2u && --dkjr_game.popup_ticks == 0u) {
        dkjr_game.popup_x = 0u;
        dkjr_game.idle_x = 0u;
        dkjr_game.popup_phase = 0u;
        if ((dkjr_player.pose & 0x7fu) == 4u) dkjr_player.timer = 10u;
    }
    if (!dkjr_game.paused) dkjr_move_player();
}

/* $0080..00AE. Directions stay held. Jump is a rising edge, shared by
 * both players on an upright cabinet. The latch survives a skipped read. */
static void dkjr_read_controls(uint8_t actions)
{
    uint8_t held = 0u;
    if (actions & EB_ACTION_RIGHT) held |= DKJR_RIGHT;
    if (actions & EB_ACTION_LEFT) held |= DKJR_LEFT;
    if (actions & EB_ACTION_UP) held |= DKJR_UP;
    if (actions & EB_ACTION_DOWN) held |= DKJR_DOWN;
    dkjr_game.input = held;
    if (actions & EB_ACTION_PRIMARY) {
        held |= DKJR_JUMP;
        if ((dkjr_game.held & DKJR_JUMP) == 0u) dkjr_game.input |= DKJR_JUMP_EDGE;
    }
    dkjr_game.held = held;
}

/* $017B..01B9, in-game path. A released switch arms the next coin.
 * Only complete groups count. Check the packed limit before adding. */
static void dkjr_coin(uint8_t system)
{
    if ((system & (EB_SYSTEM_COIN1 | EB_SYSTEM_COIN2)) == 0u) {
        dkjr_game.coin_armed = 1u;
        return;
    }
    if (!dkjr_game.coin_armed) return;
    dkjr_game.coin_armed = 0u;
    ++dkjr_game.coins;
    if (dkjr_game.coins != dkjr_game.coins_needed) return;
    dkjr_game.coins = 0u;
    if (dkjr_game.credits >= 0x90u) return;
    dkjr_game.credits = eb_bcd_add8(dkjr_game.credits, dkjr_game.credits_given);
    dkjr_enqueue(DKJR_SHOW_CREDITS, 0u);
}

/* $00E0..011B, $3831, $0C2F. Publish levels, including unchanged zeros.
 * A one-tick pulse is high on its last frame. The accent temporarily
 * replaces the regular tune and leaves the underlying selection intact. */
static void dkjr_sound(void)
{
    uint8_t i, on;
    for (i = 0u; i < DKJR_EFFECTS; ++i) {
        on = dkjr_game.effect_ticks[i] != 0u;
        if (on) --dkjr_game.effect_ticks[i];
        EB_HW_AUDIO_COMMAND(i, on);
    }
    on = dkjr_game.aux_ticks != 0u;
    if (on) --dkjr_game.aux_ticks;
    EB_HW_AUDIO_COMMAND(DKJR_AUX_GATE, on);
    if (dkjr_game.accent_ticks) {
        --dkjr_game.accent_ticks;
        EB_HW_AUDIO_COMMAND(DKJR_TUNE, dkjr_game.accent);
    } else {
        EB_HW_AUDIO_COMMAND(DKJR_TUNE, dkjr_game.tune);
    }
    on = dkjr_game.tune_gate != 0u;
    if (on) --dkjr_game.tune_gate;
    EB_HW_AUDIO_COMMAND(DKJR_TUNE_GATE, on);
    EB_HW_AUDIO_COMMAND(DKJR_MUSIC, dkjr_game.music);
}

/* $0066..00DF and $06FE. One gameplay vertical blank. Present the
 * previously staged sprites before calling this. The foreground can run
 * several times between calls, and its idle count feeds the random byte.
 * Spawn and active play are distinct ticks. Publish buffered sound after
 * any direct footstep command emitted by the movement routine. */
void dkjr_frame(uint8_t first, uint8_t second, uint8_t system)
{
    if (dkjr_game.no_credit == 0u) {
        if (!dkjr_game.upright && dkjr_game.turn) first = second;
        dkjr_read_controls(first);
    }
    --dkjr_game.frame;
    dkjr_game.random = (uint8_t)(dkjr_game.random + dkjr_game.frame + dkjr_game.idle_counter);
    dkjr_coin(system);
    if (dkjr_game.no_credit == 0u) dkjr_sound();
    if (dkjr_game.phase == DKJR_SPAWN) dkjr_setup_player();
    else if (dkjr_game.phase == DKJR_PLAY) dkjr_play();
    if (!dkjr_game.no_credit) EB_HW_AUDIO_COMMIT();
}

#if defined(EB_HW_ACTIONS) != defined(EB_HW_SYSTEM)
#error "Provide both EB_HW_ACTIONS and EB_HW_SYSTEM"
#endif
#ifdef EB_HW_ACTIONS
void dkjr_hw_frame(void)
{
    uint8_t first = EB_HW_ACTIONS(0u);
    uint8_t second = EB_HW_ACTIONS(1u);
    uint8_t system = EB_HW_SYSTEM();
    dkjr_frame(first, second, system);
}
#endif
