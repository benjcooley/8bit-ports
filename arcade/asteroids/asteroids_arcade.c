/* Asteroids arcade core and digital vector display-list reader.
 *
 * The caller owns the word image and the execution budget. Bind the two
 * optional beam operations before including this file in a display adapter.
 * A zero intensity always repositions the beam without drawing.
 */
#include <stdint.h>
#include <cc8b.h>

#ifndef AST_VECTOR_MOVE
#define AST_VECTOR_MOVE(x, y)
#endif
#ifndef AST_VECTOR_DRAW
#define AST_VECTOR_DRAW(x, y, intensity)
#endif

#define DVG_RUNNING   0u
#define DVG_HALTED    1u
#define DVG_OVERFLOW  2u
#define DVG_UNDERFLOW 3u

#define DVG_ADDRESS_MASK 0x0fffu
#define DVG_STACK_SIZE   4u

typedef struct {
    uint16_t pc;                 /* word address */
    int16_t x;
    int16_t y;
    uint16_t return_to[DVG_STACK_SIZE];
    uint8_t depth;
    uint8_t scale;               /* global exponent from LABS */
    uint8_t intensity;
    uint8_t status;
} dvg_t;

CC8B_HOT dvg_t dvg;
CC8B_BSS uint16_t dvg_words[4096];

/* A restart leaves display RAM intact. Empty stack entries are never read. */
void dvg_reset(void)
{
    dvg.pc = 0u;
    dvg.x = 0;
    dvg.y = 0;
    dvg.depth = 0u;
    dvg.scale = 0u;
    dvg.intensity = 0u;
    dvg.status = DVG_RUNNING;
}

static uint16_t dvg_fetch(void)
{
    uint16_t word = dvg_words[dvg.pc];
    dvg.pc = (uint16_t)((dvg.pc + 1u) & DVG_ADDRESS_MASK);
    return word;
}

/* The display uses signed 12-bit coordinates, including offscreen
 * positions. Wrap the counter independently of the display viewport. */
static int16_t dvg_position(uint16_t value)
{
    value &= 0x0fffu;
    if ((value & 0x0800u) != 0u) return (int16_t)(-(int16_t)(4096u - value));
    return (int16_t)value;
}

/* Relative operands use sign and magnitude. Scale the magnitude first
 * so small negative displacements truncate in the same way as positive. */
static int16_t dvg_delta(uint16_t operand, uint8_t shift)
{
    uint16_t magnitude = (uint16_t)((operand & 0x03ffu) >> shift);
    if ((operand & 0x0400u) != 0u) return (int16_t)(-(int16_t)magnitude);
    return (int16_t)magnitude;
}

static void dvg_vector(uint16_t dx, uint16_t dy, uint8_t scale)
{
    uint8_t shift;
    scale = (uint8_t)((dvg.scale + scale) & 15u);
    /* Exponents outside the full vector range suppress displacement. */
    shift = 10u;
    if (scale < 10u) shift = (uint8_t)(9u - scale);
    dvg.x = dvg_position((uint16_t)(dvg.x + dvg_delta(dx, shift)));
    dvg.y = dvg_position((uint16_t)(dvg.y + dvg_delta(dy, shift)));

    if (dvg.intensity == 0u) {
        AST_VECTOR_MOVE(dvg.x, dvg.y);
    } else {
        AST_VECTOR_DRAW(dvg.x, dvg.y, dvg.intensity);
    }
}

/* Consume one command. HALT and invalid stack operations latch until
 * reset so a damaged or partial capture can be diagnosed at the stop. */
uint8_t dvg_step(void)
{
    uint16_t first;
    uint16_t second;
    uint8_t opcode;

    if (dvg.status != DVG_RUNNING) return dvg.status;
    first = dvg_fetch();
    opcode = (uint8_t)(first >> 12);
    if (opcode < 10u) {
        /* VCTR. Y comes first, followed by intensity and X. */
        second = dvg_fetch();
        dvg.intensity = (uint8_t)(second >> 12);
        dvg_vector(second, first, opcode);
    } else if (opcode == 10u) {
        /* LABS. The global scale applies to subsequent relative moves. */
        second = dvg_fetch();
        dvg.x = dvg_position(second);
        dvg.y = dvg_position(first);
        dvg.scale = (uint8_t)(second >> 12);
        dvg.intensity = 0u;
        AST_VECTOR_MOVE(dvg.x, dvg.y);
    } else if (opcode == 11u) {
        dvg.status = DVG_HALTED;
    } else if (opcode == 12u) {
        /* JSRL saves the address following the call. */
        if (dvg.depth == DVG_STACK_SIZE) {
            dvg.status = DVG_OVERFLOW;
        } else {
            dvg.return_to[dvg.depth] = dvg.pc;
            ++dvg.depth;
            dvg.pc = (uint16_t)(first & DVG_ADDRESS_MASK);
        }
    } else if (opcode == 13u) {
        if (dvg.depth == 0u) {
            dvg.status = DVG_UNDERFLOW;
        } else {
            --dvg.depth;
            dvg.pc = dvg.return_to[dvg.depth];
        }
    } else if (opcode == 14u) {
        dvg.pc = (uint16_t)(first & DVG_ADDRESS_MASK);
    } else {
        /* SVEC packs two signed magnitudes and two separate scale bits.
         * Expand both axes to the VCTR representation before scaling. */
        uint8_t scale = (uint8_t)(2u + ((first >> 2) & 2u) + ((first >> 11) & 1u));
        dvg.intensity = (uint8_t)((first >> 4) & 15u);
        dvg_vector((uint16_t)((first & 7u) << 8), (uint16_t)(first & 0x0700u), scale);
    }
    return dvg.status;
}

/* The default vector display uses dvg_words[0x800..0xbff] for both
 * geometry and the sine table. Sprite targets can precompute both at
 * build time and use just the simulation entry points below. */
#define AST_LEFT        1u
#define AST_RIGHT       2u
#define AST_THRUST      4u
#define AST_FIRE        8u
#define AST_HYPERSPACE 16u
#define AST_COIN       32u
#define AST_START      64u
#define AST_START_TWO 128u

#define AST_SOUND_THRUST  1u
#define AST_SOUND_FIRE    2u
#define AST_SOUND_EXPLODE 3u
#define AST_SOUND_EXTRA   4u
#define AST_SOUND_BEAT    5u
#define AST_SOUND_SAUCER  6u
#define AST_SOUND_ENEMY_FIRE 7u

#ifndef AST_SOUND
#define AST_SOUND(event, value)
#endif

/* Match the original object page. Traversing down from slot 34 resolves
 * friendly shots first, then enemy shots, the saucer and finally the ship. */
#define ROCK_COUNT 27u
#define SHIP       27u
#define SAUCER     28u
#define ENEMY_SHOT 29u
#define FIRST_SHOT 31u
#define SLOT_COUNT 35u

/* A final shot can still win an extra ship while the player explodes. */
#define AST_PLAYING   0u
#define AST_GAME_OVER 1u
#define AST_WAITING   2u    /* Final GAME OVER frame and score handoff. */
#define AST_INITIALS  3u
#define AST_SCORES    4u
#define AST_ATTRACT   5u
#define SCORE_COUNT   10u
#define NO_RANK       255u

