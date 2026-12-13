/* Asteroids one-player core and digital vector display-list reader.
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

#define AST_SOUND_THRUST  1u
#define AST_SOUND_FIRE    2u
#define AST_SOUND_EXPLODE 3u
#define AST_SOUND_EXTRA   4u
#define AST_SOUND_BEAT    5u

#ifndef AST_SOUND
#define AST_SOUND(event, value)
#endif

/* Slots keep the board's descending traversal order. The four player
 * shots occupy the last slots. Saucer objects are still pending. */
#define ROCK_COUNT 27u
#define SHIP       27u
#define FIRST_SHOT 28u
#define SLOT_COUNT 32u

/* A final shot can still win an extra ship while the player explodes. */
#define AST_PLAYING   0u
#define AST_GAME_OVER 1u
#define AST_WAITING   2u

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
} asteroid_t;
CC8B_HOT asteroid_t asteroid;

/* Motion uses eighths of a display unit. Each array has the same slot
 * number for the same object. Kind holds shape and size for a rock, the
 * time to live for a shot, or a high-bit fragmentation countdown. */
CC8B_BSS uint16_t position_x[SLOT_COUNT];
CC8B_BSS uint16_t position_y[SLOT_COUNT];
CC8B_BSS int8_t speed_x[SLOT_COUNT];
CC8B_BSS int8_t speed_y[SLOT_COUNT];
CC8B_BSS uint8_t kind[SLOT_COUNT];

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
    asteroid.wave_size += 2u;
    if (asteroid.wave_size > 11u) asteroid.wave_size = 11u;
    count = asteroid.wave_size;
    asteroid.rocks = count;
    asteroid.beat_period = 48u;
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

static void fire_shot(void)
{
    uint8_t shot = SLOT_COUNT;
    while (shot > FIRST_SHOT) {
        --shot;
        if (kind[shot] == 0u) {
            int8_t x = half_velocity(AST_SINE((uint8_t)(asteroid.angle + 64u)));
            int8_t y = half_velocity(AST_SINE(asteroid.angle));
            kind[shot] = 18u;
            speed_x[shot] = shot_speed(speed_x[SHIP], x);
            speed_y[shot] = shot_speed(speed_y[SHIP], y);
            position_x[shot] = (uint16_t)(position_x[SHIP] + x + half_velocity(x));
            position_y[shot] = (uint16_t)(position_y[SHIP] + y + half_velocity(y));
            AST_SOUND(AST_SOUND_FIRE, 1u);
            return;
        }
    }
}

/* $6e74. The carry from comparing a Y draw against 24 contributes one
 * to the doubled value. The resulting value also decides warp failure. */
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
        y = (uint8_t)(((y & 7u) << 1) + 5u);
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
    for (rock = 0; rock < ROCK_COUNT; ++rock) {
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
        if ((pressed & AST_FIRE) != 0u) fire_shot();
        if ((buttons & AST_HYPERSPACE) != 0u) hyperspace();
        else {
            ship_controls(buttons);
            return;
        }
    }
    if (asteroid.respawn != 0u) --asteroid.respawn;
    if (asteroid.respawn == 0u) {
        if (asteroid.warp == 128u) lose_ship();
        else if (asteroid.warp != 0u || safe_to_spawn() != 0u) kind[SHIP] = 1u;
        else asteroid.respawn = 1u;
        asteroid.warp = 0u;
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
            if (kind[object] == 0u) {
                if (object == SHIP) center_ship();
                else {
                    --asteroid.rocks;
                    if (asteroid.rocks == 0u) asteroid.intermission = 127u;
                }
            }
        } else {
            uint16_t y;
            position_x[object] = (uint16_t)((position_x[object] + speed_x[object]) & 8191u);
            y = (uint16_t)(position_y[object] + speed_y[object]);
            if (y >= 6144u) {
                if (y < 6400u) y &= 255u;
                else y = (uint16_t)((y & 255u) | 0x1700u);
            }
            position_y[object] = y;
            if (object >= FIRST_SHOT && (asteroid.tick & 3u) == 0u) --kind[object];
        }
    }
}

/* $69f0. Reject the corners of an axis-aligned hit box. The negative
 * half-axis uses the one's complement before halving. */