typedef struct {
    uint16_t seed;
    uint16_t score;             /* Four packed decimal digits, in tens. */
    uint16_t display_end;
    uint8_t credits;
    uint8_t lives;
    uint8_t tick;
    uint8_t previous;
    uint8_t angle;
    uint8_t vx_fraction;
    uint8_t vy_fraction;
    uint8_t respawn;
    uint8_t warp;
    uint8_t rocks;
    uint8_t wave_size;
    uint8_t intermission;
    uint8_t beat_period;
    uint8_t beat_timer;
    uint8_t beat_latch;         /* Bit 4 gates the tone, bit 2 selects pitch. */
    uint8_t status;
    uint8_t beat_gate;          /* Ticks until the open gate closes. */
    uint8_t saucer_timer;       /* Counts down to entry, then to a shot. */
    uint8_t saucer_interval;    /* Fourth ticks between visits. */
    uint8_t saucer_threshold;   /* Rock count below which entry is allowed. */
    uint8_t saucer_quiet;       /* Hold off after a rock breaks. */
    uint8_t rank;               /* Row being edited, or NO_RANK. */
    uint8_t letter;
    uint8_t front_clock;        /* High byte of the free-running cabinet clock. */
    uint8_t confirm_history;
    uint8_t players;            /* Zero at power-on, then the paid player count. */
    uint16_t other_score;
    uint8_t other_lives;
    uint8_t player;             /* Active seat, 0 or 1. */
    uint8_t ready;              /* PLAYER prompt between turns. */
    uint8_t next_rank;          /* Second qualifying initials row. */
    uint8_t banner;             /* PLAYER is drawn before the countdown changes. */
    uint8_t coin_release;       /* Validate eight consecutive low samples. */
    uint8_t coin_ticks;         /* Four coin scans per game tick. */
} asteroid_t;
CC8B_HOT asteroid_t asteroid;

/* The cabinet keeps ten scores in RAM between credits. Name codes use
 * 0 for a space and 1..26 for A..Z, independent of the vector font. */
CC8B_BSS uint16_t high_scores[SCORE_COUNT];
CC8B_BSS uint8_t initials[30];

/* Motion uses eighths of a display unit. Each array has the same slot
 * number for the same object. Kind holds shape and size for a rock, the
 * time to live for a shot, or a high-bit fragmentation countdown. */
CC8B_BSS uint16_t position_x[SLOT_COUNT];
CC8B_BSS uint16_t position_y[SLOT_COUNT];
CC8B_BSS int8_t speed_x[SLOT_COUNT];
CC8B_BSS int8_t speed_y[SLOT_COUNT];
CC8B_BSS uint8_t kind[SLOT_COUNT];

/* The cabinet selects another RAM page on a change of player. Keep
 * direct-indexed loads in the busy movement and collision loops. Exchange
 * the inactive field just once per life, without copying cabinet state. */
CC8B_BSS uint16_t parked_x[SLOT_COUNT];
CC8B_BSS uint16_t parked_y[SLOT_COUNT];
CC8B_BSS int8_t parked_vx[SLOT_COUNT];
CC8B_BSS int8_t parked_vy[SLOT_COUNT];
CC8B_BSS uint8_t parked_kind[SLOT_COUNT];

typedef struct {
    uint8_t rocks, wave_size, intermission, beat_period;
    uint8_t saucer_timer, saucer_interval, saucer_threshold, saucer_quiet;
    uint8_t respawn;
} field_t;
CC8B_BSS field_t parked;

static void change_seat(void)
{
    uint16_t score = asteroid.score;
    uint8_t lives = asteroid.lives;
    asteroid.score = asteroid.other_score;
    asteroid.other_score = score;
    asteroid.lives = asteroid.other_lives;
    asteroid.other_lives = lives;
    asteroid.player ^= 1u;
}

static void exchange_fields(void)
{
    uint8_t i;
    uint8_t value;
    for (i = 0u; i < SLOT_COUNT; ++i) {
        uint16_t x = position_x[i];
        uint16_t y = position_y[i];
        int8_t vx = speed_x[i];
        int8_t vy = speed_y[i];
        uint8_t state = kind[i];
        position_x[i] = parked_x[i];
        position_y[i] = parked_y[i];
        speed_x[i] = parked_vx[i];
        speed_y[i] = parked_vy[i];
        kind[i] = parked_kind[i];
        parked_x[i] = x;
        parked_y[i] = y;
        parked_vx[i] = vx;
        parked_vy[i] = vy;
        parked_kind[i] = state;
    }
#define EXCHANGE(field) value = asteroid.field; asteroid.field = parked.field; parked.field = value
    EXCHANGE(rocks);
    EXCHANGE(wave_size);
    EXCHANGE(intermission);
    EXCHANGE(beat_period);
    EXCHANGE(saucer_timer);
    EXCHANGE(saucer_interval);
    EXCHANGE(saucer_threshold);
    EXCHANGE(saucer_quiet);
    /* The direction and fractional velocities live outside the board's
     * switched page. They follow the controls across a change of seat. */
    EXCHANGE(respawn);
#undef EXCHANGE
}

/* $77b5. Feed the new high bit back through bit one. Zero cannot lock
 * the sequence, even when all of RAM has just been cleared. */
static uint8_t asteroid_random(void)
{
    uint16_t bits = (uint16_t)(asteroid.seed << 1);
    if ((bits & 0x8000u) != 0u) bits |= 1u;
    if ((bits & 2u) != 0u) bits ^= 1u;
    if (bits == 0u) bits = 1u;
    asteroid.seed = bits;
    return (uint8_t)bits;
}

/* $77d5. Reflect the angle into the first quadrant. The byte table
 * begins at the odd address $57b9 on the vector chip. */
#define SINE_TABLE 0x0bdcu
static int8_t asteroid_sine(uint8_t angle)
{
    uint8_t index = (uint8_t)(angle & 127u);
    uint16_t pair;
    if (index > 64u) index = (uint8_t)(128u - index);
    ++index;
    pair = dvg_words[SINE_TABLE + (index >> 1)];
    if ((index & 1u) != 0u) pair >>= 8;
    if ((angle & 128u) != 0u) return (int8_t)(-(int8_t)pair);
    return (int8_t)pair;
}

#ifndef AST_SINE
#define AST_SINE(angle) asteroid_sine(angle)
#endif

/* $7233. No stationary components after splitting. Test the sign bit
 * first so the remaining limits compare as bytes on either CPU. */
static int8_t rock_speed(int8_t speed)
{
    uint8_t bits = (uint8_t)speed;
    if ((bits & 128u) != 0u) {
        if (bits < (uint8_t)-31) return -31;
        if (bits > (uint8_t)-6) return -6;
    } else {
        if (bits < 6u) return 6;
        if (bits > 31u) return 31;
    }
    return speed;
}

static int8_t scatter(uint8_t bits)
{
    if ((bits & 0x80u) != 0u) return (int8_t)(bits | 0xf0u);
    return (int8_t)(bits & 15u);
}

/* $7203. The three discarded draws between X and Y matter for replays. */
static void rock_velocity(uint8_t rock, uint8_t parent)
{
    int8_t vx = 0;
    int8_t vy = 0;
    if (parent < ROCK_COUNT) {
        vx = speed_x[parent];
        vy = speed_y[parent];
    }
    speed_x[rock] = rock_speed((int8_t)(vx + scatter(asteroid_random())));
    asteroid_random();
    asteroid_random();
    asteroid_random();
    speed_y[rock] = rock_speed((int8_t)(vy + scatter(asteroid_random())));
}

/* $7168. New waves grow by two up to eleven. Each rock starts on the
 * horizontal or vertical seam, outside the centre respawn area. */
static void launch_wave(void)
{
    uint8_t rock = ROCK_COUNT;
    uint8_t count;
    speed_x[SAUCER] = 0;
    speed_y[SAUCER] = 0;
    asteroid.wave_size += 2u;
    if (asteroid.wave_size > 11u) asteroid.wave_size = 11u;
    count = asteroid.wave_size;
    asteroid.rocks = count;
    asteroid.beat_period = 48u;
    asteroid.saucer_timer = 127u;
    if (asteroid.saucer_threshold < 10u) ++asteroid.saucer_threshold;
    while (count != 0u) {
        uint8_t edge;
        uint8_t cell;
        --count;
        --rock;
        kind[rock] = (uint8_t)((asteroid_random() & 24u) | 4u);
        rock_velocity(rock, SHIP);
        edge = asteroid_random();
        cell = (uint8_t)((edge >> 1) & 31u);
        if ((edge & 1u) != 0u) {
            if (cell >= 24u) cell &= 23u;
            position_x[rock] = 0u;
            position_y[rock] = (uint16_t)(((uint16_t)cell << 8) | (position_y[rock] & 255u));
        } else {
            position_x[rock] = (uint16_t)(((uint16_t)cell << 8) | (position_x[rock] & 255u));
            position_y[rock] = 0u;
        }
    }
}

static void center_ship(void)
{
    position_x[SHIP] = 0x1060u;
    position_y[SHIP] = 0x0c60u;
    speed_x[SHIP] = 0;
    speed_y[SHIP] = 0;
}

/* $7086. The integer speed is signed, the fractional part is unsigned.
 * The coasting correction has a one-unit bias on positive components.
 * Combine the two bytes explicitly instead of shifting negative values. */
static int16_t ship_velocity(int8_t velocity, uint8_t fraction,
                             uint8_t angle, uint8_t thrust)
{
    int16_t result = (int16_t)(((uint16_t)(uint8_t)velocity << 8) | fraction);
    if (thrust != 0u) {
        int16_t power = (int16_t)AST_SINE(angle);
        result = (int16_t)(result + power + power);
        if (result > 16383) return 16383;
        if (result < -16384) return -16383;
    } else if (result != 0) {
        result = (int16_t)(result - velocity - velocity);
        if (((uint8_t)velocity & 128u) == 0u) --result;
    }
    return result;
}

static void ship_controls(uint8_t buttons)
{
    uint8_t thrust = (uint8_t)(buttons & AST_THRUST);
    uint16_t speed;
    if ((buttons & AST_LEFT) != 0u) asteroid.angle += 3u;
    else if ((buttons & AST_RIGHT) != 0u) asteroid.angle -= 3u;
    if ((asteroid.tick & 1u) != 0u) return;
    speed = (uint16_t)ship_velocity(speed_x[SHIP], asteroid.vx_fraction,
                                   (uint8_t)(asteroid.angle + 64u), thrust);
    speed_x[SHIP] = (int8_t)(speed >> 8);
    asteroid.vx_fraction = (uint8_t)speed;
    speed = (uint16_t)ship_velocity(speed_y[SHIP], asteroid.vy_fraction,
                                   asteroid.angle, thrust);
    speed_y[SHIP] = (int8_t)(speed >> 8);
    asteroid.vy_fraction = (uint8_t)speed;
}

/* $6cd7. The shot inherits the ship's velocity and starts beyond its
 * nose. The board rotates negative numbers with sign extension. */
static int8_t half_velocity(int8_t speed)
{
    return (int8_t)(((uint8_t)speed >> 1) | ((uint8_t)speed & 128u));
}

static int8_t shot_speed(int8_t ship, int8_t speed)
{
    int8_t result = (int8_t)(ship + speed);
    if (((uint8_t)result & 128u) != 0u) {
        if ((uint8_t)result < (uint8_t)-111) return -111;
    } else if ((uint8_t)result > 111u) return 111;
    return result;
}

/* $6cf2. Both shooters share the same muzzle offset, speed limit
 * and lifetime. An occupied pair of enemy slots still costs a draw. */
static void launch_shot(uint8_t source, uint8_t angle, uint8_t limit, uint8_t first)
{
    uint8_t shot = limit;
    while (shot > first) {
        --shot;
        if (kind[shot] == 0u) {
            int8_t x = half_velocity(AST_SINE((uint8_t)(angle + 64u)));
            int8_t y = half_velocity(AST_SINE(angle));
            kind[shot] = 18u;
            speed_x[shot] = shot_speed(speed_x[source], x);
            speed_y[shot] = shot_speed(speed_y[source], y);
            position_x[shot] = (uint16_t)(position_x[source] + x + half_velocity(x));
            position_y[shot] = (uint16_t)(position_y[source] + y + half_velocity(y));
            if (source == SHIP) {
                AST_SOUND(AST_SOUND_FIRE, 1u);
            } else if (asteroid.status != AST_ATTRACT) {
                AST_SOUND(AST_SOUND_ENEMY_FIRE, 1u);
            }
            return;
        }
    }
}

/* $76f0. Divide the shorter axis by the longer one to four fractional
 * bits. Reflect a single octant back into the target's quadrant. The
 * diagonal (including a coincident target) has its own exact result. */
static const uint8_t aim_octant[16] = {
    0, 2, 5, 7, 10, 12, 15, 17, 19, 21, 23, 25, 26, 28, 29, 31
};

static uint8_t aim_angle(uint8_t dx, uint8_t dy)
{
    uint8_t x = dx & 128u ? (uint8_t)(0u - dx) : dx;
    uint8_t y = dy & 128u ? (uint8_t)(0u - dy) : dy;
    uint8_t angle = 32u;
    if (x != y) {
        uint8_t short_axis = x < y ? x : y;
        uint8_t long_axis = x < y ? y : x;
        uint8_t ratio = 0u;
        uint8_t bit;
        for (bit = 0u; bit < 4u; ++bit) {
            short_axis <<= 1;
            ratio <<= 1;
            if (short_axis >= long_axis) {
                short_axis -= long_axis;
                ++ratio;
            }
        }
        angle = aim_octant[ratio];
        if (x < y) angle = (uint8_t)(64u - angle);
    }
    if (dx & 128u) angle = (uint8_t)(128u - angle);
    if (dy & 128u) angle = (uint8_t)(0u - angle);
    return angle;
}

/* $6c54. Large saucers shoot at random. Small ones lead the muzzle by
 * subtracting half the saucer velocity from the scaled separation.
 * Across the horizontal seam the board complements X, without adding
 * one. At 35,000 points it halves the error and adds the compare carry. */
static void saucer_fire(void)
{
    uint8_t angle = asteroid_random();
    if (kind[SAUCER] == 1u) {
        uint8_t dx = (uint8_t)(((uint16_t)(position_x[SHIP] - position_x[SAUCER]) >> 6)
                              - half_velocity(speed_x[SAUCER]));
        uint8_t dy = (uint8_t)(((uint16_t)(position_y[SHIP] - position_y[SAUCER]) >> 6)
                              - half_velocity(speed_y[SAUCER]));
        uint8_t error;
        if (dx >= 64u && dx < 192u) dx ^= 255u;
        if (asteroid.score >= 0x3500u) {
            error = (uint8_t)(angle & 0x87u);
            if (error & 128u) error |= 0x78u;
            ++error;
        } else {
            error = (uint8_t)(angle & 0x8fu);
            if (error & 128u) error |= 0x70u;
        }
        angle = (uint8_t)(aim_angle(dx, dy) + error);
    }
    launch_shot(SAUCER, angle, FIRST_SHOT, ENEMY_SHOT);
}