static uint8_t separation(uint16_t left, uint16_t right)
{
    /* Both coordinates fit in 13 bits. Bit 15 records the borrow. */
    uint16_t distance = (uint16_t)(left - right);
    if ((distance & 0x8000u) != 0u) distance = (uint16_t)~distance;
    /* Even a large rock against the ship has radius only 160. */
    if (distance >= 512u) return 255u;
    return (uint8_t)(distance >> 1);
}

static uint8_t contact(uint8_t rock, uint16_t x, uint16_t y, uint8_t radius)
{
    uint8_t dx = separation(position_x[rock], x);
    uint8_t dy;
    if (dx > radius) return 0u;
    dy = separation(position_y[rock], y);
    if (dy > radius) return 0u;
    /* After the axis checks, the remaining diagonal limit fits a byte. */
    return (uint8_t)(dy < (uint8_t)(radius - dx + (radius >> 1)));
}

/* $75ec. Children inherit their parent's position and velocity. The
 * first child gets horizontal scatter, the second gets vertical. */
static void break_rock(uint8_t rock)
{
    uint8_t size = (uint8_t)(kind[rock] & 7u);
    uint8_t child = ROCK_COUNT;
    uint8_t count = 2u;
    uint8_t points = 2u;
    uint16_t old_score = asteroid.score;
    if (size == 2u) points = 5u;
    if (size == 1u) points = 0x10u;
    asteroid.score = eb_bcd_add16(old_score, points);
    if (((old_score ^ asteroid.score) & 0xf000u) != 0u) {
        ++asteroid.lives;
        AST_SOUND(AST_SOUND_EXTRA, 1u);
    }
    AST_SOUND(AST_SOUND_EXPLODE, size);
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

/* Low two bits of the size code select large (4), small (1), or medium (2).
 * The fourth index is unused. The ship adds 28 to the contact radius. */
static const uint8_t rock_radius[4] = {132u, 42u, 72u, 0u};

static void collisions(void)
{
    uint8_t object = SLOT_COUNT;
    while (object > SHIP) {
        uint8_t rock = ROCK_COUNT;
        uint8_t state;
        uint8_t padding = 0u;
        uint16_t x;
        uint16_t y;
        --object;
        state = kind[object];
        if (state == 0u || state >= 128u) continue;
        if (object == SHIP) padding = 28u;
        /* Reuse the same coordinates for up to 27 rock tests. */
        x = position_x[object];
        y = position_y[object];
        while (rock != 0u) {
            uint8_t radius;
            --rock;
            state = kind[rock];
            if (state == 0u || state >= 128u) continue;
            radius = (uint8_t)(rock_radius[state & 3u] + padding);
            if (contact(rock, x, y, radius) != 0u) {
                if (object == SHIP) lose_ship();
                else kind[object] = 0u;
                break_rock(rock);
                break;
            }
        }
    }
}

/* Construct a display list in writable memory. DVG addresses are word
 * indices. The stored pointers for ship outlines are 6502 byte addresses,
 * while the rock and font tables already contain complete call commands. */
#define EXPLOSION_CALLS 0x087cu
#define ROCK_CALLS      0x08efu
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

static void display_objects(uint8_t thrust)
{
    uint8_t object = SLOT_COUNT;
    while (object != 0u) {
        uint8_t state;
        uint8_t scale = 0u;
        --object;
        state = kind[object];
        if (state == 0u) continue;
        if (state >= 128u) {
            scale = (uint8_t)(((state >> 4) + 1u) & 15u);
        } else if ((state & 1u) != 0u) scale = 14u;
        else if ((state & 2u) != 0u) scale = 15u;
        beam_position((uint16_t)(position_x[object] >> 3),
                      (uint16_t)(position_y[object] >> 3), scale);
        if (state >= 128u) {
            emit(dvg_words[EXPLOSION_CALLS + ((state >> 2) & 3u)]);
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

static void display_score(void)
{
    uint8_t icons = asteroid.lives;
    beam_position(100u, 724u, 1u);
    digit((uint8_t)(asteroid.score >> 12));
    digit((uint8_t)(asteroid.score >> 8));
    digit((uint8_t)(asteroid.score >> 4));
    digit((uint8_t)asteroid.score);
    digit(0u);
    beam_position(160u, 684u, 14u);
    while (icons != 0u) {
        emit((uint16_t)(0xc000u | LIFE_ICON));
        --icons;
    }
}

/* The vector font has a blank, ten digits, then A through Z. Each
 * character advances 24 beam units at scale one. Pad rows to 12 so a
 * sprite renderer can also take four letters at a time. */
static const uint8_t notice_letters[] = "GAME OVER   INSERT COIN PUSH START  ";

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

static void display_end_of_game(void)
{
    /* $6970. Keep the final score on screen. The start prompt moves
     * into the visible 768-line field until attract mode is available. */
    beam_position(400u, 628u, 1u);
    letters(0u, 9u);
    if (asteroid.status == AST_WAITING) {
        if (asteroid.credits == 0u) {
            beam_position(384u, 356u, 1u);
            letters(12u, 11u);
        } else {
            beam_position(396u, 356u, 1u);
            letters(24u, 10u);
        }
    }
}

static void new_game(void)
{
    uint8_t object;
    for (object = 0; object < SLOT_COUNT; ++object) {
        kind[object] = 0u;
        position_x[object] = 0u;
        position_y[object] = 0u;
        speed_x[object] = 0;
        speed_y[object] = 0;
    }
    asteroid.angle = 0u;
    asteroid.tick = 0u;
    asteroid.vx_fraction = 0u;
    asteroid.vy_fraction = 0u;
    asteroid.respawn = 0u;
    asteroid.warp = 0u;
    asteroid.lives = 3u;
    asteroid.status = AST_PLAYING;
    asteroid.score = 0u;
    asteroid.wave_size = 2u;
    asteroid.intermission = 0u;
    /* Direct play skips the cabinet start delay. At the first wave
     * the silent interval has already reloaded from the period. */
    asteroid.beat_latch = 4u;
    asteroid.beat_gate = 0u;
    asteroid.beat_timer = 48u;
    center_ship();
    kind[SHIP] = 1u;
    launch_wave();
}

/* Start directly on a board for play testing. Later games consume
 * one credit. Original attract and start sequences are still pending. */
void asteroid_reset_state(void)
{
    asteroid.seed = 0u;
    asteroid.previous = 0u;
    asteroid.credits = 0u;
    new_game();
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
static void heartbeat(void)
{
    if ((asteroid.tick & 63u) == 0u && asteroid.beat_period > 8u)
        --asteroid.beat_period;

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

/* Advance one tick. A sprite adapter can draw directly from the object
 * arrays without allocating or constructing a vector display list. */
void asteroid_update(uint8_t buttons)
{
    uint8_t pressed = (uint8_t)(buttons & (uint8_t)~asteroid.previous);
    asteroid.previous = buttons;
    if ((pressed & AST_COIN) != 0u && asteroid.credits < 99u) ++asteroid.credits;
    if (asteroid.status == AST_WAITING) {
        /* A held start cannot spend a newly inserted credit. */
        if (asteroid.credits == 0u || (pressed & AST_START) == 0u) return;
        --asteroid.credits;
        new_game();
    }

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
        if (asteroid.lives == 0u) {
            asteroid.status = AST_WAITING;
            return;
        }
    }
    ++asteroid.tick;
    if (asteroid.rocks == 0u && asteroid.lives != 0u) {
        if (asteroid.intermission != 0u) --asteroid.intermission;
        if (asteroid.intermission == 0u) launch_wave();
    }
    update_ship(buttons, pressed);
    move_objects();
    collisions();
    AST_SOUND(AST_SOUND_THRUST, (uint8_t)(kind[SHIP] == 1u && (buttons & AST_THRUST) != 0u));
    heartbeat();
    asteroid_random();
}

void asteroid_frame(uint8_t buttons)
{
    asteroid_update(buttons);
    asteroid.display_end = 0u;
    if (asteroid.status != AST_WAITING) display_objects((uint8_t)(buttons & AST_THRUST));
    display_score();
    if (asteroid.status != AST_PLAYING) display_end_of_game();
    emit(0xb000u);
}