/* $6e74. Fold draws 24..31 onto even rows 4..18. ASL of the low
 * three bits clears carry before ADC #4. The row also decides failure. */
static void hyperspace(void)
{
    uint8_t x = (uint8_t)(asteroid_random() & 31u);
    uint8_t y;
    if (x > 28u) x = 28u;
    if (x < 3u) x = 3u;
    asteroid.warp = 1u;
    asteroid_random();
    asteroid_random();
    asteroid_random();
    asteroid_random();
    y = (uint8_t)(asteroid_random() & 31u);
    if (y >= 24u) {
        y = (uint8_t)(((y & 7u) << 1) + 4u);
        if (y >= asteroid.rocks) asteroid.warp = 128u;
    }
    if (y > 20u) y = 20u;
    if (y < 3u) y = 3u;
    position_x[SHIP] = (uint16_t)(((uint16_t)x << 8) | (position_x[SHIP] & 255u));
    position_y[SHIP] = (uint16_t)(((uint16_t)y << 8) | (position_y[SHIP] & 255u));
    speed_x[SHIP] = 0;
    speed_y[SHIP] = 0;
    kind[SHIP] = 0u;
    asteroid.respawn = 48u;
}

static void lose_ship(void)
{
    --asteroid.lives;
    kind[SHIP] = 0xa0u;
    speed_x[SHIP] = 0;
    speed_y[SHIP] = 0;
    asteroid.respawn = 129u;
    AST_SOUND(AST_SOUND_EXPLODE, 0u);
}

/* $7139. Wait for a clear central square before a replacement appears. */
static uint8_t safe_to_spawn(void)
{
    uint8_t rock;
    for (rock = 0; rock <= SAUCER; ++rock) {
        if (kind[rock] != 0u) {
            uint8_t x = (uint8_t)(position_x[rock] >> 8);
            uint8_t y = (uint8_t)(position_y[rock] >> 8);
            if (x >= 12u && x < 20u && y >= 8u && y < 16u) return 0u;
        }
    }
    return 1u;
}

static void update_ship(uint8_t buttons, uint8_t pressed)
{
    if (kind[SHIP] >= 128u) return;
    if (kind[SHIP] != 0u) {
        if ((pressed & AST_FIRE) != 0u) launch_shot(SHIP, asteroid.angle, SLOT_COUNT, FIRST_SHOT);
        if ((buttons & AST_HYPERSPACE) != 0u) hyperspace();
        else {
            ship_controls(buttons);
            return;
        }
    }
    if (asteroid.respawn != 0u) --asteroid.respawn;
    if (asteroid.respawn == 0u) {
        if (asteroid.warp == 128u) lose_ship();
        else if (asteroid.warp != 0u) kind[SHIP] = 1u;
        else if (!safe_to_spawn()) asteroid.respawn = 1u;
        else if (kind[SAUCER]) asteroid.respawn = 2u;
        else kind[SHIP] = 1u;
        asteroid.warp = 0u;
    }
}

/* $702d. Leave at the horizontal edge instead of wrapping. */
static void dismiss_saucer(void)
{
    kind[SAUCER] = 0u;
    speed_x[SAUCER] = 0;
    speed_y[SAUCER] = 0;
    asteroid.saucer_timer = asteroid.saucer_interval;
}

/* $6bd0. Keep five bits of the previous position when rotating the
 * random byte into Y. The high half of that same seed chooses the side. */
static void launch_saucer(void)
{
    uint16_t y;
    if (asteroid.saucer_interval >= 38u) asteroid.saucer_interval -= 6u;
    y = (uint16_t)((uint16_t)asteroid_random() << 5);
    if (y >= 6144u) y &= 0x17ffu;
    position_y[SAUCER] = (uint16_t)(y | ((position_y[SAUCER] & 255u) >> 3));
    if ((asteroid.seed & 0x4000u) != 0u) {
        position_x[SAUCER] = 0u;
        speed_x[SAUCER] = 16;
    } else {
        position_x[SAUCER] = 8191u;
        speed_x[SAUCER] = -16;
    }
    kind[SAUCER] = 2u;
    if (asteroid.saucer_interval < 128u &&
        (asteroid.score >= 0x3000u || asteroid_random() > (asteroid.saucer_interval >> 1)))
        kind[SAUCER] = 1u;
}

/* $6b93. After the first three large visitors, the smaller, faster
 * siren becomes possible. Both sizes have the same horizontal speed. */
static const int8_t saucer_turn[4] = {-16, 0, 0, 16};

static void update_saucer(void)
{
    if ((asteroid.tick & 3u) != 0u || kind[SAUCER] >= 128u) return;
    if (kind[SAUCER] == 0u) {
        if (kind[SHIP] != 1u && asteroid.status != AST_ATTRACT) return;
        if (asteroid.saucer_quiet != 0u) --asteroid.saucer_quiet;
        --asteroid.saucer_timer;
        if (asteroid.saucer_timer != 0u) return;
        asteroid.saucer_timer = 1u;
        if (asteroid.saucer_quiet != 0u &&
            (asteroid.rocks == 0u || asteroid.rocks >= asteroid.saucer_threshold)) return;
        launch_saucer();
        return;
    }
    if ((asteroid.tick & 127u) == 0u)
        speed_y[SAUCER] = saucer_turn[asteroid_random() & 3u];
    if (asteroid.respawn != 0u && asteroid.status != AST_ATTRACT) return;
    --asteroid.saucer_timer;
    if (asteroid.saucer_timer == 0u) {
        asteroid.saucer_timer = 10u;
        saucer_fire();
    }
}

/* $755c. Keep the siren gate separate from the firing timer. */
static void saucer_sound(void)
{
    AST_SOUND(AST_SOUND_SAUCER, kind[SAUCER] < 128u ? kind[SAUCER] : 0u);
}

/* $7465. The six strokes of the ship drift independently. Their
 * signed velocities come from the interleaved pairs at $50ec. Keep
 * 8.8 offsets in ordinary RAM and drop one stroke every 16 phases. */
#define DEBRIS_PIECES 6u
static const int8_t drift_x[DEBRIS_PIECES] = {-40, 50, 0, 60, 10, -40};
static const int8_t drift_y[DEBRIS_PIECES] = {30, -20, -60, 20, 70, -40};
CC8B_BSS uint16_t debris_x[DEBRIS_PIECES];
CC8B_BSS uint16_t debris_y[DEBRIS_PIECES];
CC8B_BSS uint8_t debris_count;

static void scatter_ship(void)
{
    uint8_t piece = DEBRIS_PIECES;
    uint8_t phase = kind[SHIP];
    if (phase < 0xa0u) return;
    /* The original reloads just the whole bytes on the first two
     * phases. Even the fractional remainder of a previous death matters. */
    if (phase < 0xa2u) {
        while (piece) {
            --piece;
            debris_x[piece] = (uint16_t)((debris_x[piece] & 255u) |
                (((uint16_t)drift_x[piece] << 4) & 0xff00u));
            debris_y[piece] = (uint16_t)((debris_y[piece] & 255u) |
                (((uint16_t)drift_y[piece] << 4) & 0xff00u));
        }
    }
    piece = (uint8_t)(16u - (phase >> 4));
    debris_count = piece;
    while (piece) {
        --piece;
        debris_x[piece] += drift_x[piece];
        debris_y[piece] += drift_y[piece];
    }
}

/* $6f57. X wraps every 8192 subunits. Y wraps every 6144, retaining
 * the low byte when crossing either edge. */
static void move_objects(void)
{
    uint8_t object = SLOT_COUNT;
    while (object != 0u) {
        uint8_t state;
        --object;
        state = kind[object];
        if (state == 0u) continue;
        if (state >= 128u) {
            uint8_t advance = (uint8_t)(1u + ((256u - state) >> 4));
            if (object == SHIP) advance = (uint8_t)(asteroid.tick & 1u);
            kind[object] = (uint8_t)(state + advance);
            if (object == SHIP) {
                if (kind[object]) scatter_ship();
                else {
                    debris_count = 0u;
                    center_ship();
                }
            } else if (kind[object] == 0u) {
                if (object == SAUCER) dismiss_saucer();
                else {
                    --asteroid.rocks;
                    if (asteroid.rocks == 0u) asteroid.intermission = 127u;
                }
            }
        } else {
            uint16_t y;
            uint16_t x = (uint16_t)(position_x[object] + speed_x[object]);
            if (object == SAUCER && x >= 8192u) {
                dismiss_saucer();
                continue;
            }
            position_x[object] = (uint16_t)(x & 8191u);
            y = (uint16_t)(position_y[object] + speed_y[object]);
            if (y >= 6144u) {
                if (y < 6400u) y &= 255u;
                else y = (uint16_t)((y & 255u) | 0x1700u);
            }
            position_y[object] = y;
            if (object >= ENEMY_SHOT && (asteroid.tick & 3u) == 0u) --kind[object];
        }
    }
}

/* Latch the moving object's coordinates once. They are invariant while
 * up to 29 candidate targets are tested, including both axes per rock. */
CC8B_HOT uint16_t contact_x;
CC8B_HOT uint16_t contact_y;

/* $69f0. Reject the corners of an axis-aligned hit box. The negative
 * half-axis uses the one's complement before halving. */
static uint8_t contact(uint8_t target, uint8_t radius)
{
    if (target >= SLOT_COUNT) return 0u;
    /* Coordinates fit 13 bits. Bit 15 records the borrow. Keep the
     * two tests here so an 8-bit CPU can reject X before loading Y,
     * without passing four words through helpers for every pair. */
    uint16_t ax = (uint16_t)(position_x[target] - contact_x);
    uint16_t ay;
    uint8_t dx;
    uint8_t dy;
    if ((ax & 0x8000u) != 0u) ax = (uint16_t)~ax;
    if (ax >= 512u) return 0u;
    dx = (uint8_t)(ax >> 1);
    if (dx > radius) return 0u;
    ay = (uint16_t)(position_y[target] - contact_y);
    if ((ay & 0x8000u) != 0u) ay = (uint16_t)~ay;
    if (ay >= 512u) return 0u;
    dy = (uint8_t)(ay >> 1);
    if (dy > radius) return 0u;
    /* Even a large saucer against a large rock has a limit of 253. */
    return (uint8_t)(dy < (uint8_t)(radius - dx + (radius >> 1)));
}

static void award_points(uint16_t points)
{
    uint16_t old_score = asteroid.score;
    asteroid.score = eb_bcd_add16(old_score, points);
    if (((old_score ^ asteroid.score) & 0xf000u) != 0u) {
        ++asteroid.lives;
        AST_SOUND(AST_SOUND_EXTRA, 1u);
    }
}

/* $75ec. Children inherit their parent's position and velocity. The
 * first child gets horizontal scatter, the second gets vertical. */
static void split_rock(uint8_t rock)
{
    uint8_t size = (uint8_t)(kind[rock] & 7u);
    uint8_t child = ROCK_COUNT;
    uint8_t count = 2u;
    asteroid.saucer_quiet = 80u;
    if (asteroid.status != AST_ATTRACT) {
        AST_SOUND(AST_SOUND_EXPLODE, size);
    }
    if (size != 1u) {
        while (child != 0u && count != 0u) {
            --child;
            if (kind[child] != 0u) continue;
            ++asteroid.rocks;
            kind[child] = (uint8_t)((asteroid_random() & 24u) | (size >> 1));
            position_x[child] = position_x[rock];
            position_y[child] = position_y[rock];
            rock_velocity(child, rock);
            if (count == 2u) position_x[child] ^= (uint16_t)((speed_x[child] & 31u) << 1);
            else position_y[child] ^= (uint16_t)((speed_y[child] & 31u) << 1);
            --count;
        }
    }
    kind[rock] = 0xa0u;
    speed_x[rock] = 0;
    speed_y[rock] = 0;
}

static void break_rock(uint8_t rock)
{
    uint8_t size = (uint8_t)(kind[rock] & 7u);
    uint8_t points = 2u;
    if (size == 2u) points = 5u;
    if (size == 1u) points = 0x10u;
    award_points(points);
    split_rock(rock);
}

static void hit_saucer(uint8_t player_hit)
{
    if (player_hit != 0u) {
        award_points(kind[SAUCER] == 1u ? 0x0100u : 0x0020u);
        asteroid.saucer_timer = asteroid.saucer_interval;
        AST_SOUND(AST_SOUND_EXPLODE, kind[SAUCER]);
    }
    kind[SAUCER] = 0xa0u;
    speed_x[SAUCER] = 0;
    speed_y[SAUCER] = 0;
}

/* Low two bits of the size code select large (4), small (1), or medium (2).
 * The fourth index is unused. The ship adds 28 to the contact radius. */
static const uint8_t rock_radius[4] = {132u, 42u, 72u, 0u};

/* Shots test the saucer before rocks. The saucer checks the player
 * before rocks, as do its shots. Resolve the ship last. */
static void collide_object(uint8_t object)
{
    if (object >= SLOT_COUNT) return;
    uint8_t rock = ROCK_COUNT;
    uint8_t state = kind[object];
    uint8_t padding = 0u;
    if (state == 0u || state >= 128u) return;
    contact_x = position_x[object];
    contact_y = position_y[object];
    if (object == SHIP) padding = 28u;
    else if (object == SAUCER) {
        padding = state == 1u ? 19u : 37u;
        if (kind[SHIP] == 1u && contact(SHIP, (uint8_t)(42u + padding)) != 0u) {
            lose_ship();
            hit_saucer(1u);
            return;
        }
    } else if (object < FIRST_SHOT) {
        if (kind[SHIP] == 1u && contact(SHIP, 42u)) {
            kind[object] = 0u;
            lose_ship();
            return;
        }
    } else if (kind[SAUCER] != 0u && kind[SAUCER] < 128u &&
               contact(SAUCER, rock_radius[kind[SAUCER]]) != 0u) {
        kind[object] = 0u;
        hit_saucer(1u);
        return;
    }
    /* The byte wraps to 255 after the final slot. */
    while (--rock < ROCK_COUNT) {
        uint8_t radius;
        state = kind[rock];
        if (state == 0u || state >= 128u) continue;
        radius = (uint8_t)(rock_radius[state & 3u] + padding);
        if (contact(rock, radius) == 0u) continue;
        if (object == SAUCER) {
            hit_saucer(0u);
            split_rock(rock);
        } else if (object >= ENEMY_SHOT && object < FIRST_SHOT) {
            kind[object] = 0u;
            split_rock(rock);
        } else {
            if (object == SHIP) lose_ship();
            else kind[object] = 0u;
            break_rock(rock);
        }
        return;
    }
}

static void collisions(void)
{
    uint8_t shot = SLOT_COUNT;
    while (shot > ENEMY_SHOT) {
        --shot;
        collide_object(shot);
    }
    collide_object(SAUCER);
    collide_object(SHIP);
}

/* Construct a display list in writable memory. DVG addresses are word
 * indices. The stored pointers for ship outlines are 6502 byte addresses,
 * while the rock and font tables already contain complete call commands. */
#define EXPLOSION_CALLS 0x087cu
#define ROCK_CALLS      0x08efu
#define SAUCER_CALL     0x0928u
#define SHIP_POINTERS   0x0937u
#define FONT_CALLS      0x0b6au
#define LIFE_ICON       0x0a6du

static void emit(uint16_t word)
{
    dvg_words[asteroid.display_end] = word;
    ++asteroid.display_end;
}

static void beam_position(uint16_t x, uint16_t y, uint8_t scale)
{
    emit((uint16_t)(0xa000u | y));
    emit((uint16_t)(((uint16_t)scale << 12) | x));
}

/* $750b. The vector chip contains seventeen angles in the first
 * quadrant. Mirror the signs of both short and long vectors as needed.
 * The optional second contour after the first return is the exhaust. */
static void ship_outline(uint8_t thrust)
{
    uint8_t angle = asteroid.angle;
    uint16_t horizontal = 0u;
    uint16_t vertical = 0u;
    uint16_t source;
    if (angle > 127u) {
        angle = (uint8_t)(0u - angle);
        vertical = 0x0400u;
    }
    if (angle >= 64u) {
        angle = (uint8_t)(128u - angle);
        horizontal = 0x0400u;
    }
    source = (uint16_t)((dvg_words[SHIP_POINTERS + (angle >> 2)] - 0x4000u) >> 1);
    while (source >= 0x0800u && source < 0x0bffu) {
        uint16_t word = dvg_words[source];
        ++source;
        if (word >= 0xf000u) {
            emit((uint16_t)(word ^ vertical ^ (horizontal >> 8)));
        } else if (word < 0xa000u) {
            emit((uint16_t)(word ^ vertical));
            emit((uint16_t)(dvg_words[source] ^ horizontal));
            ++source;
        } else if (thrust != 0u && (asteroid.tick & 4u) != 0u) {
            thrust = 0u;
        } else return;
    }
}

/* $74d8. The board blanks back to the center between fragments. An
 * absolute blank move to each new stroke gives the same lit segments. */
#define DEBRIS_STROKES 0x0870u
static void draw_debris(void)
{
    uint8_t piece = debris_count;
    while (piece) {
        uint16_t x;
        uint16_t y;
        --piece;
        x = (uint16_t)((position_x[SHIP] >> 3) + (int8_t)(debris_x[piece] >> 8));
        y = (uint16_t)((position_y[SHIP] >> 3) + (int8_t)(debris_y[piece] >> 8));
        beam_position(x & 0xfffu, y & 0xfffu, 0u);
        emit(dvg_words[DEBRIS_STROKES + piece]);
    }
}

static void display_objects(uint8_t thrust)
{
    uint8_t object = SLOT_COUNT;
    while (object != 0u) {
        uint8_t state;
        uint8_t scale = 0u;
        --object;
        state = kind[object];
        if (state == 0u) continue;
        if (object == SHIP && state >= 128u) {
            /* A collision follows movement. That tick still shows the hull. */
            if (debris_count) {
                draw_debris();
                continue;
            }
            state = 1u;
        }
        if (state >= 128u) {
            scale = (uint8_t)(((state >> 4) + 1u) & 15u);
        } else if ((state & 1u) != 0u) scale = 14u;
        else if ((state & 2u) != 0u) scale = 15u;
        beam_position((uint16_t)(position_x[object] >> 3),
                      (uint16_t)(position_y[object] >> 3), scale);
        if (state >= 128u) {
            emit(dvg_words[EXPLOSION_CALLS + ((state >> 2) & 3u)]);
        } else if (object == SAUCER) {
            /* $737c. Both sizes use the same call stored at $5250.
             * The low two bits of state already selected the scale. */
            emit(dvg_words[SAUCER_CALL]);
        } else if (object == SHIP) {
            ship_outline(thrust);
        } else if (object < SHIP) {
            emit(dvg_words[ROCK_CALLS + ((state >> 3) & 3u)]);
        } else {
            emit(0xf070u);
        }
    }
}

static void digit(uint8_t value)
{
    emit(dvg_words[FONT_CALLS + 1u + (value & 15u)]);
}

static void score_digits(uint16_t score)
{
    digit((uint8_t)(score >> 12));
    digit((uint8_t)(score >> 8));
    digit((uint8_t)(score >> 4));
    digit((uint8_t)score);
    digit(0u);
}

/* The vector font has a blank, ten digits, then A through Z. Each
 * character advances 24 beam units at scale one. Pad rows to 12 so a
 * sprite renderer can also take four letters at a time. */
static const uint8_t notice_letters[] = "GAME OVER   COINPLAYER  PUSH START  HIGH SCORES LEFT RIGHT  H TO ENTER  ";

static void letters(uint8_t first, uint8_t count)
{
    while (count != 0u) {
        uint8_t letter = notice_letters[first];
        uint8_t glyph = 0u;
        if (letter != ' ') glyph = (uint8_t)(letter - 'A' + 11u);
        emit(dvg_words[FONT_CALLS + glyph]);
        ++first;
        --count;
    }
}

static void display_score(void)
{
    uint8_t icons = asteroid.lives;
    if (asteroid.players == 2u && asteroid.status < AST_SCORES) {
        beam_position(36u, 724u, 1u);
        emit(dvg_words[FONT_CALLS + 26u]); /* P */
        digit((uint8_t)(asteroid.player + 1u));
    }
    if (asteroid.banner) {
        beam_position(400u, 600u, 1u);
        letters(16u, 7u);
        digit((uint8_t)(asteroid.player + 1u));
    }
    beam_position(100u, 724u, 1u);
    score_digits(asteroid.score);
    beam_position(160u, 684u, 14u);
    while (icons != 0u) {
        emit((uint16_t)(0xc000u | LIFE_ICON));
        --icons;
    }
}

static void name_letters(uint8_t row, uint8_t editing)
{
    uint8_t i;
    uint8_t offset = (uint8_t)(row * 3u);
    for (i = 0u; i < 3u; ++i) {
        uint8_t glyph = initials[offset + i];
        if (glyph != 0u) glyph += 10u;
        if (editing != 0u && i == asteroid.letter && (asteroid.tick & 16u) != 0u)
            glyph = 0u;
        emit(dvg_words[FONT_CALLS + glyph]);
    }
}

static void display_end_of_game(void)
{
    uint8_t row;
    if (asteroid.status <= AST_WAITING) {
        beam_position(400u, 628u, 1u);
        letters(0u, 9u);
        return;
    }
    if (asteroid.status == AST_INITIALS) {
        beam_position(380u, 592u, 1u);
        letters(36u, 11u);
        beam_position(440u, 456u, 2u);
        name_letters(asteroid.rank, 1u);
        beam_position(392u, 304u, 1u);
        letters(48u, 10u);
        beam_position(392u, 240u, 1u);
        letters(60u, 10u);
        return;
    }
    if (asteroid.status == AST_SCORES) {
        uint16_t y = 576u;
        beam_position(380u, 644u, 1u);
        letters(36u, 11u);
        for (row = 0u; row < SCORE_COUNT; ++row) {
            if (high_scores[row] == 0u) break;
            beam_position(368u, y, 1u);
            score_digits(high_scores[row]);
            beam_position(584u, y, 1u);
            name_letters(row, 0u);
            y -= 48u;
        }
    }
    /* $689d, $693b. The one-coin price stays on the screen even when
     * the PUSH START message blinks. The editor suppresses both. */
    beam_position(320u, 100u, 1u);
    digit(1u);
    letters(11u, 5u);
    letters(11u, 1u);
    digit(1u);
    letters(11u, 1u);
    letters(16u, 4u);
    if (asteroid.credits && !(asteroid.tick & 32u)) {
        beam_position(400u, 664u, 1u);
        letters(24u, 10u);
    }
}

/* $6ed8, $71df. A paid start clears the object flags, not the
 * coordinates. Launching the next field reuses the low byte along
 * the seam, including motion accumulated during the attract display. */
static void empty_field(void)
{
    uint8_t slot;
    for (slot = 0u; slot < SLOT_COUNT; ++slot) kind[slot] = 0u;
    asteroid.rocks = 0u;
    asteroid.wave_size = 2u;
}

/* $7cf3 → $6803. Power on in a silent moving field without a ship.
 * The ten scores survive additional credits but not a cabinet reset. */
void asteroid_reset_state(void)
{
    uint8_t i;
    for (i = 0u; i < SCORE_COUNT; ++i) high_scores[i] = 0u;
    for (i = 0u; i < 30u; ++i) initials[i] = 0u;
    debris_count = 0u;
    for (i = 0u; i < DEBRIS_PIECES; ++i) {
        debris_x[i] = 0u;
        debris_y[i] = 0u;
    }
    asteroid.seed = 0u;
    asteroid.score = 0u;
    asteroid.previous = 0u;
    asteroid.credits = 0u;
    asteroid.coin_release = 0u;
    asteroid.coin_ticks = 0u;
    asteroid.tick = 0u;
    asteroid.front_clock = 0u;
    asteroid.players = 0u;
    asteroid.player = 0u;
    asteroid.lives = 0u;
    asteroid.other_lives = 0u;
    asteroid.other_score = 0u;
    asteroid.letter = 0u;
    asteroid.confirm_history = 0u;
    asteroid.rank = NO_RANK;
    asteroid.next_rank = NO_RANK;
    asteroid.status = AST_ATTRACT;
    asteroid.banner = 0u;
    asteroid.ready = 0u;
    asteroid.angle = 0u;
    asteroid.vx_fraction = 0u;
    asteroid.vy_fraction = 0u;
    asteroid.warp = 0u;
    asteroid.beat_latch = 0u;
    asteroid.beat_timer = 0u;
    asteroid.beat_gate = 0u;
    empty_field();
    for (i = 0u; i < SLOT_COUNT; ++i) {
        parked_kind[i] = 0u;
        position_x[i] = parked_x[i] = 0u;
        position_y[i] = parked_y[i] = 0u;
        speed_x[i] = parked_vx[i] = 0;
        speed_y[i] = parked_vy[i] = 0;
    }
    parked.rocks = 0u;
    parked.wave_size = 0u;
    parked.saucer_timer = 0u;
    parked.saucer_interval = 0u;
    parked.saucer_quiet = 0u;
    parked.saucer_threshold = 0u;
    parked.intermission = 0u;
    parked.beat_period = 0u;
    parked.respawn = 0u;
    asteroid.saucer_quiet = 0u;
    asteroid.saucer_threshold = 0u;
    asteroid.saucer_interval = 0u;
    asteroid.intermission = 0u;
    asteroid.respawn = 0u;
    launch_wave();
}

/* $7a93. A keyboard or pad press represents one valid coin leaving
 * the chute. At four scans per refresh the board takes two ticks to
 * accept the release and 30 more to pay it. A second acceptance pays
 * the previous coin immediately. A held key never feeds more coins. */
static void scan_coin(uint8_t pressed)
{
    if (pressed & AST_COIN) asteroid.coin_release = 2u;
    if (asteroid.coin_ticks && !--asteroid.coin_ticks) ++asteroid.credits;
    if (asteroid.coin_release && !--asteroid.coin_release) {
        if (asteroid.coin_ticks) ++asteroid.credits;
        asteroid.coin_ticks = 30u;
    }
}

static void prepare_field(void)
{
    center_ship();
    asteroid.respawn = 1u;
    asteroid.intermission = 127u;
    asteroid.beat_period = 48u;
    asteroid.saucer_timer = 146u;
    asteroid.saucer_interval = 146u;
    asteroid.saucer_threshold = 5u;
}

/* $68c4..693a. The second page receives its wave immediately. The
 * active page stays empty during PLAYER 1. Neither the random stream
 * nor the free-running tick counter starts over on a paid game. */
static void start_game(uint8_t players)
{
    asteroid.players = players;
    asteroid.credits -= players;
    asteroid.player = 0u;
    asteroid.lives = 3u;
    asteroid.other_lives = 0u;
    asteroid.score = 0u;
    asteroid.other_score = 0u;
    asteroid.status = AST_PLAYING;
    asteroid.rank = NO_RANK;
    asteroid.next_rank = NO_RANK;
    asteroid.letter = 0u;
    asteroid.confirm_history = 0u;
    asteroid.ready = 128u;
    asteroid.warp = 0u;
    asteroid.beat_latch = 4u;
    asteroid.beat_timer = 4u;
    asteroid.beat_gate = 0u;
    if (players == 2u) {
        asteroid.other_lives = 3u;
        exchange_fields();
        empty_field();
        if (!asteroid.intermission) launch_wave();
        prepare_field();
        exchange_fields();
    } else {
        /* $68f0 writes these timers on both pages, even in solo play.
         * The next two-player start can still observe the parked delay. */
        parked.respawn = 1u;
        parked.intermission = 127u;
        parked.beat_period = 48u;
        parked.saucer_timer = 146u;
        parked.saucer_interval = 146u;
        parked.saucer_threshold = 5u;
    }
    empty_field();
    prepare_field();
}

void asteroid_reset(void)
{
    asteroid_reset_state();
    asteroid.display_end = 0u;
    emit(0xb000u);
}

/* $6960 and $7588. The period controls silence between tones. Sample
 * it on the falling edge, because it can change during the four ticks
 * of sound. Hyperspace keeps the beat running while the ship is hidden. */
static void accelerate_beat(void)
{
    /* During PLAYER the board skips the period change, including the
     * last countdown tick. The gate and silent interval still update. */
    if (!asteroid.banner && (asteroid.tick & 63u) == 0u && asteroid.beat_period > 8u)
        --asteroid.beat_period;
}

static void heartbeat(void)
{

    if (asteroid.rocks != 0u && (kind[SHIP] & 128u) == 0u &&
        (kind[SHIP] | asteroid.warp) != 0u) {
        if (asteroid.beat_gate == 0u) {
            --asteroid.beat_timer;
            if (asteroid.beat_timer == 0u) {
                asteroid.beat_gate = 4u;
                asteroid.beat_latch ^= 0x14u;
                AST_SOUND(AST_SOUND_BEAT, (asteroid.beat_latch & 4u) != 0u ? 2u : 1u);
            }
            return;
        }
        --asteroid.beat_gate;
        if (asteroid.beat_gate != 0u) return;
    }

    /* Explosions and empty waves close the output immediately but
     * leave the gate countdown suspended until play resumes. */
    if ((asteroid.beat_latch & 0x10u) != 0u) {
        asteroid.beat_latch &= 15u;
        AST_SOUND(AST_SOUND_BEAT, 0u);
    }
    asteroid.beat_timer = asteroid.beat_period;
}

/* $765c. Insert below equal scores, shifting the three initials with
 * each displaced row. Zero never qualifies, even on an empty machine. */
static uint8_t insert_score(uint16_t score)
{
    uint8_t row = SCORE_COUNT;
    uint8_t end = 30u;
    while (row != 0u && score > high_scores[row - 1u]) {
        --row;
        end -= 3u;
        if (row != SCORE_COUNT - 1u) {
            high_scores[row + 1u] = high_scores[row];
            initials[end + 3u] = initials[end];
            initials[end + 4u] = initials[end + 1u];
            initials[end + 5u] = initials[end + 2u];
        }
    }
    if (row == SCORE_COUNT) return NO_RANK;
    high_scores[row] = score;
    initials[end] = 1u;
    initials[end + 1u] = 0u;
    initials[end + 2u] = 0u;
    return row;
}

/* $765c inserts P2 first and edits that row first. Inserting P1 above
 * it can move the row down or push it out of the ten best scores. */
static void rank_score(void)
{
    asteroid.status = AST_WAITING;
    if (asteroid.players == 2u) {
        uint8_t second;
        uint8_t last_seat = asteroid.player;
        if (last_seat) change_seat();
        second = insert_score(asteroid.other_score);
        asteroid.rank = insert_score(asteroid.score);
        if (second != NO_RANK) {
            if (asteroid.rank <= second) ++second;
            if (second < SCORE_COUNT) {
                asteroid.next_rank = asteroid.rank;
                asteroid.rank = second;
                change_seat();
            }
        }
        /* $6db4 selects the editor's physical page as well as score. */
        if (asteroid.player != last_seat) exchange_fields();
    } else asteroid.rank = insert_score(asteroid.score);
    asteroid.front_clock = asteroid.rank == NO_RANK ? 255u : 0xf0u;
}

/* $6d90. Rotation repeats every eight ticks. The hyperspace switch
 * confirms a letter after two released samples and three held samples. */
static void edit_initials(uint8_t buttons)
{
    uint8_t index = (uint8_t)(asteroid.rank * 3u + asteroid.letter);
    uint8_t letter;
    asteroid.confirm_history = (uint8_t)((asteroid.confirm_history << 1) |
                                         ((buttons & AST_HYPERSPACE) >> 4));
    if ((asteroid.confirm_history & 31u) == 7u) {
        ++asteroid.letter;
        if (asteroid.letter < 3u) {
            ++index;
            initials[index] = 1u;
            asteroid.front_clock = 0xf4u;
        }
    }
    if (asteroid.letter == 3u || asteroid.front_clock == 0u) {
        asteroid.letter = 0u;
        /* Timeout clears both pending names. A confirmed third letter
         * passes the controls to the next qualifier. Both select page 1. */
        if (!asteroid.front_clock) asteroid.next_rank = NO_RANK;
        asteroid.front_clock = 0xf0u;
        asteroid.rank = asteroid.next_rank;
        asteroid.next_rank = NO_RANK;
        if (asteroid.player) {
            exchange_fields();
            change_seat();
        }
        return;
    }
    if ((asteroid.tick & 7u) != 0u) return;
    letter = initials[index];
    if ((buttons & AST_LEFT) != 0u) letter = letter == 26u ? 0u : (uint8_t)(letter + 1u);
    else if ((buttons & AST_RIGHT) != 0u) letter = letter == 0u ? 26u : (uint8_t)(letter - 1u);
    initials[index] = letter;
}

static void wave_timer(void)
{
    /* $6876 tests the old timer at the tail of the tick. It also runs
     * on the second player's already populated field. */
    if (asteroid.intermission) --asteroid.intermission;
    else if (!asteroid.rocks && !kind[SAUCER]) launch_wave();
}

/* $73c4. Alternate the ten best scores with a silent field. There is
 * no player in attract mode, and a saucer hitting a rock earns nothing. */
static void idle_frame(uint8_t buttons)
{
    if (asteroid.rank != NO_RANK) edit_initials(buttons);
    if (asteroid.rank != NO_RANK) asteroid.status = AST_INITIALS;
    else if ((asteroid.front_clock & 4u) == 0u && high_scores[0] != 0u)
        asteroid.status = AST_SCORES;
    else {
        asteroid.status = AST_ATTRACT;
        update_saucer();
        move_objects();
        collisions();
    }
    asteroid_random();
    wave_timer();
}

/* Advance one tick. A sprite adapter can draw directly from the object
 * arrays without allocating or constructing a vector display list. */
void asteroid_update(uint8_t buttons)
{
    uint8_t pressed = (uint8_t)(buttons & (uint8_t)~asteroid.previous);
    asteroid.previous = buttons;
    scan_coin(pressed);
    if (!++asteroid.tick) ++asteroid.front_clock;
    asteroid.banner = asteroid.ready;
    if (asteroid.ready) --asteroid.ready;
    if (asteroid.status >= AST_WAITING) {
        /* $68b0 reads switch levels. Start 1 wins simultaneous presses. */
        if (asteroid.credits && (buttons & AST_START)) start_game(1u);
        else if (asteroid.credits >= 2u && (buttons & AST_START_TWO)) start_game(2u);
        else idle_frame(buttons);
        return;
    }
    accelerate_beat();

    /* $6970. Cabinet decisions precede motion and hits. Wait for the
     * final shot, which could still earn a replacement ship. */
    if (asteroid.lives == 0u &&
        (kind[FIRST_SHOT] | kind[FIRST_SHOT+1] | kind[FIRST_SHOT+2] | kind[FIRST_SHOT+3]) == 0u)
        asteroid.status = AST_GAME_OVER;

    /* $6992. Death sets $81. The first update after the explosion
     * decrements it to $80. On the following cabinet pass the board
     * loads $10 for a replacement or leaves play if no ships remain. */
    if (kind[SHIP] == 0u && asteroid.respawn == 128u) {
        asteroid.respawn = 16u;
        /* $69cf mutes the cabinet but leaves the last field intact.
         * The normal end-of-tick random draw and wave clock still run. */
        if (!(asteroid.lives | asteroid.other_lives)) {
            AST_SOUND(AST_SOUND_SAUCER, 0u);
            rank_score();
            if (asteroid.rank != NO_RANK) edit_initials(buttons);
            asteroid_random();
            wave_timer();
            return;
        }
        dismiss_saucer();
        /* $69b1 starts the prompt even when the other player is out
         * and this player earned a spare ship. Only the swap is optional. */
        if (asteroid.players == 2u) {
            if (asteroid.other_lives) {
                exchange_fields();
                change_seat();
            }
            asteroid.ready = 128u;
            asteroid.status = AST_PLAYING;
        }
    }
    if (!asteroid.ready) {
        update_ship(buttons, pressed);
        update_saucer();
    }
    move_objects();
    collisions();
    AST_SOUND(AST_SOUND_THRUST, (uint8_t)(kind[SHIP] == 1u && (buttons & AST_THRUST) != 0u));
    heartbeat();
    saucer_sound();
    asteroid_random();
    wave_timer();
}

void asteroid_frame(uint8_t buttons)
{
    asteroid_update(buttons);
    asteroid.display_end = 0u;
    if (asteroid.status <= AST_GAME_OVER || asteroid.status == AST_ATTRACT)
        display_objects((uint8_t)(buttons & AST_THRUST));
    display_score();
    if (asteroid.status != AST_PLAYING) display_end_of_game();
    emit(0xb000u);
}
